// Налаштування Wi-Fi і вибір режиму. Без Arduino, щоб перевірити на ПК. Радіо вмикає web.h.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Свій стандартний пароль тримайте в secrets.h (зразок: secrets.example.h), цей файл не потрапляє в git.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "zminymene"
#endif

const char* const STANDARD_SSID = "Podavach";
const char* const STANDARD_PASS = WIFI_PASSWORD;
const char* const STANDARD_HOST = "podavach";

struct NetConfig {
  bool client = false;  // true: під'єднуватись до наявної мережі, false: власна точка доступу
  char ssid[33];
  char pass[64];
  char host[33];  // ім'я в адресі: http://ІМ'Я.local
  NetConfig() {
    strcpy(ssid, STANDARD_SSID);
    strcpy(pass, STANDARD_PASS);
    strcpy(host, STANDARD_HOST);
  }
};

inline bool printable(const char* s) {
  for (; *s; s++) if ((uint8_t)*s < 32 || *s == 127) return false;
  return true;
}

// Повертає причину відмови або nullptr. Порожній пароль дозволено лише для чужої відкритої мережі.
inline const char* setNet(NetConfig& n, bool client, const char* ssid, const char* pass) {
  size_t s = strlen(ssid), p = strlen(pass);
  if (!s || s >= sizeof n.ssid || !printable(ssid)) return "назва мережі має бути від 1 до 32 байтів";
  if ((p || !client) && (p < 8 || p >= sizeof n.pass)) return "пароль мережі має бути від 8 до 63 символів";
  if (!printable(pass)) return "недозволений символ у паролі";
  n.client = client;
  strcpy(n.ssid, ssid);
  strcpy(n.pass, pass);
  return nullptr;
}

// Приймає і «Ім'я», і «ім'я.local». Повертає причину відмови або nullptr.
inline const char* setHost(NetConfig& n, const char* text) {
  char h[sizeof n.host + 6];
  size_t len = strlen(text);
  const char* const WHY = "ім'я в адресі: від 1 до 32 латинських літер, цифр чи дефісів, дефіс не скраю";
  if (len >= sizeof h) return WHY;
  for (size_t i = 0; i <= len; i++) h[i] = text[i] >= 'A' && text[i] <= 'Z' ? text[i] + 32 : text[i];
  if (len > 6 && !strcmp(h + len - 6, ".local")) h[len -= 6] = 0;
  if (!len || len >= sizeof n.host || h[0] == '-' || h[len - 1] == '-') return WHY;
  for (const char* p = h; *p; p++) if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-')) return WHY;
  strcpy(n.host, h);
  return nullptr;
}

enum class Wifi : uint8_t { Off, Ap, Connecting, Client, Standard };

inline const char* name(Wifi w) {
  static const char* const T[] = {"off", "ap", "connecting", "client", "standard"};
  return T[(int)w];
}

// Рядок для журналу. lost: власну мережу піднято, бо збережена недоступна.
inline void wifiText(char* t, size_t n, Wifi mode, const NetConfig& c, const char* address, bool lost) {
  if (mode == Wifi::Client) snprintf(t, n, "Під'єднано до Wi-Fi «%s», адреса %s", c.ssid, address);
  else if (mode == Wifi::Connecting) snprintf(t, n, "Під'єднуюсь до Wi-Fi «%s»", c.ssid);
  else if (mode == Wifi::Ap) snprintf(t, n, "Увімкнено власну мережу «%s»", c.ssid);
  else if (mode == Wifi::Off) snprintf(t, n, "Wi-Fi вимкнено");
  else if (lost) snprintf(t, n, "Немає зв'язку з Wi-Fi «%s», увімкнено мережу %s", c.ssid, STANDARD_SSID);
  else snprintf(t, n, "Увімкнено стандартну мережу %s", STANDARD_SSID);
}

// Коли яка мережа. Standard: точка доступу зі стандартними назвою й паролем.
struct WifiPlan {
  static const uint32_t CONNECT_MS = 20000, LOST_MS = 60000, RETRY_MS = 5 * 60000, IDLE_MS = 10 * 60000;
  Wifi mode = Wifi::Off;
  bool forced = false;  // Standard увімкнули кнопкою, а не через невдале під'єднання
  uint32_t turn = 0;    // зростає, коли радіо треба налаштувати знову

  void hold() { forced = true; enter(Wifi::Off, 0); }
  void reload() { forced = false; enter(Wifi::Off, 0); }

  // link: під'єднано до мережі; guests: хтось під'єднаний до нас; idle: мс від останнього запиту.
  // Повертає false, коли Wi-Fi час вимкнути.
  bool update(uint32_t ms, bool wanted, bool client, bool link, bool guests, uint32_t idle) {
    if (!wanted) { forced = false; if (mode != Wifi::Off) enter(Wifi::Off, ms); return true; }
    switch (mode) {
      case Wifi::Off: enter(forced ? Wifi::Standard : client ? Wifi::Connecting : Wifi::Ap, ms); break;
      case Wifi::Connecting:
        if (link) { mode = Wifi::Client; since_ = ms; }
        else if (ms - since_ > CONNECT_MS) enter(Wifi::Standard, ms);
        break;
      case Wifi::Client:
        if (link) since_ = ms;
        else if (ms - since_ > LOST_MS) enter(Wifi::Standard, ms);
        break;
      case Wifi::Ap: return idle < IDLE_MS || ms - since_ < IDLE_MS;
      case Wifi::Standard:
        if (forced) {
          if (idle < IDLE_MS || ms - since_ < IDLE_MS) break;
          if (!client) return false;
          reload();  // ніхто не скористався, повертаємось до збереженої мережі
        } else if (guests) since_ = ms;
        else if (ms - since_ > RETRY_MS) enter(Wifi::Connecting, ms);
        break;
    }
    return true;
  }

 private:
  uint32_t since_ = 0;
  void enter(Wifi w, uint32_t ms) { mode = w; since_ = ms; turn++; }
};

// Що індикатор показує про Wi-Fi, поки тримають BOOT і ще 1 с після.
enum class Hint : uint8_t { None, On, Off, Standard, BlinkOwn, BlinkStandard };

// Кнопка BOOT. Дію вибирає час утримання, а виконується вона, коли кнопку відпустили.
struct BootButton {
  enum Press { None, Toggle, StandardNet, ResetAdmin };  // до 10 с, 10–20 с, від 20 с
  Hint hint = Hint::None;

  // wifiOn, standard: чи ввімкнено Wi-Fi і чи це стандартна мережа, до виконання дії.
  Press update(float dt, bool down, bool wifiOn, bool standard) {
    if (down) {
      held_ += dt;
      off_ = held_ < 10 && wifiOn;  // колір мережі, яку вимикають, а після відпускання 0,5 с колір і 0,5 с темно
      hint = held_ < 10 ? (wifiOn && standard ? Hint::Standard : Hint::On) : held_ < 20 ? Hint::Standard : standard ? Hint::BlinkStandard : Hint::BlinkOwn;
      left_ = 1;
      return None;
    }
    float was = held_;
    held_ = 0;
    if (was > 0) return was < 10 ? Toggle : was < 20 ? StandardNet : ResetAdmin;
    if (left_ > 0 && (left_ -= dt) <= 0) hint = Hint::None;
    else if (off_ && left_ > 0 && left_ <= 0.5f) hint = Hint::Off;
    return None;
  }

 private:
  float held_ = 0, left_ = 0;
  bool off_ = false;
};
