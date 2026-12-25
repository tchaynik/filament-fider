// Виконує команди й надсилає телеметрію. Не знає, звідки команда прийшла: зараз це USB, згодом HTTP.
// Кожен канал зв'язку створює свій Shell. Без Arduino: залізо ховається за Board,
// тож ту саму програму запускає емулятор test/emulator.cpp.
//
// Звичайний режим: текст, у кінці кожної відповіді рядок OK або ERR: причина.
// Після «json on»: один JSON на рядок. Відповідь має type=reply, ok і, якщо невдача, error.
// Телеметрія має type=state, події type=event. Перед командою можна поставити «#12 », тоді у відповіді буде id 12.
#pragma once
#include <stdarg.h>
#include <stdio.h>
#include "cli.h"

struct Snapshot {
  float pos, speed, fed, hallRear, hallFront;
  bool posOk, filament, driver, button;
  Wifi wifi;
  bool common;  // спільний датчик бачить нитку
};

struct WifiInfo { Wifi mode; const char *ssid, *address; bool client; };

template <class Board>
class Shell {
 public:
  static const uint32_t PING_MS = 2000;  // у режимі json ручна подача зупиняється, якщо стільки немає жодного рядка

  Shell(Board& b, Feeder& f, Config& c) : b_(b), f_(f), c_(c) {}

  void setJson() { json_ = true; }
  // Хто надіслав наступний рядок. Через USB ім'я порожнє.
  Role role = Role::Admin;
  char who[17] = "";

  void put(char c) {
    if (!line_.put(c)) return;
    heard_ = b_.ms();
    if (line_.over) { id_ = -1; cmd_ = "?"; reply("задовгий рядок"); return; }
    run(line_.text);
  }

  // Викликати щоциклу.
  void tick() {
    uint32_t now = b_.ms();
    bool lost = !b_.linked() || ((json_ || !b_.streams()) && now - heard_ > PING_MS);
    if (f_.state == State::Manual && mine_ && lost) {
      f_.stop();
      event("link_lost", "зв'язок зник, ручну подачу зупинено");
    }
    if (f_.state != State::Manual) mine_ = false;
    if (f_.state != last_) { last_ = f_.state; event("state", name(last_)); }
    if (f_.automatic != auto_) { auto_ = f_.automatic; event("mode", auto_ ? "автоматика" : "ручний режим"); }
    if (f_.moveEnd != end_) {
      end_ = f_.moveEnd;
      if (end_ != MoveEnd::None && end_ != MoveEnd::Running) event(end_ == MoveEnd::Ok ? "move_ok" : "move_stopped", text(end_));
    }
    if (period_ && now - sent_ >= period_ && b_.room() > 400) { sent_ = now; telemetry(); }
  }

  void event(const char* what, const char* detail) {
    if (json_) out("{\"type\":\"event\",\"ms\":%lu,\"event\":\"%s\",\"detail\":\"%s\"}\n", (unsigned long)b_.ms(), what, detail);
    else if (!plot_) out("* %s: %s\n", what, detail);
  }

 private:
  Board& b_;
  Feeder& f_;
  Config& c_;
  cli::Line line_;
  State last_ = State::Empty;
  bool auto_ = false;
  MoveEnd end_ = MoveEnd::None;
  bool json_ = false, plot_ = false, mine_ = false;
  uint32_t period_ = 0, sent_ = 0, heard_ = 0;
  long id_ = -1;
  const char* cmd_ = "";
  char word_[12] = "";

  void out(const char* f, ...) __attribute__((format(printf, 2, 3))) {
    char s[512];
    va_list a;
    va_start(a, f);
    vsnprintf(s, sizeof s, f, a);
    va_end(a);
    b_.write(s);
  }

  // Початок і кінець відповіді. У JSON дані йдуть між ними як "data":{...}
  void open() {
    if (!json_) return;
    out("{\"type\":\"reply\",");
    if (id_ >= 0) out("\"id\":%ld,", id_);
    out("\"cmd\":\"%s\",", cmd_);
  }
  void reply(const char* error = nullptr) {
    open();
    if (json_) error ? out("\"ok\":false,\"error\":\"%s\"}\n", error) : out("\"ok\":true}\n");
    else error ? out("ERR: %s\n", error) : out("OK\n");
  }
  void beginData() { open(); if (json_) out("\"ok\":true,\"data\":{"); }
  void endData() { out(json_ ? "}}\n" : "OK\n"); }

  bool load(int& sg, int& cs) {
    uint32_t v;
    if (c_.stealth < 0.5f || !b_.reg(tmcSg, v)) return false;
    sg = v & 1023;
    if (!b_.reg(tmcStatus, v)) return false;
    cs = v >> 16 & 31;
    return true;
  }
  static const uint8_t tmcSg = 0x41, tmcStatus = 0x6F;

  void fields(const Snapshot& s) {
    out("\"ms\":%lu,\"state\":\"%s\",\"auto\":%d,\"forgotten\":%d,\"filament\":%d,\"common\":%d,\"carriage\":%.3f,\"carriage_ok\":%d,\"speed\":%.2f,\"fed\":%.2f,"
        "\"hall_rear\":%.3f,\"hall_front\":%.3f,\"driver\":%d",
        (unsigned long)b_.ms(), name(f_.state), f_.automatic, f_.forgotten(), s.filament, s.common, s.pos, s.posOk, s.speed, s.fed, s.hallRear, s.hallFront, s.driver);
  }

  void telemetry() {
    Snapshot s = b_.snapshot();
    int sg = 0, cs = 0;
    bool l = (plot_ || json_) && period_ >= 50 && s.driver && load(sg, cs);
    if (json_) {
      out("{\"type\":\"state\",");
      fields(s);
      if (l) out(",\"load\":%d,\"cs\":%d", sg, cs);
      out("}\n");
    } else if (plot_) {
      out("каретка:%.3f,швидкість:%.2f", s.pos, s.speed);
      if (l) out(",навантаження:%.3f", sg / 1023.0f);
      out("\n");
    } else {
      out("%s нитка=%d каретка=%.2f%s швидкість=%.1f подано=%.0f холл=%.2f/%.2f\n", name(f_.state), s.filament, s.pos,
          s.posOk ? "" : "?", s.speed, s.fed, s.hallRear, s.hallFront);
    }
  }

  void status() {
    Snapshot s = b_.snapshot();
    uint32_t v = 0;
    bool okReg = s.driver && b_.reg(tmcStatus, v);
    beginData();
    if (json_) {
      fields(s);
      out(",\"move\":\"%s\",\"move_ok\":%d,\"button\":%d,\"wifi\":\"%s\",\"driver_trouble\":\"%s\"", text(f_.moveEnd), f_.moveEnd == MoveEnd::Ok, s.button, name(s.wifi), okReg ? b_.trouble(v) : "");
    } else {
      out("Стан:       %s, %s%s\nНитка:      %s, на виході %s\n", name(f_.state), f_.automatic ? "автоматика" : "ручний режим",
          f_.forgotten() ? ", а принтер уже тягне нитку: auto on" : "", s.filament ? "є" : "немає", s.common ? "є" : "немає");
      out("Каретка:    %.0f%%%s, датчики %.3f / %.3f В\n", s.pos * 100, s.posOk ? "" : " (магніта не видно)", s.hallRear, s.hallFront);
      out("Швидкість:  %.1f мм/с, подано %.1f мм\n", s.speed, s.fed);
      if (f_.moveEnd != MoveEnd::None) out("Ручна подача: %s\n", text(f_.moveEnd));
      out("Драйвер:    %s%s%s\n", s.driver ? "відповідає" : "не відповідає", okReg && *b_.trouble(v) ? ", " : "", okReg ? b_.trouble(v) : "");
      out("Кнопка: %d, Wi-Fi: %s, працює %lu с\n", s.button, name(s.wifi), (unsigned long)(b_.ms() / 1000));
    }
    endData();
  }

  void param(const Field& f, bool comma) {
    if (json_) out("%s\"%s\":{\"value\":%.5g,\"min\":%g,\"max\":%g,\"label\":\"%s\"}", comma ? "," : "", f.key, f.at(c_), f.min, f.max, f.label);
    else out("%-9s %-8.5g %g..%g  %s\n", f.key, f.at(c_), f.min, f.max, f.label);
  }

  void run(const char* line) {
    id_ = -1;
    if (*line == '#') {
      char* e;
      id_ = strtol(line + 1, &e, 10);
      line = e;
    }
    cli::Request r = cli::parse(line);
    if (sscanf(line, " %11[a-zA-Z01]", word_) != 1) strcpy(word_, "?");
    cmd_ = word_;
    using cli::Op;
    if (role < cli::need(r.op)) return reply("для вашої ролі ця команда закрита");
    switch (r.op) {
      case Op::None: return;
      case Op::Bad: return reply(r.error);
      case Op::Ping: return reply();
      case Op::Help:
        if (json_) return reply("довідка лише в звичайному режимі: json off");
        b_.write(cli::HELP);
        return reply();
      case Op::Json:
        if (!b_.streams() && !r.what) return reply("через HTTP відповіді завжди json");
        json_ = r.what; period_ = 0; return reply();
      case Op::Status: return status();
      case Op::Watch:
      case Op::Plot:
        if (!b_.streams()) return reply("потік є лише через USB, тут питайте status");
        plot_ = r.op == Op::Plot && r.a > 0;
        period_ = (uint32_t)r.a;
        return reply();
      case Op::Stop: f_.stop(); return reply();
      case Op::Auto:
        if (r.what && !b_.snapshot().driver) return reply("драйвер не відповідає");
        return reply(f_.setAutomatic(r.what) ? nullptr : "нитка ще не в трубці, спершу заправте її");
      case Op::Jog: {
        Snapshot s = b_.snapshot();
        if (!s.driver) return reply("драйвер не відповідає");
        float mm = c_.feed.jogSpeed;  // близько секунди руху
        const char* why = f_.move(mm < 20 ? mm : 20, c_.feed.jogSpeed, s.posOk, s.fed);
        if (!why) { mine_ = true; end_ = MoveEnd::Running; }
        return reply(why);
      }
      case Op::Feed: {
        Snapshot s = b_.snapshot();
        if (!s.driver) return reply("драйвер не відповідає");
        const char* why = f_.move(r.a, r.b, s.posOk, s.fed);
        if (!why) { mine_ = true; end_ = MoveEnd::Running; }
        return reply(why);
      }
      case Op::Get:
        beginData();
        if (r.field) param(*r.field, false);
        else for (const Field& f : FIELDS) param(f, &f != FIELDS);
        return endData();
      case Op::Set:
        setField(c_, *r.field, r.text);
        b_.changed();
        beginData();
        param(*r.field, false);
        return endData();
      case Op::Defaults: {
        Carriage keep = c_.carriage;  // калібрування лишаємо
        c_ = Config();
        c_.carriage = keep;
        b_.changed();
        return reply();
      }
      case Op::Cal: return reply(b_.calibrate(r.what) ? nullptr : "магніта не видно");
      case Op::Driver:
        if (f_.motorOn()) return reply("спершу stop");
        return reply(b_.driver() ? nullptr : "немає відповіді, перевірте 24 В, UART та адресу 0");
      case Op::Regs:
      case Op::RegRead: {
        beginData();
        bool first = true;
        for (const cli::Reg& g : cli::REGS) {
          uint32_t v;
          if (r.op == Op::RegRead && g.addr != r.reg) continue;
          bool ok = b_.reg(g.addr, v);
          if (json_) ok ? out("%s\"%s\":%lu", first ? "" : ",", g.name, (unsigned long)v) : out("%s\"%s\":null", first ? "" : ",", g.name);
          else ok ? out("%-10s 0x%08lX\n", g.name, (unsigned long)v) : out("%-10s немає відповіді\n", g.name);
          first = false;
        }
        return endData();
      }
      case Op::Load: {
        int sg, cs;
        if (c_.stealth < 0.5f) return reply("спершу set stealth 1");
        if (!load(sg, cs)) return reply("драйвер не відповідає");
        beginData();
        if (json_) out("\"load\":%d,\"cs\":%d", sg, cs);
        else out("SG_RESULT %d (менше означає більше навантаження), струм %d з 31\n", sg, cs);
        return endData();
      }
      case Op::User: {
        if (r.what != 'i') return reply(b_.editUser(r, who));
        Users u = b_.users();
        beginData();
        bool first = true;
        for (const User& x : u.list) {
          if (x.role == Role::None) continue;
          if (json_) out("%s\"%s\":{\"role\":\"%s\",\"on\":%d}", first ? "" : ",", x.name, ROLE_KEYS[(int)x.role], x.on);
          else out("%-16s %-8s %s\n", x.name, ROLE_KEYS[(int)x.role], x.on ? "" : "вимкнений");
          first = false;
        }
        return endData();
      }
      case Op::Wifi: {
        if (r.what != 'i') { b_.wifi(r); return reply(); }
        WifiInfo i = b_.wifiInfo();
        beginData();
        if (json_) {
          out("\"mode\":\"%s\",\"client\":%d,\"address\":\"%s\",\"ssid\":\"", name(i.mode), i.client, i.address);
          for (const char* p = i.ssid; *p; p++) out(*p == '"' || *p == '\\' ? "\\%c" : "%c", *p);
          out("\"");
        } else {
          out("Зараз: %s%s%s\nЗбережено: %s «%s»\n", name(i.mode), *i.address ? ", http://" : "", i.address, i.client ? "під'єднуватись до" : "точка доступу", i.ssid);
        }
        return endData();
      }
    }
  }
};
