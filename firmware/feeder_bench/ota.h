// Оновлення прошивки через мережу: чи це наш файл і чи прижилась нова версія. Без Arduino, щоб перевірити на ПК.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef FW_VERSION
#define FW_VERSION "dev"  // справжню підставляє tools/version.py: дата й номер коміту
#endif

struct FirmwareInfo {
  const char* version = FW_VERSION;
  const char* slot = "";  // у якій із двох копій працюємо
  bool trial = false;     // щойно оновлено, плата ще перевіряє нову версію
  bool rolled = false;    // остання нова версія не запустилась, повернулась попередня
};

// Дивиться на файл під час завантаження. Цілість файлу перевіряє ще й сама плата за контрольною сумою.
class FirmwareCheck {
 public:
  void add(const uint8_t* d, size_t n) {
    static const char MARK[] = "@filament-fider:firmware";  // цей рядок є в кожній нашій прошивці
    for (size_t i = 0; i < n; i++, at_++) {
      if (at_ < sizeof head_) head_[at_] = d[i];
      if (found_ == sizeof MARK - 1) continue;
      if (d[i] == (uint8_t)MARK[found_]) found_++;
      else found_ = d[i] == (uint8_t)MARK[0];  // @ у рядку лише на початку
      ours_ = found_ == sizeof MARK - 1;
    }
  }
  // Перші байти: образ для ESP32-S3, і саме програма, а не завантажувач чи файл для всієї пам'яті.
  bool wrongStart() const {
    static const uint8_t APP[4] = {0x32, 0x54, 0xCD, 0xAB};
    return at_ >= sizeof head_ && (head_[0] != 0xE9 || head_[12] != 9 || head_[13] != 0 || memcmp(head_ + 32, APP, 4));
  }
  bool good() const { return at_ >= sizeof head_ && !wrongStart() && ours_; }

 private:
  uint8_t head_[36] = {};
  size_t at_ = 0, found_ = 0;
  bool ours_ = false;
};

// Перші хвилини нової версії. Якщо плата перезавантажиться раніше, ніж Accept, запуститься попередня.
class Trial {
 public:
  enum Result { Wait, Accept, Reject };
  static const uint32_t MIN_MS = 30000, MAX_MS = 180000;
  Result update(uint32_t ms, bool radio) {
    seen_ |= radio;
    if (seen_ && ms >= MIN_MS) return Accept;
    return ms >= MAX_MS ? Reject : Wait;
  }

 private:
  bool seen_ = false;  // Wi-Fi хоч раз запрацював, тож наступне оновлення теж можливе
};
