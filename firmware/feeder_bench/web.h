// Wi-Fi: сторінки налаштувань і команди через HTTP. Працює на окремому ядрі,
// щоб повільний телефон не заважав подачі. Команди виконує головний цикл.
#pragma once
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include "config.h"
#include "net.h"

struct Live {
  State state = State::Empty;
  float pos = 0, speed = 0, fed = 0;
  bool posOk = false, filament = false, driver = false;
};

namespace web {
const char* const HOST = "podavach";  // http://podavach.local у наявній мережі

SemaphoreHandle_t lock;  // захищає все до порожнього рядка
Config config;
NetConfig net;
Live live;
bool changed = false, netChanged = false;  // змінено зі сторінки, головний цикл має забрати
bool reload = false;                       // net новий, Wi-Fi треба запустити знову
char command = 0;
enum class Job : uint8_t { None, Waiting, Running, Done } job = Job::None;
char line[160];
String answer;
Wifi mode = Wifi::Off;
char address[16] = "";

volatile bool wanted = false, hold = false;

WebServer server(80);
WifiPlan plan;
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
const char HOME[] = R"HTML(<h1>Подавач</h1><pre id=s>...</pre>
<button onclick="fetch('/cmd?c=s',{method:'POST'})">Зупинити</button>
<p><a href=/settings>Налаштування подачі</a></p><p><a href=/wifi>Wi-Fi</a></p><script>
setInterval(()=>fetch('/state').then(r=>r.text()).then(t=>s.textContent=t).catch(()=>s.textContent='Немає зв\'язку'),700)
</script></html>)HTML";
const char SETTINGS[] = R"HTML(<p><a href=/>Назад</a></p><h2>Калібрування каретки</h2>
<button onclick="c('n')">Магніт знято</button><button onclick="c('0')">Каретка позаду</button><button onclick="c('1')">Каретка попереду</button>
<script>function c(x){fetch('/cmd?c='+x,{method:'POST'})}</script>
<h2>Налаштування</h2><form method=post action=/save>)HTML";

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

void home() { lastSeen = millis(); send(200, HOME); }

void settings() {
  lastSeen = millis();
  Config c;
  { Guard g; c = config; }
  String h = SETTINGS;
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
  lastSeen = millis();
  Live l;
  { Guard g; l = live; }
  char b[256];
  snprintf(b, sizeof b, "Стан: %s\nНитка на вході: %s\nКаретка: %.0f%%%s\nШвидкість: %.1f мм/с\nПодано: %.0f мм\nДрайвер: %s",
           name(l.state), l.filament ? "є" : "немає", l.pos * 100, l.posOk ? "" : " (магніта не видно)", l.speed, l.fed,
           l.driver ? "відповідає" : "не відповідає");
  server.send(200, "text/plain; charset=utf-8", b);
}

void save() {
  if (foreign()) return;
  lastSeen = millis();
  {
    Guard g;
    for (const Field& f : FIELDS)
      if (server.hasArg(f.key)) setField(config, f, server.arg(f.key).c_str());
    changed = true;
  }
  server.sendHeader("Location", "/settings");
  server.send(303);
}

void cmd() {
  if (foreign()) return;
  lastSeen = millis();
  char c = server.arg("c")[0];
  if (c != 'n' && c != '0' && c != '1' && c != 's') return server.send(400);
  { Guard g; command = c; }
  server.send(204);
}

void wifiPage() {
  lastSeen = millis();
  NetConfig n;
  { Guard g; n = net; }
  String h = "<p><a href=/>Назад</a></p><h2>Wi-Fi</h2><form method=post action=/wifi>"
             "<label>Режим<select name=mode><option value=ap>Власна точка доступу<option value=client";
  h += n.client ? " selected" : "";
  h += ">Під'єднатися до наявної мережі</select></label><label>Назва мережі (SSID)<input name=ssid maxlength=32 value=\"";
  h += escape(n.ssid);
  h += "\"></label><label>Пароль мережі, порожньо: лишити попередній<input name=pass type=password maxlength=63 autocomplete=new-password></label>"
       "<button>Зберегти</button></form>"
       "<p>Якщо під'єднатися не вдасться, подавач знову підніме стандартну мережу. Викликати її можна й самому: тримайте BOOT 10 секунд.</p></html>";
  send(200, h);
}

void wifiSave() {
  if (foreign()) return;
  lastSeen = millis();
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
  if (foreign()) return;
  lastSeen = millis();
  String body = server.arg("plain");
  body.trim();
  if (!body.length() || body.length() >= sizeof line || !printable(body.c_str())) return server.send(400);
  {
    Guard g;
    if (job != Job::None) return server.send(503);
    strcpy(line, body.c_str());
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
    if (hold) { hold = false; wanted = true; plan.hold(); }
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
  static const char* headers[] = {"Origin"};
  server.collectHeaders(headers, 1);
  server.on("/", HTTP_GET, home);
  server.on("/state", HTTP_GET, state);
  server.on("/settings", HTTP_GET, settings);
  server.on("/save", HTTP_POST, save);
  server.on("/cmd", HTTP_POST, cmd);
  server.on("/wifi", HTTP_GET, wifiPage);
  server.on("/wifi", HTTP_POST, wifiSave);
  server.on("/cli", HTTP_POST, runLine);
}
void start() { xTaskCreatePinnedToCore(task, "web", 10240, nullptr, 1, nullptr, 0); }
}  // namespace web
