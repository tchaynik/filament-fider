// Емулятор стенда для перевірки CLI і tools/feeder.py без плати: команди з stdin, відповіді в stdout.
// Каретка тут умовна: нитку тягнуть 5 мм/с, коли працює auto.
#include <fcntl.h>
#include <sys/time.h>
#include <unistd.h>
#include "../feeder_bench/shell.h"
#include "../feeder_bench/tmc2209.h"

struct Emulator {
  Feeder f;
  Config c;
  float fed = 0, p = 0.4f;
  bool filament = true, posOk = true;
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
  Snapshot snapshot() { return {p, f.motorOn() ? f.speed : 0, fed, 1.5f, 1.8f, posOk, filament, true, false, mode, filament}; }
  bool reg(uint8_t a, uint32_t& v) { v = a == 0x41 ? 300 : a == 0x6F ? 16u << 16 : a; return true; }
  const char* trouble(uint32_t v) { return tmc::trouble(v); }
  void changed() { f.cfg = c.feed; }
  bool calibrate(char) { return true; }
  bool driver() { return true; }
  void wifi(const cli::Request& r) {
    if (r.what < 2) mode = r.what ? Wifi::Ap : Wifi::Off;
    else if (r.what == 'r') net = NetConfig();
    else setNet(net, r.what == 'c', r.ssid, r.pass);
  }
  Users users() { return people; }
  const char* editUser(const cli::Request& r, const char* me) { return ::editUser(people, r.what, r.user, r.role, Secret(), r.name, me); }
  WifiInfo wifiInfo() { return {mode, net.ssid, "", net.client}; }
};

int main() {
  Emulator e;
  Shell<Emulator> sh(e, e.f, e.c);
  fcntl(0, F_SETFL, O_NONBLOCK);
  for (;;) {
    char b[256];
    int n = read(0, b, sizeof b);
    if (n == 0) return 0;
    for (int i = 0; i < n; i++) sh.put(b[i]);
    float v = e.f.update(.002f, e.filament, e.filament, false, e.posOk, e.p, e.fed);
    if (!e.f.motorOn()) v = 0;
    e.fed += v * .002f;
    if (e.f.state == State::Feed || e.f.state == State::Start) e.p += (v - 5) * .002f / 16;
    sh.tick();
    usleep(2000);
  }
}
