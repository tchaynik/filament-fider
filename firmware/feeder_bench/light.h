// Індикатор режиму: один адресний RGB-світлодіод. Без Arduino, щоб перевірити на ПК.
// Режими різняться не лише кольором, а й блиманням: червоний і зелений розрізняють не всі.
#pragma once
#include "dual.h"
#include "net.h"

struct Color {
  uint8_t r, g, b;
  bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b; }
};

enum class Show : uint8_t {
  Idle,     // чекає: тьмяний зелений, повільно дихає
  Feed,     // подає: зелений, світить рівно
  Swap,     // заміна котушки: яскравий білий, два спалахи й пауза
  Refill,   // потрібна нова котушка: фіолетовий, повільно блимає
  Manual,   // ручний режим: бірюзовий, що 2 с коротко гасне
  Forgotten,  // ручний режим, а принтер уже тягне нитку: бірюзовий, блимає щосекунди
  Trouble,  // затор, нитка не заправилась або помилка: червоний, швидко блимає
};

// Поки тримають BOOT і ще 1 с після, замість режиму видно стан Wi-Fi. brightness: 0..1.
inline Color light(Show show, Hint hint, uint32_t ms, float brightness) {
  auto dim = [&](float r, float g, float b) {
    auto f = [&](float x) { x *= brightness; return x <= 0 ? uint8_t(0) : x < 1 ? uint8_t(1) : uint8_t(x); };
    return Color{f(r), f(g), f(b)};
  };
  const Color dark = dim(0, 0, 0), blue = dim(0, 0, 255), yellow = dim(255, 170, 0);
  bool blink = ms % 250 < 125;
  switch (hint) {
    case Hint::On: return blue;
    case Hint::Off: return dark;
    case Hint::Standard: return yellow;
    case Hint::BlinkOwn: return blink ? blue : dark;
    case Hint::BlinkStandard: return blink ? yellow : dark;
    case Hint::None: break;
  }
  uint32_t t = ms % 1000;
  switch (show) {
    case Show::Feed: return dim(0, 200, 30);
    case Show::Swap: return t < 120 || (t >= 240 && t < 360) ? dim(255, 255, 255) : dark;
    case Show::Refill: return ms % 2000 < 1000 ? dim(150, 0, 255) : dark;
    case Show::Manual: return ms % 2000 < 1800 ? dim(0, 60, 50) : dark;
    case Show::Forgotten: return ms % 1000 < 500 ? dim(0, 200, 170) : dark;
    case Show::Trouble: return ms % 300 < 150 ? dim(255, 0, 0) : dark;
    default: {
      float x = (ms % 4000) / 2000.0f;
      x = x < 1 ? x : 2 - x;
      return dim(0, 10 + 50 * x, 2 + 8 * x);
    }
  }
}

inline Show showOf(const Dual& d, bool common, const bool filament[2], const bool driver[2]) {
  if (!driver[0] && !driver[1]) return Show::Trouble;
  if (d.automatic() && d.swap.fault()) return Show::Trouble;
  for (int i = 0; i < 2; i++) {
    State s = d.ch[i].state;
    if (s == State::Jam || s == State::NoSensor || s == State::NotLoaded || (filament[i] && !driver[i])) return Show::Trouble;
  }
  if (d.automatic() && d.now.phase != Phase::Own) return d.swap.state == Swap::WaitClear && !common ? Show::Refill : Show::Swap;
  if (d.automatic() && d.ch[d.now.active].state == State::Tail) return Show::Swap;  // хвіст старої нитки ще виходить
  if (d.motorOn(0) || d.motorOn(1) || (d.automatic() && d.ch[d.now.active].state == State::Feed)) return Show::Feed;
  return d.automatic() ? Show::Idle : d.forgotten() ? Show::Forgotten : Show::Manual;
}
