#pragma once
struct FakeMdns { void begin(const char*) {} void end() {} };
inline FakeMdns MDNS;
