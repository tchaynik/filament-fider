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
#include "net.h"
#include "users.h"

struct Live {
  State state[2] = {State::Empty, State::Empty};
  Swap swap = Swap::Run;
  DualIn in = {};
  float speed[2] = {0, 0};
  bool driver[2] = {false, false};
  bool automatic = false, forgotten = false, signal = false, hall = false, waiting = false;
  int8_t active = -1;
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

const char HEAD[] = R"HTML(<!doctype html><html lang=uk><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Подавач</title>
<style>body{font:17px system-ui;max-width:30em;margin:auto;padding:16px;background:#f4f3ee;color:#222}
label{display:block;margin:12px 0}input,select{width:100%;box-sizing:border-box;font:inherit;padding:8px}
button{font:inherit;padding:10px 14px;margin:4px 4px 4px 0}pre{background:#fff;padding:12px;white-space:pre-wrap}</style>
)HTML";
// Кнопки надсилають ті самі команди, що й USB. Права перевіряє плата, а не сторінка.
const char SCRIPT[] = R"HTML(<p id=e></p><script>
function c(x){fetch('/cli',{method:'POST',body:x}).then(r=>r.ok?r.text():'{"error":"Немає доступу, увійдіть знову"}')
.then(t=>e.textContent=JSON.parse(t.split('\n')[0]).error||'Виконано').catch(()=>e.textContent='Немає зв\'язку')}
</script>)HTML";
const char POLL[] = R"HTML(<script>setInterval(()=>fetch('/state').then(r=>{if(r.status==401)location='/login';return r.text()})
.then(t=>s.textContent=t).catch(()=>s.textContent='Немає зв\'язку'),700)</script></html>)HTML";
const char SETTINGS[] = R"HTML(<p><a href=/>Назад</a></p><h2>Калібрування каретки</h2>
<button onclick="c('cal zero')">Магніт знято</button><button onclick="c('cal rear')">Каретка позаду</button><button onclick="c('cal front')">Каретка попереду</button>)HTML";
const char LOGIN[] = R"HTML(<h1>Подавач</h1><form method=post action=/login><label>Ім'я<input name=name autocapitalize=none autocomplete=username></label>
<label>Пароль<input name=pass type=password autocomplete=current-password></label><button>Увійти</button></form></html>)HTML";

void send(int code, const String& body) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "text/html; charset=utf-8", String(HEAD) + body);
}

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
  send(403, "Запит з іншої сторінки");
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
  if (u.role != Role::None) send(403, "Для вашої ролі це закрито. <a href=/>Назад</a>");
  else if (server.method() == HTTP_GET && server.uri() != "/state") redirect("/login");
  else send(401, "Потрібно <a href=/login>увійти</a>");
  return false;
}

void loginPage() { lastSeen = millis(); send(200, LOGIN); }

void login() {
  if (foreign()) return;
  // Після п'яти помилок поспіль одна спроба на 5 секунд, щоб пароль не підібрали перебором.
  if (failures >= 5 && millis() - failedAt < 5000) return send(429, "Забагато спроб, зачекайте 5 секунд. <a href=/login>Назад</a>");
  String name = server.arg("name"), pass = server.arg("pass");
  User u;
  { Guard g; if (User* f = users.find(name.c_str())) u = *f; }
  if (pass.length() > 63 || !matches(pass.c_str(), u.secret) || u.role == Role::None || !u.on) {
    failures++;
    failedAt = millis();
    return send(401, "Неправильне ім'я або пароль. <a href=/login>Назад</a>");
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
  String h = "<h1>Подавач</h1><pre id=s>...</pre>";
  if (u.role >= Role::Operator)
    h += "<button onclick=\"c('stop')\">Зупинити</button><button onclick=\"c('auto on')\">Автоматика</button><button onclick=\"c('auto off')\">Ручний режим</button><button onclick=\"c('a jog')\">Протягнути A</button><button onclick=\"c('b jog')\">Протягнути B</button>";
  if (u.role >= Role::Expert) h += "<p><a href=/settings>Налаштування подачі</a></p>";
  if (u.role >= Role::Admin) h += "<p><a href=/wifi>Wi-Fi</a></p><p><a href=/users>Користувачі</a></p>";
  h += "<p><a href=/password>Змінити свій пароль</a></p><form method=post action=/logout><button>Вийти: ";
  send(200, h + u.name + "</button></form>" + SCRIPT + POLL);
}

void passwordPage() {
  if (!allowed(Role::Viewer)) return;
  send(200, "<p><a href=/>Назад</a></p><h2>Свій пароль</h2><form method=post action=/password>"
            "<label>Старий<input name=old type=password autocomplete=current-password></label>"
            "<label>Новий<input name=pass type=password minlength=4 maxlength=63 autocomplete=new-password></label><button>Змінити</button></form></html>");
}

void passwordSave() {
  User u;
  if (!allowed(Role::Viewer, &u)) return;
  String old = server.arg("old"), pass = server.arg("pass");
  const char* error = matches(old.c_str(), u.secret) ? badPassword(pass.c_str()) : "старий пароль неправильний";
  if (!error) error = edit('p', u.name, u.role, makeSecret(pass.c_str()), "", u.name);
  if (error) return send(400, String("Не змінено: ") + error + ". <a href=/password>Назад</a>");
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
  String h = "<p><a href=/>Назад</a></p><h2>Користувачі</h2>";
  for (const User& u : all.list) {
    if (u.role == Role::None) continue;
    h += String("<form method=post action=/users><h3>") + u.name + (u.on ? "" : " (вимкнений)") + "</h3><input type=hidden name=name value=" + u.name + ">";
    if (&u != &all.list[0] && strcmp(u.name, me.name)) {  // собі й основному admin лише пароль, це перевіряє і users.h
      h += roles(u.role) + "<button name=do value=role>Змінити роль</button><button name=do value=";
      h += u.on ? "off>Вимкнути</button>" : "on>Увімкнути</button>";
      h += "<button name=do value=del>Видалити</button><input name=to maxlength=16 placeholder=\"Нове ім'я\" autocomplete=off>"
           "<button name=do value=name>Змінити ім'я</button>";
    }
    h += "<input name=pass type=password placeholder=\"Новий пароль\" autocomplete=new-password><button name=do value=pass>Змінити пароль</button></form>";
  }
  h += "<h2>Додати</h2><form method=post action=/users><label>Ім'я<input name=name maxlength=16 autocapitalize=none autocomplete=off></label>"
       "<label>Пароль<input name=pass type=password minlength=4 maxlength=63 autocomplete=new-password></label><label>Роль";
  send(200, h + roles(Role::Viewer) + "</label><button name=do value=add>Додати</button></form>"
            "<p>Перегляд: лише стан. Оператор: ще й подача та зупинка. Експерт: усі налаштування подачі. Адмін: ще й Wi-Fi та користувачі.</p></html>");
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
  if (error) return send(400, String("Не збережено: ") + error + ". <a href=/users>Назад</a>");
  redirect("/users");
}

void settings() {
  if (!allowed(Role::Expert)) return;
  Config c;
  { Guard g; c = config; }
  String h = String(SETTINGS) + SCRIPT + "<h2>Налаштування</h2><form method=post action=/save>";
  char b[320];
  for (const Field& f : FIELDS) {
    if (!f.onPage) continue;
    snprintf(b, sizeof b, "<label>%s<input name=%s type=number inputmode=decimal min=%g max=%g step=any value=%g></label>",
             f.label, f.key, f.min, f.max, f.at(c));
    h += b;
  }
  send(200, h + "<button>Зберегти</button></form></html>");
}

void state() {
  if (!allowed(Role::Viewer)) return;
  Live l;
  { Guard g; l = live; }
  char b[1000];
  int n = snprintf(b, sizeof b, "Режим: %s\nНитка в трубці: %s\n",
                   l.automatic ? "автоматика" : l.waiting ? "автоматика чекає на драйвер і каретку" : l.forgotten ? "ручний, а принтер уже тягне нитку. Увімкніть автоматику" : "ручний",
                   l.active < 0 ? "невідомо чия" : l.active ? "з каналу B" : "з каналу A");
  if (l.swap != Swap::Run) n += snprintf(b + n, sizeof b - n, "Заміна котушки: %s\n", name(l.swap));
  for (int i = 0; i < 2; i++)
    n += snprintf(b + n, sizeof b - n, "\nКанал %c: %s\nНитка: %s\nШвидкість: %.1f мм/с\nПодано: %.0f мм\nДрайвер: %s\n", 'A' + i, name(l.state[i]),
                  l.in.filament[i] ? "є" : "немає", l.speed[i], l.in.fed[i], l.driver[i] ? "відповідає" : "не відповідає");
  snprintf(b + n, sizeof b - n, "\nНитка на виході: %s\nКаретка: %.0f%%%s\nСигнал принтеру: %s", l.in.common ? "є" : "немає", l.in.pos * 100,
           l.in.posOk ? "" : l.hall ? " (магніта не видно)" : " (датчиків Холла немає)", l.signal ? "нитки немає" : "нитка є");
  server.send(200, "text/plain; charset=utf-8", b);
}

void save() {
  if (!allowed(Role::Expert)) return;
  {
    Guard g;
    for (const Field& f : FIELDS)
      if (server.hasArg(f.key)) setField(config, f, server.arg(f.key).c_str());
    changed = true;
  }
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void wifiPage() {
  if (!allowed(Role::Admin)) return;
  NetConfig n;
  { Guard g; n = net; }
  String h = "<p><a href=/>Назад</a></p><h2>Wi-Fi</h2><form method=post action=/wifi>"
             "<label>Режим<select name=mode><option value=ap>Власна точка доступу<option value=client";
  h += n.client ? " selected" : "";
  h += ">Під'єднатися до наявної мережі</select></label><label>Назва мережі (SSID)<input name=ssid maxlength=32 value=\"";
  h += escape(n.ssid);
  h += "\"></label><label>Пароль мережі, порожньо: лишити попередній<input name=pass type=password maxlength=63 autocomplete=new-password></label>"
       "<button>Зберегти</button></form>"
       "<p>Якщо під'єднатися не вдасться, подавач знову підніме стандартну мережу. Викликати її можна й самому: тримайте BOOT від 10 до 19 секунд.</p></html>";
  send(200, h);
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
  if (error) return send(400, String("Не збережено: ") + error + ". <a href=/wifi>Назад</a>");
  send(200, client ? "Збережено. Подавач під'єднується до мережі, адреса <a href=http://podavach.local>podavach.local</a>. Якщо за хвилину не вийшло, шукайте мережу Podavach."
                   : "Збережено. Під'єднайтеся до точки доступу з новою назвою, адреса http://192.168.4.1");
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
