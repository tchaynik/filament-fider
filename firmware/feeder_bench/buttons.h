// Кнопки A і B: кожна окремо або обидві разом. Без Arduino, щоб перевірити на ПК.
#pragma once

struct Buttons {
  static constexpr float WAIT_S = 0.2f;  // стільки чекаємо другу кнопку, щоб мотор не смикнувся
  bool a = false, b = false;             // одиночні натискання, уже з цією затримкою

  // Повертає true один раз, коли натиснули обидві. rawA і rawB уже без брязкоту.
  bool update(float dt, bool rawA, bool rawB) {
    bool both = rawA && rawB && !chord_ && !a && !b;
    if (both) chord_ = true;
    if (!rawA && !rawB) chord_ = false;
    one(dt, rawA, a, waitA_);
    one(dt, rawB, b, waitB_);
    return both;
  }

 private:
  bool chord_ = false;
  float waitA_ = 0, waitB_ = 0;

  void one(float dt, bool raw, bool& out, float& wait) {
    if (chord_) { out = false; wait = 0; return; }
    if (raw) { wait += dt; out = wait >= WAIT_S; return; }
    out = wait > 0 && wait < WAIT_S;  // короткий дотик: один такт після відпускання
    wait = 0;
  }
};
