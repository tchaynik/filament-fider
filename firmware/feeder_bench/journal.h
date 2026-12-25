// Журнал дій користувачів: хто, що і звідки. Спільний для сторінки, Telegram, USB і кнопок на корпусі.
// Живе до вимкнення плати: запис у пам'ять гальмував би мотори. Паролів і токенів тут не буває.
#pragma once
#include <Arduino.h>
#include <stdarg.h>

enum class Via : uint8_t { Web, Telegram, Usb, Button };
inline const char* name(Via v) {
  static const char* const T[] = {"сторінка", "Telegram", "USB", "кнопка"};
  return T[(int)v];
}

namespace journal {
struct Entry { uint32_t ms; uint16_t times; Via via; char who[28]; char what[200]; };
const int SIZE = 40;

SemaphoreHandle_t lock;
Entry list[SIZE];
int total = 0;  // найновіший list[(total - 1) % SIZE]

void clip(char* to, size_t size, const char* s) {  // обрізає, не ламаючи літеру UTF-8
  size_t n = strlen(s);
  if (n >= size) for (n = size - 1; n && (s[n] & 0xC0) == 0x80;) n--;
  memcpy(to, s, n);
  to[n] = 0;
}

// why: чому не вийшло, або nullptr. Однакові записи поспіль лічить, щоб чужий не витіснив журнал.
void add(Via via, const char* who, const char* what, const char* why = nullptr) {
  char all[320];
  snprintf(all, sizeof all, why ? "%s. Відмова: %s" : "%s", what, why);
  Entry e = {(uint32_t)millis(), 1, via, "", ""};
  clip(e.who, sizeof e.who, who);
  clip(e.what, sizeof e.what, all);
  xSemaphoreTake(lock, portMAX_DELAY);  // тримають лише мікросекунди
  Entry& last = list[(total + SIZE - 1) % SIZE];
  if (total && last.via == via && !strcmp(last.who, e.who) && !strcmp(last.what, e.what)) {
    last.ms = e.ms;
    if (last.times < 9999) last.times++;
  } else {
    list[total++ % SIZE] = e;
    if (total == 2 * SIZE) total = SIZE;
  }
  xSemaphoreGive(lock);
}

// k: 0 найновіший. false: більше немає.
bool get(int k, Entry& e) {
  xSemaphoreTake(lock, portMAX_DELAY);
  bool has = k < SIZE && k < total;
  if (has) e = list[(total - 1 - k) % SIZE];
  xSemaphoreGive(lock);
  return has;
}
void begin() { lock = xSemaphoreCreateMutex(); }
}  // namespace journal
