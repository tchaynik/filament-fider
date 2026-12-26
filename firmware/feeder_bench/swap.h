// Логіка заміни котушки: стара нитка закінчується, нова її наздоганяє.
// Кінець старої нитки визначає спільний датчик. Датчик каналу лише каже, що канал порожній.
// Канали до неї під'єднує dual.h. Перевірено лише в симуляції: test/swap_sim.cpp, test/dual_sim.cpp.
#pragma once
#include <math.h>
#include <stdint.h>

struct SwapSettings {
  float maxSpeed = 40;     // мм/с. Для друку 45 мм³/с (18,7 мм/с) потрібно більше ніж 20
  float accel = 200;       // мм/с²
  float fullAt = 0.65f;    // каретка попереду цієї позначки: мотор стоїть, решта ходу для ретрактів принтера
  float hungryAt = 0.25f;  // каретка позаду цієї позначки: повна швидкість
  float contactAt = 0.3f;  // каретка пройшла цю позначку: нова нитка у щось уперлась
  float exitMm = 45;       // від шестерень до датчика каналу за екструдером, за моделлю, виміряти
  float reserveMm = 53.5f;    // від кінчика нової нитки, 5 мм за датчиком каналу, до спільного датчика
  float lostMm = 25;       // стільки понад reserveMm, а датчик не спрацював: нитка не дійшла
  float pathMm = 1080;     // від спільного датчика до шестерень принтера, виміряти на місці
  float entryMm = 50;      // стільки подати за шестерні принтера, щоб вважати нитку захопленою
  float nearMm = 30;       // ділянка біля шестерень, де кінчик може не зайти
  float backMm = 30;       // відтягнути перед новою спробою
  float nudgeMm = 6;       // дотиснути на вході в екструдер
  float slipMm = 150;      // стільки подано, а каретка весь час позаду: мотор ковзає
  float stallS = 20;       // нитка стоїть довше: спробувати зрушити
  float entryWaitS = 120;  // стоїть біля шестерень принтера: сигнал
  float waitS = 600;       // стоїть деінде: сигнал
  float pulseS = 120;      // скільки тримати такий сигнал. Постійний не дав би почати наступний друк
  int tries = 3;
  bool useFlow = true;     // зважати на швидкість старої нитки перед її кінцем
  float softMm = 20;       // за стільки до очікуваного стику сповільнитись
  float softOver = 8;      // мм/с понад швидкість старої нитки
  float holdAt = 0.6f;     // де тримати каретку під час підтискання
  float holdGain = 80;     // мм/с на повний хід каретки
  float backGain = 180;    // те саме, коли принтер тягне нитку назад
};

// TailOut: стару нитку мотор уже не штовхає, хоча датчик її ще бачить. Мабуть, вийшов хвіст.
enum class Swap : uint8_t { Run, TailOut, WaitClear, Chase, Press, Back, Nudge, Done, NotReached, Slip, NoSensor };

inline const char* name(Swap s) {
  static const char* const N[] = {"RUN", "TAIL_OUT", "WAIT_CLEAR", "CHASE", "PRESS", "BACK",
                                  "NUDGE", "DONE", "NOT_REACHED", "SLIP", "NO_SENSOR"};
  return N[(int)s];
}

struct SwapIn {
  bool oldIn, newIn;    // датчики каналів після екструдерів: нитка є
  bool common;          // спільний датчик: нитка є
  bool posOk;
  float pos;            // каретка: 0 позаду, 1 попереду
  float oldFed, newFed; // скільки мотори подали за кроками, мм. newFed = 0, коли нитка в резерві
};

class Swapper {
 public:
  SwapSettings cfg;
  Swap state = Swap::Run;
  float oldSpeed = 0, newSpeed = 0;  // мм/с, задані моторам
  bool signal = false;               // сигнал принтеру: стати на паузу
  bool late = false;                 // хвіст старої нитки, мабуть, зник раніше, ніж нова його наздогнала
  float flow = 0;                    // мм/с, скільки нитки бере принтер, за даними каретки й мотора
  float touchSpeed = 0;              // мм/с, швидкість нової нитки в мить упору
  float contactMm = -1;              // де нитки зустрілись, мм після спільного датчика

  // Де зараз кінчик нової нитки, мм після спільного датчика.
  float tip(const SwapIn& in) const { return in.newFed - zero_ - in.pos * 16; }

  void update(float dt, const SwapIn& in) {
    debounce(oldIn_, in.oldIn, bo_, dt);
    debounce(newIn_, in.newIn, bn_, dt);
    debounce(common_, in.common, bc_, dt);
    float wantOld = 0, wantNew = 0;
    measure(dt, in);
    signal = false;
    if (state != Swap::Done && fault()) { oldSpeed = newSpeed = 0; signal = true; return; }
    if (state != Swap::Done && !in.posOk) { state = Swap::NoSensor; oldSpeed = newSpeed = 0; signal = true; return; }

    switch (state) {
      case Swap::Run:
        wantOld = follow(in.pos);
        if (in.pos > 0.05f) from_ = in.oldFed;
        if (in.pos > cfg.hungryAt) fall_ = 0;
        else if (in.pos > 0.05f) fall_ += dt;
        if (!oldIn_) wantOld = leave();
        else if (in.oldFed - from_ > cfg.slipMm) { state = Swap::TailOut; t_ = 0; flow = safe_; }
        break;

      case Swap::TailOut:  // хвіст принтер витягне до датчика за відомий час, а затор ні
        t_ += dt;
        if (!oldIn_) { wantOld = leave(); break; }
        if (in.pos > cfg.hungryAt) { state = Swap::Run; from_ = in.oldFed; break; }
        {
          // Мотор хвіст уже не штовхає, тож каретка їхала назад саме зі швидкістю принтера.
          float slow = fminf(fminf(low_, lowWas_), fallFlow());
          float wait = fmaxf(10, 2 * cfg.exitMm / fmaxf(slow, 0.1f));  // до 10 хв
          if (t_ < wait) wantOld = fminf(cfg.maxSpeed, 1.5f * flow + 1);
          signal = pulse(t_, wait);
        }
        break;

      case Swap::WaitClear:  // головне правило: поки датчик бачить стару нитку, нова стоїть
        t_ += dt;
        signal = (!common_ && !newIn_) || pulse(t_, cfg.waitS);
        if (!common_ && newIn_) { state = Swap::Chase; seen_ = false; limit_ = cfg.reserveMm + cfg.lostMm; restart(in); chase_ = 0; oldFlow_ = flow; }
        break;

      case Swap::Chase:
      case Swap::Press:
        chase_ += dt;
        wantNew = state == Swap::Chase ? approach(in) : press(in);
        // Датчик спрацював зарано: це принтер відтягнув стару нитку назад. Нова знову чекає.
        if (common_ && !seen_ && !resumed_ && in.newFed < cfg.reserveMm - cfg.lostMm) { state = Swap::WaitClear; t_ = 0; break; }
        if (common_ && !seen_) { seen_ = true; zero_ = in.newFed; tries_ = 0; restart(in); }
        if (!seen_ && in.newFed > limit_) { retry(in, Swap::NotReached); break; }
        if (state == Swap::Chase && in.pos >= cfg.contactAt) {
          state = Swap::Press;
          if (contactMm < 0) touchSpeed = newSpeed;
          if (contactMm < 0 && seen_) { contactMm = tip(in); late = contactMm > cfg.pathMm - cfg.nearMm; }
        }
        if (in.pos > 0.05f) slipFrom_ = in.newFed;
        if (in.newFed - slipFrom_ > cfg.slipMm + (state == Swap::Chase ? cfg.pathMm : 0)) { state = Swap::Slip; break; }
        // Далі шестерень нитка може пройти, лише якщо принтер її тягне. Це і є доказ захоплення.
        if (seen_ && in.pos > 0.05f && tip(in) > cfg.pathMm + cfg.entryMm) { late |= contactMm < 0; state = Swap::Done; break; }
        stall(dt, in);
        break;

      case Swap::Back:
        wantNew = -cfg.maxSpeed / 2;
        // Кінчик відійшов аж до свого датчика: далі не тягнемо, щоб нитка не вийшла з шестерень
        if (in.newFed <= target_ || !in.newIn) { state = Swap::Chase; if (!seen_) limit_ = in.newFed + cfg.backMm + cfg.reserveMm + cfg.lostMm; slipFrom_ = in.newFed; }
        break;

      case Swap::Nudge:
        wantNew = 10;
        if (in.newFed >= target_) {
          state = Swap::Press;
          if (in.pos > 0.9f) zero_ += tip(in) - tipWas_;  // уперлись: ці кроки мотор пропустив
          best_ = mark_ = in.newFed;
        }
        break;

      default:  // Done: нова нитка стала основною
        wantNew = follow(in.pos);
        break;
    }
    gone_ = newIn_ ? 0 : gone_ + dt;
    if (gone_ > 2 && state >= Swap::Chase) signal = true;  // нова теж закінчилась
    oldSpeed = ramp(oldSpeed, wantOld, dt);
    newSpeed = ramp(newSpeed, wantNew, dt);
  }

  // Після ввімкнення живлення. started: у флеші записано, що нова нитка вже рушила.
  // Запис роблять перед першим кроком нової нитки, коли обидва мотори стоять.
  void resume(bool started, const SwapIn& in) {
    oldIn_ = in.oldIn; newIn_ = in.newIn; common_ = in.common;
    from_ = in.oldFed;
    if (in.oldIn) { state = Swap::Run; return; }
    if (!started) { state = Swap::WaitClear; return; }
    state = Swap::Chase;
    resumed_ = true;        // де саме кінчик, невідомо, тому рахуємо від датчика
    seen_ = in.common;
    zero_ = in.newFed;
    limit_ = in.newFed + cfg.reserveMm + cfg.lostMm;
    restart(in);
  }

  bool fault() const { return state >= Swap::NotReached; }
  // Новою ниткою керує заміна. Кнопка тоді заправляє канал лише до його датчика.
  bool busy() const { return state != Swap::Run && state != Swap::TailOut && state != Swap::Done; }
  bool moving() const { return state >= Swap::Chase && state <= Swap::Nudge; }

 private:
  bool back_ = false;
  bool oldIn_ = true, newIn_ = true, common_ = true, seen_ = false, resumed_ = false;
  float bo_ = 0, bn_ = 0, bc_ = 0, from_ = 0, zero_ = 0, limit_ = 0, target_ = 0;
  float t_ = 0, best_ = 0, mark_ = 0, tipWas_ = 0, slipFrom_ = 0, stalled_ = 0, total_ = 0;
  float oldFlow_ = 0, age_ = 0, chase_ = 0, last_ = 0, gone_ = 0;
  float safe_ = 0, next_ = 0, sample_ = 0;  // витрата 5–10 с тому, до того як хвіст вийшов із шестерень
  float low_ = 1e3f, lowWas_ = 1e3f;            // найменша витрата за останні 30–60 с: хвіст могли тягнути й так повільно
  float fall_ = 0;                          // с, за скільки каретка дійшла від hungryAt до задньої межі
  int samples_ = 0;
  int tries_ = 0, src_ = 0;

  // Датчик каналу звільнився: хвіст за шестернями, цей мотор більше не вмикаємо.
  float leave() {
    state = Swap::WaitClear;
    t_ = 0;
    flow = fall_ > 3 ? fminf(safe_, fallFlow()) : safe_;  // повільний друк: safe_ уже зіпсував холостий хід
    return 0;
  }
  // Швидкість принтера за тим, як каретка їхала назад без подачі.
  float fallFlow() const { return (cfg.hungryAt - 0.05f) * 16 / fmaxf(fall_, 0.01f); }
  bool pulse(float t, float from) const { return t > from && t < from + cfg.pulseS; }
  void debounce(bool& v, bool now, float& b, float dt) {
    if (now == v) b = 0;
    else if ((b += dt) >= 0.05f) { v = now; b = 0; }
  }
  float regulate(float pos, float hungry, float full) const {
    float v = cfg.maxSpeed * (full - pos) / (full - hungry);
    return v < 0 ? 0 : v > cfg.maxSpeed ? cfg.maxSpeed : v;
  }
  float backward(float pos) const { return -fminf(cfg.maxSpeed, cfg.backGain * (pos - cfg.fullAt)); }
  // Звичайна подача: уперед або, коли принтер відтягує нитку, назад.
  float follow(float pos) {
    if (pos > cfg.fullAt + 0.15f) back_ = true;
    if (pos <= cfg.fullAt + 0.03f) back_ = false;
    return back_ ? backward(pos) : regulate(pos, cfg.hungryAt, cfg.fullAt);
  }
  float ramp(float v, float want, float dt) const {
    float d = cfg.accel * dt;
    return want > v + d ? v + d : want < v - d ? v - d : want;
  }
  // Витрата = подано мотором мінус те, що накопичила каретка. Поки жодна нитка не з'єднує
  // мотор із принтером (очікування й наздоганяння), лишається остання оцінка.
  void measure(float dt, const SwapIn& in) {
    // Каретка позаду: мотор, мабуть, крутиться вхолосту, такий вимір лише зіпсує оцінку.
    bool byOld = state == Swap::Run && in.pos > 0.2f;
    bool byNew = state == Swap::Press || state == Swap::Done;
    float c = (byNew ? in.newFed : in.oldFed) - in.pos * 16;
    int src = byOld ? 1 : byNew ? 2 : 0;
    if (byOld && age_ < 10) age_ += dt;
    if (src && src == src_) flow += ((c - last_) / dt - flow) * dt / (byNew ? 3 : age_);
    if (flow < 0) flow = 0;
    if (flow > cfg.maxSpeed) flow = cfg.maxSpeed;
    if (byOld && (sample_ += dt) > 5) {
      sample_ = 0; safe_ = next_; next_ = flow;
      if (safe_ > 0) low_ = fminf(low_, safe_);
      if (++samples_ >= 6) { samples_ = 0; lowWas_ = low_; low_ = safe_ > 0 ? safe_ : 1e3f; }
    }
    last_ = c;
    src_ = src;
  }
  // Швидко до місця, де має бути хвіст, далі м'яко. Якщо хвоста там немає (друк пришвидшився),
  // знову повна швидкість, інакше можна не встигнути.
  float approach(const SwapIn& in) const {
    float fast = regulate(in.pos, cfg.hungryAt, cfg.fullAt);
    if (!cfg.useFlow) return fast;
    float left = flow * chase_ - (in.newFed - cfg.reserveMm);
    float soft = flow + cfg.softOver;
    return left < cfg.softMm && left > -cfg.softMm && soft < fast ? soft : fast;
  }
  float press(const SwapIn& in) const {
    // Принтер тягне нитку назад: відступаємо разом із хвостом, каретка й далі притиснута.
    // Не далі ніж до резерву, щоб кінчик не вийшов зі свого датчика.
    if (in.pos > cfg.fullAt + 0.1f) return in.newFed > 0 ? backward(in.pos) : 0;
    if (!cfg.useFlow) return regulate(in.pos, cfg.hungryAt, cfg.fullAt);
    float v = flow + cfg.holdGain * (cfg.holdAt - in.pos);
    return v < 0 || in.pos > 0.92f ? 0 : v > cfg.maxSpeed ? cfg.maxSpeed : v;
  }
  void restart(const SwapIn& in) { best_ = mark_ = slipFrom_ = in.newFed; stalled_ = total_ = 0; }
  void back(const SwapIn& in) { state = Swap::Back; target_ = in.newFed - cfg.backMm; }
  void retry(const SwapIn& in, Swap failed) {
    if (++tries_ > cfg.tries) state = failed; else back(in);
  }
  // Нитка не йде вперед: принтер на паузі або кінчик зачепився. Без сигналу від принтера
  // це не розрізнити, тому спершу кілька обережних спроб, а сигнал лише після довгого простою.
  void stall(float dt, const SwapIn& in) {
    if (in.newFed > best_ + 1) { best_ = in.newFed; stalled_ = 0; }
    // Лічильник спроб скидає лише справжній рух, а не похибка кроків після кожного відтягування.
    if (in.newFed > mark_ + 10) { mark_ = in.newFed; total_ = 0; tries_ = seen_ ? 0 : tries_; }
    stalled_ += dt;
    total_ += dt;
    bool near = seen_ && tip(in) >= cfg.pathMm - cfg.nearMm;
    if (pulse(total_, near ? cfg.entryWaitS : cfg.waitS)) signal = true;
    // Біля шестерень кожна секунда це недоекструзія. Наскільки швидко реагувати, підказує
    // швидкість старої нитки: чекаємо час, за який принтер узяв би 5 мм.
    float wait = cfg.stallS;
    if (near && oldFlow_ > 0.01f) wait = fminf(cfg.stallS, fmaxf(1, 5 / oldFlow_) * (1 + 4 * tries_));
    if (stalled_ < wait || tries_ >= cfg.tries) return;
    stalled_ = 0;
    tries_++;
    if (near) { state = Swap::Nudge; target_ = in.newFed + cfg.nudgeMm; tipWas_ = tip(in); }
    else back(in);
  }
};
