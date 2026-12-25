#pragma once
#include <string>
struct FakeUpdate {
  std::string data;
  bool open = false, broken = false, done = false;
  bool begin() { data = ""; done = false; return open = true; }
  size_t write(uint8_t* d, size_t n) { data.append((char*)d, n); return n; }
  bool end(bool) { open = false; return done = !broken; }
  void abort() { open = false; }
};
inline FakeUpdate Update;
