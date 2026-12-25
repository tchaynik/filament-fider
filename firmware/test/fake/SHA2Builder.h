#pragma once
#include <cstdint>
#include <cstring>
struct SHA256Builder {  // не криптографія, лише різні числа для різних рядків
  uint64_t h = 0;
  void begin() { h = 14695981039346656037ull; }
  void add(const uint8_t* d, size_t n) { while (n--) h = (h ^ *d++) * 1099511628211ull; }
  void calculate() {}
  void getBytes(uint8_t* out) { for (int i = 0; i < 4; i++) memcpy(out + 8 * i, &h, 8); }
};
