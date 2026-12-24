// Індикатор режиму: один адресний RGB-світлодіод. Без Arduino, щоб перевірити на ПК.
// Режими різняться не лише кольором, а й блиманням: червоний і зелений розрізняють не всі.
#pragma once
#include "feeder.h"
#include "net.h"

struct Color {
  uint8_t r, g, b;
  bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b; }
};

enum class Show : uint8_t {
  Idle,     // чекає: тьмяний білий, повільно дихає
  Feed,     // подає: зелений, світить рівно
  Swap,     // заміна котушки: блакитний, два спалахи й пауза
  Refill,   // потрібна нова котушка: бурштиновий, повільно блимає
  Trouble,  // затор або помилка: червоний, швидко блимає
};

// Поки тримають BOOT і ще 2 с після, замість режиму видно стан Wi-Fi. brightness: 0..1.
inline Color light(Show show, Hint hint, uint32_t ms, float brightness) {
  auto dim = [&](float r, float g, float b) {
    auto f = [&](float x) { x *= brightness; return x <= 0 ? uint8_t(0) : x < 1 ? uint8_t(1) : uint8_t(x); };
    return Color{f(r), f(g), f(b)};
  };
  const Color dark = dim(0, 0, 0), green = dim(0, 200, 30), red = dim(255, 0, 0);
  bool blink = ms % 600 < 300;
  switch (hint) {
    case Hint::On: return green;
    case Hint::Off: return dark;
    case Hint::Standard: return red;
    case Hint::BlinkOwn: return blink ? green : dark;
    case Hint::BlinkStandard: return blink ? red : dark;
    case Hint::None: break;
  }
  uint32_t t = ms % 1000;
  switch (show) {
    case Show::Feed: return green;
    case Show::Swap: return t < 120 || (t >= 240 && t < 360) ? dim(0, 180, 255) : dark;
    case Show::Refill: return ms % 2000 < 1000 ? dim(255, 110, 0) : dark;
    case Show::Trouble: return ms % 300 < 150 ? red : dark;
    default: {
      float x = (ms % 4000) / 2000.0f;
      x = x < 1 ? x : 2 - x;
      return dim(20 + 60 * x, 20 + 60 * x, 20 + 60 * x);
    }
  }
}

inline Show showOf(State s, bool driver) {
  if (!driver || s == State::Jam || s == State::NoSensor) return Show::Trouble;
  if (s == State::Feed || s == State::Manual) return Show::Feed;
  if (s == State::Tail) return Show::Swap;  // стара нитка закінчилась, її хвіст ще виходить
  if (s == State::Done) return Show::Refill;
  return Show::Idle;
}
