// Симуляція обох каналів разом: заправляння кнопками, кілька замін поспіль, вимкнення живлення.
// Модель спрощена так само, як у swap_sim.cpp. Вона перевіряє логіку, а не механіку.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include "../feeder_bench/notify.h"

struct World {
  Dual d;
  Watcher watcher;
  std::string told;  // усі сповіщення поспіль
  int notes = 0;
  // Нитка: кінчик і хвіст, мм від датчика C. Координата до каретки = після каретки + p.
  // Шестерні каналу -103.5, датчик каналу -58.5, шестерні принтера G.
  struct Fil { bool here = false; float tip = 0, len = 0; };
  static constexpr float G = 1080, GEAR = -103.5f, SENSE = -58.5f;
  Fil f[2];         // нитка в каналі, кінчик у координаті до каретки
  bool tail = false;  // попередня нитка ще в трубці
  float tailEnd = 0;  // її хвіст, координата після каретки
  int inTube = -1;  // чия нитка тягне каретку: 0, 1
  bool grabbed = false;
  float p = 0, fed[2] = {0, 0}, t = 0, gap = 0, starve = 0, over = 0, printed = 0;
  bool button[2] = {false, false};
  bool sawSignal = false, clash = false, noHall = false, noA = false, noB = false, noC = false;

  float end(int i) const { return f[i].tip - f[i].len; }  // до каретки
  bool sense(int i) const { return f[i].here && f[i].tip >= SENSE && end(i) < SENSE; }
  bool tailAt(float x) const { return tail && tailEnd + p < x; }
  bool common() const { return (f[0].here && f[0].tip >= 0 && end(0) < 0) || (f[1].here && f[1].tip >= 0 && end(1) < 0) || tailAt(0); }
  int tailCh = 0;
  DualIn in() const {
    return {{!noA && (sense(0) || (tailAt(SENSE) && tailCh == 0)), !noB && (sense(1) || (tailAt(SENSE) && tailCh == 1))}, common() && !noC, {button[0], button[1]}, !noHall, p / 16, {fed[0], fed[1]}};
  }
  void put(int ch, float len) { assert(!f[ch].here); f[ch] = {true, GEAR + 1, len}; }

  void step(float pull) {
    const float dt = .002f;
    d.update(dt, in());
    if (d.needWrite()) d.flash = d.saved().pack();
    sawSignal |= d.signal;
    char text[320];
    DualIn seen = in();
    if (watcher.update(dt, d, seen.common, seen.filament, text)) { told += text; told += "\n"; notes++; }
    float a = pull * dt;
    float s[2];
    for (int i = 0; i < 2; i++) { s[i] = d.motorOn(i) ? d.speed[i] * dt : 0; fed[i] += s[i]; }
    if (d.motorOn(0) && d.motorOn(1) && f[0].here && f[1].here && f[0].tip > -40 && f[1].tip > -40) clash = true;
    if (f[0].here && f[1].here && f[0].tip > -30 && f[1].tip > -30) clash = true;
    if (tail) {  // старою ниткою керує лише принтер
      tailEnd += a;
      if (tailEnd >= G) { tail = false; }
    }
    bool pushing = false;
    for (int i = 0; i < 2; i++) {
      if (!f[i].here) continue;
      bool held = end(i) < GEAR;  // шестерні ще тримають
      if (i != inTube) {
        if (held) f[i].tip += s[i];
        if (f[i].tip <= 1) continue;
        inTube = i;  // пройшла C, далі вона рухає каретку
        grabbed = false;
        s[i] = 0;
      }
      pushing = true;
      if (!held) {  // хвіст вийшов із шестерень: тепер це «стара» нитка
        tail = true; tailCh = i; tailEnd = end(i) - p;
        f[i].here = false; inTube = -1; grabbed = false;
        continue;
      }
      f[i].tip += s[i];
      if (grabbed) {
        printed += a;
        float x = tipT + a;
        p = f[i].tip - x;
        if (p < 0) { starve -= p; x += p; p = 0; }
        if (p > 16) { over += p - 16; f[i].tip -= p - 16; p = 16; }
        tipT = x;
      } else {
        float lim = tail ? tailEnd : G;
        if (!tail && wasTail) gap += a;
        p = fmaxf(0, f[i].tip - lim);
        if (p > 16) { f[i].tip -= p - 16; p = 16; }
        tipT = f[i].tip - p;
        if (!tail && a > 0 && tipT >= G - .01f) { grabbed = true; }
      }
    }
    if (!tail && grabbed) wasTail = true;
    if (!pushing) p = fmaxf(0, p - 50 * dt);
    t += dt;
  }
  float tipT = 0;
  bool wasTail = false;
  void run(float s, float pull = 0) { for (int i = 0, n = s * 500; i < n; i++) step(pull); }
  void press(int ch, float s) { button[ch] = true; run(s); button[ch] = false; run(.1f); }
  void first(int ch, float len) {  // перша котушка: тримають до принтера, потім A+B
    put(ch, len);
    press(ch, 60);
    assert(d.now.active == ch && !d.automatic() && p > 7);
    assert(!d.setAutomatic(true, in()));
    run(1);
    assert(d.ch[ch].state == State::Feed);
    sawSignal = false;  // порожня трубка в ручному режимі теж дає сигнал
  }
  void reload(int ch, float len) { put(ch, len); button[ch] = true; run(.1f); button[ch] = false; run(8); }
  void power() {  // вимкнули й увімкнули: лічильники з нуля, лишилось тільки збережене
    Saved s = Saved::unpack(d.flash);
    d = Dual();
    d.configure(Settings(), G);
    d.restore(s);
    fed[0] = fed[1] = 0;
  }
  World() { d.configure(Settings(), G); }
  void show(const char* n) { printf("%-44s %s, активний %c, розрив %.1f, голод %.1f, сигнал %s\n", n, d.automatic() ? "автоматика" : "ручний", "-AB"[d.now.active + 1], gap, starve, sawSignal ? "був" : "ні"); }
  void good(int ch) { assert(d.now.active == ch && d.now.phase == Phase::Own && d.automatic() && d.ch[ch].state == State::Feed && starve < 1 && gap < 1 && !clash); }
};

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  for (float v : {1.f, 5.f, 18.7f}) {  // чотири заміни поспіль, порожній канал щоразу заправляють знову
    World w; w.first(0, 2000);
    w.reload(1, 2500);
    assert(w.d.ch[1].state == State::Empty && w.f[1].tip > -54.5f && w.f[1].tip < -51.5f);
    for (int n = 0; n < 4; n++) {
      int now = n % 2;
      assert(w.d.now.active == now);
      for (int i = 0; i < 4e6 && w.d.now.active == now; i++) w.step(v);
      w.run(20, v); w.good(!now);
      w.put(now, 2500); w.button[now] = true; w.run(.1f, v); w.button[now] = false; w.run(8, v);
      w.good(!now);
      assert(w.d.ch[now].state == State::Empty && w.f[now].tip > -54.5f && w.f[now].tip < -51.5f);
    }
    char b[60]; snprintf(b, 60, "4 заміни, нитка %.1f мм/с", v); w.show(b); assert(!w.sawSignal && w.notes == 4 && w.told.find("друк іде з котушки B") < w.told.find("друк іде з котушки A"));
  }
  for (int again : {1, 0}) {  // другої котушки немає: сигнал, коли звільнився C, далі заправили B або знову A
    World w; w.first(0, 2000); w.sawSignal = false;
    while (w.f[0].here || w.common()) { w.step(5); assert(!w.sawSignal); }
    w.run(.3f, 5); assert(w.sawSignal && w.d.signal);
    w.reload(again, 2500); w.run(1); assert(w.d.now.phase == Phase::Moved && !w.d.signal);
    w.run(400, 5); w.show(again ? "без резерву, заправили B" : "без резерву, заправили знову A"); w.good(again);
    assert(w.told.find("резервної котушки немає") != std::string::npos && w.notes == (again ? 2 : 1));
  }
  { World w; w.put(0, 2000); w.put(1, 2000); w.button[0] = w.button[1] = true; w.run(30);  // обидві кнопки каналів тримають у порожній подавач
    w.button[0] = w.button[1] = false; w.run(1); w.show("заправляють обидва канали разом"); assert(!w.clash && w.d.now.active == 0 && w.f[1].tip < -46.5f); }
  { World w; w.first(0, 2000); w.reload(1, 2500);  // B у резерві: ні кнопка, ні команда її далі не ведуть
    float x = w.f[1].tip; w.press(1, 5); assert(w.f[1].tip == x && w.d.automatic()); assert(w.d.move(1, 50, 10, w.in())); w.good(0); }
  { World w; w.first(0, 2000);  // нитку витягли назад: це не кінець котушки, B не рушає
    w.reload(1, 2500); w.grabbed = false; float x = w.f[1].tip; while (w.f[0].tip > -100) { w.f[0].tip -= .05f; w.inTube = -1; w.p = 0; w.step(0); } w.f[0].here = false; w.run(20);
    w.show("нитку витягли назад"); assert(!w.d.automatic() && w.d.now.active == -1 && w.f[1].tip == x); }
  for (float at : {-80.f, -20.f, 5.f, 60.f, 400.f}) {  // A+B посеред заміни: мотори стоять, потім заміна триває
    World w; w.first(0, 2000); w.reload(1, 2500);
    while (!(w.tail && w.tailEnd > at)) w.step(5);
    w.d.setAutomatic(false, w.in()); float x = w.f[1].tip; w.run(30); assert(w.f[1].tip == x); w.sawSignal = false;
    assert(!w.d.setAutomatic(true, w.in())); w.run(350, 5); char b[60]; snprintf(b, 60, "пауза A+B, хвіст на %.0f мм", at); w.show(b); w.good(1); assert(!w.sawSignal); }
  { World w; w.first(0, 2000); w.reload(1, 2500); while (!(w.tail && w.tailEnd > 60)) w.step(5); w.d.stop(); float x = w.f[1].tip; w.run(30); assert(w.f[1].tip == x && !w.d.automatic()); }
  { World w; w.first(0, 2000); w.run(5, 5);  // драйвер зник (вимкнули 24 В), потім повернувся
    w.d.ready[0] = false; w.run(1, 0); assert(w.d.speed[0] == 0 && !w.d.motorOn(0) && !w.sawSignal); w.run(5, 0); assert(w.d.signal && w.notes == 1 && w.told.find("Драйвер мотора A") == 0);
    w.d.ready[0] = true; w.run(20, 5); w.show("драйвер зник і повернувся"); w.good(0); assert(!w.d.signal); }
  { World w; w.first(0, 2000); w.d.ready[0] = false; w.power(); w.d.ready[0] = false; w.run(5); assert(!w.d.automatic() && w.d.waiting() && w.d.saved().automatic);  // 24 В пізніше за USB
    w.d.ready[0] = true; w.run(5, 5); w.show("24 В увімкнули пізніше"); w.good(0); }
  { World w; w.first(0, 2000); w.run(5, 5); w.noHall = true; w.step(5); w.noHall = false; w.run(5, 5); w.good(0);  // каретка: один збій і справжній обрив
    w.noHall = true; w.run(1); assert(w.d.speed[0] == 0 && w.d.signal && w.d.swap.fault()); w.run(3); assert(w.notes == 1 && w.told.find("каретку не видно") != std::string::npos);
    w.noHall = false; w.d.setAutomatic(false, w.in()); w.run(.1f); assert(!w.d.setAutomatic(true, w.in())); w.run(5, 5); w.good(0); }
  { World w; w.first(0, 2000); w.reload(1, 2500); w.noC = true; w.run(5, 5); assert(w.d.ch[0].state == State::Feed);  // датчик C від'єднався: B не рушає, принтеру сигнал
    float x = w.f[1].tip; while (w.f[0].here) w.step(5); w.run(14, 5); w.show("датчик C від'єднано"); assert(w.notes == 1 && w.told.find("датчик C") != std::string::npos); assert(!w.d.automatic() && w.f[1].tip == x && w.d.signal); }
  { World w; w.d.ready[0] = w.d.ready[1] = false; w.noHall = true; w.button[0] = true; w.run(5); assert(!w.d.motorOn(0) && w.d.setAutomatic(true, w.in())); }  // гола плата
  { World w; w.noA = w.noB = w.noC = true;  // жодного кінцевика: мотор веде лише кнопка, автоматика не вмикається
    w.put(0, 2000); w.button[0] = true; w.run(20); assert(w.d.speed[0] > 0 && w.fed[0] > 250); w.button[0] = false; w.run(.1f); assert(w.d.speed[0] == 0 && w.d.ch[0].state == State::Empty);
    float x = w.fed[0]; w.run(30); assert(w.fed[0] == x && w.d.setAutomatic(true, w.in()) && w.d.signal); w.show("жодного кінцевика"); }
  // живлення вимикають у випадкові моменти, принтер тим часом стоїть
  srand(1); int cuts = 0; float worst = 0;
  for (int k = 0; k < 25; k++) {
    World w; w.first(0, 1500 + rand() % 500); w.reload(1, 5000);
    int left = 5;
    float next = 20 + rand() % 200;
    for (int i = 0; i < 500 * 1000 && (w.d.now.active == 0 || w.d.now.phase != Phase::Own || i < 500 * 600); i++) {
      if (left && (next -= .002f) < 0) {
        left--; w.power(); w.run(1.2f); next = 5 + rand() % 150; cuts++; }
      w.step(5);
    }
    if (!(w.d.now.active == 1 && w.d.automatic() && w.starve < 1 && w.gap < 40 && !w.clash)) { printf("%d: %s\n", k, name(w.d.swap.state)); w.show("вимкнення живлення"); return 1; }
    worst = fmaxf(worst, w.gap);
  }
  printf("вимкнень живлення %d, найбільший розрив %.1f мм\n", cuts, worst);
  { Saved s; for (int v = 0; v < 256; v++) { s = Saved::unpack(v); assert(s.active >= -1 && s.active <= 1); } s.automatic = true; s.active = 1; s.phase = Phase::Moved; s.next = 0; Saved r = Saved::unpack(s.pack()); assert(r.automatic && r.active == 1 && r.phase == Phase::Moved && r.next == 0); }
  puts("усе пройшло");
}
