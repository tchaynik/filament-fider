#pragma once
#include "Arduino.h"
struct IPAddress {
  IPAddress(int = 0, int = 0, int = 0, int = 0) {}
  bool operator==(const IPAddress&) const { return true; }
  String toString() const { return ""; }
};
enum { WIFI_OFF, WIFI_AP, WIFI_STA, WL_CONNECTED };
struct FakeWiFi {
  void disconnect(bool) {}
  void softAPdisconnect(bool) {}
  void persistent(bool) {}
  void mode(int) {}
  void setHostname(const char*) {}
  void begin(const char*, const char*) {}
  bool softAP(const char*, const char*) { return true; }
  int softAPgetStationNum() { return 0; }
  int status() { return WIFI_OFF; }
  IPAddress localIP() { return {}; }
  IPAddress softAPIP() { return {}; }
};
inline FakeWiFi WiFi;
inline void configTime(long, int, const char*) {}
