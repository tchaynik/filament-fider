// Рівно стільки Arduino, скільки треба, щоб виконати web.h на ПК.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <string>

struct String {
  std::string s;
  String(const char* c = "") : s(c) {}
  String(const std::string& c) : s(c) {}
  size_t length() const { return s.size(); }
  const char* c_str() const { return s.c_str(); }
  int indexOf(const char* x) const { auto i = s.find(x); return i == std::string::npos ? -1 : int(i); }
  String substring(size_t a, size_t b) const { return a >= s.size() ? String("") : String(s.substr(a, b - a)); }
  void replace(const char* a, const char* b) { for (size_t i = 0, n = strlen(a); (i = s.find(a, i)) != std::string::npos; i += strlen(b)) s.replace(i, n, b); }
  void trim() { while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back(); }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(char c) { s += c; return *this; }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator!=(const String& o) const { return s != o.s; }
};
inline String operator+(const String& a, const String& b) { return String(a.s + b.s); }

inline uint32_t fakeMs = 1000;
inline std::function<void()> mainLoop = [] {};  // крутиться, поки задача web чекає
inline uint32_t millis() { return fakeMs; }
inline void vTaskDelay(int ms) { fakeMs += ms ? ms : 1; mainLoop(); }
inline int pdMS_TO_TICKS(int ms) { return ms; }

// Замок лише перевіряє, що його не беруть двічі.
typedef bool* SemaphoreHandle_t;
const uint32_t portMAX_DELAY = ~0u;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new bool(false); }
inline void xSemaphoreTake(SemaphoreHandle_t h, uint32_t) { if (*h) { puts("подвійний lock"); _Exit(1); } *h = true; }
inline void xSemaphoreGive(SemaphoreHandle_t h) { *h = false; }
struct FakeQueue { size_t max, size; std::deque<std::string> list; };
typedef FakeQueue* QueueHandle_t;
inline QueueHandle_t xQueueCreate(size_t n, size_t size) { return new FakeQueue{n, size, {}}; }
inline bool xQueueSend(QueueHandle_t q, const void* p, int) { if (q->list.size() == q->max) return false; q->list.emplace_back((const char*)p, q->size); return true; }
inline bool xQueueReceive(QueueHandle_t q, void* p, int) { if (q->list.empty()) return false; memcpy(p, q->list[0].data(), q->size); q->list.pop_front(); return true; }
inline void xTaskCreatePinnedToCore(void (*)(void*), const char*, int, void*, int, void*, int) {}

inline void esp_fill_random(void* p, size_t n) {
  static uint32_t x = 1;
  for (size_t i = 0; i < n; i++) ((uint8_t*)p)[i] = (x = x * 1103515245 + 12345) >> 16;
}
// strlcpy є не всюди: у Windows немає, у Linux лише з glibc 2.38.
#if defined(_WIN32)
#define FAKE_STRLCPY
#elif defined(__GLIBC__)
#if !__GLIBC_PREREQ(2, 38)
#define FAKE_STRLCPY
#endif
#endif
#ifdef FAKE_STRLCPY
inline void strlcpy(char* d, const char* s, size_t n) { snprintf(d, n, "%s", s); }
#endif
