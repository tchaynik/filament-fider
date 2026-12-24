// Розбір команд. Без Arduino, щоб перевірити на ПК. Виконує їх shell.h.
#pragma once
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "net.h"

namespace cli {
enum class Op : uint8_t { None, Bad, Help, Status, Watch, Plot, Feed, Auto, Stop, Get, Set, Defaults, Cal, Driver, Regs, RegRead, Load, Wifi, Json, Ping };

struct Request {
  Op op = Op::None;
  float a = 0, b = 0;           // feed: мм і мм/с; watch, plot: період, мс (0 = вимкнути)
  char what = 0;                // cal: n, 0, 1; json: 0 або 1; wifi: 0, 1, i(стан), a(точка), c(клієнт), r(стандартні)
  uint8_t reg = 0;
  const Field* field = nullptr;
  char text[16] = "";           // нове значення параметра
  char ssid[33] = "", pass[64] = "";
  const char* error = "";
};
const int LINE = 160;

// Регістри лише для читання. Струм і режим міняйте через set: там діють межі.
struct Reg { const char* name; uint8_t addr; };
inline const Reg REGS[] = {{"GCONF", 0x00}, {"GSTAT", 0x01}, {"IFCNT", 0x02}, {"IOIN", 0x06}, {"TSTEP", 0x12}, {"SG_RESULT", 0x41},
                           {"MSCNT", 0x6A}, {"CHOPCONF", 0x6C}, {"DRV_STATUS", 0x6F}, {"PWM_SCALE", 0x71}};

const char HELP[] =
    "Рух\n"
    "  feed ММ [ММ/С]     подати, від'ємне число відтягує (без каретки до 50 мм)\n"
    "  auto               подавати за кареткою, як після кнопки\n"
    "  stop               зупинити мотор (коротко: s)\n"
    "Стан\n"
    "  status             усе одразу\n"
    "  watch [МС|off]     рядок стану кожні МС, типово 200\n"
    "  plot [МС|off]      числа для Serial Plotter, типово 50\n"
    "Параметри\n"
    "  get [НАЗВА]        показати всі або один\n"
    "  set НАЗВА ЧИСЛО    змінити\n"
    "  defaults           початкові значення\n"
    "  cal zero|rear|front  магніт знято, каретка позаду, каретка попереду (коротко: n, 0, 1)\n"
    "Драйвер TMC2209\n"
    "  driver             налаштувати знову (коротко: d)\n"
    "  regs               усі регістри\n"
    "  reg НАЗВА          один регістр\n"
    "  load               навантаження зараз (спершу set stealth 1)\n"
    "Інше\n"
    "  json on|off        відповіді для програми, по одному JSON на рядок\n"
    "  help, ping\n"
    "Wi-Fi (назву чи пароль із пробілами беріть у лапки)\n"
    "  wifi               режим і адреса\n"
    "  wifi on|off        увімкнути або вимкнути\n"
    "  wifi ap НАЗВА ПАРОЛЬ        власна точка доступу\n"
    "  wifi client НАЗВА [ПАРОЛЬ]  під'єднатися до наявної мережі\n"
    "  wifi reset         стандартні назва й пароль\n";

inline bool number(const char* s, float& out) {
  char b[16];
  size_t n = strlen(s);
  if (!n || n >= sizeof b) return false;
  for (size_t i = 0; i <= n; i++) b[i] = s[i] == ',' ? '.' : s[i];
  char* end;
  out = strtof(b, &end);
  return !*end && isfinite(out);
}

inline bool same(const char* a, const char* b) {
  for (; *a && *b; a++, b++) if ((*a | 32) != (*b | 32)) return false;
  return *a == *b;
}

inline Request bad(const char* why) { Request r; r.op = Op::Bad; r.error = why; return r; }

inline Request parse(const char* line) {
  char buf[LINE];
  if (strlen(line) >= sizeof buf) return bad("задовгий рядок");
  const char* w[4] = {"", "", "", ""};
  int n = 0;
  char* o = buf;
  for (const char* p = line;;) {  // слова через пробіл; у лапках \" і \\ означають самі ці символи
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    if (n == 4) return bad("забагато слів");
    w[n++] = o;
    if (*p == '"') {
      for (p++; *p && *p != '"'; p++) {
        if (*p == '\\' && (p[1] == '"' || p[1] == '\\')) p++;
        *o++ = *p;
      }
      if (*p++ != '"') return bad("немає закритих лапок");
      if (*p && *p != ' ' && *p != '\t') return bad("після лапок потрібен пробіл");
    } else while (*p && *p != ' ' && *p != '\t') *o++ = *p++;
    *o++ = 0;
  }
  Request r;
  if (!n) return r;
  auto is = [&](const char* s) { return same(w[0], s); };
  auto simple = [&](Op op) { if (n > 1) return bad("ця команда без параметрів"); r.op = op; return r; };

  if (is("help") || is("?")) return simple(Op::Help);
  if (is("status")) return simple(Op::Status);
  if (is("stop") || is("s")) { r.op = Op::Stop; return r; }  // стоп спрацьовує навіть із зайвими словами
  if (is("auto")) return simple(Op::Auto);
  if (is("defaults")) return simple(Op::Defaults);
  if (is("driver") || is("d")) return simple(Op::Driver);
  if (is("regs")) return simple(Op::Regs);
  if (is("load")) return simple(Op::Load);
  if (is("ping")) return simple(Op::Ping);
  if (n == 1 && (is("n") || is("0") || is("1"))) { r.op = Op::Cal; r.what = w[0][0] | 32; if (!is("n")) r.what = w[0][0]; return r; }

  if (is("cal")) {
    r.op = Op::Cal;
    r.what = same(w[1], "zero") ? 'n' : same(w[1], "rear") ? '0' : same(w[1], "front") ? '1' : 0;
    return r.what && n == 2 ? r : bad("cal zero, cal rear або cal front");
  }
  if (is("watch") || is("plot")) {
    r.op = is("watch") ? Op::Watch : Op::Plot;
    r.a = is("watch") ? 200 : 50;
    if (n > 2) return bad("потрібне одне число або off");
    if (n == 2 && same(w[1], "off")) r.a = 0;
    else if (n == 2 && (!number(w[1], r.a) || r.a < 20 || r.a > 60000)) return bad("період від 20 до 60000 мс або off");
    return r;
  }
  if (is("feed")) {
    r.op = Op::Feed;
    r.b = 10;
    if (n < 2 || n > 3 || !number(w[1], r.a) || r.a == 0 || (n == 3 && (!number(w[2], r.b) || r.b <= 0))) return bad("feed ММ [ММ/С], наприклад feed 100 15");
    return r;
  }
  if (is("get") || is("set")) {
    r.op = is("get") ? Op::Get : Op::Set;
    if (r.op == Op::Get && n == 1) return r;
    for (const Field& f : FIELDS) if (same(f.key, w[1])) r.field = &f;
    if (!r.field) return bad("немає такого параметра, список: get");
    if (r.op == Op::Get) return n == 2 ? r : bad("get НАЗВА");
    float v;
    if (n != 3 || !number(w[2], v)) return bad("set НАЗВА ЧИСЛО");
    strcpy(r.text, w[2]);
    return r;
  }
  if (is("reg")) {
    r.op = Op::RegRead;
    for (const Reg& x : REGS) if (n == 2 && same(x.name, w[1])) { r.reg = x.addr; return r; }
    return bad("немає такого регістра, список: regs");
  }
  if (is("json")) {
    r.op = Op::Json;
    r.what = same(w[1], "on");
    return n == 2 && (r.what || same(w[1], "off")) ? r : bad("json on або json off");
  }
  if (is("wifi")) {
    r.op = Op::Wifi;
    if (n == 1) { r.what = 'i'; return r; }
    if (n == 2 && same(w[1], "on")) { r.what = 1; return r; }
    if (n == 2 && same(w[1], "off")) return r;
    if (n == 2 && same(w[1], "reset")) { r.what = 'r'; return r; }
    NetConfig t;
    const char* why = nullptr;
    if ((n == 4 && same(w[1], "ap")) || (n > 2 && same(w[1], "client"))) {
      r.what = w[1][0] | 32;
      why = setNet(t, r.what == 'c', w[2], w[3]);
      if (!why) { strcpy(r.ssid, w[2]); strcpy(r.pass, w[3]); }
    } else return bad("wifi [on|off|ap|client|reset], докладно: help");
    return why ? bad(why) : r;
  }
  return bad("невідома команда, список: help");
}

// Збирає рядок із символів. true, коли рядок готовий.
struct Line {
  char text[LINE] = "";
  int n = 0;
  bool over = false, ready = false;
  bool put(char c) {
    if (ready) { n = 0; over = ready = false; }
    if (c == '\n' || c == '\r') {
      if (!n && !over) return false;
      if (over) n = 0;             // задовгий рядок не виконуємо навіть частково
      text[n] = 0;
      if (over) strcpy(text, "задовго");
      return ready = true;
    }
    if (c == 8 || c == 127) { if (n) n--; }
    else if (n < (int)sizeof text - 1) text[n++] = c;
    else over = true;
    return false;
  }
};
}  // namespace cli
