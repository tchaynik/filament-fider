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

enum class State : uint8_t { Empty, Feed, Tail, Done, Jam, NoSensor, Manual };

// Чим закінчилась ручна подача на задану відстань.
enum class MoveEnd : uint8_t { None, Running, Ok, Stopped, NoFilament, Blocked, Jam, NoSensor };

inline const char* text(MoveEnd e) {
  static const char* const T[] = {"", "триває", "виконано", "перервано", "немає нитки на вході", "упор: каретка попереду",
                                  "затор: каретка весь час позаду", "каретку не видно"};
  return T[(int)e];
}

inline const char* name(State s) {
  switch (s) {
    case State::Empty: return "EMPTY";
    case State::Feed: return "FEED";
    case State::Tail: return "TAIL";
    case State::Done: return "DONE";
    case State::Jam: return "JAM";
    case State::Manual: return "MANUAL";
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
  float speed = 0;   // мм/с, задана мотору, від'ємна = назад
  MoveEnd moveEnd = MoveEnd::None;

  // dt у секундах, fedMm: скільки мотор подав усього. Повертає швидкість.
  float update(float dt, bool filament, bool button, bool posOk, float pos, float fedMm) {
    if (filament != present_) {
      if ((bounce_ += dt) >= cfg.debounceS) { present_ = filament; bounce_ = 0; }
    } else bounce_ = 0;

    // Нове натискання кнопки скидає помилку. Утримання подає нитку вручну.
    bool pressed = button && !wasButton_;
    wasButton_ = button;
    if (pressed) { endMove(MoveEnd::Stopped); state = present_ ? State::Feed : State::Empty; hungryFrom_ = fedMm; }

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
      case State::Manual: {
        float left = target_ - fedMm;
        if (fabsf(left) < 0.01f || (left > 0) != (sign_ > 0)) { finish(MoveEnd::Ok); break; }
        if (!posOk && blindFrom_ < 0) blindFrom_ = fedMm * sign_ + 1e6f;
        if (posOk) blindFrom_ = -1;
        else if (fedMm * sign_ + 1e6f - blindFrom_ > BLIND_MM) { finish(MoveEnd::NoSensor); break; }
        if (sign_ > 0 && !present_) { finish(MoveEnd::NoFilament); break; }
        if (sign_ > 0 && posOk && pos > 0.95f) { finish(MoveEnd::Blocked); break; }
        if (sign_ < 0 || !posOk || pos > cfg.hungryAt) hungryFrom_ = fedMm;
        if (fedMm - hungryFrom_ > cfg.jamMm) { endMove(MoveEnd::Jam); state = State::Jam; break; }
        float v = sqrtf(2 * cfg.accel * fabsf(left)) * 0.9f;  // щоб встигнути загальмувати
        if (v < 0.5f) v = 0.5f;
        want = sign_ * (v < moveSpeed_ ? v : moveSpeed_);
        break;
      }
      default: break;
    }
    if (state == State::Jam || state == State::NoSensor || state == State::Done || (state == State::Empty && moveEnd != MoveEnd::None && speed == 0)) return speed = 0;
    return ramp(want, dt);
  }

  void stop() { endMove(MoveEnd::Stopped); state = State::Empty; speed = 0; }
  bool motorOn() const { return state == State::Feed || state == State::Tail || state == State::Manual; }

  // Автоматична подача без кнопки. false, якщо нитки немає або мотор уже рухається.
  bool start(float fedMm) {
    if (!present_ || motorOn()) return false;
    state = State::Feed;
    hungryFrom_ = fedMm;
    return true;
  }

  static constexpr float BLIND_MM = 50, MOVE_MM = 500;
  // Подати mm (від'ємне: назад). Повертає причину відмови або nullptr.
  const char* move(float mm, float mmPerS, bool posOk, float fedMm) {
    if (motorOn()) return "мотор уже рухається, спершу stop";
    if (!(fabsf(mm) <= MOVE_MM)) return "за один раз не більше ніж 500 мм";
    if (!posOk && fabsf(mm) > BLIND_MM) return "каретку не видно, тож не більше ніж 50 мм";
    if (mm > 0 && !present_) return "немає нитки на вході";
    if (!(mmPerS > 0)) return "швидкість має бути більша за нуль";
    state = State::Manual;
    moveEnd = MoveEnd::Running;
    sign_ = mm < 0 ? -1 : 1;
    target_ = fedMm + mm;
    moveSpeed_ = mmPerS < cfg.maxSpeed ? mmPerS : cfg.maxSpeed;
    hungryFrom_ = fedMm;
    blindFrom_ = -1;
    return nullptr;
  }

 private:
  bool present_ = false, wasButton_ = false;
  float bounce_ = 0, tailFrom_ = 0, hungryFrom_ = 0;
  float target_ = 0, moveSpeed_ = 0, blindFrom_ = -1;
  int sign_ = 1;

  void endMove(MoveEnd e) { if (moveEnd == MoveEnd::Running) moveEnd = e; }
  void finish(MoveEnd e) { endMove(e); state = State::Empty; speed = 0; }

  float ramp(float want, float dt) {
    float d = cfg.accel * dt;
    speed = want > speed + d ? speed + d : want < speed - d ? speed - d : want;
    return speed;
  }
};
