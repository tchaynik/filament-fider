// Логіка подачі для стенда. Без Arduino, щоб її можна було перевірити на ПК.
#pragma once
#include <math.h>
#include <stdint.h>

struct Settings {
  float maxSpeed = 40;      // мм/с, найбільша швидкість подачі
  float jogSpeed = 15;      // мм/с, заправляння й поки тримаєте кнопку
  float accel = 200;        // мм/с²
  float fullAt = 0.75f;     // каретка попереду цієї позначки: мотор стоїть
  float hungryAt = 0.25f;   // каретка позаду цієї позначки: повна швидкість
  float jamMm = 150;        // стільки подали, а каретка й далі позаду: вийшов хвіст або затор
  float debounceS = 0.05f;
};

// Датчик каналу стоїть після шестерень і показує, чи заправлено канал. Кінець нитки визначає
// спільний датчик на виході Y-з'єднувача: Done, поки він ще бачить хвіст, далі Out.
// Load: заправляння кнопкою. У спільному каналі є інша нитка: до датчика каналу. Немає: до спільного
// датчика, а далі трубкою до принтера, поки тримають. NotLoaded: нитка не дійшла до датчика.
// Tail: мотор подає, а каретка позаду. Або хвіст уже вийшов із шестерень, або це затор.
enum class State : uint8_t { Empty, Load, Feed, Tail, Done, Out, NotLoaded, Jam, NoSensor, Manual };

// Чим закінчилась ручна подача на задану відстань.
enum class MoveEnd : uint8_t { None, Running, Ok, Stopped, NoFilament, Blocked, Jam, NoSensor };

inline const char* text(MoveEnd e) {
  static const char* const T[] = {"", "триває", "виконано", "перервано", "датчик не бачить нитки", "упор: каретка попереду",
                                  "затор: каретка весь час позаду", "каретку не видно"};
  return T[(int)e];
}

inline const char* name(State s) {
  switch (s) {
    case State::Empty: return "EMPTY";
    case State::Load: return "LOAD";
    case State::Feed: return "FEED";
    case State::Tail: return "TAIL";
    case State::Done: return "DONE";
    case State::Out: return "OUT";
    case State::NotLoaded: return "NOT_LOADED";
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
  // Ставить логіка заміни, поки вона триває (Swapper::busy). Спільний датчик тоді може бути
  // вільний між двома нитками, тож кнопка веде нитку лише до датчика свого каналу.
  bool swapping = false;

  // dt у секундах, fedMm: скільки мотор подав усього. Повертає швидкість.
  // filament: датчик каналу, common: спільний датчик.
  float update(float dt, bool filament, bool common, bool button, bool posOk, float pos, float fedMm) {
    if (filament != present_) {
      if ((bounce_ += dt) >= cfg.debounceS) { present_ = filament; bounce_ = 0; }
    } else bounce_ = 0;

    if (common != common_) {
      if ((bounceC_ += dt) >= cfg.debounceS) { common_ = common; bounceC_ = 0; }
    } else bounceC_ = 0;
    if (!present_ || !common_) reserve_ = tube_ = false;

    // Нове натискання скидає помилку. Далі залежить від того, де нитка:
    // немає в каналі: заправити, друге натискання зупиняє;
    // чекає в резерві або йде заміна: нічого, нею керує автоматика;
    // не дійшла до спільного датчика: довести до нього;
    // дійшла, трубка ще порожня: вести трубкою, поки тримають;
    // трубка заповнена: увімкнути подачу, утримання додає нитку вручну.
    bool pressed = button && !wasButton_;
    wasButton_ = button;
    if (pressed) {
      endMove(MoveEnd::Stopped);
      hungryFrom_ = fedMm;
      if (state == State::Load || (present_ && (reserve_ || swapping))) state = State::Empty;
      else if (!present_) load(fedMm, LOAD_MM, false);
      else if (!common_) load(fedMm, TO_COMMON_MM + LOST_MM, true);
      else if (tube_) load(fedMm, 0, true);
      else { state = State::Feed; holding_ = true; }
    }
    if (!button) holding_ = false;
    if (holding_ && present_) {
      state = posOk ? State::Feed : State::NoSensor;
      if (!posOk) { holding_ = false; return speed = 0; }
      hungryFrom_ = fedMm;
      return ramp(pos < cfg.fullAt ? cfg.jogSpeed : 0, dt);
    }
    // Датчик каналу звільнився: хвіст уже за шестернями, принтер дотягне його сам. Далі лише кнопка.
    if (!present_ && (state == State::Feed || state == State::Tail || state == State::Jam)) state = State::Done;
    if (state == State::Done && !common_) state = State::Out;

    float want = 0;
    switch (state) {
      case State::Feed:
      case State::Tail:
        if (!posOk) { state = State::NoSensor; break; }
        if (pos > cfg.hungryAt) {
          state = State::Feed;
          hungryFrom_ = fedMm;
          average_ += (speed - average_) * dt / 10;
          if ((sample_ += dt) > 10) { sample_ = 0; usual_ = next_; next_ = average_; }
        } else if (state == State::Feed && fedMm - hungryFrom_ > cfg.jamMm) {
          state = State::Tail;
          wait_ = fminf(120, fmaxf(10, 2 * GEAR_TO_SENSOR / fmaxf(usual_, 0.1f)));
        }
        if (state == State::Tail) {  // хвіст принтер витягне за відомий час, а затор ні
          if ((wait_ -= dt) <= 0) { state = State::Jam; break; }
          want = fminf(cfg.maxSpeed, 1.5f * usual_ + 1);
          break;
        }
        want = regulate(pos);
        break;
      case State::Load:
        if (tube_) {  // трубка до принтера: лише поки тримають кнопку
          if (!button) { if (speed == 0) state = State::Empty; break; }
          if (!posOk) { state = State::NoSensor; break; }
          want = regulate(pos);
          if (pos > cfg.fullAt - 0.1f) { state = State::Feed; tube_ = false; hungryFrom_ = fedMm; }  // уперлась в екструдер принтера
          break;
        }
        if (present_ && !reached_) {
          reached_ = true;
          reachedAt_ = fedMm;
          toCommon_ = !common_ && !swapping;
          loadTo_ = fedMm + (toCommon_ ? TO_COMMON_MM + LOST_MM : RESERVE_MM);
        }
        if (reached_ && toCommon_ && (common_ || swapping)) {
          // Спрацював зарано: це інша нитка. Стоїмо, далі керує автоматика.
          if (swapping || fedMm - reachedAt_ < TO_COMMON_MM - LOST_MM) reserve_ = true;
          else tube_ = true;
          if (reserve_ || !button) { state = State::Empty; speed = 0; }
          break;
        }
        if (fedMm >= loadTo_) {
          reserve_ = reached_ && !toCommon_;
          state = reserve_ ? State::Empty : State::NotLoaded;
          speed = 0;
          break;
        }
        want = fminf(cfg.jogSpeed, slowFor(loadTo_ - fedMm));
        break;
      case State::Manual: {
        float left = target_ - fedMm;
        if (fabsf(left) < 0.01f || (left > 0) != (sign_ > 0)) { finish(MoveEnd::Ok); break; }
        if (!posOk && blindFrom_ < 0) blindFrom_ = fedMm * sign_ + 1e6f;
        if (posOk) blindFrom_ = -1;
        else if (fedMm * sign_ + 1e6f - blindFrom_ > BLIND_MM) { finish(MoveEnd::NoSensor); break; }
        if (present_) loadTo_ = fedMm;  // нитка була й зникла: далі подавати нічого
        if (sign_ > 0 && !present_ && fedMm >= loadTo_) { finish(MoveEnd::NoFilament); break; }
        if (sign_ > 0 && posOk && pos > 0.95f) { finish(MoveEnd::Blocked); break; }
        if (sign_ < 0 || !posOk || pos > cfg.hungryAt) hungryFrom_ = fedMm;
        if (fedMm - hungryFrom_ > cfg.jamMm) { endMove(MoveEnd::Jam); state = State::Jam; break; }
        float v = slowFor(fabsf(left));
        want = sign_ * (v < moveSpeed_ ? v : moveSpeed_);
        break;
      }
      default: break;
    }
    if (state == State::Jam || state == State::NoSensor || state == State::Done || state == State::Out || state == State::NotLoaded || (state == State::Empty && moveEnd != MoveEnd::None && speed == 0)) return speed = 0;
    return ramp(want, dt);
  }

  void stop() { endMove(MoveEnd::Stopped); state = State::Empty; speed = 0; }
  bool motorOn() const { return state == State::Feed || state == State::Tail || state == State::Manual || state == State::Load; }

  // Автоматична подача без кнопки. false, якщо нитки немає або мотор уже рухається.
  bool start(float fedMm) {
    if (!present_ || motorOn() || reserve_ || swapping) return false;
    tube_ = false;
    state = State::Feed;
    hungryFrom_ = fedMm;
    return true;
  }

  static constexpr float BLIND_MM = 50, MOVE_MM = 500;
  static constexpr float GEAR_TO_SENSOR = 30;  // мм, за моделлю, виміряти
  static constexpr float LOAD_MM = 100;        // стільки можна подати, доки датчик не бачить нитки
  static constexpr float RESERVE_MM = 5;       // стільки після датчика, щоб нитка лежала на ньому надійно
  static constexpr float TO_COMMON_MM = 67;    // від датчика каналу до спільного, за моделлю, виміряти
  static constexpr float LOST_MM = 25;         // стільки понад відстань, а датчик не спрацював: нитка не дійшла
  // Подати mm (від'ємне: назад). Повертає причину відмови або nullptr.
  const char* move(float mm, float mmPerS, bool posOk, float fedMm) {
    if (motorOn()) return "мотор уже рухається, спершу stop";
    if (!(fabsf(mm) <= MOVE_MM)) return "за один раз не більше ніж 500 мм";
    if (!posOk && fabsf(mm) > BLIND_MM) return "каретку не видно, тож не більше ніж 50 мм";
    if (!(mmPerS > 0)) return "швидкість має бути більша за нуль";
    state = State::Manual;
    moveEnd = MoveEnd::Running;
    sign_ = mm < 0 ? -1 : 1;
    target_ = fedMm + mm;
    moveSpeed_ = mmPerS < cfg.maxSpeed ? mmPerS : cfg.maxSpeed;
    hungryFrom_ = fedMm;
    blindFrom_ = -1;
    loadTo_ = fedMm + LOAD_MM;
    return nullptr;
  }

 private:
  bool present_ = false, wasButton_ = false, holding_ = false;
  bool common_ = false;
  bool reached_ = false, toCommon_ = false;  // заправляння: пройшла датчик каналу, веземо до спільного
  bool reserve_ = false;   // нитка чекає за датчиком каналу, у спільному чужа
  bool tube_ = false;      // нитка на спільному датчику, трубка до принтера ще порожня
  float bounceC_ = 0, reachedAt_ = 0;
  float bounce_ = 0, hungryFrom_ = 0, average_ = 0, sample_ = 0, next_ = 0, usual_ = 0, wait_ = 0, loadTo_ = 0;  // usual_: швидкість подачі 10–20 с тому
  float target_ = 0, moveSpeed_ = 0, blindFrom_ = -1;
  int sign_ = 1;

  // known: нитка вже на датчику каналу, де саме кінчик, невідомо.
  void load(float fedMm, float mm, bool known) {
    state = State::Load;
    reached_ = toCommon_ = known;
    reachedAt_ = fedMm - TO_COMMON_MM;
    loadTo_ = fedMm + mm;
  }
  float regulate(float pos) const {
    float v = cfg.maxSpeed * (cfg.fullAt - pos) / (cfg.fullAt - cfg.hungryAt);
    return v < 0 ? 0 : v > cfg.maxSpeed ? cfg.maxSpeed : v;
  }
  void endMove(MoveEnd e) { if (moveEnd == MoveEnd::Running) moveEnd = e; }
  void finish(MoveEnd e) { endMove(e); state = State::Empty; speed = 0; }

  // Швидкість, з якої мотор встигне загальмувати за left мм.
  float slowFor(float left) const { return fmaxf(0.5f, sqrtf(2 * cfg.accel * left) * 0.9f); }
  float ramp(float want, float dt) {
    float d = cfg.accel * dt;
    speed = want > speed + d ? speed + d : want < speed - d ? speed - d : want;
    return speed;
  }
};
