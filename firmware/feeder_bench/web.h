// Wi-Fi: сторінки налаштувань і команди через HTTP. Працює на окремому ядрі,
// щоб повільний телефон не заважав подачі. Команди виконує головний цикл.
#pragma once
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <esp_sntp.h>
#include <PBKDF2_HMACBuilder.h>
#include <SHA2Builder.h>
#include <WebServer.h>
#include <WiFi.h>
#include "cli.h"
#include "config.h"
#include "dual.h"
#include "font.h"
#include "journal.h"
#include "net.h"
#include "page.h"
#include "telegram.h"
#include "users.h"

struct Live {
  State state[2] = {State::Empty, State::Empty};
  Swap swap = Swap::Run;
  DualIn in = {};
  float speed[2] = {0, 0};
  bool driver[2] = {false, false};
  bool automatic = false, forgotten = false, signal = false, hall = false, waiting = false;
  int8_t active = -1, owner = -1;  // головний канал; чия нитка на датчику C
  uint8_t lamp = 0;                 // Show: сторінка показує те саме, що індикатор
};

namespace web {
DNSServer dns;  // у власній мережі: будь-яке ім'я веде до подавача, тож телефон сам відкриває сторінку

SemaphoreHandle_t lock;  // захищає все до порожнього рядка
Config config;
NetConfig net;
Live live;
bool changed = false, netChanged = false;  // змінено зі сторінки, головний цикл має забрати
bool reload = false;                       // net новий, Wi-Fi треба запустити знову
Users users;
AccessKeys keys;
bool usersChanged = false;  // головний цикл має записати users і keys у пам'ять
enum class Job : uint8_t { None, Waiting, Running, Done } job = Job::None;
char line[160];
Role lineRole = Role::None;
char lineUser[17] = "";
Via lineVia = Via::Web;
String answer;
Wifi mode = Wifi::Off;
char address[16] = "";
// Оновлення: сторінка просить (Ask), головний цикл завмирає (Go), а після запису перезапускає плату (Restart).
enum class Upgrade : uint8_t { None, Ask, Go, Restart };
volatile Upgrade upgrade = Upgrade::None;
char resume[52] = "";  // «вхід ім'я» того, хто оновлює: після перезапуску вхід лишиться. З постійним ключем замість входу «-»
FirmwareInfo firmware;

volatile bool wanted = false, hold = false, resetAdmin = false;

WebServer server(80);
WifiPlan plan;
Sessions sessions;  // лише для задачі web
uint32_t failures = 0, failedAt = 0;
uint32_t lastSeen = 0;

struct Guard {
  Guard() { xSemaphoreTake(lock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(lock); }
};

// Оболонка сторінки: меню за роллю і вміст. path: де ми зараз, щоб позначити в меню.
void send(int code, const String& body, Role role = Role::None, const char* path = "") {
  static const struct { const char *path, *name; Role need; } MENU[] = {
      {"/", "Подача", Role::Viewer}, {"/settings", "Налаштування", Role::Expert}, {"/password", "Профіль", Role::Viewer}};
  String h = HEAD;
  if (role != Role::None) {
    h += "<header>";
    for (auto& m : MENU) if (role >= m.need) h += String("<a href=") + m.path + (strcmp(m.path, path) ? ">" : " aria-current=page>") + m.name + "</a>";
    h += "</header>";
  }
  h += "<main>";
  h += body;
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "text/html; charset=utf-8", h + "</main></html>");
}

// Відмова: що сталося і куди повернутись.
void refuse(int code, const char* what, const String& why, const char* back) {
  send(code, String("<h1>") + what + "</h1><p>" + why + "</p><div class=row><a class=button href=" + back + ">Повернутися</a></div>");
}
String saved(const char* text) { return server.hasArg("ok") ? String("<p class=note>") + text + "</p>" : String(""); }

String escape(const char* s) {
  String r;
  for (; *s; s++) {
    if (*s == '&') r += "&amp;";
    else if (*s == '<') r += "&lt;";
    else if (*s == '"') r += "&quot;";
    else r += *s;
  }
  return r;
}

// Чужа сторінка в браузері не має надсилати нам запити.
bool foreign() {
  String o = server.header("Origin");
  if (!o.length() || o == "http://" + server.hostHeader()) return false;
  refuse(403, "Запит відхилено", "Він прийшов з іншої сторінки.", "/");
  return true;
}

// Повільний хеш із випадковою сіллю. Рахує близько тисячі повторів, тож не викликати під lock.
void hash(const char* pass, Secret& s) {
  SHA256Builder sha;
  PBKDF2_HMACBuilder k(&sha);
  k.setPassword((const uint8_t*)pass, strlen(pass));
  k.setSalt(s.salt, sizeof s.salt);
  k.setIterations(1000);
  k.calculate();
  k.getBytes(s.hash);
}
Secret makeSecret(const char* pass) {
  Secret s;
  esp_fill_random(s.salt, sizeof s.salt);
  hash(pass, s);
  return s;
}
bool matches(const char* pass, const Secret& known) {
  static const uint8_t NONE[32] = {};
  Secret s;
  memcpy(s.salt, known.salt, sizeof s.salt);
  hash(pass, s);  // якщо хеш не порахувався, у s.hash лишаються нулі, і це не має пройти
  return *pass && sameBytes(s.hash, known.hash, sizeof s.hash) && !sameBytes(s.hash, NONE, sizeof s.hash);
}

const char* edit(char what, const char* name, Role role, const Secret& s, const char* to, const char* me) {
  const char* error;
  {
    Guard g;
    error = editUser(users, what, name, role, s, to, me);
    if (!error) usersChanged = true;
  }
  if (!error) tg::userEdited(what, name, to);
  return error;
}

Role roleFor(const char* login) {
  Guard g;
  User* u = users.find(login);
  return u && u->on ? u->role : Role::None;
}

String cookie() {
  String all = "; " + server.header("Cookie");
  int i = all.indexOf("; sid=");
  return i < 0 ? String("") : all.substring(i + 6, i + 6 + 32);
}

void keyHash(const char* key, uint8_t (&out)[32]) {  // ключ випадковий і довгий, повільний хеш не потрібен
  SHA256Builder sha;
  sha.begin();
  sha.add((const uint8_t*)key, strlen(key));
  sha.calculate();
  sha.getBytes(out);
}

bool byKey() { return server.header("X-Feeder-Key").length(); }

// Хто надіслав запит. Роль щоразу береться зі списку, тож зміна прав діє одразу. update: ключ дозволяє оновлення.
User visitor(bool* update = nullptr) {
  if (byKey()) {
    uint8_t h[32];
    bool can = false;
    keyHash(server.header("X-Feeder-Key").c_str(), h);
    Guard g;
    User* u = keys.who(users, h, can);
    if (update) *update = can;
    return u ? *u : User();
  }
  String t = cookie();
  Guard g;
  User* u = sessions.who(t.c_str(), users, millis());
  return u ? *u : User();
}

void redirect(const char* to) {
  server.sendHeader("Location", to);
  server.send(303);
}

// Перевіряє вхід і роль. Якщо не можна, сама надсилає відповідь.
bool allowed(Role need, User* who = nullptr) {
  if (server.method() == HTTP_POST && foreign()) return false;
  User u = visitor();
  if (who) *who = u;
  if (u.role != Role::None) lastSeen = millis();
  if (u.role >= need) return true;
  if (u.role != Role::None) refuse(403, "Немає доступу", "Для вашої ролі це закрито. Права змінює адміністратор.", "/");
  else if (server.method() == HTTP_GET && server.uri() != "/state") redirect("/login");
  else refuse(401, "Потрібен вхід", "Увійдіть ще раз.", "/login");
  return false;
}

// Адреса плати у власній мережі, інакше порожньо.
String ownAddress() {
  Guard g;
  return mode == Wifi::Ap || mode == Wifi::Standard ? address : "";
}

// Телефон після під'єднання перевіряє інтернет за чужою адресою. Переспрямування на подавач відкриває віконце входу.
// Не відповідати 204, ніби інтернет є: перевірка HTTPS однаково не пройде, і Android спитає, чи лишатись у мережі.
// Ведемо на IP, а не на .local: у віконці ім'я може не знайтись.
bool portal() {
  String ip = ownAddress(), asked = server.hostHeader(), name;
  { Guard g; name = net.host; }
  if (!ip.length() || asked == ip || asked == name + ".local") return false;
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Location", "http://" + ip + "/");
  server.send(302, "text/plain", "Podavach");
  return true;
}

void missing() {
  if (!portal()) refuse(404, "Немає такої сторінки", "Можливо, адресу введено з помилкою.", "/");
}

void loginPage() {
  lastSeen = millis();
  String h = LOGIN;
  if (ownAddress().length()) {
    Guard g;
    h += String("<p class=soft>Усе можна зробити просто в цьому віконці. Потрібен звичайний браузер? На Android виберіть у меню віконця пункт «Використовувати мережу як є» або схожий, на iPhone залишіться в мережі без інтернету, і відкрийте <b>http://") + net.host + ".local</b>.</p>";
  }
  send(200, h);
}

// Перевіряє ім'я й пароль із запиту. Якщо не можна, сама надсилає відповідь.
bool proven(User& u, const char* what) {
  if (foreign()) return false;
  // Після п'яти помилок поспіль одна спроба на 5 секунд, щоб пароль не підібрали перебором.
  if (failures >= 5 && millis() - failedAt < 5000) return refuse(429, "Забагато спроб", "Зачекайте 5 секунд і спробуйте знову.", "/login"), false;
  String name = server.arg("name"), pass = server.arg("pass");
  { Guard g; if (User* f = users.find(name.c_str())) u = *f; }
  if (pass.length() > 63 || !matches(pass.c_str(), u.secret) || u.role == Role::None || !u.on) {
    failures++;
    failedAt = millis();
    journal::add(Via::Web, badName(name.c_str()) ? "?" : name.c_str(), what, "неправильне ім'я або пароль");
    return refuse(401, "Не вдалося увійти", "Неправильне ім'я або пароль.", "/login"), false;
  }
  failures = 0;
  lastSeen = millis();
  return true;
}

void randomToken(char (&t)[33]) {
  uint8_t r[16];
  esp_fill_random(r, sizeof r);
  for (int i = 0; i < 16; i++) snprintf(t + 2 * i, 3, "%02x", r[i]);
}

void login() {
  User u;
  if (!proven(u, "Вхід на сторінку")) return;
  char token[33];
  randomToken(token);
  sessions.open(token, u, millis());
  journal::add(Via::Web, u.name, "Вхід на сторінку");
  server.sendHeader("Set-Cookie", String("sid=") + token + "; HttpOnly; SameSite=Strict; Path=/");
  redirect("/");
}

void logout() {
  if (foreign()) return;
  sessions.close(cookie().c_str());
  redirect("/login");
}

void home() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  bool can = u.role >= Role::Operator;
  String h = SCRIPT;
  h += HOME_TOP;
  if (can) h += HOME_BUTTONS;
  h += HOME_WAY;
  if (can) h += HOME_JOG_A;
  h += HOME_MID;
  if (can) h += HOME_JOG_B;
  send(200, h + HOME_SCRIPT, u.role, "/");
}

// Майстер: на сторінці розгорнуто лише поточний крок, зроблені позначено, наступні видно назвами.
struct TgStep { int now; tg::Info i; bool home; };
TgStep telegramStep() {
  TgStep s{0, tg::state(), false};
  { Guard g; s.home = mode == Wifi::Client; }
  s.now = !s.home ? 1 : s.i.bot != tg::Bot::Ok ? 2 : !s.i.chats ? 3 : !s.i.delivered ? 4 : 5;
  return s;
}
// Коли цей рядок змінився, сторінка оновлює себе.
String telegramMark(const TgStep& s) {
  char b[32];
  snprintf(b, sizeof b, "%d-%d-%d-%d-%d-%lx", s.now, (int)s.i.bot, s.i.chats, s.i.waiting, s.i.code[0] != 0, (unsigned long)(uintptr_t)s.i.error & 0xffff);
  return b;
}
// Посилання й код для того, хто дивиться на сторінку. Чужий код не показуємо.
String invite(const tg::Info& i, const char* login, const char* back = "telegram") {
  if (!i.code[0] || strcmp(i.login, login))
    return String("<form method=post action=/telegram/me><input type=hidden name=back value=") + back + "><button class=main name=do value=link>Під'єднати мій Telegram</button></form>";
  return String("<p>Натисніть кнопку. Відкриється ваш бот, там натисніть <b>Start</b> (або «Почати»).</p><p><a class='button main' target=_blank rel=noreferrer href=\"https://t.me/") + i.name + "?start=" + i.code +
         "\">Відкрити бота</a></p><p>Telegram на іншому пристрої? Знайдіть там <b>@" + i.name + "</b> і надішліть йому код <b>" + i.code +
         "</b></p><p class=soft>Код діє 15 хвилин і лише раз. Нікому його не передавайте: він дає ваші права.</p><p class=note>Чекаю на вас у Telegram...</p>";
}

// Оновлення прошивки. Спершу адмін ще раз вводить пароль, після цього його вхід має 10 хвилин на завантаження файлу.
const uint32_t UPGRADE_MS = 10 * 60000;
char upgradeKey[33] = "";
uint32_t upgradeFrom = 0;
bool writing = false, written = false;
String upgradeError;
FirmwareCheck check;

bool upgradeOpen() {
  bool can = false;
  if (byKey()) return visitor(&can).role == Role::Admin && can;
  return upgradeKey[0] && cookie() == upgradeKey && millis() - upgradeFrom < UPGRADE_MS;
}

void upgradePage() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  FirmwareInfo f;
  { Guard g; f = firmware; }
  String h = String("<h1>Оновлення прошивки</h1><p>Зараз працює версія <b>") + f.version + "</b>.</p>";
  if (f.trial) h += "<p class=note>Нова версія запустилась. Ще до пів хвилини плата перевіряє її, не вимикайте живлення.</p><script>setTimeout(()=>location='/update',5000)</script>";
  else if (server.hasArg("ok") && !f.rolled) h += "<p class=note>Оновлено</p>";
  else if (f.rolled) h += "<p class='note bad'>Остання нова версія не запустилась, тож плата повернулась до попередньої.</p>";
  if (!f.trial && upgradeOpen()) h += UPGRADE_FORM;
  else if (!f.trial) h += "<form method=post action=/update/allow><label class=field>Ваш пароль<small>Ще раз, бо прошивка керує моторами. Після цього буде 10 хвилин, щоб вибрати файл.</small>"
                          "<input name=pass type=password autocomplete=current-password required></label><button class=main>Далі</button></form>";
  send(200, h, u.role, "/settings");
}

void upgradeState() {
  if (!allowed(Role::Admin)) return;
  FirmwareInfo f;
  { Guard g; f = firmware; }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", f.trial ? "trial" : f.rolled ? "rolled" : "ok");
}

void upgradeAllow() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  if (failures >= 5 && millis() - failedAt < 5000) return refuse(429, "Забагато спроб", "Зачекайте 5 секунд і спробуйте знову.", "/update");
  if (!matches(server.arg("pass").c_str(), u.secret)) {
    failures++;
    failedAt = millis();
    journal::add(Via::Web, u.name, "Оновлення прошивки", "неправильний пароль");
    return refuse(403, "Не вдалося продовжити", "Неправильний пароль.", "/update");
  }
  if (byKey()) return refuse(400, "Не вдалося продовжити", "Дозвіл для ключа дають під час його створення: key --update.", "/update");
  failures = 0;
  strlcpy(upgradeKey, cookie().c_str(), sizeof upgradeKey);
  upgradeFrom = millis();
  redirect("/update");
}

// Новий ключ для програми, наприклад tools/feeder.py. Показуємо його один раз, попередній ключ цього користувача зникає.
void newKey() {
  User u;
  if (!proven(u, "Створити ключ")) return;
  bool update = server.arg("update") == "1";
  if (update && u.role != Role::Admin) return refuse(403, "Ключ не створено", "Оновлювати прошивку може лише адмін.", "/");
  char key[33];
  uint8_t h[32];
  randomToken(key);
  keyHash(key, h);
  {
    Guard g;
    keys.put(users, u, h, update);
    usersChanged = true;
  }
  journal::add(Via::Web, u.name, update ? "Створити ключ, оновлення дозволено" : "Створити ключ");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", key);
}

void upgradeStop(const char* why) {
  if (writing) Update.abort();
  writing = false;
  upgradeError = why;
  Guard g;
  upgrade = Upgrade::None;
}

// Головний цикл дозволяє, лише коли подача на паузі й мотори стоять.
bool upgradeAsk() {
  { Guard g; upgrade = Upgrade::Ask; }
  for (uint32_t from = millis(); millis() - from < 1500;) {
    vTaskDelay(2);
    Guard g;
    if (upgrade == Upgrade::Go) return true;
  }
  Guard g;
  if (upgrade == Upgrade::Go) return true;
  upgrade = Upgrade::None;
  return false;
}

// Частини файлу. Відповідь тут надсилати не можна, це зробить upgradeDone.
void upgradeChunk() {
  HTTPUpload& p = server.upload();
  if (p.status == UPLOAD_FILE_START) {
    upgradeStop("");
    written = false;
    check = FirmwareCheck();
    lastSeen = millis();
    String from = server.header("Origin");
    if ((from.length() && from != "http://" + server.hostHeader()) || visitor().role != Role::Admin) return upgradeStop("немає доступу");
    if (!upgradeOpen()) return upgradeStop(byKey() ? "цей ключ не дозволяє оновлення, створіть новий із --update" : "спершу введіть свій пароль");
    if (firmware.trial) return upgradeStop("плата ще перевіряє попереднє оновлення, зачекайте пів хвилини");
    if (!upgradeAsk()) return upgradeStop("подавач працює. Вимкніть автоматику й дочекайтесь, поки мотори стануть");
    if (!Update.begin()) return upgradeStop("плата не дала місця для нової версії");
    writing = true;
  } else if (p.status == UPLOAD_FILE_WRITE) {
    if (!writing) return;
    check.add(p.buf, p.currentSize);
    if (check.wrongStart()) return upgradeStop("це не прошивка подавача. Потрібен файл firmware.bin");
    if (Update.write(p.buf, p.currentSize) != p.currentSize) return upgradeStop("файл завеликий або не записався");
    lastSeen = millis();
    vTaskDelay(1);  // інакше сторож вирішить, що ядро зависло
  } else if (p.status == UPLOAD_FILE_END) {
    if (!writing) return;
    if (!check.good()) return upgradeStop("це не прошивка подавача. Потрібен файл firmware.bin");
    if (!Update.end(true)) return upgradeStop("файл пошкоджений або неповний");
    writing = false;
    written = true;
  } else upgradeStop("зв'язок обірвався");
}

void upgradeDone() {
  User u;
  bool ok = written;
  String why = upgradeError.length() ? upgradeError : String("файл не отримано");
  written = false;
  upgradeError = "";
  if (!allowed(Role::Admin, &u)) return;
  if (!ok) {
    journal::add(Via::Web, u.name, "Оновлення прошивки", why.c_str());
    return refuse(400, "Прошивку не оновлено", String("Причина: ") + why + ". Працює попередня версія.", "/update");
  }
  send(200, "<h1>Нову версію записано</h1><p>Плата перезапускається. За хвилину відкрийте <a href=/update>сторінку оновлення</a>.</p>");
  Guard g;
  snprintf(resume, sizeof resume, "%s %s", byKey() ? "-" : upgradeKey, u.name);
  upgradeKey[0] = 0;
  upgrade = Upgrade::Restart;
}

// Після перезапуску лишає вхід тому, хто оновлював. Викликати до start().
void resumeSession(const char* text) {
  char key[33], name[17];
  if (sscanf(text, "%32s %16s", key, name) != 2 || (strlen(key) != 32 && strcmp(key, "-"))) return;
  if (User* u = users.find(name)) {
    if (key[1]) sessions.open(key, *u, millis());
    journal::add(Via::Web, name, "Оновлення прошивки", firmware.trial ? nullptr : "нова версія не запустилась");
  }
}

void passwordPage() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  TgStep s = telegramStep();
  String telegram = "";
  if (s.i.bot == tg::Bot::Ok) {
    bool mine = false;
    { tg::Guard g; for (const TgLink& l : tg::config.link) mine |= l.user && !strcmp(l.login, u.name); }
    telegram = SCRIPT;
    telegram += "<h2>Мій Telegram</h2>";
    if (mine) telegram += String("<p>Під'єднано до @") + s.i.name + ". Туди приходять сповіщення, " + (u.role >= Role::Operator ? "а бот слухається /status, /pause і /resume" : "а бот відповідає на /status") +
                          ".</p><form method=post action=/telegram/me><button name=do value=unlink>Від'єднати</button></form>";
    else telegram += String("<p>Отримуйте сповіщення про котушки й питайте бота, що відбувається.</p>") + invite(s.i, u.name, "me");
    telegram += "<script>const mark='" + telegramMark(s) + TG_SCRIPT;
  }
  send(200, String("<h1>") + u.name + "</h1><p>Роль: " + ROLE_NAMES[(int)u.role] + "</p><form method=post action=/logout><button>Вийти</button></form>"
            "<h2>Змінити пароль</h2><form method=post action=/password>"
            "<label class=field>Старий пароль<input name=old type=password autocomplete=current-password required></label>"
            "<label class=field>Новий пароль<small>Від 4 символів. Після зміни треба увійти знову.</small><input name=pass type=password minlength=4 maxlength=63 autocomplete=new-password required></label>"
            "<button class=main>Змінити пароль</button></form>" + telegram, u.role, "/password");
}

void passwordSave() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  String old = server.arg("old"), pass = server.arg("pass");
  const char* error = matches(old.c_str(), u.secret) ? badPassword(pass.c_str()) : "старий пароль неправильний";
  if (!error) error = edit('p', u.name, u.role, makeSecret(pass.c_str()), "", u.name);
  journal::add(Via::Web, u.name, "Змінити свій пароль", error);
  if (error) return refuse(400, "Пароль не змінено", String("Причина: ") + error + ".", "/password");
  redirect("/login");
}

String roles(Role now) {
  String h = "<select name=role>";
  for (int i = 1; i <= 4; i++) {
    h += String("<option value=") + ROLE_KEYS[i] + (i == (int)now ? " selected>" : ">") + ROLE_NAMES[i];
  }
  return h + "</select>";
}

// Імена складаються лише з літер, цифр і . _ -, тож у сторінку їх можна вставляти як є.
void usersPage() {
  User me;
  if (!allowed(Role::Admin, &me)) return;
  Users all;
  AccessKeys known;
  { Guard g; all = users; known = keys; }
  String h = String("<h1>Користувачі</h1>") + saved("Збережено");
  for (const User& u : all.list) {
    if (u.role == Role::None) continue;
    h += String("<details><summary>") + u.name + "<span>" + ROLE_NAMES[(int)u.role] + (u.on ? "" : ", вимкнений") + "</span></summary>";
    String form = String("<form method=post action=/users><input type=hidden name=name value=") + u.name + ">";
    if (&u != &all.list[0] && strcmp(u.name, me.name)) {  // собі й основному admin лише пароль, це перевіряє і users.h
      h += form + "<label class=field>Роль" + roles(u.role) + "</label><button name=do value=role>Змінити роль</button></form>";
      h += form + "<label class=field>Нове ім'я<input name=to maxlength=16 autocapitalize=none autocomplete=off required></label><button name=do value=name>Змінити ім'я</button></form>";
    }
    h += form + "<label class=field>Новий пароль<input name=pass type=password minlength=4 maxlength=63 autocomplete=new-password required></label><button name=do value=pass>Змінити пароль</button></form>";
    if (&u != &all.list[0] && strcmp(u.name, me.name)) {
      h += form + "<div class=row><button name=do value=" + (u.on ? "off>Вимкнути" : "on>Увімкнути") + "</button><button class=bad name=do value=del onclick=\"return confirm('Видалити користувача?')\">Видалити</button></div></form>";
    }
    if (AccessKeys::Key* k = known.of(u)) h += form + "<p>Є ключ для програм" + (k->update ? ", дозволяє оновлювати прошивку" : "") + ". Новий пароль теж його скасує.</p><button name=do value=unkey>Відкликати ключ</button></form>";
    h += "</details>";
  }
  h += "<h2>Додати користувача</h2><form method=post action=/users><label class=field>Ім'я<small>Латинські літери, цифри, крапка, _ або -</small><input name=name maxlength=16 autocapitalize=none autocomplete=off required></label>"
       "<label class=field>Пароль<input name=pass type=password minlength=4 maxlength=63 autocomplete=new-password required></label><label class=field>Роль"
       "<small>Перегляд бачить стан. Оператор ще й керує подачею. Експерт міняє налаштування. Адміністратор ще й Wi-Fi та користувачів.</small>";
  send(200, h + roles(Role::Viewer) + "</label><button class=main name=do value=add>Додати</button></form>", me.role, "/settings");
}

void usersSave() {
  User me;
  if (!allowed(Role::Admin, &me)) return;
  String what = server.arg("do"), name = server.arg("name"), pass = server.arg("pass");
  if (what == "unkey") {
    bool ok = false;
    {
      Guard g;
      if (User* u = users.find(name.c_str())) { ok = keys.of(*u); keys.drop(*u); usersChanged = true; }
    }
    if (!ok) return refuse(400, "Не збережено", "Ключа вже немає.", "/users");
    journal::add(Via::Web, me.name, (String("Відкликати ключ ") + name).c_str());
    return redirect("/users?ok=1");
  }
  Role role = roleOf(server.arg("role").c_str());
  bool withPass = what == "add" || what == "pass";
  char op = what == "add" ? 'a' : what == "pass" ? 'p' : what == "role" ? 'l' : what == "del" ? 'd' : what == "name" ? 'n' : what == "on" ? '1' : what == "off" ? '0' : 0;
  const char* error = withPass ? badPassword(pass.c_str()) : nullptr;
  if (!error) error = edit(op, name.c_str(), role, withPass ? makeSecret(pass.c_str()) : Secret(), server.arg("to").c_str(), me.name);
  char text[120];
  if (op && !badName(name.c_str())) {
    cli::userText(text, sizeof text, op, name.c_str(), role, badName(server.arg("to").c_str()) ? "?" : server.arg("to").c_str());
    journal::add(Via::Web, me.name, text, error);
  }
  if (error) return refuse(400, "Не збережено", String("Причина: ") + error + ".", "/users");
  redirect("/users?ok=1");
}

// Як показати параметр людині: пояснення під назвою. yes: замість числа 0 або 1 вибір «Ні» чи «Так».
struct Shown { const char *key, *label, *hint; bool yes; };
const Shown EVERYDAY[] = {
    {"path", "Довжина трубки до принтера, мм", "Від виходу подавача до екструдера принтера. За нею подавач розуміє, що заміну завершено.", false},
    {"light", "Яскравість індикатора, %", "0 вимикає світлодіод.", false}};
const Shown TECHNICAL[] = {
    {"inva", "Мотор A крутить навпаки", "Поставте «Так», якщо нитка A йде назад замість уперед. Дроти перепаювати не треба.", true},
    {"invb", "Мотор B крутить навпаки", "Те саме для нитки B.", true},
    {"speed", "Найбільша швидкість подачі, мм/с", "Для сопла 0,8 на повній швидкості треба понад 20.", false},
    {"jog", "Швидкість заправляння, мм/с", "Коли нитку веде кнопка.", false},
    {"accel", "Прискорення, мм/с²", "Менше, якщо мотор пропускає кроки на старті.", false},
    {"run", "Струм мотора, А", "Почніть із 0,5. Додавайте потроху, якщо мотор пропускає кроки.", false},
    {"hold", "Струм утримання, А", "Коли мотор стоїть, але тримає нитку.", false},
    {"jam", "Перевіряти затор після, мм", "Стільки подано, а каретка й досі показує нестачу.", false},
    {"siginv", "Перевернути сигнал принтеру", "Якщо принтер бачить нитку, коли її немає.", true}};

template <size_t N>
void fields(String& h, const Shown (&list)[N], Config& c) {
  char b[600];
  for (const Shown& x : list)
    for (const Field& f : FIELDS) {
      if (strcmp(f.key, x.key)) continue;
      int n = snprintf(b, sizeof b, "<label class=field>%s<small>%s</small>", x.label, x.hint);
      bool on = f.at(c) > 0.5f;
      if (x.yes) snprintf(b + n, sizeof b - n, "<select name=%s><option value=0>Ні<option value=1%s>Так</select></label>", f.key, on ? " selected" : "");
      else snprintf(b + n, sizeof b - n, "<input name=%s type=number inputmode=decimal min=%g max=%g step=any value=%g required></label>", f.key, f.min, f.max, f.at(c));
      h += b;
    }
}

void settings() {
  User u;
  if (!allowed(Role::Expert, &u)) return;
  Config c;
  { Guard g; c = config; }
  String h = SCRIPT;
  h += "<h1>Налаштування</h1>" + saved("Збережено");
  if (u.role >= Role::Admin) h += "<div class=row><a class=button href=/wifi>Мережа Wi-Fi</a><a class=button href=/telegram>Сповіщення в Telegram</a><a class=button href=/users>Користувачі</a><a class=button href=/log>Журнал дій</a><a class=button href=/update>Оновлення прошивки</a></div>";
  h += "<h2>Подача</h2><form method=post action=/save>";
  fields(h, EVERYDAY, c);
  h += "<details><summary>Технічні параметри<span>мотор, швидкості, сигнал принтеру</span></summary>";
  fields(h, TECHNICAL, c);
  send(200, h + "</details><div class=row><button class=main>Зберегти</button></div></form>" + CALIBRATION + CALIBRATION_SCRIPT, u.role, "/settings");
}

// Числа для сторінки. Слова до них підбирає скрипт у page.h.
void state() {
  if (!allowed(Role::Viewer)) return;
  Live l;
  { Guard g; l = live; }
  char b[640];
  int n = snprintf(b, sizeof b, "{\"auto\":%d,\"waiting\":%d,\"forgotten\":%d,\"lamp\":%d,\"active\":%d,\"owner\":%d,\"swap\":\"%s\",\"signal\":%d,"
                   "\"c\":%d,\"pos\":%.3f,\"posOk\":%d,\"hall\":%d,\"ch\":[", l.automatic, l.waiting, l.forgotten, l.lamp, l.active, l.owner, name(l.swap),
                   l.signal, l.in.common, l.in.pos, l.in.posOk, l.hall);
  for (int i = 0; i < 2; i++)
    n += snprintf(b + n, sizeof b - n, "%s{\"s\":\"%s\",\"in\":%d,\"v\":%.2f,\"fed\":%.0f,\"drv\":%d}", i ? "," : "", name(l.state[i]), l.in.filament[i], l.speed[i], l.in.fed[i], l.driver[i]);
  snprintf(b + n, sizeof b - n, "]}");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", b);
}

void font(const uint8_t* d, size_t n) {
  server.sendHeader("Cache-Control", "max-age=31536000");
  server.send_P(200, "font/woff2", (const char*)d, n);
}

void save() {
  User u;
  if (!allowed(Role::Expert, &u)) return;
  char text[200] = "";
  int n = 0;
  {
    Guard g;
    for (const Field& f : FIELDS) {
      if (!server.hasArg(f.key)) continue;
      float was = f.at(config);
      setField(config, f, server.arg(f.key).c_str());
      if (f.at(config) != was && n < (int)sizeof text - 40) n += snprintf(text + n, sizeof text - n, "%s%s: %g замість %g", n ? ", " : "Параметри: ", f.key, f.at(config), was);
    }
    changed = true;
  }
  if (n) journal::add(Via::Web, u.name, text);
  redirect("/settings?ok=1");
}

void wifiPage() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  NetConfig n;
  { Guard g; n = net; }
  String h = "<h1>Wi-Fi</h1><form method=post action=/wifi><fieldset><legend>Як під'єднуватись до подавача</legend><label class=pick><input type=radio name=mode value=ap";
  h += n.client ? "" : " checked";
  h += ">Подавач створює власну мережу</label><label class=pick><input type=radio name=mode value=client";
  h += n.client ? " checked" : "";
  h += ">Подавач заходить у вашу домашню мережу</label></fieldset><label class=field>Назва мережі<small>Лише 2,4 ГГц.</small><input name=ssid maxlength=32 autocapitalize=none required value=\"";
  h += escape(n.ssid);
  h += "\"></label><label class=field>Пароль мережі<small>Порожньо: лишиться попередній.</small><input name=pass type=password maxlength=63 autocomplete=new-password></label>"
       "<label class=field>Адреса подавача<small>Латинські літери, цифри й дефіс. Без .local.</small><input name=host maxlength=38 autocapitalize=none spellcheck=false required value=\"";
  h += n.host;
  h += String("\"></label><p class=soft>Зараз сторінка відкривається за адресою <b>http://") + n.host + ".local</b> і у власній мережі, і в домашній.</p>"
       "<button class=main>Зберегти</button></form>"
       "<h2>Якщо зв'язок зникне</h2><p>Коли подавач не може зайти у вашу мережу, він сам створює стандартну: <b>Podavach</b>. Її можна викликати й кнопкою BOOT: тримайте від 10 до 19 секунд.</p>";
  send(200, h, u.role, "/settings");
}

void wifiSave() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  NetConfig n;
  { Guard g; n = net; }
  bool client = server.arg("mode") == "client";
  String ssid = server.arg("ssid"), pass = server.arg("pass");
  const char* error = nullptr;
  if (!pass.length()) {
    if (client != n.client || ssid != n.ssid) error = "для нової мережі потрібен пароль (відкриту мережу можна задати через USB)";
    pass = n.pass;
  }
  if (!error) error = setNet(n, client, ssid.c_str(), pass.c_str());
  if (!error && server.hasArg("host")) error = setHost(n, server.arg("host").c_str());
  if (error) return refuse(400, "Не збережено", String("Причина: ") + error + ".", "/wifi");
  String link = String("<a href=http://") + n.host + ".local>http://" + n.host + ".local</a>";
  send(200, client ? String("<h1>Під'єднуюсь до вашої мережі</h1><p>Перейдіть телефоном у ту саму мережу й відкрийте ") + link + ". Якщо за хвилину не відкрилось, шукайте мережу Podavach.</p>"
                     "<p>Налаштовуєте Telegram? Увійдіть там ще раз і відкрийте Налаштування, Сповіщення в Telegram.</p>"
                   : String("<h1>Збережено</h1><p>Під'єднайтеся до мережі <b>") + escape(n.ssid) + "</b> знову й відкрийте " + link + ". Не відкривається? Спробуйте <a href=http://192.168.4.1>192.168.4.1</a>.</p>");
  char text[140];
  snprintf(text, sizeof text, "Wi-Fi: %s %s, адреса %s.local", client ? "домашня мережа" : "власна мережа", n.ssid, n.host);
  journal::add(Via::Web, u.name, text);
  Guard g;
  net = n;
  netChanged = reload = true;
}

void telegramState() {
  if (allowed(Role::Viewer)) { server.sendHeader("Cache-Control", "no-store"); server.send(200, "text/plain", telegramMark(telegramStep())); }
}

void telegramPage() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  TgStep s = telegramStep();
  NetConfig n;
  { Guard g; n = net; }
  String error = s.i.error[0] ? String("<p class='note bad'>Не вийшло: ") + s.i.error + ".</p>" : String("");
  const char chats[] = {char('0' + s.i.chats), 0};
  auto open = [&](int k, const char* title, const String& done) {
    String h = String("<li") + (s.now == k ? " class=here aria-current=step" : s.now > k ? " class=done" : "") + "><h2>" + title + "</h2>";
    if (s.now > k) h += "<p class=soft>" + done + "</p>";
    return h;
  };
  String h = SCRIPT;
  h += "<h1>Сповіщення в Telegram</h1>";
  h += s.now == 5 ? TG_READY : TG_INTRO;
  if (s.now == 5) h += error;
  h += "<ol class=wizard>" + open(1, "Домашня мережа Wi-Fi", "Подавач у мережі " + escape(n.ssid) + ", інтернет для Telegram є звідки взяти.");
  if (s.now == 1) { String t = TG_WIFI; t.replace("podavach", n.host); h += t; }
  h += "</li>" + open(2, "Свій бот", String("Бот @") + s.i.name + " відповідає.");
  if (s.now == 2) {
    if (s.i.bot == tg::Bot::Checking) h += error.length() ? error : String("<p class=note>Перевіряю токен...</p>");
    else {
      if (s.i.bot == tg::Bot::BadToken) h += error;
      uint8_t r[2];
      esp_fill_random(r, sizeof r);
      char name[24];
      snprintf(name, sizeof name, "podavach_%02x%02x_bot", r[0], r[1]);
      h += TG_BOT_A;
      h += name;
      h += TG_BOT_B;
    }
  }
  h += "</li>" + open(3, "Ваш Telegram", String("Під'єднано людей: ") + chats + ".");
  if (s.now == 3) {
    h += error;
    h += invite(s.i, u.name);
  }
  h += "</li>" + open(4, "Пробне повідомлення", "Надіслано.");
  if (s.now == 4) {
    h += error;
    h += s.i.waiting ? "<p class=note>Надсилаю...</p>" : "<p>Перевіримо, чи все доходить.</p><form method=post action=/telegram><button class=main name=do value=test>Надіслати пробне</button></form>";
  }
  h += "</li></ol>";
  if (s.i.chats) {
    TgConfig c;
    { tg::Guard g; c = tg::config; }
    h += TG_PEOPLE;
    for (const TgLink& l : c.link) {
      if (!l.user) continue;
      Role r = roleFor(l.login);
      h += String("<form method=post action=/telegram class=person><span><b>") + l.login + "</b> " + (r == Role::None ? "вимкнений" : ROLE_NAMES[(int)r]) + (l.chat != l.user ? ", сповіщення в групу" : "") +
           "</span><input type=hidden name=who value=" + l.login + "><button name=do value=unlink>Від'єднати</button></form>";
    }
  }
  if (s.i.bot != tg::Bot::None) {
    h += "<h2>Керування</h2><form method=post action=/telegram class=row>";
    if (s.now == 5) h += "<button name=do value=test>Надіслати пробне ще раз</button>";
    h += "<button class=bad name=do value=off onclick=\"return confirm('Забути бота й усі чати?')\">Вимкнути й почати спочатку</button></form>";
  }
  send(200, h + "<script>const mark='" + telegramMark(s) + TG_SCRIPT, u.role, "/settings");
}

// Кожен під'єднує собі Telegram сам, бо права там такі самі, як у нього на сторінці.
void telegramMe() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  if (server.arg("do") == "unlink") { tg::unlink(u.name); journal::add(Via::Web, u.name, "Від'єднати свій Telegram"); }
  else if (const char* error = tg::link(u.name)) return refuse(400, "Не вийшло", String("Причина: ") + error + ".", "/password");
  redirect(server.arg("back") == "telegram" ? "/telegram" : "/password");
}

void logPage() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  String h = "<h1>Журнал дій</h1><p class=soft>Останні записи, найновіші зверху. Оновлюється сам. Після вимкнення живлення чи перезапуску журнал починається знову.</p><p id=told class='note bad' role=status hidden></p><ul class=log>";
  long now = time(nullptr);
  journal::Entry e;
  for (int k = 0; journal::get(k, e); k++) {
    unsigned long ago = (millis() - e.ms) / 1000;
    char t[80];
    if (now > 1700000000) snprintf(t, sizeof t, "<time data-t=%ld></time>", now - (long)ago);
    else snprintf(t, sizeof t, "<time>%lu хв тому</time>", ago / 60);  // без інтернету плата не знає, котра година
    h += String("<li>") + t + "<b>" + escape(e.who) + (e.who[0] ? ", " : "") + name(e.via) + "</b><span>" + escape(e.what);
    if (e.times > 1) { snprintf(t, sizeof t, " (разів: %u)", e.times); h += t; }
    h += "</span></li>";
  }
  send(200, h + "</ul>" + LOG_SCRIPT, u.role, "/settings");
}

void telegramSave() {
  User u;
  if (!allowed(Role::Admin, &u)) return;
  String what = server.arg("do"), token = server.arg("token");
  token.trim();
  const char* error = nullptr;
  if (what == "token") error = tg::setToken(token.c_str(), u.name);
  else if (what == "unlink") tg::unlink(server.arg("who").c_str());
  else if (what == "test") error = tg::test();
  else if (what == "off") tg::off();
  String text = what == "token" ? "Telegram: новий бот" : what == "test" ? "Telegram: пробне повідомлення" : what == "off" ? "Telegram: вимкнути бота" : "";
  if (what == "unlink" && !badName(server.arg("who").c_str())) text = "Від'єднати Telegram користувача " + server.arg("who");
  if (text.length()) journal::add(Via::Web, u.name, text.c_str(), error);
  if (error) return refuse(400, "Не вийшло", String("Причина: ") + error + ".", "/telegram");
  redirect("/telegram");
}

// Передає команду головному циклу й чекає на відповідь. Для сторінки й Telegram, вони в різних задачах.
bool execute(const char* text, Role role, const char* user, String& reply, Via via) {
  {
    Guard g;
    if (job != Job::None) return false;
    strlcpy(line, text, sizeof line);
    strlcpy(lineUser, user, sizeof lineUser);
    lineVia = via;
    lineRole = role;  // чи вистачає ролі, вирішує shell.h окремо для кожної команди
    job = Job::Waiting;
  }
  for (uint32_t from = millis();;) {
    vTaskDelay(1);
    Guard g;
    if (job == Job::Done) { job = Job::None; reply = answer; return true; }
    // Уже розпочату команду дочекаємось, а нерозпочату скасовуємо, щоб вона не спрацювала пізніше.
    if (job == Job::Waiting && millis() - from > 1000) { job = Job::None; return false; }
  }
}

// Відповідь бота на /status.
String describe() {
  static const char* const LAMP[] = {"Чекає, поки принтер тягне нитку.", "Подає нитку.", "Замінює котушку.", "Потрібна нова котушка: нитка закінчилась.", "Ручний режим, мотори стоять.",
                                     "Принтер тягне нитку, а автоматику вимкнено.", "Потрібна увага: затор, каретка або драйвер. Подробиці на сторінці подавача."};
  Live l;
  { Guard g; l = live; }
  char b[500];
  int n = snprintf(b, sizeof b, "%s\nАвтоматика: %s", LAMP[l.lamp], l.automatic ? "увімкнена" : l.waiting ? "чекає на мотори" : "вимкнена");
  for (int i = 0; i < 2; i++)
    n += snprintf(b + n, sizeof b - n, "\nКотушка %c%s: %s, подано %.2f м", 'A' + i, l.active == i ? " (головна)" : "", l.in.filament[i] ? "нитка є" : "нитки немає", l.in.fed[i] / 1000);
  return b;
}

// Команда в тілі запиту, відповідь така сама, як через USB у режимі json.
void runLine() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  String body = server.arg("plain"), reply;
  body.trim();
  if (!body.length() || body.length() >= sizeof line || !printable(body.c_str())) return server.send(400);
  if (!execute(body.c_str(), u.role, u.name, reply, Via::Web)) return server.send(503);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/x-ndjson; charset=utf-8", reply);
}

void radio(const NetConfig& n) {
  server.stop();
  MDNS.end();
  dns.stop();
  WiFi.disconnect(true);
  WiFi.softAPdisconnect(true);
  WiFi.persistent(false);  // паролі зберігає лише config головного циклу
  switch (plan.mode) {
    case Wifi::Off: WiFi.mode(WIFI_OFF); return;
    case Wifi::Connecting:
      WiFi.mode(WIFI_STA);
      WiFi.setHostname(n.host);
      WiFi.begin(n.ssid, n.pass[0] ? n.pass : nullptr);
      break;
    default: {
      bool standard = plan.mode == Wifi::Standard;
      WiFi.mode(WIFI_AP);
      if (!WiFi.softAP(standard ? STANDARD_SSID : n.ssid, standard ? STANDARD_PASS : n.pass)) wanted = false;
    }
  }
  server.begin();
}

// Годинник потрібен лише журналу. Плата звіряє його щогодини, записуємо перший раз після ввімкнення.
volatile bool clockSet = false;
void onClock(struct timeval*) { clockSet = true; }

void task(void*) {
  bool clockNoted = false, clockAsked = false;
  uint32_t turn = 0;
  Wifi last = Wifi::Off;
  for (;;) {
    if (hold) {
      hold = false;
      wanted = true;
      plan.hold();
    }
    if (resetAdmin) {
      resetAdmin = false;
      failures = 0;
      edit('p', "admin", Role::Admin, makeSecret("admin"), "", "");
    }
    NetConfig n;
    {
      Guard g;
      n = net;
      if (reload) { reload = false; plan.reload(); }
    }
    bool sta = last == Wifi::Connecting || last == Wifi::Client;
    if (!plan.update(millis(), wanted, n.client, sta && WiFi.status() == WL_CONNECTED, !sta && last != Wifi::Off && WiFi.softAPgetStationNum(),
                     millis() - lastSeen)) wanted = false;
    if (plan.turn != turn) {
      vTaskDelay(pdMS_TO_TICKS(300));  // щоб телефон устиг отримати останню відповідь
      turn = plan.turn;
      radio(n);
    }
    if (plan.mode != last) {
      last = plan.mode;
      bool own = last == Wifi::Ap || last == Wifi::Standard;
      if (own || last == Wifi::Client) MDNS.begin(n.host);
      if (own) dns.start(53, "*", WiFi.softAPIP());
      IPAddress ip = last == Wifi::Client ? WiFi.localIP() : last == Wifi::Off || last == Wifi::Connecting ? IPAddress(0, 0, 0, 0) : WiFi.softAPIP();
      Guard g;
      mode = last;
      strlcpy(address, ip == IPAddress(0, 0, 0, 0) ? "" : ip.toString().c_str(), sizeof address);
      char text[160];
      wifiText(text, sizeof text, last, n, address, n.client && !plan.forced);
      if (last != Wifi::Connecting) journal::board(text, journal::Kind::Network);
      if (last == Wifi::Client && !clockAsked) {
        clockAsked = true;
        sntp_set_time_sync_notification_cb(onClock);
        configTime(0, 0, "pool.ntp.org");
      }
    }
    if (clockSet && !clockNoted) { clockNoted = true; journal::board("Час оновлено з інтернету", journal::Kind::Network); }
    if (last != Wifi::Off) server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(last != Wifi::Off ? 2 : 50));
  }
}

void begin() {
  lock = xSemaphoreCreateMutex();
  journal::begin();
  tg::roleFor = roleFor;
  tg::execute = [](const char* text, Role role, const char* user, String& reply) { return execute(text, role, user, reply, Via::Telegram); };
  tg::describe = describe;
  static const char* headers[] = {"Origin", "Cookie", "X-Feeder-Key"};
  server.collectHeaders(headers, 3);
  server.on("/", HTTP_GET, [] { if (!portal()) home(); });
  server.onNotFound(missing);
  server.on("/state", HTTP_GET, state);
  server.on("/latin.woff2", HTTP_GET, [] { font(FONT_LATIN, sizeof FONT_LATIN); });
  server.on("/cyrillic.woff2", HTTP_GET, [] { font(FONT_CYRILLIC, sizeof FONT_CYRILLIC); });
  server.on("/settings", HTTP_GET, settings);
  server.on("/save", HTTP_POST, save);
  server.on("/login", HTTP_GET, loginPage);
  server.on("/login", HTTP_POST, login);
  server.on("/key", HTTP_POST, newKey);
  server.on("/logout", HTTP_POST, logout);
  server.on("/password", HTTP_GET, passwordPage);
  server.on("/password", HTTP_POST, passwordSave);
  server.on("/users", HTTP_GET, usersPage);
  server.on("/users", HTTP_POST, usersSave);
  server.on("/wifi", HTTP_GET, wifiPage);
  server.on("/wifi", HTTP_POST, wifiSave);
  server.on("/telegram", HTTP_GET, telegramPage);
  server.on("/telegram", HTTP_POST, telegramSave);
  server.on("/log", HTTP_GET, logPage);
  server.on("/telegram/me", HTTP_POST, telegramMe);
  server.on("/telegram/state", HTTP_GET, telegramState);
  server.on("/cli", HTTP_POST, runLine);
  server.on("/update", HTTP_GET, upgradePage);
  server.on("/update", HTTP_POST, upgradeDone, upgradeChunk);
  server.on("/update/allow", HTTP_POST, upgradeAllow);
  server.on("/update/state", HTTP_GET, upgradeState);
}
void start() { xTaskCreatePinnedToCore(task, "web", 10240, nullptr, 1, nullptr, 0); }
}  // namespace web
