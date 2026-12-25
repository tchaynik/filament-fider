#pragma once
#include "Arduino.h"
enum HTTPMethod { HTTP_GET, HTTP_POST };
struct WebServer {
  std::map<std::string, std::function<void()>> routes[2];
  std::map<std::string, std::string> args, in, out;
  std::string path, body;
  HTTPMethod how = HTTP_GET;
  int code = 0;
  std::string host = "podavach.local";
  std::function<void()> lost;
  WebServer(int) {}
  void on(const char* p, HTTPMethod m, std::function<void()> f) { routes[m][p] = f; }
  void onNotFound(std::function<void()> f) { lost = f; }
  void collectHeaders(const char**, int) {}
  void begin() {}
  void stop() {}
  void handleClient() {}
  HTTPMethod method() { return how; }
  String uri() { return path; }
  String hostHeader() { return host; }
  String header(const char* n) { return in[n]; }
  String arg(const char* n) { return args.count(n) ? args[n] : ""; }
  bool hasArg(const char* n) { return args.count(n); }
  void sendHeader(const String& n, const String& v) { out[n.s] = v.s; }
  void send(int c, const char* = "", const String& b = "") { code = c; body = b.s; }
  void send_P(int c, const char*, const char* d, size_t n) { code = c; body.assign(d, n); }
};
