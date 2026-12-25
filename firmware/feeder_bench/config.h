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
  float mmPerRev = 6.9f;  // нитки за оберт мотора екструдера K1 (rotation_distance у прошивці K1)
  float stealth = 0;      // 1: StealthChop, лише в ньому видно навантаження. 0: SpreadCycle, як у K1
  float brightness = 20;  // індикатор, %
  float pathMm = 1080;    // від спільного датчика до шестерень екструдера принтера, виміряти на місці
  float signalInvert = 0; // 0: оптрон відкритий, поки нитка є. 1: навпаки
  Carriage carriage;      // калібрування каретки
};

struct Field {
  const char *key, *label;
  float min, max, step;
  float& (*at)(Config&);
  bool onPage = true;     // показувати на сторінці Wi-Fi
};

inline const Field FIELDS[] = {
    {"speed", "Найбільша швидкість, мм/с", 5, 60, 1, [](Config& c) -> float& { return c.feed.maxSpeed; }},
    {"jog", "Швидкість від кнопки, мм/с", 2, 40, 1, [](Config& c) -> float& { return c.feed.jogSpeed; }},
    {"accel", "Прискорення, мм/с²", 50, 1000, 10, [](Config& c) -> float& { return c.feed.accel; }},
    {"jam", "Хвіст або затор після, мм", 40, 500, 10, [](Config& c) -> float& { return c.feed.jamMm; }},
    {"run", "Струм мотора, А", 0.1f, 0.7f, 0.05f, [](Config& c) -> float& { return c.runAmps; }},
    {"hold", "Струм утримання, А", 0.05f, 0.5f, 0.05f, [](Config& c) -> float& { return c.holdAmps; }},
    {"inv", "Зворотний напрямок (0 або 1)", 0, 1, 1, [](Config& c) -> float& { return c.invertDir; }},
    {"light", "Яскравість індикатора, %", 0, 100, 5, [](Config& c) -> float& { return c.brightness; }},
    {"full", "Каретка попереду: мотор стоїть", 0.55f, 0.75f, 0.01f, [](Config& c) -> float& { return c.feed.fullAt; }, false},
    {"hungry", "Каретка позаду: повна швидкість", 0.1f, 0.45f, 0.01f, [](Config& c) -> float& { return c.feed.hungryAt; }, false},
    {"debounce", "Фільтр датчика нитки, с", 0.01f, 1, 0.01f, [](Config& c) -> float& { return c.feed.debounceS; }, false},
    {"mmrev", "Нитки за оберт мотора, мм", 5, 9, 0.01f, [](Config& c) -> float& { return c.mmPerRev; }, false},
    {"stealth", "StealthChop для вимірювання навантаження (0 або 1)", 0, 1, 1, [](Config& c) -> float& { return c.stealth; }, false},
    {"rr", "Задній датчик без магніта, В", 0, 3.3f, 0.001f, [](Config& c) -> float& { return c.carriage.restRear; }, false},
    {"rf", "Передній датчик без магніта, В", 0, 3.3f, 0.001f, [](Config& c) -> float& { return c.carriage.restFront; }, false},
    {"a0", "Каретка позаду, відношення датчиків", -1, 1, 0.001f, [](Config& c) -> float& { return c.carriage.atRear; }, false},
    {"a1", "Каретка попереду, відношення датчиків", -1, 1, 0.001f, [](Config& c) -> float& { return c.carriage.atFront; }, false},
    {"path", "Від виходу подавача до екструдера принтера, мм", 100, 5000, 10, [](Config& c) -> float& { return c.pathMm; }},
    {"siginv", "Сигнал принтеру навпаки (0 або 1)", 0, 1, 1, [](Config& c) -> float& { return c.signalInvert; }},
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
