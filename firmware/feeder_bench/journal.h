// Журнал: дії користувачів (сторінка, Telegram, USB, кнопки) і події самої плати.
// Живе до вимкнення плати: запис у пам'ять гальмував би мотори. Паролів і токенів тут не буває.
#pragma once
#include <Arduino.h>
#include <stdarg.h>

enum class Via : uint8_t { Web, Telegram, Usb, Button, Board };
inline const char* name(Via v) {
  static const char* const T[] = {"сторінка", "Telegram", "USB", "кнопка", "плата"};
  return T[(int)v];
}

namespace journal {
struct Entry { uint32_t ms, order; uint16_t times; Via via; char who[28]; char what[200]; };
const int SIZE = 40, NET_SIZE = 10;

// Кільце записів: найновіший витісняє найдавніший.
template <int N>
struct Ring {
  Entry list[N];
  int total = 0;  // найновіший list[(total - 1) % N]
  Entry* at(int k) { return k < N && k < total ? &list[(total - 1 - k) % N] : nullptr; }  // 0 найновіший
  void add(const Entry& e) {
    Entry* last = at(0);
    if (last && last->via == e.via && !strcmp(last->who, e.who) && !strcmp(last->what, e.what)) {
      last->ms = e.ms;
      last->order = e.order;
      if (last->times < 9999) last->times++;
      return;
    }
    list[total++ % N] = e;
    if (total == 2 * N) total = N;
  }
};

SemaphoreHandle_t lock;
Ring<SIZE> events;
Ring<NET_SIZE> network;  // окремо, щоб часті перепідключення Wi-Fi не витіснили дії людей
Entry first;             // увімкнення плати, лишається завжди
uint32_t order = 0;

void clip(char* to, size_t size, const char* s) {  // обрізає, не ламаючи літеру UTF-8
  size_t n = strlen(s);
  if (n >= size) for (n = size - 1; n && (s[n] & 0xC0) == 0x80;) n--;
  memcpy(to, s, n);
  to[n] = 0;
}

enum class Kind : uint8_t { Event, Network, First };

// why: чому не вийшло, або nullptr. Однакові записи поспіль лічить, щоб чужий не витіснив журнал.
void add(Via via, const char* who, const char* what, const char* why = nullptr, Kind kind = Kind::Event) {
  char all[320];
  snprintf(all, sizeof all, why ? "%s. Відмова: %s" : "%s", what, why);
  Entry e = {(uint32_t)millis(), 0, 1, via, "", ""};
  clip(e.who, sizeof e.who, who);
  clip(e.what, sizeof e.what, all);
  xSemaphoreTake(lock, portMAX_DELAY);  // тримають лише мікросекунди
  e.order = ++order;
  if (kind == Kind::First) first = e;
  else if (kind == Kind::Network) network.add(e);
  else events.add(e);
  xSemaphoreGive(lock);
}

// Подія самої плати, без людини.
void board(const char* what, Kind kind = Kind::Event) { add(Via::Board, "", what, nullptr, kind); }

// k: 0 найновіший. false: більше немає.
bool get(int k, Entry& e) {
  xSemaphoreTake(lock, portMAX_DELAY);
  Entry* found = nullptr;
  for (int a = 0, b = 0; k >= 0; k--) {
    Entry *x = events.at(a), *y = network.at(b);
    if (!x && !y) { found = k || !first.order ? nullptr : &first; break; }
    bool one = !y || (x && x->order > y->order);
    found = one ? x : y;
    one ? a++ : b++;
  }
  if (found) e = *found;
  xSemaphoreGive(lock);
  return found;
}
void begin() { lock = xSemaphoreCreateMutex(); }
}  // namespace journal
