// Стенд автоподавача: ESP32-S3 SuperMini, один TMC2209 з екструдером Creality K1, каретка, мікроперемикачі каналу й спільний.
// Плата в Arduino IDE: "ESP32S3 Dev Module", USB CDC On Boot: Enabled.
#include <Preferences.h>
#include "buttons.h"
#include "feeder.h"
#include "light.h"
#include "shell.h"
#include "tmc2209.h"
#include "web.h"

// Виводи каналу A
const int HALL_REAR = 1, HALL_FRONT = 2;
const int PIN_STEP = 4, PIN_DIR = 5, PIN_EN = 6;
const int SWITCH_IN = 12, SWITCH_COMMON = 14, BUTTON = 15, BUTTON_B = 16;
const int TMC_TX = 17, TMC_RX = 18;
const int LIGHT = 38;     // індикатор на боковій панелі над BOOT: один WS2812B зі стрічки
const int BOOT = 0;       // під час роботи вмикає Wi-Fi, затиснута при ввімкненні: режим прошивання
const int RGB_LED = 48;   // такий самий світлодіод на платі, повторює індикатор

// Струм, швидкості й напрямок задаються на сторінці Wi-Fi, початкові значення в config.h і feeder.h
const float R_SENSE = 0.11;                   // резистори на модулі драйвера, Ом
const bool FILAMENT_LEVEL = LOW;              // рівень на вході, коли нитка є

const uint32_t TICK_HZ = 40000;

Feeder feeder;
Preferences store;
hw_timer_t* timer;
bool driverOk = false;
bool savedAuto = false;  // режим, записаний у пам'ять
Config config;
NetConfig net;
bool newDriver = false;  // струм, напрямок і режим міняємо лише на стоячому моторі
bool toPage = false;     // сторінці Wi-Fi потрібна свіжа копія налаштувань
bool netUnsaved = false, netToWeb = false, usersUnsaved = false;
bool unsaved = false;    // у пам'ять пишемо лише коли мотор стоїть, бо запис гальмує кроки

// Кроки рахує переривання, тому швидкість не залежить від решти програми.
volatile uint32_t stepRate = 0;  // кроків за секунду
volatile int32_t stepCount = 0;
volatile int8_t stepDir = 1;

void ARDUINO_ISR_ATTR onTick() {
  static uint32_t acc = 0;
  static bool high = false;
  if (high) { digitalWrite(PIN_STEP, LOW); high = false; }
  acc += stepRate;
  if (acc >= TICK_HZ) {
    acc -= TICK_HZ;
    digitalWrite(PIN_STEP, HIGH);
    high = true;
    stepCount = stepCount + stepDir;
  }
}

float volts(int pin) {
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(pin);
  return mv / 8000.0f;
}

float stepsPerMm = 0, fedBase = 0;
float fedMm() { return fedBase + stepCount / stepsPerMm; }

// Лише коли мотор стоїть.
void setDir(int dir) {
  stepDir = dir;
  digitalWrite(PIN_DIR, (config.invertDir > 0.5f) != (dir < 0) ? HIGH : LOW);
}

void applyDriver() {
  newDriver = false;
  float fed = stepsPerMm ? fedMm() : 0;
  stepsPerMm = 200 * tmc::MICROSTEPS / config.mmPerRev;  // 231,9 для 6,9 мм
  noInterrupts();
  stepCount = 0;
  interrupts();
  fedBase = fed;
  setDir(1);
  driverOk = tmc::begin(Serial1, millis, 0, config.runAmps, config.holdAmps, R_SENSE, config.stealth > 0.5f);
}

void load() {
  for (const Field& f : FIELDS) f.at(config) = store.getFloat(f.key, f.at(config));
  char ssid[33], pass[64];
  if (store.getString("wssid", ssid, sizeof ssid) && store.getString("wpass", pass, sizeof pass)) setNet(net, store.getBool("wclient"), ssid, pass);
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
}

void saveUsers() {
  Users u;
  { web::Guard g; u = web::users; }
  store.putBytes("users", &u, sizeof u);
  usersUnsaved = false;
}

void saveNet() {
  store.putBool("wclient", net.client);
  store.putString("wssid", net.ssid);
  store.putString("wpass", net.pass);
  netUnsaved = false;
}

// Налаштування змінились не зі сторінки Wi-Fi.
void configChanged() {
  feeder.cfg = config.feed;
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
  bool reg(uint8_t a, uint32_t& v) { return tmc::read(Serial1, millis, 0, a, v); }
  const char* trouble(uint32_t v) { return tmc::trouble(v); }
  void changed() { configChanged(); }
  bool calibrate(char c) { return ::calibrate(c); }
  bool driver() { applyDriver(); return driverOk; }
  WifiInfo wifiInfo() { return {wifiMode, net.ssid, wifiAddress, net.client}; }
  Users users() { web::Guard g; return web::users; }
  const char* editUser(const cli::Request& r, const char* me) {
    Secret s;
    if (r.pass[0]) s = web::makeSecret(r.pass);
    web::Guard g;
    const char* why = ::editUser(web::users, r.what, r.user, r.role, s, r.name, me);
    if (!why) usersUnsaved = true;
    return why;
  }
  void wifi(const cli::Request& r) {
    if (r.what < 2) { web::wanted = r.what; return; }
    if (r.what == 'r') net = NetConfig();
    else setNet(net, r.what == 'c', r.ssid, r.pass);
    if (net.client) web::wanted = true;
    netUnsaved = netToWeb = true;
  }
};
struct Usb : Hardware {
  void write(const char* s) { Serial.write((const uint8_t*)s, strlen(s)); }
  int room() { return Serial.availableForWrite(); }
  bool linked() { return Serial; }
  bool streams() { return true; }
} usb;
struct Http : Hardware {
  String out;
  bool open = false;  // поза запитом відповідати нікому
  void write(const char* s) { if (open) out += s; }
  int room() { return 0; }
  bool linked() { return true; }
  bool streams() { return false; }
} http;
Shell<Usb> shell(usb, feeder, config);
Shell<Http> httpShell(http, feeder, config);

void setup() {
  gpio_set_level((gpio_num_t)PIN_EN, 1);  // мотор вимкнено ще до налаштування виводу
  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_STEP, OUTPUT);
  pinMode(PIN_DIR, OUTPUT);
  pinMode(SWITCH_IN, INPUT_PULLUP);
  pinMode(SWITCH_COMMON, INPUT_PULLUP);
  pinMode(BUTTON, INPUT_PULLUP);
  pinMode(BUTTON_B, INPUT_PULLUP);
  pinMode(BOOT, INPUT_PULLUP);

  // Якщо програма на комп'ютері перестала читати порт, подача не має на неї чекати.
  Serial.setTxBufferSize(4096);
  Serial.setTxTimeoutMs(1);
  Serial.begin(115200);
  Serial1.begin(115200, SERIAL_8N1, TMC_RX, TMC_TX);
  store.begin("feeder", false);
  load();

  delay(1500);  // щоб монітор порту встиг під'єднатись
  feeder.cfg = config.feed;
  feeder.automatic = savedAuto = store.getBool("auto");
  applyDriver();
  shell.event("boot", driverOk ? "TMC2209 відповідає, список команд: help" : "TMC2209 не відповідає, перевірте 24 В, UART та адресу 0");
  web::begin();
  web::config = config;
  web::net = net;
  loadUsers();
  web::wanted = net.client;  // власну точку доступу вмикає кнопка BOOT
  web::start();
  httpShell.setJson();

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTick);
  timerAlarm(timer, 1000000 / TICK_HZ, true, 0);
}

void loop() {
  static uint32_t last = micros();
  static float buttonS = 0, buttonBS = 0, bootS = 0;
  static bool button = false, buttonB = false, boot = false;
  static Buttons buttons;
  static BootButton bootButton;
  static Wifi wifiShown = Wifi::Off;
  uint32_t us = micros();
  if (us - last < 2000) return;  // 500 разів за секунду
  float dt = (us - last) * 1e-6f;
  last = us;

  float vr = volts(HALL_REAR), vf = volts(HALL_FRONT), pos = 0;
  bool raw = digitalRead(BUTTON) == LOW;
  buttonS = raw == button ? 0 : buttonS + dt;
  if (buttonS > 0.03f) { button = raw; buttonS = 0; }
  raw = digitalRead(BUTTON_B) == LOW;
  buttonBS = raw == buttonB ? 0 : buttonBS + dt;
  if (buttonBS > 0.03f) { buttonB = raw; buttonBS = 0; }
  if (buttons.update(dt, button, buttonB)) feeder.setAutomatic(!feeder.automatic);  // самій кнопці B поки нічим керувати

  raw = digitalRead(BOOT) == LOW;
  bootS = raw == boot ? 0 : bootS + dt;
  if (bootS > 0.05f) {
    boot = raw;
    bootS = 0;
  }
  switch (bootButton.update(dt, boot, web::wanted, wifiMode == Wifi::Standard)) {
    case BootButton::Toggle: web::wanted = !web::wanted; break;
    case BootButton::StandardNet: web::hold = true; break;
    case BootButton::ResetAdmin: web::resetAdmin = true; break;  // мережа лишається як була
    default: break;
  }
  if (wifiMode != wifiShown) {
    wifiShown = wifiMode;
    char text[48];
    snprintf(text, sizeof text, "%s %s", name(wifiShown), wifiAddress);
    shell.event("wifi", text);
  }

  bool filament = digitalRead(SWITCH_IN) == FILAMENT_LEVEL;
  bool common = digitalRead(SWITCH_COMMON) == FILAMENT_LEVEL;
  bool posOk = config.carriage.position(vr, vf, pos);
  float fed = fedMm();
  now = {pos, now.speed, fed, vr, vf, posOk, filament, driverOk, button, wifiShown, common};
  for (int i = 0; i < 64 && Serial.available(); i++) shell.put(Serial.read());
  shell.tick();
  httpShell.tick();

  // До руху, бо запис гальмує кроки. Режим змінився під час руху: запишемо після зупинки.
  if (feeder.automatic != savedAuto && stepRate == 0) store.putBool("auto", savedAuto = feeder.automatic);

  float v = feeder.update(dt, filament, common, buttons.a && driverOk, posOk, pos, fed);

  bool on = driverOk && feeder.motorOn();
  if (!on) v = 0;
  now.speed = v;
  uint32_t rate = (uint32_t)(fabsf(v) * stepsPerMm);
  int dir = v < 0 ? -1 : 1;
  if (rate && dir != stepDir) {  // напрямок міняємо лише між кроками
    stepRate = 0;
    delayMicroseconds(60);
    setDir(dir);
  }
  stepRate = rate;
  digitalWrite(PIN_EN, on ? LOW : HIGH);

  // Обмін зі сторінкою. Швидкості діють одразу, струм, напрямок і режим після зупинки мотора.
  bool fresh = false, request = false;
  static char line[sizeof web::line];
  if (xSemaphoreTake(web::lock, 0)) {
    web::live = {feeder.state, pos, v, fed, posOk, filament, driverOk, common, feeder.automatic, feeder.forgotten()};
    if (web::changed) { config = web::config; web::changed = false; fresh = true; }
    else if (toPage) { web::config = config; toPage = false; }
    if (web::usersChanged) { web::usersChanged = false; usersUnsaved = true; }
    if (web::netChanged) { net = web::net; web::netChanged = false; netUnsaved = true; netToWeb = false; }
    else if (netToWeb) { web::net = net; web::reload = true; netToWeb = false; }
    wifiMode = web::mode;
    strcpy(wifiAddress, web::address);
    if (web::job == web::Job::Waiting) { strcpy(line, web::line); httpShell.role = web::lineRole; strcpy(httpShell.who, web::lineUser); web::job = web::Job::Running; request = true; }
    xSemaphoreGive(web::lock);
  }
  if (fresh) { feeder.cfg = config.feed; newDriver = unsaved = true; }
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
  if (newDriver && stepRate == 0) applyDriver();
  if (unsaved && stepRate == 0) saveAll();
  if (netUnsaved && stepRate == 0) saveNet();
  if (usersUnsaved && stepRate == 0) saveUsers();

  static Color shown = {1, 2, 3};  // неможливий колір, щоб перший раз записати
  Color c = light(showOf(feeder, driverOk), bootButton.hint, millis(), config.brightness / 100);
  if (!(c == shown)) {
    shown = c;
    rgbLedWriteOrdered(LIGHT, LED_COLOR_ORDER_GRB, c.r, c.g, c.b);
    rgbLedWrite(RGB_LED, c.r, c.g, c.b);
  }
}
