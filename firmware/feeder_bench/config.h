// Налаштування, які можна міняти зі сторінки Wi-Fi. Без Arduino, щоб перевірити на ПК.
#pragma once
#include <math.h>
#include <stdlib.h>
#include "feeder.h"

struct Config {
  Settings feed;
  float runAmps = 0.5f;   // стільки ж задає прошивка K1
  float holdAmps = 0.2f;
  float invertDir = 0;    // 1, якщо крутить назад
};

struct Field {
  const char *key, *label;
  float min, max, step;
  float& (*at)(Config&);
};

inline const Field FIELDS[] = {
    {"speed", "Найбільша швидкість, мм/с", 5, 60, 1, [](Config& c) -> float& { return c.feed.maxSpeed; }},
    {"jog", "Швидкість від кнопки, мм/с", 2, 40, 1, [](Config& c) -> float& { return c.feed.jogSpeed; }},
    {"accel", "Прискорення, мм/с²", 50, 1000, 10, [](Config& c) -> float& { return c.feed.accel; }},
    {"tail", "Доподати після кінця нитки, мм", 40, 90, 1, [](Config& c) -> float& { return c.feed.tailMm; }},
    {"jam", "Затор після, мм", 40, 500, 10, [](Config& c) -> float& { return c.feed.jamMm; }},
    {"run", "Струм мотора, А", 0.1f, 0.7f, 0.05f, [](Config& c) -> float& { return c.runAmps; }},
    {"hold", "Струм утримання, А", 0.05f, 0.5f, 0.05f, [](Config& c) -> float& { return c.holdAmps; }},
    {"inv", "Зворотний напрямок (0 або 1)", 0, 1, 1, [](Config& c) -> float& { return c.invertDir; }},
};

// Приймає і крапку, і кому. Хибний текст не змінює значення, а завеликі числа обрізає.
inline bool setField(Config& c, const Field& f, const char* text) {
  char b[16];
  int n = 0;
  for (; text[n] && n < 15; n++) b[n] = text[n] == ',' ? '.' : text[n];
  b[n] = 0;
  char* end;
  float v = strtof(b, &end);
  if (end == b || *end || !isfinite(v)) return false;
  f.at(c) = v < f.min ? f.min : v > f.max ? f.max : v;
  return true;
}
