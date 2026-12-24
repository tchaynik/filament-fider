// Не справжній хеш: лише щоб різні паролі та солі давали різне.
#pragma once
#include "Arduino.h"
struct PBKDF2_HMACBuilder {
  std::string p, s;
  PBKDF2_HMACBuilder(void*) {}
  void setPassword(const uint8_t* d, size_t n) { p.assign((const char*)d, n); }
  void setSalt(const uint8_t* d, size_t n) { s.assign((const char*)d, n); }
  void setIterations(int) {}
  void calculate() {}
  void getBytes(uint8_t* o) { for (int i = 0; i < 32; i++) o[i] = std::hash<std::string>()(s + p + char(i)) >> 8; }
};
