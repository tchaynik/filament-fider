// Wi-Fi: сторінки налаштувань і команди через HTTP. Працює на окремому ядрі,
// щоб повільний телефон не заважав подачі. Команди виконує головний цикл.
#pragma once
#include <ESPmDNS.h>
#include <PBKDF2_HMACBuilder.h>
#include <SHA2Builder.h>
#include <WebServer.h>
#include <WiFi.h>
#include "config.h"
#include "dual.h"
#include "font.h"
#include "net.h"
#include "page.h"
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
const char* const HOST = "podavach";  // http://podavach.local у наявній мережі

SemaphoreHandle_t lock;  // захищає все до порожнього рядка
Config config;
NetConfig net;
Live live;
bool changed = false, netChanged = false;  // змінено зі сторінки, головний цикл має забрати
bool reload = false;                       // net новий, Wi-Fi треба запустити знову
Users users;
bool usersChanged = false;  // головний цикл має записати users у пам'ять
enum class Job : uint8_t { None, Waiting, Running, Done } job = Job::None;
char line[160];
Role lineRole = Role::None;
char lineUser[17] = "";
String answer;
Wifi mode = Wifi::Off;
char address[16] = "";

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
  Guard g;
  const char* error = editUser(users, what, name, role, s, to, me);
  if (!error) usersChanged = true;
  return error;
}

String cookie() {
  String all = "; " + server.header("Cookie");
  int i = all.indexOf("; sid=");
  return i < 0 ? String("") : all.substring(i + 6, i + 6 + 32);
}

// Хто надіслав запит. Роль щоразу береться зі списку, тож зміна прав діє одразу.
User visitor() {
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

void loginPage() { lastSeen = millis(); send(200, LOGIN); }

void login() {
  if (foreign()) return;
  // Після п'яти помилок поспіль одна спроба на 5 секунд, щоб пароль не підібрали перебором.
  if (failures >= 5 && millis() - failedAt < 5000) return refuse(429, "Забагато спроб", "Зачекайте 5 секунд і спробуйте знову.", "/login");
  String name = server.arg("name"), pass = server.arg("pass");
  User u;
  { Guard g; if (User* f = users.find(name.c_str())) u = *f; }
  if (pass.length() > 63 || !matches(pass.c_str(), u.secret) || u.role == Role::None || !u.on) {
    failures++;
    failedAt = millis();
    return refuse(401, "Не вдалося увійти", "Неправильне ім'я або пароль.", "/login");
  }
  failures = 0;
  lastSeen = millis();
  uint8_t r[16];
  char token[33];
  esp_fill_random(r, sizeof r);
  for (int i = 0; i < 16; i++) snprintf(token + 2 * i, 3, "%02x", r[i]);
  sessions.open(token, u, millis());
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

void passwordPage() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  send(200, String("<h1>") + u.name + "</h1><p>Роль: " + ROLE_NAMES[(int)u.role] + "</p><form method=post action=/logout><button>Вийти</button></form>"
            "<h2>Змінити пароль</h2><form method=post action=/password>"
            "<label class=field>Старий пароль<input name=old type=password autocomplete=current-password required></label>"
            "<label class=field>Новий пароль<small>Від 4 символів. Після зміни треба увійти знову.</small><input name=pass type=password minlength=4 maxlength=63 autocomplete=new-password required></label>"
            "<button class=main>Змінити пароль</button></form>", u.role, "/password");
}

void passwordSave() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  String old = server.arg("old"), pass = server.arg("pass");
  const char* error = matches(old.c_str(), u.secret) ? badPassword(pass.c_str()) : "старий пароль неправильний";
  if (!error) error = edit('p', u.name, u.role, makeSecret(pass.c_str()), "", u.name);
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
  { Guard g; all = users; }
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
  Role role = roleOf(server.arg("role").c_str());
  bool withPass = what == "add" || what == "pass";
  char op = what == "add" ? 'a' : what == "pass" ? 'p' : what == "role" ? 'l' : what == "del" ? 'd' : what == "name" ? 'n' : what == "on" ? '1' : what == "off" ? '0' : 0;
  const char* error = withPass ? badPassword(pass.c_str()) : nullptr;
  if (!error) error = edit(op, name.c_str(), role, withPass ? makeSecret(pass.c_str()) : Secret(), server.arg("to").c_str(), me.name);
  if (error) return refuse(400, "Не збережено", String("Причина: ") + error + ".", "/users");
  redirect("/users?ok=1");
}

// Як показати параметр людині: пояснення під назвою. yes: замість числа 0 або 1 вибір «Ні» чи «Так».
struct Shown { const char *key, *label, *hint; bool yes; };
const Shown EVERYDAY[] = {
    {"path", "Довжина трубки до принтера, мм", "Від виходу подавача до екструдера принтера. За нею подавач розуміє, що заміну завершено.", false},
    {"light", "Яскравість індикатора, %", "0 вимикає світлодіод.", false}};
const Shown TECHNICAL[] = {
    {"speed", "Найбільша швидкість подачі, мм/с", "Для сопла 0,8 на повній швидкості треба понад 20.", false},
    {"jog", "Швидкість заправляння, мм/с", "Коли нитку веде кнопка.", false},
    {"accel", "Прискорення, мм/с²", "Менше, якщо мотор пропускає кроки на старті.", false},
    {"run", "Струм мотора, А", "Почніть із 0,5. Додавайте потроху, якщо мотор пропускає кроки.", false},
    {"hold", "Струм утримання, А", "Коли мотор стоїть, але тримає нитку.", false},
    {"inv", "Мотори крутять навпаки", "Поставте «Так», якщо нитка йде назад замість уперед.", true},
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
  if (u.role >= Role::Admin) h += "<div class=row><a class=button href=/wifi>Мережа Wi-Fi</a><a class=button href=/users>Користувачі</a></div>";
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
  if (!allowed(Role::Expert)) return;
  {
    Guard g;
    for (const Field& f : FIELDS)
      if (server.hasArg(f.key)) setField(config, f, server.arg(f.key).c_str());
    changed = true;
  }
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
       "<button class=main>Зберегти</button></form>"
       "<h2>Якщо зв'язок зникне</h2><p>Коли подавач не може зайти у вашу мережу, він сам створює стандартну: <b>Podavach</b>. Її можна викликати й кнопкою BOOT: тримайте від 10 до 19 секунд.</p>";
  send(200, h, u.role, "/settings");
}

void wifiSave() {
  if (!allowed(Role::Admin)) return;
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
  if (error) return refuse(400, "Не збережено", String("Причина: ") + error + ".", "/wifi");
  send(200, client ? "<h1>Під'єднуюсь до вашої мережі</h1><p>Перейдіть телефоном у ту саму мережу й відкрийте <a href=http://podavach.local>podavach.local</a>. Якщо за хвилину не відкрилось, шукайте мережу Podavach.</p>"
                   : "<h1>Мережу змінено</h1><p>Під'єднайтеся до мережі з новою назвою й відкрийте <a href=http://192.168.4.1>192.168.4.1</a>.</p>");
  Guard g;
  net = n;
  netChanged = reload = true;
}

// Команда в тілі запиту, відповідь така сама, як через USB у режимі json.
void runLine() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  String body = server.arg("plain");
  body.trim();
  if (!body.length() || body.length() >= sizeof line || !printable(body.c_str())) return server.send(400);
  {
    Guard g;
    if (job != Job::None) return server.send(503);
    strcpy(line, body.c_str());
    strcpy(lineUser, u.name);
    lineRole = u.role;  // чи вистачає ролі, вирішує shell.h окремо для кожної команди
    job = Job::Waiting;
  }
  for (uint32_t from = millis();;) {
    vTaskDelay(1);
    Guard g;
    if (job == Job::Done) { job = Job::None; break; }
    // Уже розпочату команду дочекаємось, а нерозпочату скасовуємо, щоб вона не спрацювала пізніше.
    if (job == Job::Waiting && millis() - from > 1000) { job = Job::None; return server.send(503); }
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/x-ndjson; charset=utf-8", answer);
}

void radio(const NetConfig& n) {
  server.stop();
  MDNS.end();
  WiFi.disconnect(true);
  WiFi.softAPdisconnect(true);
  WiFi.persistent(false);  // паролі зберігає лише config головного циклу
  switch (plan.mode) {
    case Wifi::Off: WiFi.mode(WIFI_OFF); return;
    case Wifi::Connecting:
      WiFi.mode(WIFI_STA);
      WiFi.setHostname(HOST);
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

void task(void*) {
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
      if (last == Wifi::Client) MDNS.begin(HOST);
      IPAddress ip = last == Wifi::Client ? WiFi.localIP() : last == Wifi::Off || last == Wifi::Connecting ? IPAddress(0, 0, 0, 0) : WiFi.softAPIP();
      Guard g;
      mode = last;
      strlcpy(address, ip == IPAddress(0, 0, 0, 0) ? "" : ip.toString().c_str(), sizeof address);
    }
    if (last != Wifi::Off) server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(last != Wifi::Off ? 2 : 50));
  }
}

void begin() {
  lock = xSemaphoreCreateMutex();
  static const char* headers[] = {"Origin", "Cookie"};
  server.collectHeaders(headers, 2);
  server.on("/", HTTP_GET, home);
  server.on("/state", HTTP_GET, state);
  server.on("/latin.woff2", HTTP_GET, [] { font(FONT_LATIN, sizeof FONT_LATIN); });
  server.on("/cyrillic.woff2", HTTP_GET, [] { font(FONT_CYRILLIC, sizeof FONT_CYRILLIC); });
  server.on("/settings", HTTP_GET, settings);
  server.on("/save", HTTP_POST, save);
  server.on("/login", HTTP_GET, loginPage);
  server.on("/login", HTTP_POST, login);
  server.on("/logout", HTTP_POST, logout);
  server.on("/password", HTTP_GET, passwordPage);
  server.on("/password", HTTP_POST, passwordSave);
  server.on("/users", HTTP_GET, usersPage);
  server.on("/users", HTTP_POST, usersSave);
  server.on("/wifi", HTTP_GET, wifiPage);
  server.on("/wifi", HTTP_POST, wifiSave);
  server.on("/cli", HTTP_POST, runLine);
}
void start() { xTaskCreatePinnedToCore(task, "web", 10240, nullptr, 1, nullptr, 0); }
}  // namespace web
