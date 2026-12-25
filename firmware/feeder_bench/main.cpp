// Автоподавач на дві котушки: ESP32-S3 SuperMini, два TMC2209 з екструдерами Creality K1, каретка, три мікроперемикачі.
// Працює й на голій платі: без драйверів мотори не рухаються, а сторінка, Wi-Fi і BOOT діють.
// Плата, версії та налаштування збирання: platformio.ini у корені репозиторію.
#include <Arduino.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include "buttons.h"
#include "feeder.h"
#include "https.h"
#include "light.h"
#include "shell.h"
#include "tmc2209.h"
#include "web.h"

// Виводи; де їх пара, спершу канал A, потім B
const int HALL_REAR = 1, HALL_FRONT = 2;
const int PIN_STEP[2] = {4, 8}, PIN_DIR[2] = {5, 9}, PIN_EN[2] = {6, 10};
const int SWITCH_IN[2] = {12, 13}, SWITCH_COMMON = 14, BUTTON[2] = {15, 16};
const int SIGNAL = 21;    // оптрон до принтера
const int TMC_TX = 17, TMC_RX = 18;
const int LIGHT = 38;     // індикатор на боковій панелі над BOOT: один WS2812B зі стрічки
const int BOOT = 0;       // під час роботи вмикає Wi-Fi, затиснута при ввімкненні: режим прошивання
const int RGB_LED = 48;   // такий самий світлодіод на платі, повторює індикатор

// Струм, швидкості й напрямок задаються на сторінці Wi-Fi, початкові значення в config.h і feeder.h
const float R_SENSE = 0.11;                   // резистори на модулі драйвера, Ом
const bool FILAMENT_LEVEL = LOW;              // рівень на вході, коли нитка є

const uint32_t TICK_HZ = 40000;
const float HALL_ALIVE = 0.1f;                // В. Менше: датчика Холла немає, лінію тягне донизу внутрішній резистор

Dual dual;
Preferences store;
hw_timer_t* timer;
Config config;
NetConfig net;
bool newDriver = false;  // струм, напрямок і режим міняємо лише на стоячому моторі
bool toPage = false;     // сторінці Wi-Fi потрібна свіжа копія налаштувань
bool tgUnsaved = false;
bool netUnsaved = false, netToWeb = false, usersUnsaved = false;
bool unsaved = false;    // у пам'ять пишемо лише коли мотор стоїть, бо запис гальмує кроки

// Кроки рахує переривання, тому швидкість не залежить від решти програми.
struct Motor {
  volatile uint32_t rate = 0;  // кроків за секунду
  volatile int32_t count = 0;
  volatile int8_t dir = 1;
  uint32_t acc = 0;
  bool high = false;
  float base = 0;              // мм, подано до останнього скидання лічильника
} motors[2];

void ARDUINO_ISR_ATTR onTick() {
  for (int i = 0; i < 2; i++) {
    Motor& m = motors[i];
    if (m.high) { digitalWrite(PIN_STEP[i], LOW); m.high = false; }
    m.acc += m.rate;
    if (m.acc >= TICK_HZ) {
      m.acc -= TICK_HZ;
      digitalWrite(PIN_STEP[i], HIGH);
      m.high = true;
      m.count = m.count + m.dir;
    }
  }
}

// Нову версію після оновлення підтверджує не ядро Arduino на старті, а наша перевірка в loop().
extern "C" bool verifyRollbackLater() { return true; }

bool still() { return motors[0].rate == 0 && motors[1].rate == 0; }

float volts(int pin) {
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(pin);
  return mv / 8000.0f;
}

float stepsPerMm = 0;
float fedMm(int i) { return stepsPerMm ? motors[i].base + motors[i].count / stepsPerMm : 0; }

// Лише коли мотор стоїть.
void setDir(int i, int dir) {
  motors[i].dir = dir;
  digitalWrite(PIN_DIR[i], (config.invertDir > 0.5f) != (dir < 0) ? HIGH : LOW);
}

bool applyDriver(int i) {
  setDir(i, 1);
  return dual.ready[i] = tmc::begin(Serial1, millis, i, config.runAmps, config.holdAmps, R_SENSE, config.stealth > 0.5f);
}

// Лише коли обидва мотори стоять.
void applyDrivers() {
  newDriver = false;
  for (int i = 0; i < 2; i++) motors[i].base = fedMm(i);
  stepsPerMm = 200 * tmc::MICROSTEPS / config.mmPerRev;  // 231,9 для 6,9 мм
  for (int i = 0; i < 2; i++) { motors[i].count = 0; applyDriver(i); }
}

void load() {
  for (const Field& f : FIELDS) f.at(config) = store.getFloat(f.key, f.at(config));
  char ssid[33], pass[64], host[33];
  if (store.getString("wssid", ssid, sizeof ssid) && store.getString("wpass", pass, sizeof pass)) setNet(net, store.getBool("wclient"), ssid, pass);
  if (store.getString("whost", host, sizeof host)) setHost(net, host);
}

void saveAll() {
  for (const Field& f : FIELDS) store.putFloat(f.key, f.at(config));
  unsaved = false;
}

void loadUsers() {
  Users u;
  if (store.getBytesLength("users") != sizeof u || store.getBytes("users", &u, sizeof u) != sizeof u || !u.valid()) {
    u = Users();
    u.setSecret("admin", web::makeSecret("admin"));
    usersUnsaved = true;
  }
  web::users = u;
  AccessKeys k;
  if (store.getBytesLength("keys") == sizeof k && store.getBytes("keys", &k, sizeof k) == sizeof k && k.version == AccessKeys::VERSION) web::keys = k;
}

void saveUsers() {
  Users u;
  AccessKeys k;
  { web::Guard g; u = web::users; k = web::keys; }
  store.putBytes("users", &u, sizeof u);
  store.putBytes("keys", &k, sizeof k);
  usersUnsaved = false;
}

void loadTelegram() {
  TgConfig c;
  if (store.getBytesLength("tg") != sizeof c || store.getBytes("tg", &c, sizeof c) != sizeof c || badToken(c.token)) return;
  tg::Guard g;
  tg::config = c;
  tg::info.delivered = c.count();  // колись уже налаштували, майстер не починати знову
}

void saveTelegram() {
  TgConfig c;
  { tg::Guard g; c = tg::config; }
  store.putBytes("tg", &c, sizeof c);
  tgUnsaved = false;
}

void saveNet() {
  store.putBool("wclient", net.client);
  store.putString("wssid", net.ssid);
  store.putString("wpass", net.pass);
  store.putString("whost", net.host);
  netUnsaved = false;
}

// Налаштування змінились не зі сторінки Wi-Fi.
void configChanged() {
  dual.configure(config.feed, config.pathMm);
  newDriver = unsaved = toPage = true;
}

Snapshot now;  // те, що побачив останній прохід циклу

bool calibrate(char c) {
  float r;
  Carriage& k = config.carriage;
  if (c == 'n') { k.restRear = now.hallRear; k.restFront = now.hallFront; }
  else if (!k.ratio(now.hallRear, now.hallFront, r)) return false;
  else (c == '0' ? k.atRear : k.atFront) = r;
  unsaved = toPage = true;
  return true;
}

Wifi wifiMode = Wifi::Off;
char wifiAddress[16] = "";

// Залізо для команд, спільне для USB та HTTP.
struct Hardware {
  uint32_t ms() { return millis(); }
  Snapshot snapshot() { return now; }
  bool reg(int i, uint8_t a, uint32_t& v) { return tmc::read(Serial1, millis, i, a, v); }
  const char* trouble(uint32_t v) { return tmc::trouble(v); }
  void changed() { configChanged(); }
  bool calibrate(char c) { return ::calibrate(c); }
  bool driver(int i) { return applyDriver(i); }
  void note(Via via, const char* who, const char* what, const char* why) { journal::add(via, who, what, why); }
  FirmwareInfo firmware() { return web::firmware; }
  WifiInfo wifiInfo() { return {wifiMode, net.ssid, wifiAddress, net.client, net.host}; }
  Users users() { web::Guard g; return web::users; }
  const char* editUser(const cli::Request& r, const char* me) {
    Secret s;
    if (r.pass[0]) s = web::makeSecret(r.pass);
    const char* why;
    {
      web::Guard g;
      why = ::editUser(web::users, r.what, r.user, r.role, s, r.name, me);
    }
    if (why) return why;
    usersUnsaved = true;
    tg::userEdited(r.what, r.user, r.name);
    return nullptr;
  }
  tg::Info tgInfo() { return tg::state(); }
  const char* telegram(const cli::Request& r) { return tg::run(r.what, r.pass, r.user); }
  void wifi(const cli::Request& r) {
    if (r.what < 2) { web::wanted = r.what; return; }
    if (r.what == 'r') net = NetConfig();
    else if (r.what == 'n') setHost(net, r.ssid);
    else setNet(net, r.what == 'c', r.ssid, r.pass);
    if (net.client) web::wanted = true;
    netUnsaved = netToWeb = true;
  }
};
struct Usb : Hardware {
  void journal(const char*, const char* what, const char* why) { note(Via::Usb, "", what, why); }
  void write(const char* s) { Serial.write((const uint8_t*)s, strlen(s)); }
  int room() { return Serial.availableForWrite(); }
  bool linked() { return Serial; }
  bool streams() { return true; }
} usb;
struct Http : Hardware {
  Via via = Via::Web;
  void journal(const char* who, const char* what, const char* why) { note(via, who, what, why); }
  String out;
  bool open = false;  // поза запитом відповідати нікому
  void write(const char* s) { if (open) out += s; }
  int room() { return 0; }
  bool linked() { return true; }
  bool streams() { return false; }
} http;
Shell<Usb> shell(usb, dual, config);
Shell<Http> httpShell(http, dual, config);

// Раз на пів секунди перевіряє один із драйверів. 24 В можуть зникнути або з'явитися будь-коли,
// а після цього драйвер забуває налаштування.
void watchDrivers() {
  static uint32_t last = 0;
  static uint8_t turn = 0, missed[2] = {0, 0};
  if (millis() - last < 500) return;
  last = millis();
  int i = turn ^= 1;
  uint32_t v;
  bool answered = tmc::read(Serial1, millis, i, tmc::GSTAT, v);
  bool was = dual.ready[i];
  missed[i] = answered ? 0 : missed[i] < 3 ? missed[i] + 1 : 3;
  if (missed[i] == 3 || (answered && (v & 1))) dual.ready[i] = false;  // біт 0: драйвер перезапустився
  if (dual.ready[i]) return;
  motors[i].rate = 0;
  digitalWrite(PIN_EN[i], HIGH);
  if (answered) applyDriver(i);
  if (dual.ready[i] != was) shell.event("driver", i, dual.ready[i] ? "відповідає" : "не відповідає, мотор вимкнено");
}

void noteStart(bool updated);

void setup() {
  for (int i = 0; i < 2; i++) {
    gpio_set_level((gpio_num_t)PIN_EN[i], 1);  // мотор вимкнено ще до налаштування виводу
    pinMode(PIN_EN[i], OUTPUT);
    pinMode(PIN_STEP[i], OUTPUT);
    pinMode(PIN_DIR[i], OUTPUT);
    pinMode(SWITCH_IN[i], INPUT_PULLUP);
    pinMode(BUTTON[i], INPUT_PULLUP);
  }
  pinMode(SWITCH_COMMON, INPUT_PULLUP);
  pinMode(SIGNAL, OUTPUT);
  pinMode(BOOT, INPUT_PULLUP);

  // Якщо програма на комп'ютері перестала читати порт, подача не має на неї чекати.
  Serial.setTxBufferSize(4096);
  Serial.setTxTimeoutMs(1);
  Serial.begin(115200);
  Serial1.begin(115200, SERIAL_8N1, TMC_RX, TMC_TX);
  store.begin("feeder", false);
  load();

  for (int pin : {HALL_REAR, HALL_FRONT}) {
    analogReadMilliVolts(pin);                 // спершу вивід стає аналоговим, це скидає резистор
    gpio_pulldown_en((gpio_num_t)pin);
  }

  delay(1500);  // щоб монітор порту встиг під'єднатись
  dual.configure(config.feed, config.pathMm);
  dual.restore(Saved::unpack(store.getUChar("dual", Saved().pack())));
  applyDrivers();
  shell.event("boot", "список команд: help");
  for (int i = 0; i < 2; i++) shell.event("driver", i, dual.ready[i] ? "відповідає" : "не відповідає, перевірте 24 В, UART та адресу");
  web::begin();
  web::config = config;
  web::net = net;
  loadUsers();
  esp_ota_img_states_t image;
  const esp_partition_t* here = esp_ota_get_running_partition();
  web::firmware.slot = here->label;
  web::firmware.trial = esp_ota_get_state_partition(here, &image) == ESP_OK && image == ESP_OTA_IMG_PENDING_VERIFY;
  web::firmware.rolled = esp_ota_get_last_invalid_partition();
  char resume[sizeof web::resume];
  bool updated = store.getString("resume", resume, sizeof resume);
  noteStart(updated);
  if (updated) {
    web::resumeSession(resume);
    if (!web::firmware.trial) store.remove("resume");  // інакше ключ ще знадобиться попередній версії
  }
  web::wanted = net.client || web::firmware.trial;  // власну точку доступу вмикає кнопка BOOT
  tg::begin();  // до сторінки, вона питає його стан
  tg::request = httpsPost;
  loadTelegram();
  web::start();
  tg::start();
  httpShell.setJson();

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTick);
  timerAlarm(timer, 1000000 / TICK_HZ, true, 0);
  if (web::firmware.trial) enableLoopWDT();  // зависла нова версія перезапуститься й поступиться попередній
}

// Перший запис журналу: чому плата запустилась. updated: сама перезапустилась після запису нової прошивки.
void noteStart(bool updated) {
  const char* why = "причина невідома";
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: why = "подано живлення"; break;
    case ESP_RST_SW: why = updated ? "перезапуск після оновлення" : "програмний перезапуск"; break;
    case ESP_RST_PANIC: case ESP_RST_CPU_LOCKUP: why = "перезапуск через збій програми"; break;
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: why = "перезапуск, бо програма зависла"; break;
    case ESP_RST_BROWNOUT: case ESP_RST_PWR_GLITCH: why = "перезапуск, бо просіло живлення"; break;
    case ESP_RST_USB: case ESP_RST_JTAG: why = "перезапуск через USB"; break;
    default: break;
  }
  char text[160];
  snprintf(text, sizeof text, "Плату ввімкнено: %s. Прошивка %s", why, FW_VERSION);
  journal::board(text, journal::Kind::First);
}

// Пише в пам'ять, тож лише коли мотори стоять.
void checkTrial() {
  static Trial trial;
  Trial::Result r = trial.update(millis(), wifiMode == Wifi::Ap || wifiMode == Wifi::Client || wifiMode == Wifi::Standard);
  if (r == Trial::Wait || !still()) return;
  if (r == Trial::Reject) esp_ota_mark_app_invalid_rollback_and_reboot();
  esp_ota_mark_app_valid_cancel_rollback();
  disableLoopWDT();
  store.remove("resume");
  { web::Guard g; web::firmware.trial = web::firmware.rolled = false; }
  shell.event("update", FW_VERSION);
  journal::board("Нову прошивку перевірено, вона лишається");
}

void loop() {
  static uint32_t last = micros();
  static float buttonS[2] = {0, 0}, bootS = 0;
  static bool button[2] = {false, false}, boot = false;
  static Buttons buttons;
  static BootButton bootButton;
  static Wifi wifiShown = Wifi::Off;
  uint32_t us = micros();
  if (us - last < 2000) return;  // 500 разів за секунду
  float dt = (us - last) * 1e-6f;
  last = us;
  if (web::upgrade == web::Upgrade::Go) return;  // мотори стоять, прошивка записується
  if (web::upgrade == web::Upgrade::Restart) {
    delay(1500);  // щоб сторінка встигла отримати відповідь
    store.putString("resume", web::resume);
    ESP.restart();
  }
  if (web::firmware.trial) checkTrial();

  float vr = volts(HALL_REAR), vf = volts(HALL_FRONT), pos = 0;
  bool raw;
  for (int i = 0; i < 2; i++) {
    raw = digitalRead(BUTTON[i]) == LOW;
    buttonS[i] = raw == button[i] ? 0 : buttonS[i] + dt;
    if (buttonS[i] > 0.03f) { button[i] = raw; buttonS[i] = 0; }
  }
  bool chord = buttons.update(dt, button[0], button[1]);

  raw = digitalRead(BOOT) == LOW;
  bootS = raw == boot ? 0 : bootS + dt;
  if (bootS > 0.05f) {
    boot = raw;
    bootS = 0;
  }
  switch (bootButton.update(dt, boot, web::wanted, wifiMode == Wifi::Standard)) {
    case BootButton::Toggle: web::wanted = !web::wanted; journal::add(Via::Button, "BOOT", web::wanted ? "Увімкнути Wi-Fi" : "Вимкнути Wi-Fi"); break;
    case BootButton::StandardNet: web::hold = true; journal::add(Via::Button, "BOOT", "Увімкнути стандартну мережу"); break;
    case BootButton::ResetAdmin: web::resetAdmin = true; journal::add(Via::Button, "BOOT", "Повернути пароль admin"); break;  // мережа лишається як була
    default: break;
  }
  if (wifiMode != wifiShown) {
    wifiShown = wifiMode;
    char text[48];
    snprintf(text, sizeof text, "%s %s", name(wifiShown), wifiAddress);
    shell.event("wifi", text);
  }

  bool hall = vr > HALL_ALIVE && vf > HALL_ALIVE;
  bool posOk = hall && config.carriage.position(vr, vf, pos);
  DualIn in = {{digitalRead(SWITCH_IN[0]) == FILAMENT_LEVEL, digitalRead(SWITCH_IN[1]) == FILAMENT_LEVEL}, digitalRead(SWITCH_COMMON) == FILAMENT_LEVEL,
               {buttons.a, buttons.b}, posOk, pos, {fedMm(0), fedMm(1)}};
  now = {in, vr, vf, {dual.speed[0], dual.speed[1]}, {dual.ready[0], dual.ready[1]}, wifiShown, hall};
  now.in.button[0] = button[0];
  now.in.button[1] = button[1];
  for (int i = 0; i < 64 && Serial.available(); i++) shell.put(Serial.read());
  shell.tick();
  httpShell.tick();
  if (chord) {
    bool on = !dual.automatic();
    const char* why = dual.setAutomatic(on, in);
    if (why) shell.event("refused", why);
    journal::add(Via::Button, "A+B", on ? "Увімкнути автоматику" : "Вимкнути автоматику", why);
  }

  static bool pressed[2] = {false, false};
  for (int i = 0; i < 2; i++) {
    if (in.button[i] && !pressed[i]) journal::add(Via::Button, i ? "B" : "A", "Натиснуто кнопку каналу");
    pressed[i] = in.button[i];
  }
  dual.update(dt, in);
  for (int i = 0; i < 2; i++) {
    Motor& m = motors[i];
    bool on = dual.motorOn(i);
    float v = on ? dual.speed[i] : 0;
    uint32_t rate = (uint32_t)(fabsf(v) * stepsPerMm);
    int dir = v < 0 ? -1 : 1;
    if (rate && dir != m.dir) {  // напрямок міняємо лише між кроками
      m.rate = 0;
      delayMicroseconds(60);
      setDir(i, dir);
    }
    m.rate = rate;
    digitalWrite(PIN_EN[i], on ? LOW : HIGH);
  }
  digitalWrite(SIGNAL, dual.signal != (config.signalInvert > 0.5f) ? LOW : HIGH);  // HIGH: оптрон відкритий
  // Записуємо до першого кроку нової нитки, dual сам тримає мотори, доки не запишемо.
  if (dual.needWrite() && still()) store.putUChar("dual", dual.flash = dual.saved().pack());
  watchDrivers();

  static Watcher watcher;
  static char alert[sizeof Note::text];
  if (watcher.update(dt, dual, now.in.common, now.in.filament, alert)) { tg::push(alert); journal::board(alert); }

  // Обмін зі сторінкою. Швидкості діють одразу, струм, напрямок і режим після зупинки мотора.
  bool fresh = false, request = false;
  static char line[sizeof web::line];
  if (xSemaphoreTake(web::lock, 0)) {
    web::live = {{dual.ch[0].state, dual.ch[1].state}, dual.automatic() ? dual.swap.state : Swap::Run, now.in, {dual.speed[0], dual.speed[1]},
                 {dual.ready[0], dual.ready[1]}, dual.automatic(), dual.forgotten(), dual.signal, hall, dual.waiting(), dual.now.active,
                 (int8_t)dual.owner(), (uint8_t)showOf(dual, now.in.common, now.in.filament, dual.ready)};
    if (web::changed) { config = web::config; web::changed = false; fresh = true; }
    else if (toPage) { web::config = config; toPage = false; }
    if (web::usersChanged) { web::usersChanged = false; usersUnsaved = true; }
    if (web::netChanged) { net = web::net; web::netChanged = false; netUnsaved = true; netToWeb = false; }
    else if (netToWeb) { web::net = net; web::reload = true; netToWeb = false; }
    wifiMode = web::mode;
    if (web::upgrade == web::Upgrade::Ask && still() && !dual.motorOn(0) && !dual.motorOn(1) && !dual.automatic() && !dual.waiting() &&
        !(newDriver || unsaved || netUnsaved || usersUnsaved || tgUnsaved)) web::upgrade = web::Upgrade::Go;
    strcpy(wifiAddress, web::address);
    if (web::job == web::Job::Waiting) { strcpy(line, web::line); httpShell.role = web::lineRole; strcpy(httpShell.who, web::lineUser); http.via = web::lineVia; web::job = web::Job::Running; request = true; }
    xSemaphoreGive(web::lock);
  }
  if (fresh) { dual.configure(config.feed, config.pathMm); newDriver = unsaved = true; }
  if (xSemaphoreTake(tg::lock, 0)) {
    if (tg::dirty) { tg::dirty = false; tgUnsaved = true; }
    xSemaphoreGive(tg::lock);
  }
  if (request) {
    http.out = "";
    http.open = true;
    for (const char* p = line; *p; p++) httpShell.put(*p);
    httpShell.put('\n');
    http.open = false;
    xSemaphoreTake(web::lock, portMAX_DELAY);  // друга задача тримає його лише мікросекунди
    web::answer = http.out;
    web::job = web::Job::Done;
    xSemaphoreGive(web::lock);
  }
  if (newDriver && still()) applyDrivers();
  if (unsaved && still()) saveAll();
  if (netUnsaved && still()) saveNet();
  if (usersUnsaved && still()) saveUsers();
  if (tgUnsaved && still()) saveTelegram();

  static Color shown = {1, 2, 3};  // неможливий колір, щоб перший раз записати
  Color c = light(showOf(dual, now.in.common, now.in.filament, dual.ready), bootButton.hint, millis(), config.brightness / 100);
  if (!(c == shown)) {
    shown = c;
    rgbLedWriteOrdered(LIGHT, LED_COLOR_ORDER_GRB, c.r, c.g, c.b);
    rgbLedWrite(RGB_LED, c.r, c.g, c.b);
  }
}
