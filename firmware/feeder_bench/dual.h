// Обидва канали разом: хто зараз подає, хто чекає, коли починати заміну. Без Arduino, щоб перевірити на ПК.
// Активним каналом керує Feeder, заміною Swapper, заправлянням резерву Feeder другого каналу.
#pragma once
#include "feeder.h"
#include "swap.h"

struct DualIn {
  bool filament[2];  // датчики каналів A і B
  bool common;       // спільний датчик C
  bool button[2];
  bool posOk;
  float pos;
  float fed[2];      // скільки подали мотори за кроками, мм
};

// Що з ниткою активного каналу. Ended: її кінець пройшов датчик каналу.
// Moved: нова нитка вже рушила, у спільному каналі може бути будь-яка з двох.
enum class Phase : uint8_t { Own, Ended, Moved };

// Це треба зберігати, щоб після вимкнення живлення продовжити. За датчиками не видно, чия нитка на C.
struct Saved {
  bool automatic = false;
  int8_t active = -1;  // 0 = A, 1 = B, -1 невідомо
  Phase phase = Phase::Own;
  int8_t next = 1;     // канал нової нитки, коли phase = Moved
  uint8_t pack() const { return automatic | (active + 1) << 1 | (int)phase << 3 | next << 5; }
  static Saved unpack(uint8_t v) {
    Saved s;
    int a = (v >> 1 & 3) - 1, p = v >> 3 & 3;
    if (a > 1 || p > 2) return s;
    s.automatic = v & 1;
    s.active = a;
    s.phase = (Phase)p;
    s.next = v >> 5 & 1;
    return s;
  }
};

class Dual {
 public:
  Feeder ch[2];
  Swapper swap;
  Saved now;
  bool signal = false;        // принтеру: нитки немає, стати на паузу
  float speed[2] = {0, 0};    // мм/с, задані моторам
  bool ready[2] = {true, true};  // драйвер відповідає й налаштований
  uint8_t flash = 0;          // що записано у пам'яті. Поки там старе, мотори стоять

  // Час записати saved().pack(): під час запису кроки губляться, тож мотори вже зупинено.
  bool needWrite() const { return saved().pack() != flash && speed[0] == 0 && speed[1] == 0; }

  void configure(const Settings& s, float pathMm) {
    ch[0].cfg = ch[1].cfg = s;
    cfg_.maxSpeed = s.maxSpeed;
    cfg_.accel = s.accel;
    cfg_.fullAt = s.fullAt;
    cfg_.hungryAt = s.hungryAt;
    cfg_.pathMm = pathMm;
    swap.cfg = cfg_;
  }
  // Після ввімкнення живлення. Продовжить, щойно датчики пройдуть фільтр.
  void restore(Saved s) {
    now = s;
    flash = s.pack();
    waking_ = s.automatic;
    settle_ = WAKE_S;
    now.automatic = false;
  }
  // Збережене значення: поки прокидаємось, режим уже той, що був.
  Saved saved() const {
    Saved s = now;
    s.automatic |= waking_;
    if (s.phase != Phase::Moved) s.next = 1;  // ще не вирішено, зайвий запис не потрібен
    return s;
  }

  bool automatic() const { return now.automatic; }
  bool swapping() const { return now.automatic && swap.busy(); }
  // Чия нитка на C. -1: невідомо.
  int owner() const { return now.phase == Phase::Moved ? now.next : now.active; }
  bool forgotten() const { return !now.automatic && owner() >= 0 && ch[owner()].forgotten(); }
  bool motorOn(int i) const { return ready[i] && ((swapping() && swap.moving() && i == now.next) || ch[i].motorOn()); }
  // Автоматика була ввімкнена до вимкнення живлення, але продовжувати ще рано.
  bool waiting() const { return waking_; }

  // Повертає причину відмови або nullptr.
  const char* setAutomatic(bool on, const DualIn& in) {
    if (on == now.automatic) return nullptr;
    if (on && !in.posOk) return "каретку не видно, перевірте датчики Холла й магніт";
    if (on && owner() >= 0 && !ready[owner()]) return "драйвер каналу не відповідає";
    waking_ = false;
    if (!on) {
      now.automatic = false;
      for (Feeder& f : ch) if (f.automatic) f.setAutomatic(false);
      return nullptr;
    }
    bool c = ch[0].common();
    if (now.active < 0) {
      if (!c || ch[0].present() == ch[1].present()) return "невідомо, чия нитка в трубці: заправте її кнопкою каналу";
      now.active = ch[1].present();
      now.phase = Phase::Own;
    }
    if (now.phase == Phase::Own) {
      ch[now.active].mine = true;
      if (!ch[now.active].setAutomatic(true)) return "нитка ще не в трубці, спершу заправте її";
    }
    now.automatic = true;
    resume(in);
    return nullptr;
  }
  void stop() {
    waking_ = false;
    now.automatic = false;
    for (Feeder& f : ch) f.stop();
    want_[0] = want_[1] = speed[0] = speed[1] = 0;
  }
  // Ручна подача на відстань. Повертає причину відмови або nullptr.
  const char* move(int i, float mm, float mmPerS, const DualIn& in) {
    if (swapping()) return "іде заміна котушки, спершу stop";
    bool other = owner() == !i || (owner() < 0 && !ch[i].present() && ch[!i].present());
    if (mm > 0 && ch[i].common() && other) return "на виході нитка іншого каналу";
    return ch[i].move(mm, mmPerS, in.posOk, in.fed[i]);
  }

  void update(float dt, DualIn in) {
    // Одиничний збій вимірювання каретки не привід зупиняти друк
    if (in.posOk) { blind_ = 0; seenPos_ = in.pos; }
    else if ((blind_ += dt) < 0.3f) { in.posOk = true; in.pos = seenPos_; }
    step(dt, in);
    bool hold = saved().pack() != flash;
    for (int i = 0; i < 2; i++) {
      float want = hold ? 0 : want_[i], d = cfg_.accel * dt;
      speed[i] = want > speed[i] + d ? speed[i] + d : want < speed[i] - d ? speed[i] - d : want;
      if (!ready[i]) speed[i] = 0;
    }
  }

 private:
  void step(float dt, const DualIn& in) {
    bool pressed = (in.button[0] && !was_[0]) || (in.button[1] && !was_[1]);
    for (int i = 0; i < 2; i++) {
      Feeder& f = ch[i];
      was_[i] = in.button[i];
      f.mine = owner() < 0 || owner() == i;
      f.swapping = swapping() || ch[!i].leading();  // двом ниткам у Y-з'єднувачі разом не можна
      f.automatic = now.automatic && !swapping() && now.active == i;
      bool driven = swapping() && swap.moving() && i == now.next;
      float v = f.update(dt, in.filament[i], in.common, in.button[i] && !driven && ready[i], in.posOk, in.pos, in.fed[i]);
      want_[i] = f.motorOn() ? v : 0;
      if (f.leading() && now.automatic) setAutomatic(false, in);  // порожню трубку заповнює людина
      if (f.arrived() && (owner() != i || now.phase != Phase::Own)) { now.active = i; now.phase = Phase::Own; }
    }
    empty_ = ch[0].common() ? 0 : empty_ + dt;

    // Щойно ввімкнулись: датчики ще не пройшли фільтр.
    if (settle_ > 0) settle_ -= dt;
    else if (now.phase == Phase::Own && now.active >= 0 && !ch[now.active].present()) {
      // Кінець нитки проходить спершу датчик каналу, потім C. Навпаки буває, коли нитку витягли
      // назад або датчик C від'єднався: він тоді показує «нитки немає».
      if (empty_ > 0.5f) { now.active = -1; setAutomatic(false, in); }
      else now.phase = Phase::Ended;
    }
    // Без драйвера чи каретки чекаємо: 24 В могли ввімкнути пізніше за USB.
    if (waking_ && settle_ <= 0 && in.posOk && (owner() < 0 || ready[owner()])) { waking_ = false; setAutomatic(true, in); }

    signal = empty_ > 0;  // у ручному режимі як звичайний датчик нитки
    if (!now.automatic) { jam_ = lost_ = 0; return; }
    if (swap.fault() && pressed) resume(in);

    int old = now.active;
    if (now.phase != Phase::Moved) {
      // Друга котушка або, якщо її немає, нова нитка в тому самому каналі
      now.next = !ch[!old].present() && now.phase == Phase::Ended && ch[old].present() ? old : !old;
      base_ = in.fed[now.next];
    }
    swap.update(dt, swapIn(in));
    if (swap.moving()) now.phase = Phase::Moved;
    if (swap.moving() || (swap.busy() && now.phase == Phase::Moved)) want_[now.next] = swap.newSpeed;
    if (swap.state == Swap::Done) {
      now.active = now.next;
      now.phase = Phase::Own;
      ch[now.active].takeOver(in.fed[now.active]);
      ch[now.active].speed = swap.newSpeed;
      resume(in);
    }
    // Затор одразу після ввімкнення автоматики може бути й хвостом, що вже вийшов із шестерень.
    // Тоді датчик каналу скоро звільниться, тому друк зупиняємо не відразу.
    State st = ch[now.active].state;
    if (st == State::Start) jam_ = -START_JAM_S;
    else if (st == State::Jam && now.phase == Phase::Own) jam_ += dt;
    else jam_ = 0;
    lost_ = ready[owner()] ? 0 : lost_ + dt;
    signal = swap.signal || (jam_ > 0 && jam_ < cfg_.pulseS) || lost_ > 2;
  }

  static constexpr float WAKE_S = 1;  // найдовший фільтр датчика
  static constexpr float START_JAM_S = 15;
  SwapSettings cfg_;
  bool was_[2] = {false, false};
  float want_[2] = {0, 0};
  float base_ = 0, empty_ = 0, settle_ = 0, jam_ = 0, lost_ = 0, blind_ = 1, seenPos_ = 0;
  bool waking_ = false;

  SwapIn swapIn(const DualIn& in) const {
    int n = now.next;
    bool ready = ch[n].present() && !ch[n].motorOn();  // спершу кнопка дозаправляє до резерву
    return {now.phase == Phase::Own && ch[now.active].present(), ready, ch[0].common(), in.posOk, in.pos, in.fed[now.active], in.fed[n] - base_};
  }
  void resume(const DualIn& in) {
    swap = Swapper();
    swap.cfg = cfg_;
    base_ = in.fed[now.next];
    swap.resume(now.phase == Phase::Moved, swapIn(in));
  }
};
