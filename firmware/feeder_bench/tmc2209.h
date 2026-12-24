// Мінімальний обмін із TMC2209 через одну лінію PDN_UART. Без бібліотек.
#pragma once
#include <math.h>
#include <stdint.h>

namespace tmc {
const int MICROSTEPS = 8;  // відповідає CHOPCONF нижче
enum : uint8_t { GCONF = 0x00, GSTAT = 0x01, IFCNT = 0x02, IHOLD_IRUN = 0x10, SG_RESULT = 0x41, CHOPCONF = 0x6C, DRV_STATUS = 0x6F };

inline uint8_t crc(const uint8_t* d, int n) {
  uint8_t c = 0;
  for (int i = 0; i < n; i++) {
    uint8_t b = d[i];
    for (int j = 0; j < 8; j++, b >>= 1) c = ((c >> 7) ^ (b & 1)) ? (c << 1) ^ 0x07 : c << 1;
  }
  return c;
}

// Струм (А, діюче значення) у код 0..31 для чутливого діапазону (vsense = 1).
inline uint8_t currentCode(float amps, float rSense) {
  int c = (int)lroundf(32 * 1.41421f * amps * (rSense + 0.02f) / 0.18f) - 1;
  return c < 0 ? 0 : c > 31 ? 31 : c;
}

template <class Port>
void write(Port& p, uint8_t addr, uint8_t reg, uint32_t v) {
  uint8_t d[8] = {0x05, addr, uint8_t(reg | 0x80), uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), 0};
  d[7] = crc(d, 7);
  p.write(d, 8);
  p.flush();
}

// Лінія спільна, тому спершу приходить відлуння власного запиту.
template <class Port, class Clock>
bool read(Port& p, Clock ms, uint8_t addr, uint8_t reg, uint32_t& v) {
  while (p.available()) p.read();
  uint8_t q[4] = {0x05, addr, reg, 0};
  q[3] = crc(q, 3);
  p.write(q, 4);
  p.flush();
  uint8_t w[8] = {0};
  for (uint32_t t = ms(); ms() - t < 20;) {
    if (!p.available()) continue;
    for (int i = 0; i < 7; i++) w[i] = w[i + 1];
    w[7] = (uint8_t)p.read();
    if (w[0] == 0x05 && w[1] == 0xFF && w[2] == reg && w[7] == crc(w, 7)) {
      v = uint32_t(w[3]) << 24 | uint32_t(w[4]) << 16 | uint32_t(w[5]) << 8 | w[6];
      return true;
    }
  }
  return false;
}

// Мотор екструдера K1 на 40 мм/с робить майже 6 об/с, тому 8 мікрокроків (драйвер сам згладжує
// їх до 256) і режим SpreadCycle, як у прошивці K1. StealthChop потрібен, щоб міряти навантаження. true, якщо драйвер прийняв усі записи.
template <class Port, class Clock>
bool begin(Port& p, Clock ms, uint8_t addr, float runA, float holdA, float rSense, bool stealth = false) {
  uint32_t before, after;
  if (!read(p, ms, addr, IFCNT, before)) return false;
  write(p, addr, GCONF, stealth ? 0x000001C0 : 0x000001C4);
  write(p, addr, GSTAT, 0x7);
  write(p, addr, IHOLD_IRUN, uint32_t(6) << 16 | uint32_t(currentCode(runA, rSense)) << 8 | currentCode(holdA, rSense));
  write(p, addr, CHOPCONF, 0x15030053);
  return read(p, ms, addr, IFCNT, after) && uint8_t(after - before) == 4;
}

// Перша проблема з DRV_STATUS словами або порожній рядок.
inline const char* trouble(uint32_t s) {
  if (s & 1 << 1) return "перегрів, драйвер вимкнув мотор";
  if (s & 1 << 0) return "драйвер гарячий";
  if (s & 0x3C) return "коротке замикання обмотки";
  return "";
}
}  // namespace tmc
