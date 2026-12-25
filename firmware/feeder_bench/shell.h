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
#include "dual.h"
#include "ota.h"

struct Snapshot {
  DualIn in;  // датчики, кнопки, каретка й лічильники подачі
  float hallRear, hallFront;
  float speed[2];
  bool driver[2];
  Wifi wifi;
  bool hall;  // обидва датчики Холла під'єднані
};

struct WifiInfo { Wifi mode; const char *ssid, *address; bool client; const char* host; };

template <class Board>
class Shell {
 public:
  static const uint32_t PING_MS = 2000;  // у режимі json ручна подача зупиняється, якщо стільки немає жодного рядка

  Shell(Board& b, Dual& d, Config& c) : b_(b), d_(d), c_(c) {}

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
    for (int i = 0; i < 2; i++) {
      Feeder& f = d_.ch[i];
      if (f.state == State::Manual && mine_[i] && lost) {
        if (d_.now.active == i) d_.stop(); else f.stop();
        event("link_lost", "зв'язок зник, ручну подачу зупинено");
      }
      if (f.state != State::Manual) mine_[i] = false;
      if (f.state != last_[i]) { last_[i] = f.state; event("state", i, name(f.state)); }
      if (f.moveEnd != end_[i]) {
        MoveEnd e = end_[i] = f.moveEnd;
        if (e != MoveEnd::None && e != MoveEnd::Running) event(e == MoveEnd::Ok ? "move_ok" : "move_stopped", i, text(e));
      }
    }
    if (d_.automatic() != auto_) { auto_ = d_.automatic(); event("mode", auto_ ? "автоматика" : "ручний режим"); }
    Swap s = swapState();
    if (s != swap_) { swap_ = s; event("swap", name(s)); }
    if (d_.now.active != active_) { active_ = d_.now.active; event("active", channel(active_)); }
    if (d_.signal != signal_) { signal_ = d_.signal; event("signal", signal_ ? "принтеру: нитки немає" : "принтеру: нитка є"); }
    if (period_ && now - sent_ >= period_ && b_.room() > 400) { sent_ = now; telemetry(); }
  }

  void event(const char* what, const char* detail) {
    if (json_) out("{\"type\":\"event\",\"ms\":%lu,\"event\":\"%s\",\"detail\":\"%s\"}\n", (unsigned long)b_.ms(), what, detail);
    else if (!plot_) out("* %s: %s\n", what, detail);
  }
  void event(const char* what, int ch, const char* detail) {
    char t[80];
    snprintf(t, sizeof t, "%c %s", 'A' + ch, detail);
    event(what, t);
  }

 private:
  Board& b_;
  Dual& d_;
  Config& c_;
  cli::Line line_;
  State last_[2] = {State::Empty, State::Empty};
  MoveEnd end_[2] = {MoveEnd::None, MoveEnd::None};
  bool mine_[2] = {false, false};  // ручну подачу почато звідси
  Swap swap_ = Swap::Run;
  int8_t active_ = -1;
  bool auto_ = false, signal_ = false, json_ = false, plot_ = false;
  uint32_t period_ = 0, sent_ = 0, heard_ = 0;
  long id_ = -1;
  const char* cmd_ = "";
  const char* error_ = nullptr;  // чим закінчилась остання команда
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
    error_ = error;
    open();
    if (json_) error ? out("\"ok\":false,\"error\":\"%s\"}\n", error) : out("\"ok\":true}\n");
    else error ? out("ERR: %s\n", error) : out("OK\n");
  }
  void beginData() { open(); if (json_) out("\"ok\":true,\"data\":{"); }
  void endData() { out(json_ ? "}}\n" : "OK\n"); }

  static const char* channel(int i) { return i < 0 ? "?" : i ? "B" : "A"; }
  Swap swapState() const { return d_.automatic() ? d_.swap.state : Swap::Run; }

  bool load(int ch, int& sg, int& cs) {
    uint32_t v;
    if (c_.stealth < 0.5f || !b_.reg(ch, tmcSg, v)) return false;
    sg = v & 1023;
    if (!b_.reg(ch, tmcStatus, v)) return false;
    cs = v >> 16 & 31;
    return true;
  }
  static const uint8_t tmcSg = 0x41, tmcStatus = 0x6F;

  void fields(const Snapshot& s) {
    out("\"ms\":%lu,\"auto\":%d,\"forgotten\":%d,\"active\":\"%s\",\"swap\":\"%s\",\"signal\":%d,\"common\":%d,\"carriage\":%.3f,\"carriage_ok\":%d,"
        "\"hall\":%d,\"hall_rear\":%.3f,\"hall_front\":%.3f,\"waiting\":%d",
        (unsigned long)b_.ms(), d_.automatic(), d_.forgotten(), channel(d_.now.active), name(swapState()), d_.signal, s.in.common, s.in.pos, s.in.posOk,
        s.hall, s.hallRear, s.hallFront, d_.waiting());
    for (int i = 0; i < 2; i++) {
      char c = 'a' + i;
      out(",\"state_%c\":\"%s\",\"filament_%c\":%d,\"speed_%c\":%.2f,\"fed_%c\":%.2f,\"driver_%c\":%d", c, name(d_.ch[i].state), c, s.in.filament[i],
          c, s.speed[i], c, s.in.fed[i], c, s.driver[i]);
    }
  }

  void telemetry() {
    Snapshot s = b_.snapshot();
    int ch = d_.owner() == 1, sg = 0, cs = 0;  // навантаження того мотора, чия нитка в трубці
    bool l = (plot_ || json_) && period_ >= 50 && s.driver[ch] && load(ch, sg, cs);
    if (json_) {
      out("{\"type\":\"state\",");
      fields(s);
      if (l) out(",\"load\":%d,\"cs\":%d", sg, cs);
      out("}\n");
    } else if (plot_) {
      out("каретка:%.3f,швидкість_A:%.2f,швидкість_B:%.2f", s.in.pos, s.speed[0], s.speed[1]);
      if (l) out(",навантаження:%.3f", sg / 1023.0f);
      out("\n");
    } else {
      for (int i = 0; i < 2; i++)
        out("%c %s нитка=%d швидкість=%.1f подано=%.3f м | ", 'A' + i, name(d_.ch[i].state), s.in.filament[i], s.speed[i], s.in.fed[i] / 1000);
      out("C=%d каретка=%.2f%s заміна=%s\n", s.in.common, s.in.pos, s.in.posOk ? "" : "?", name(swapState()));
    }
  }

  void status() {
    Snapshot s = b_.snapshot();
    const char* trouble[2];
    for (int i = 0; i < 2; i++) {
      uint32_t v = 0;
      trouble[i] = s.driver[i] && b_.reg(i, tmcStatus, v) ? b_.trouble(v) : "";
    }
    beginData();
    if (json_) {
      fields(s);
      for (int i = 0; i < 2; i++) {
        char c = 'a' + i;
        MoveEnd e = d_.ch[i].moveEnd;
        out(",\"move_%c\":\"%s\",\"move_ok_%c\":%d,\"button_%c\":%d,\"driver_trouble_%c\":\"%s\"", c, text(e), c, e == MoveEnd::Ok, c, s.in.button[i], c, trouble[i]);
      }
      FirmwareInfo fw = b_.firmware();
      out(",\"wifi\":\"%s\",\"fw\":\"%s\",\"slot\":\"%s\",\"trial\":%d,\"rolled\":%d", name(s.wifi), fw.version, fw.slot, fw.trial, fw.rolled);
    } else {
      out("Режим:      %s%s, нитка в трубці з каналу %s\n", d_.automatic() ? "автоматика" : "ручний",
          d_.forgotten() ? ", а принтер уже тягне нитку: auto on" : "", channel(d_.now.active));
      if (d_.waiting()) out("            автоматика продовжить, щойно з'являться драйвер і каретка\n");
      if (swapState() != Swap::Run) out("Заміна:     %s\n", name(swapState()));
      for (int i = 0; i < 2; i++) {
        MoveEnd e = d_.ch[i].moveEnd;
        out("Канал %c:    %s, %s, %.1f мм/с, подано %.3f м, кнопка %d\n", 'A' + i, name(d_.ch[i].state), s.in.filament[i] ? "нитка є" : "нитки немає",
            s.speed[i], s.in.fed[i] / 1000, s.in.button[i]);
        out("            драйвер %s%s%s", s.driver[i] ? "відповідає" : "не відповідає", *trouble[i] ? ", " : "", trouble[i]);
        if (e != MoveEnd::None) out(", ручна подача: %s", text(e));
        out("\n");
      }
      out("Вихід C:    %s, сигнал принтеру: %s\n", s.in.common ? "нитка є" : "нитки немає", d_.signal ? "нитки немає" : "нитка є");
      out("Каретка:    %.0f%%%s, датчики %.3f / %.3f В\n", s.in.pos * 100, s.in.posOk ? "" : s.hall ? " (магніта не видно)" : " (датчиків Холла немає)", s.hallRear, s.hallFront);
      out("Wi-Fi:      %s, працює %lu с\n", name(s.wifi), (unsigned long)(b_.ms() / 1000));
      FirmwareInfo fw = b_.firmware();
      out("Прошивка:   %s%s\n", fw.version, fw.trial ? ", перевіряється після оновлення" : fw.rolled ? ", остання нова не запустилась" : "");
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
    if (sscanf(line, " %*1[abAB]%*1[ \t] %11[a-zA-Z01]", word_) != 1 && sscanf(line, " %11[a-zA-Z01]", word_) != 1) strcpy(word_, "?");
    cmd_ = word_;
    if (r.op == cli::Op::Telegram && !r.user[0]) strcpy(r.user, *who ? who : "admin");
    error_ = nullptr;
    execute(r);
    char text[160];
    if (cli::actionText(r, text, sizeof text)) b_.journal(who, text, error_);
  }

  void execute(const cli::Request& r) {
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
      case Op::Stop: d_.stop(); return reply();
      case Op::Auto: {
        Snapshot s = b_.snapshot();
        if (r.what && !s.driver[0] && !s.driver[1]) return reply("драйвер не відповідає");
        return reply(d_.setAutomatic(r.what, s.in));
      }
      case Op::Jog:
      case Op::Feed: {
        Snapshot s = b_.snapshot();
        if (!s.driver[r.ch]) return reply("драйвер не відповідає");
        float v = c_.feed.jogSpeed;  // jog: близько секунди руху
        const char* why = r.op == Op::Jog ? d_.move(r.ch, v < 20 ? v : 20, v, s.in) : d_.move(r.ch, r.a, r.b, s.in);
        if (!why) { mine_[r.ch] = true; end_[r.ch] = MoveEnd::Running; }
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
        if (d_.motorOn(0) || d_.motorOn(1)) return reply("спершу stop");
        return reply(b_.driver(r.ch) ? nullptr : r.ch ? "немає відповіді, перевірте 24 В, UART та адресу 1" : "немає відповіді, перевірте 24 В, UART та адресу 0");
      case Op::Regs:
      case Op::RegRead: {
        beginData();
        bool first = true;
        for (const cli::Reg& g : cli::REGS) {
          uint32_t v;
          if (r.op == Op::RegRead && g.addr != r.reg) continue;
          bool ok = b_.reg(r.ch, g.addr, v);
          if (json_) ok ? out("%s\"%s\":%lu", first ? "" : ",", g.name, (unsigned long)v) : out("%s\"%s\":null", first ? "" : ",", g.name);
          else ok ? out("%-10s 0x%08lX\n", g.name, (unsigned long)v) : out("%-10s немає відповіді\n", g.name);
          first = false;
        }
        return endData();
      }
      case Op::Load: {
        int sg, cs;
        if (c_.stealth < 0.5f) return reply("спершу set stealth 1");
        if (!load(r.ch, sg, cs)) return reply("драйвер не відповідає");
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
      case Op::Telegram: {
        const char* why = r.what == 'i' ? nullptr : b_.telegram(r);
        if (why || (r.what != 'i' && r.what != 'l')) return reply(why);
        auto i = b_.tgInfo();
        static const char* const BOT[] = {"none", "checking", "ok", "bad_token"};
        beginData();
        if (json_) out("\"bot\":\"%s\",\"name\":\"%s\",\"code\":\"%s\",\"chats\":%d,\"waiting\":%d,\"online\":%d,\"error\":\"%s\"", BOT[(int)i.bot], i.name, i.code, i.chats, i.waiting, i.online, i.error);
        else {
          out("Бот: %s %s, людей %d, не надіслано %d, %s%s%s\n", BOT[(int)i.bot], i.name, i.chats, i.waiting, i.online ? "мережа є" : "мережі немає", *i.error ? ", помилка: " : "", i.error);
          if (*i.code && *i.name) out("Під'єднати Telegram: https://t.me/%s?start=%s або надішліть боту %s\n", i.name, i.code, i.code);
        }
        return endData();
      }
      case Op::Wifi: {
        if (r.what != 'i') { b_.wifi(r); return reply(); }
        WifiInfo i = b_.wifiInfo();
        beginData();
        if (json_) {
          out("\"mode\":\"%s\",\"client\":%d,\"address\":\"%s\",\"host\":\"%s\",\"ssid\":\"", name(i.mode), i.client, i.address, i.host);
          for (const char* p = i.ssid; *p; p++) out(*p == '"' || *p == '\\' ? "\\%c" : "%c", *p);
          out("\"");
        } else {
          out("Зараз: %s%s%s\nЗбережено: %s «%s», адреса http://%s.local\n", name(i.mode), *i.address ? ", http://" : "", i.address, i.client ? "під'єднуватись до" : "точка доступу", i.ssid, i.host);
        }
        return endData();
      }
    }
  }
};
