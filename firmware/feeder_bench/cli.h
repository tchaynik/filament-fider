// Розбір команд. Без Arduino, щоб перевірити на ПК. Виконує їх shell.h.
#pragma once
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "net.h"
#include "users.h"

namespace cli {
enum class Op : uint8_t { None, Bad, Help, Status, Watch, Plot, Feed, Auto, Stop, Get, Set, Defaults, Cal, Driver, Regs, RegRead, Load, Wifi, Json, Ping, Jog, User, Telegram };

struct Request {
  Op op = Op::None;
  float a = 0, b = 0;           // feed: мм і мм/с; watch, plot: період, мс (0 = вимкнути)
  char what = 0;                // cal: n, 0, 1; json: 0 або 1; wifi: 0, 1, i(стан), a(точка), c(клієнт), n(ім'я в адресі), r(стандартні);
                                // tg: i(стан), t(токен), l(під'єднати чат), p(пробне), 0(вимкнути);
                                // user: i(перелік), a(додати), p(пароль), l(роль), d(видалити), 1 і 0(увімкнути, вимкнути), n(нове ім'я)
  uint8_t reg = 0;
  uint8_t ch = 0;               // канал: 0 = A, 1 = B
  const Field* field = nullptr;
  char text[16] = "";           // нове значення параметра
  char ssid[33] = "", pass[64] = "";  // пароль мережі або користувача
  char user[17] = "", name[17] = "";
  Role role = Role::None;
  const char* error = "";
};
const int LINE = 160;

// Найменша роль, якій дозволено команду. Через USB роль завжди Admin.
inline Role need(Op op) {
  switch (op) {
    case Op::None: case Op::Bad: case Op::Help: case Op::Ping: case Op::Json: case Op::Status: case Op::Watch: case Op::Plot: return Role::Viewer;
    case Op::Jog: case Op::Auto: case Op::Stop: return Role::Operator;
    case Op::Wifi: case Op::User: case Op::Telegram: return Role::Admin;
    default: return Role::Expert;
  }
}

// Регістри лише для читання. Струм і режим міняйте через set: там діють межі.
struct Reg { const char* name; uint8_t addr; };
inline const Reg REGS[] = {{"GCONF", 0x00}, {"GSTAT", 0x01}, {"IFCNT", 0x02}, {"IOIN", 0x06}, {"TSTEP", 0x12}, {"SG_RESULT", 0x41},
                           {"MSCNT", 0x6A}, {"CHOPCONF", 0x6C}, {"DRV_STATUS", 0x6F}, {"PWM_SCALE", 0x71}};

const char HELP[] =
    "Рух. Перед feed, jog, driver, regs, reg і load можна вказати канал: a або b, без нього a\n"
    "  [a|b] feed ММ [ММ/С]  подати, від'ємне число відтягує (без каретки до 50 мм)\n"
    "  auto on|off        автоматика або ручний режим, як кнопки A і B разом\n"
    "  [a|b] jog          протягнути трохи нитки, до 20 мм\n"
    "  stop               зупинити мотори і вимкнути автоматику (коротко: s)\n"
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
    "  wifi name ІМ'Я              адреса http://ІМ'Я.local\n"
    "  wifi reset         стандартні назва, пароль та ім'я в адресі\n"
    "Сповіщення в Telegram\n"
    "  tg                 стан\n"
    "  tg token ТОКЕН     бот від @BotFather, далі tg link\n"
    "  tg link [ІМ'Я]     код, щоб користувач під'єднав свій Telegram, без імені ваш\n"
    "  tg test            пробне повідомлення\n"
    "  tg off             забути бота й чати\n"
    "Користувачі для входу через Wi-Fi, ролі viewer, operator, expert, admin\n"
    "  user               перелік\n"
    "  user add ІМ'Я ПАРОЛЬ РОЛЬ\n"
    "  user pass ІМ'Я ПАРОЛЬ, user role ІМ'Я РОЛЬ, user name ІМ'Я НОВЕ\n"
    "  user on|off|del ІМ'Я\n";

// Дія над користувачем словами, для журналу. what як у Request.
inline void userText(char* t, size_t n, char what, const char* user, Role role, const char* to) {
  switch (what) {
    case 'a': snprintf(t, n, "Додати користувача %s, роль %s", user, ROLE_NAMES[(int)role]); break;
    case 'p': snprintf(t, n, "Змінити пароль користувача %s", user); break;
    case 'l': snprintf(t, n, "Змінити роль %s на %s", user, ROLE_NAMES[(int)role]); break;
    case 'n': snprintf(t, n, "Перейменувати %s на %s", user, to); break;
    case 'd': snprintf(t, n, "Видалити користувача %s", user); break;
    default: snprintf(t, n, "%s користувача %s", what == '1' ? "Увімкнути" : "Вимкнути", user);
  }
}

// Команда словами, для журналу. false: вона нічого не змінює, записувати не треба.
inline bool actionText(const Request& r, char* t, size_t n) {
  char ch = 'A' + r.ch;
  switch (r.op) {
    case Op::Feed: snprintf(t, n, "Подати %g мм, котушка %c", r.a, ch); return true;
    case Op::Jog: snprintf(t, n, "Протягнути нитку %c", ch); return true;
    case Op::Auto: snprintf(t, n, "%s автоматику", r.what ? "Увімкнути" : "Вимкнути"); return true;
    case Op::Stop: snprintf(t, n, "Зупинити мотори"); return true;
    case Op::Set: snprintf(t, n, "Параметр %s: %s", r.field->key, r.text); return true;
    case Op::Defaults: snprintf(t, n, "Повернути початкові параметри"); return true;
    case Op::Cal: snprintf(t, n, "Калібрування каретки: %s", r.what == 'n' ? "магніт забрано" : r.what == '0' ? "біля котушок" : "біля принтера"); return true;
    case Op::Driver: snprintf(t, n, "Налаштувати драйвер %c знову", ch); return true;
    case Op::Wifi:
      if (r.what == 'i') return false;
      if (r.what < 2) snprintf(t, n, "%s Wi-Fi", r.what ? "Увімкнути" : "Вимкнути");
      else if (r.what == 'r') snprintf(t, n, "Повернути стандартну мережу Wi-Fi");
      else if (r.what == 'n') snprintf(t, n, "Адреса подавача: %s.local", r.ssid);
      else snprintf(t, n, "Wi-Fi: %s %s", r.what == 'c' ? "домашня мережа" : "власна мережа", r.ssid);
      return true;
    case Op::User: if (r.what == 'i') return false; userText(t, n, r.what, r.user, r.role, r.name); return true;
    case Op::Telegram:
      if (r.what == 'i') return false;
      if (r.what == 'l') snprintf(t, n, "Код Telegram для %s", r.user);
      else snprintf(t, n, "Telegram: %s", r.what == 't' ? "новий бот" : r.what == 'p' ? "пробне повідомлення" : "вимкнути бота");
      return true;
    default: return false;
  }
}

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

inline Request parseOne(const char* line) {
  char buf[LINE];
  if (strlen(line) >= sizeof buf) return bad("задовгий рядок");
  const char* w[5] = {"", "", "", "", ""};
  int n = 0;
  char* o = buf;
  for (const char* p = line;;) {  // слова через пробіл; у лапках \" і \\ означають самі ці символи
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    if (n == 5) return bad("забагато слів");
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
  if (is("auto")) {
    r.op = Op::Auto;
    r.what = !same(w[1], "off");
    return n == 1 || (n == 2 && (!r.what || same(w[1], "on"))) ? r : bad("auto on або auto off");
  }
  if (is("defaults")) return simple(Op::Defaults);
  if (is("driver") || is("d")) return simple(Op::Driver);
  if (is("regs")) return simple(Op::Regs);
  if (is("load")) return simple(Op::Load);
  if (is("jog")) return simple(Op::Jog);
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
    } else if (n == 3 && same(w[1], "name")) {
      r.what = 'n';
      why = setHost(t, w[2]);
      if (!why) strcpy(r.ssid, t.host);
    } else return bad("wifi [on|off|ap|client|name|reset], докладно: help");
    return why ? bad(why) : r;
  }
  if (is("tg")) {
    r.op = Op::Telegram;
    r.what = n == 1 ? 'i' : n == 3 && same(w[1], "token") ? 't' : n == 3 && same(w[1], "link") ? 'l' : n != 2 ? 0 : same(w[1], "link") ? 'l' : same(w[1], "test") ? 'p' : same(w[1], "off") ? '0' : 0;
    if (!r.what) return bad("tg [token|link|test|off], докладно: help");
    if (r.what == 'l' && n == 3) {
      if (const char* e = badName(w[2])) return bad(e);
      strcpy(r.user, w[2]);
    }
    if (r.what == 't') {
      if (strlen(w[2]) >= sizeof r.pass) return bad("задовгий токен");
      strcpy(r.pass, w[2]);
    }
    return r;
  }
  if (is("user")) {
    r.op = Op::User;
    if (n == 1) { r.what = 'i'; return r; }
    const char* pass = nullptr;
    const char* role = nullptr;
    if (n == 5 && same(w[1], "add")) { r.what = 'a'; pass = w[3]; role = w[4]; }
    else if (n == 4 && same(w[1], "pass")) { r.what = 'p'; pass = w[3]; }
    else if (n == 4 && same(w[1], "role")) { r.what = 'l'; role = w[3]; }
    else if (n == 4 && same(w[1], "name")) r.what = 'n';
    else if (n == 3 && same(w[1], "del")) r.what = 'd';
    else if (n == 3 && same(w[1], "on")) r.what = '1';
    else if (n == 3 && same(w[1], "off")) r.what = '0';
    else return bad("user [add|pass|role|name|on|off|del], докладно: help");
    if (const char* e = badName(w[2])) return bad(e);
    if (pass && badPassword(pass)) return bad(badPassword(pass));
    if (role && (r.role = roleOf(role)) == Role::None) return bad("роль: viewer, operator, expert або admin");
    strcpy(r.user, w[2]);
    if (r.what == 'n') {
      if (const char* e = badName(w[3])) return bad(e);
      strcpy(r.name, w[3]);
    }
    if (pass) strcpy(r.pass, pass);
    return r;
  }
  return bad("невідома команда, список: help");
}

// Те саме з каналом попереду: «b feed 100».
inline Request parse(const char* line) {
  while (*line == ' ' || *line == '\t') line++;
  int c = (line[0] | 32) - 'a';
  if ((c != 0 && c != 1) || (line[1] != ' ' && line[1] != '\t')) return parseOne(line);
  Request r = parseOne(line + 1);
  switch (r.op) {
    case Op::Bad: return r;
    case Op::Feed: case Op::Jog: case Op::Driver: case Op::Regs: case Op::RegRead: case Op::Load: r.ch = c; return r;
    default: return bad("канал вказують лише для feed, jog, driver, regs, reg і load");
  }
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
