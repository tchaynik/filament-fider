// Точка доступу зі сторінкою налаштувань. Працює на окремому ядрі,
// щоб повільний телефон не заважав подачі.
#pragma once
#include <WebServer.h>
#include <WiFi.h>
#include "config.h"

// Свій пароль тримайте в secrets.h (зразок: secrets.example.h), цей файл не потрапляє в git.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "zminymene"
#endif

const char* const WIFI_NAME = "Podavach";
const char* const WIFI_PASS = WIFI_PASSWORD;
const uint32_t WIFI_IDLE_MS = 10 * 60 * 1000;  // без запитів вимикається сама

struct Live {
  State state = State::Empty;
  float pos = 0, speed = 0, fed = 0;
  bool posOk = false, filament = false, driver = false;
};

namespace web {
SemaphoreHandle_t lock;  // захищає config, live, changed і command
Config config;
Live live;
bool changed = false;
char command = 0;
volatile bool wanted = false;

WebServer server(80);
uint32_t lastSeen = 0;

const char PAGE[] = R"HTML(<!doctype html><html lang=uk><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Подавач</title>
<style>body{font:17px system-ui;max-width:30em;margin:auto;padding:16px;background:#f4f3ee;color:#222}
label{display:block;margin:12px 0}input{width:100%;box-sizing:border-box;font:inherit;padding:8px}
button{font:inherit;padding:10px 14px;margin:4px 4px 4px 0}pre{background:#fff;padding:12px;white-space:pre-wrap}</style>
<h1>Подавач</h1><pre id=s>...</pre>
<button onclick="c('s')">Зупинити</button>
<h2>Калібрування каретки</h2>
<button onclick="c('n')">Магніт знято</button><button onclick="c('0')">Каретка позаду</button><button onclick="c('1')">Каретка попереду</button>
<h2>Налаштування</h2><form method=post action=/save>)HTML";
const char PAGE_END[] = R"HTML(<button>Зберегти</button></form><script>
function c(x){fetch('/cmd?c='+x,{method:'POST'})}
setInterval(()=>fetch('/state').then(r=>r.text()).then(t=>s.textContent=t).catch(()=>s.textContent='Немає зв\'язку'),700)
</script></html>)HTML";

void page() {
  lastSeen = millis();
  xSemaphoreTake(lock, portMAX_DELAY);
  Config c = config;
  xSemaphoreGive(lock);
  String h = PAGE;
  char b[320];
  for (const Field& f : FIELDS) {
    snprintf(b, sizeof b, "<label>%s<input name=%s type=number inputmode=decimal min=%g max=%g step=any value=%g></label>",
             f.label, f.key, f.min, f.max, f.at(c));
    h += b;
  }
  h += PAGE_END;
  server.send(200, "text/html", h);
}

void state() {
  lastSeen = millis();
  xSemaphoreTake(lock, portMAX_DELAY);
  Live l = live;
  xSemaphoreGive(lock);
  char b[256];
  snprintf(b, sizeof b, "Стан: %s\nНитка на вході: %s\nКаретка: %.0f%%%s\nШвидкість: %.1f мм/с\nПодано: %.0f мм\nДрайвер: %s",
           name(l.state), l.filament ? "є" : "немає", l.pos * 100, l.posOk ? "" : " (магніта не видно)", l.speed, l.fed,
           l.driver ? "відповідає" : "не відповідає");
  server.send(200, "text/plain; charset=utf-8", b);
}

void save() {
  lastSeen = millis();
  xSemaphoreTake(lock, portMAX_DELAY);
  for (const Field& f : FIELDS)
    if (server.hasArg(f.key)) setField(config, f, server.arg(f.key).c_str());
  changed = true;
  xSemaphoreGive(lock);
  server.sendHeader("Location", "/");
  server.send(303);
}

void cmd() {
  lastSeen = millis();
  char c = server.arg("c")[0];
  if (c == 'n' || c == '0' || c == '1' || c == 's') {
    xSemaphoreTake(lock, portMAX_DELAY);
    command = c;
    xSemaphoreGive(lock);
  }
  server.send(204);
}

void task(void*) {
  bool on = false;
  for (;;) {
    if (wanted && !on) {
      WiFi.mode(WIFI_AP);
      on = WiFi.softAP(WIFI_NAME, WIFI_PASS);
      if (on) {
        server.begin();
        lastSeen = millis();
        Serial.printf("Wi-Fi: %s, сторінка http://%s\n", WIFI_NAME, WiFi.softAPIP().toString().c_str());
      } else {
        wanted = false;
        Serial.println("Wi-Fi не запустився");
      }
    } else if (!wanted && on) {
      server.stop();
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_OFF);
      on = false;
      Serial.println("Wi-Fi вимкнено");
    }
    if (on) {
      server.handleClient();
      if (millis() - lastSeen > WIFI_IDLE_MS) wanted = false;
    }
    vTaskDelay(pdMS_TO_TICKS(on ? 2 : 50));
  }
}

void begin() {
  lock = xSemaphoreCreateMutex();
  server.on("/", HTTP_GET, page);
  server.on("/state", HTTP_GET, state);
  server.on("/save", HTTP_POST, save);
  server.on("/cmd", HTTP_POST, cmd);
  xTaskCreatePinnedToCore(task, "web", 8192, nullptr, 1, nullptr, 0);
}
}  // namespace web
