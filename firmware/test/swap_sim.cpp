// Симуляція заміни котушки. Модель спрощена: нитка не стискається, каретка без маси.
// Вона перевіряє логіку станів, а не те, що механіка справді працює.
#include <cassert>
#include <cstdio>
#include <functional>
#include "../feeder_bench/swap.h"

struct World {
  Swapper s;
  // Відстані вздовж каналу від спільного датчика: шестерні подавача -103.5, датчик каналу -58.5
  float G = 1080;               // шестерні принтера, мм після спільного датчика
  bool spring = true;           // пружина відводить каретку назад
  bool haveNew = true, slips = false, oldSlips = false, sensorStuck = false, posOk = true;
  float blockY = 1e9f;          // зачеплення до каретки, у Y-з'єднувачі
  float blockTube = 1e9f;       // зачеплення після каретки, у фітингу чи трубці
  int clearsAfter = 0;          // скільки разів відтягнути, щоб звільнилось
  int gears = 0;                // 0: беруть одразу, 1: лише з дотиском, 2: не беруть
  std::function<float(float)> pull = [](float) { return 5.f; };

  float t = 0, p = 8, tail = -103.5 - 8 - 190, oldFed = 0, newFed = 0, tipF = -53.5, tipT = -53.5;
  bool grabbed = false;
  float gap = 0, starve = 0, pmin = 99, pmax = 0, tChase = -1, tMeet = -1, tDone = -1, tSignal = -1, moved = 0;
  int backs = 0;
  float over = 0;               // скільки нитки принтер вштовхнув понад хід каретки

  SwapIn in() const { return {tail + p < -58.5, haveNew && tipF >= -58.5, sensorStuck || (tail < G && tail + p < 0) || tipF >= 0, posOk, p / 16, oldFed, newFed}; }

  void step(float dt) {
    float v = pull(t);
    bool tailIn = tail < G;
    SwapIn in = this->in();
    Swap before = s.state;
    s.update(dt, in);
    if (s.state == Swap::Back && before != Swap::Back && --clearsAfter <= 0) blockY = blockTube = 1e9f;
    if (s.state == Swap::Back && before != Swap::Back) backs++;
    float a = s.oldSpeed * dt, b = s.newSpeed * dt, d = v * dt;
    oldFed += a; newFed += b;

    if (tail + p < -103.5) {                       // хвіст ще в шестернях старого каналу
      float np = p + (oldSlips ? 0 : a) - d;
      if (np < 0) { starve -= np; if (oldSlips) d += np; np = 0; }
      if (np > 16) { over += np - 16; np = 16; }
      tail += d; p = np;
    } else if (tailIn) { tail += d; if (spring && tipF <= 0) p = fmaxf(0, p - 50 * dt); }
    tailIn = tail < G;
    if (tail + p >= -103.5 && s.state >= Swap::Chase) {
      if (!tailIn && !grabbed) gap += fmaxf(d, 0);
      if (!slips) tipF += b;
      if (tipF > blockY) tipF = blockY;
      if (grabbed) {
        tipT += d;
        p = tipF - tipT;
        if (p < 0) { starve -= p; tipT += p; p = 0; }
        if (p > 16) { over += p - 16; tipF -= p - 16; p = 16; }
      } else {
        float lim = tailIn ? tail : G;
        if (blockTube < lim) lim = blockTube;
        float need = fmaxf(0, tipF - lim);
        p = spring ? need : (b < 0 ? fmaxf(need, p + b) : fmaxf(need, p));
        if (p < 0) p = 0;
        if (p > 16) { if (d < 0) over += p - 16; tipF -= p - 16; p = 16; }
        tipT = tipF - p;
        if (!tailIn && d > 0 && tipT >= G - 0.01f && gears < (p > 14 ? 2 : 1)) grabbed = true;
      }
      if (tChase < 0) { tChase = t; }
      if (tMeet < 0 && s.state == Swap::Press) { tMeet = t; moved = tail; }
      if (tMeet >= 0) { pmin = fminf(pmin, p); pmax = fmaxf(pmax, p); }
    }
    if (s.signal && tSignal < 0) tSignal = t;
    if (s.state == Swap::Done && tDone < 0) tDone = t;
    t += dt;
  }
  // Спершу звичайна подача старої нитки, відлік часу від миті, коли звільнився її вхідний датчик.
  void warm() {
    if (warmed) return;
    warmed = true;
    while (tail + p < -58.5) step(.002f);
    t = 0; tSignal = -1;
  }
  bool warmed = false;
  void run(float sec) { warm(); for (int i = 0, n = sec * 500; i < n; i++) step(.002f); }
  void show(const char* n) {
    printf("%-46s %-11s наздоганяє %5.1f с, стик на %6.1f мм, швидкість упору %4.1f, каретка %4.1f..%4.1f, розрив %5.1f, голод %4.1f, відтягувань %d, сигнал %s\n", n, name(s.state),
           tMeet < 0 ? -1 : tMeet - tChase, tMeet < 0 ? -1 : moved, s.touchSpeed, pmin, pmax, gap, starve, backs, tSignal < 0 ? "ні" : s.signal ? "так" : "був, знято");
  }
};

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  auto good = [](World& w, const char* n) { w.show(n); assert(w.s.state == Swap::Done && w.grabbed && w.gap < 1 && w.starve < 1 && w.backs <= 4); };
  auto flow = [](float v) { return [v](float) { return v; }; };
  char b[80];
  for (float mm3 : {0.5f, 5.f, 12.f, 32.f, 45.f}) {
    World w; float v = mm3 / 2.405f; w.pull = flow(v); w.run(1500 / v + 60);
    snprintf(b, 80, "друк %.1f мм³/с, нитка %.1f мм/с", mm3, v); good(w, b); assert(w.tSignal < 0);
  }
  { World w; w.pull = [](float t) { return fmodf(t, .5f) < .05f ? -20.f : fmodf(t, .5f) < .1f ? 20.f : 6.f; }; w.run(300); good(w, "ретракт 1 мм двічі на секунду"); }
  for (auto r : {std::pair<float, float>{.8f, 40}, {2, 30}, {5, 60}}) {
    World w; float T = r.first / r.second; w.pull = [=](float t) { float x = fmodf(t, .7f); return x < T ? -r.second : x > .3f && x < .3f + T ? r.second : 6.f; }; w.run(300);
    snprintf(b, 80, "ретракт %.1f мм, %.0f мм/с", r.first, r.second); good(w, b); assert(w.over < .5f); }
  // Вивантаження K1 посеред заміни: 30 мм назад по 3 мм/с і 50 мм по 33 мм/с, через 5 хв друк далі
  for (float at : {-300.f, 100.f, 300.f, 700.f, 1000.f, 1150.f}) {
    World w; float t0 = -1, pos0 = 0; bool chased = false; w.pull = [&](float t) {
      float where = w.grabbed ? 1080 + w.tipT - 1080 : w.tail; if (t0 < 0 && where > at) { t0 = t; pos0 = w.p; }
      float x = t0 < 0 ? -1 : t - t0; return x < 0 ? 5.f : x < 10 ? -3.f : x < 11.5f ? -33.3f : x < 300 ? 0.f : 5.f; };
    w.warmed = true; w.t = 0; for (int i = 0; i < 500 * 900; i++) { w.step(.002f); if (t0 >= 0 && w.t - t0 > 14 && w.t - t0 < 15 && w.s.state == Swap::Press) chased |= w.p > 4; }
    snprintf(b, 80, "вивантаження, хвіст на %.0f мм, понад хід %.1f", at, w.over); w.show(b); assert(w.s.state == Swap::Done && w.over < 1 && w.starve < 1); if (at > 50 && at < 1050) assert(chased); }
  { World w; w.pull = [](float t) { return fmodf(t, 2) < 1 ? 18.7f : 0.f; }; w.run(300); good(w, "ривки 0 / 45 мм³/с"); }
  { World w; w.pull = [&](float t) { return w.tail > 3 && w.tail < 3.5f && t < 300 ? 0.f : 5.f; }; w.run(700); good(w, "пауза, хвіст одразу за датчиком"); assert(w.tSignal < 0); }
  { World w; w.pull = [&](float t) { return w.tail > 500 && t < 1200 ? 0.f : 5.f; }; w.run(1700); good(w, "пауза 15 хв, хвіст посеред трубки"); assert(w.tSignal > 0 && !w.s.signal); }
  { World w; w.pull = [&](float t) { return w.tail > 1080 && t < 400 ? 0.f : 5.f; }; w.run(700); good(w, "пауза, кінчик на вході в екструдер"); }
  { World w; w.pull = flow(18.7f); w.blockY = -40; w.clearsAfter = 1; w.run(200); good(w, "зачеплення в Y, звільнилось з 1 спроби"); }
  { World w; w.pull = flow(18.7f); w.blockY = -40; w.clearsAfter = 3; w.run(200); good(w, "зачеплення в Y, звільнилось з 3 спроби"); }
  { World w; w.blockY = -40; w.clearsAfter = 99; w.run(200); w.show("застрягла в Y"); assert(w.s.state == Swap::NotReached && w.s.signal && w.tail < 950); }
  { World w; w.pull = flow(5); w.blockTube = 68; w.clearsAfter = 1; w.run(400); good(w, "зачеплення у фітингу каретки, повільний друк"); }
  { World w; w.pull = flow(18.7f); w.blockTube = 68; w.clearsAfter = 1; w.run(400); w.show("те саме за 45 мм³/с"); assert(w.s.state == Swap::Done); }
  { World w; w.gears = 1; w.run(400); w.show("екструдер бере лише з дотиском"); assert(w.gap < 15 && w.s.state == Swap::Done && w.tSignal < 0); }
  { World w; w.gears = 2; w.run(500); w.show("екструдер не бере нитку"); assert(w.s.state == Swap::Press && w.tSignal > 0); }
  { World w; w.slips = true; w.run(200); w.show("мотор ковзає по нитці"); assert(w.s.state == Swap::NotReached); }
  { World w; w.haveNew = false; w.run(400); w.show("другої котушки немає"); assert(w.s.state == Swap::WaitClear && w.s.signal && w.newFed == 0 && w.tSignal > 58.f / 5); }
  { World w; w.haveNew = false; w.pull = [&](float) { return w.tail > 100 && !w.haveNew ? 0.f : 5.f; }; w.run(100); w.haveNew = true; w.run(400); good(w, "другу котушку поставили на паузі"); }
  { World w; w.sensorStuck = true; w.run(700); w.show("спільний датчик не звільнився"); assert(w.newFed == 0 && w.s.signal); }
  { World w; w.pull = flow(18.7f); w.s.cfg.maxSpeed = 19.5f; w.run(300); w.show("45 мм³/с, а подача лише 19,5 мм/с"); assert(w.gap > 1 && w.s.late); }
  { World w; w.run(25); w.posOk = false; w.run(1); w.show("немає датчика каретки"); assert(w.s.state == Swap::NoSensor && w.s.signal); }
  { World w; w.spring = false; w.run(500); w.show("БЕЗ пружини каретки, найгірший випадок"); }
  // Друк закінчився, щойно хвіст пройшов вихідний датчик. Наступний друк за годину
  for (float before : {5.f, 18.7f}) for (float at : {0.f, .5f, 10.f, 30.f}) {
    World w; w.pull = [&w, before, at](float t) { return w.tail + w.p >= at && t < 3600 ? 0.f : before; };
    w.run(3590); assert(w.pmax < 14 && !w.s.signal && w.s.newSpeed < 0.01f); w.run(1700);
    snprintf(b, 80, "друк %.1f мм/с став за %.1f мм від датчика", before, at); good(w, b);
  }
  { World w; w.pull = [&w](float t) { static float back = 0; if ((back > 0 || w.tail + w.p > 2) && back < 15 && t < 3600) { back += .04f; return -20.f; } return back >= 15 && t < 3600 ? 0.f : 5.f; };
    w.run(3590); assert(w.newFed < 50 && w.tail + w.p < 0); w.run(1700); good(w, "кінець друку й ретракт 15 мм назад за датчик"); }
  // Живлення подавача вимкнули між друками. Лічильники втрачено, у флеші лише «нова рушила»
  for (float at : {-60.f, .5f, 30.f, 500.f, 1079.f}) {
    World w; bool started = false; w.pull = [&w, at](float t) { return w.tail + w.p >= at && t < 3600 ? 0.f : 5.f; };
    w.warm(); while (w.t < 3000) { w.step(.002f); started |= w.s.state >= Swap::Chase; }
    w.oldFed = w.newFed = 0; w.s = Swapper(); w.s.resume(started, w.in()); w.run(2300);
    snprintf(b, 80, "живлення вимкнено, хвіст на %.1f мм", at); w.show(b); assert(w.s.state == Swap::Done && w.grabbed && w.starve < 1 && w.gap < 40 && w.backs <= 10);
  }
  // Швидкість старої нитки виміряно, а потім друк різко змінився
  for (bool flowOn : {false, true}) for (auto c : {std::pair<float, float>{5, 5}, {18.7f, 18.7f}, {5, 18.7f}, {.2f, 18.7f}, {18.7f, .2f}, {18.7f, 0}}) {
    World w; w.s.cfg.useFlow = flowOn; w.pull = [&w, c](float t) { return w.tail + w.p < 0 ? c.first : t < 900 && c.second < 1 ? c.second : fmaxf(c.second, 5); };
    w.run(1400); snprintf(b, 80, "%s, було %.1f, стало %.1f", flowOn ? "з оцінкою" : "без оцінки", c.first, c.second); good(w, b);
    assert(!flowOn || w.moved < 250);
  }
  // Датчик каналу після екструдера: коли він звільнився, старий мотор гальмує й більше не вмикається
  for (float v : {1.f, 5.f, 18.7f}) { World w; w.pull = flow(v); w.warm(); float f = w.oldFed; w.run(1200 / v); assert(w.oldFed - f < 8 && w.tSignal < 0); }
  { // Мотор старої нитки ковзає, а нитка ще є: сигнал, і заміна не починається
    World w; w.pull = flow(5); w.oldSlips = true; for (int i = 0; i < 90000; i++) w.step(.002f);
    printf("стара нитка ковзає: %s, сигнал %s, нова подана на %.0f мм\n", name(w.s.state), w.tSignal >= 0 ? "так" : "ні", w.newFed); assert(w.tSignal >= 0 && w.newFed == 0); }
  { // Те саме за дуже повільного друку: сигнал є, але до 10 хв пізніше
    World w; w.pull = flow(.2f); w.oldSlips = true; w.warmed = true; w.run(1500);
    printf("повільна нитка ковзає: сигнал на %.0f с\n", w.tSignal); assert(w.tSignal >= 0 && w.newFed == 0); }
  { // Головне правило: доки датчик бачить стару нитку, нова не рухається
    World w; while (w.tail + w.p < 0) { assert(w.newFed == 0); w.step(.002f); } }
  puts("усе пройшло");
}
