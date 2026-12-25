// Емулятор стенда для перевірки CLI і tools/feeder.py без плати: команди з stdin, відповіді в stdout.
// Каретка тут умовна: нитку тягнуть 5 мм/с, коли працює auto.
#include <fcntl.h>
#include <sys/time.h>
#include <unistd.h>
#include "../feeder_bench/notify.h"
#include "../feeder_bench/shell.h"
#include "../feeder_bench/tmc2209.h"

struct Emulator {
  Dual d;
  Config c;
  float fed[2] = {0, 0}, p = 0.4f;
  DualIn in() const { return {{true, false}, true, {false, false}, true, p, {fed[0], fed[1]}}; }
  Wifi mode = Wifi::Off;
  NetConfig net;
  Users people;
  uint32_t ms() {
    timeval t;
    gettimeofday(&t, nullptr);
    return uint32_t(t.tv_sec * 1000 + t.tv_usec / 1000);
  }
  void write(const char* s) { if (::write(1, s, strlen(s)) < 0) _exit(1); }
  int room() { return 9999; }
  bool linked() { return true; }
  bool streams() { return true; }
  Snapshot snapshot() { return {in(), 1.5f, 1.8f, {d.speed[0], d.speed[1]}, {true, true}, mode, true}; }
  bool reg(int, uint8_t a, uint32_t& v) { v = a == 0x41 ? 300 : a == 0x6F ? 16u << 16 : a; return true; }
  const char* trouble(uint32_t v) { return tmc::trouble(v); }
  void changed() { d.configure(c.feed, c.pathMm); }
  bool calibrate(char) { return true; }
  bool driver(int) { return true; }
  void wifi(const cli::Request& r) {
    if (r.what < 2) mode = r.what ? Wifi::Ap : Wifi::Off;
    else if (r.what == 'r') net = NetConfig();
    else if (r.what == 'n') setHost(net, r.ssid);
    else setNet(net, r.what == 'c', r.ssid, r.pass);
  }
  void journal(const char*, const char*, const char*) {}
  struct Tg { int bot = 0; const char *name = "", *code = "", *error = ""; int chats = 0, waiting = 0; bool online = false; };
  Tg tgInfo() { return {}; }
  const char* telegram(const cli::Request& r) { return r.what == 't' ? badToken(r.pass) : nullptr; }
  Users users() { return people; }
  const char* editUser(const cli::Request& r, const char* me) { return ::editUser(people, r.what, r.user, r.role, Secret(), r.name, me); }
  FirmwareInfo firmware() { return {}; }
  WifiInfo wifiInfo() { return {mode, net.ssid, "", net.client, net.host}; }
};

int main() {
  Emulator e;
  Shell<Emulator> sh(e, e.d, e.c);
  e.changed();
  fcntl(0, F_SETFL, O_NONBLOCK);
  for (;;) {
    char b[256];
    int n = read(0, b, sizeof b);
    if (n == 0) return 0;
    for (int i = 0; i < n; i++) sh.put(b[i]);
    e.d.update(.002f, e.in());
    if (e.d.needWrite()) e.d.flash = e.d.saved().pack();
    for (int i = 0; i < 2; i++) e.fed[i] += e.d.motorOn(i) ? e.d.speed[i] * .002f : 0;
    if (e.d.automatic()) e.p = fminf(1, fmaxf(0, e.p + (e.d.speed[0] - 5) * .002f / 16));
    sh.tick();
    usleep(2000);
  }
}
