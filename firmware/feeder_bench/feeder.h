// Логіка подачі для стенда. Без Arduino, щоб її можна було перевірити на ПК.
#pragma once
#include <math.h>
#include <stdint.h>

struct Settings {
  float maxSpeed = 40;      // мм/с, найбільша швидкість подачі
  float jogSpeed = 15;      // мм/с, поки тримаєте кнопку
  float accel = 200;        // мм/с²
  float fullAt = 0.75f;     // каретка попереду цієї позначки: мотор стоїть
  float hungryAt = 0.25f;   // каретка позаду цієї позначки: повна швидкість
  float tailMm = 45;        // скільки ще подати після вхідного датчика (до шестерень близько 40 мм)
  float jamMm = 150;        // стільки подали, а каретка й далі позаду: затор
  float debounceS = 0.05f;
};

enum class State : uint8_t { Empty, Feed, Tail, Done, Jam, NoSensor };

inline const char* name(State s) {
  switch (s) {
    case State::Empty: return "EMPTY";
    case State::Feed: return "FEED";
    case State::Tail: return "TAIL";
    case State::Done: return "DONE";
    case State::Jam: return "JAM";
    default: return "NO_SENSOR";
  }
}

// Положення каретки за двома датчиками Холла: 0 = позаду, 1 = попереду.
struct Carriage {
  float restRear = 1.65f, restFront = 1.65f;  // напруга без магніта, В
  float atRear = -0.8f, atFront = 0.8f;       // відношення в крайніх точках
  float minSignal = 0.05f;                    // менше за це: магніта не видно, В

  bool ratio(float vRear, float vFront, float& out) const {
    float r = fabsf(vRear - restRear), f = fabsf(vFront - restFront);
    if (r + f < minSignal) return false;
    out = (f - r) / (f + r);
    return true;
  }
  bool position(float vRear, float vFront, float& out) const {
    float x;
    if (!ratio(vRear, vFront, x) || fabsf(atFront - atRear) < 0.2f) return false;
    x = (x - atRear) / (atFront - atRear);
    out = x < 0 ? 0 : x > 1 ? 1 : x;
    return true;
  }
};

class Feeder {
 public:
  Settings cfg;
  State state = State::Empty;
  float speed = 0;   // мм/с, задана мотору

  // dt у секундах, fedMm: скільки мотор подав усього. Повертає швидкість.
  float update(float dt, bool filament, bool button, bool posOk, float pos, float fedMm) {
    if (filament != present_) {
      if ((bounce_ += dt) >= cfg.debounceS) { present_ = filament; bounce_ = 0; }
    } else bounce_ = 0;

    // Нове натискання кнопки скидає помилку. Утримання подає нитку вручну.
    bool pressed = button && !wasButton_;
    wasButton_ = button;
    if (pressed) { state = present_ ? State::Feed : State::Empty; hungryFrom_ = fedMm; }

    if (button && present_) {
      state = State::Feed;
      hungryFrom_ = fedMm;
      return ramp(cfg.jogSpeed, dt);
    }

    float want = 0;
    switch (state) {
      case State::Feed:
      case State::Tail:
        if (!posOk) { state = State::NoSensor; break; }
        if (state == State::Feed && !present_) { state = State::Tail; tailFrom_ = fedMm; }
        if (state == State::Tail && fedMm - tailFrom_ >= cfg.tailMm) { state = State::Done; break; }
        if (pos > cfg.hungryAt) hungryFrom_ = fedMm;
        if (fedMm - hungryFrom_ > cfg.jamMm) { state = State::Jam; break; }
        want = cfg.maxSpeed * (cfg.fullAt - pos) / (cfg.fullAt - cfg.hungryAt);
        want = want < 0 ? 0 : want > cfg.maxSpeed ? cfg.maxSpeed : want;
        break;
      default: break;
    }
    if (state == State::Jam || state == State::NoSensor || state == State::Done) return speed = 0;
    return ramp(want, dt);
  }

  void stop() { state = State::Empty; speed = 0; }
  bool motorOn() const { return state == State::Feed || state == State::Tail; }

 private:
  bool present_ = false, wasButton_ = false;
  float bounce_ = 0, tailFrom_ = 0, hungryFrom_ = 0;

  float ramp(float want, float dt) {
    float d = cfg.accel * dt;
    speed = want > speed + d ? speed + d : want < speed - d ? speed - d : want;
    return speed;
  }
};
