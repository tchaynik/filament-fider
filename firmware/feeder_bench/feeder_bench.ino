// Стенд автоподавача: ESP32-S3 SuperMini, один TMC2209 з екструдером Creality K1, каретка, вхідний мікроперемикач.
// Плата в Arduino IDE: "ESP32S3 Dev Module", USB CDC On Boot: Enabled.
#include <Preferences.h>
#include "feeder.h"
#include "shell.h"
#include "tmc2209.h"
#include "web.h"

// Виводи каналу A
const int HALL_REAR = 1, HALL_FRONT = 2;
const int PIN_STEP = 4, PIN_DIR = 5, PIN_EN = 6;
const int SWITCH_IN = 12, BUTTON = 15;
const int TMC_TX = 17, TMC_RX = 18;
const int LED = 38;
const int BOOT = 0;       // під час роботи вмикає Wi-Fi, затиснута при ввімкненні: режим прошивання
const int RGB_LED = 48;   // світлодіод на платі: синій, коли Wi-Fi увімкнено

// Струм, швидкості й напрямок задаються на сторінці Wi-Fi, початкові значення в config.h і feeder.h
const float R_SENSE = 0.11;                   // резистори на модулі драйвера, Ом
const bool FILAMENT_LEVEL = LOW;              // рівень на вході, коли нитка є

const uint32_t TICK_HZ = 40000;

Feeder feeder;
Preferences store;
hw_timer_t* timer;
bool driverOk = false;
Config config;
bool newDriver = false;  // струм, напрямок і режим міняємо лише на стоячому моторі
bool toPage = false;   // сторінці Wi-Fi потрібна свіжа копія налаштувань
bool unsaved = false;  // у пам'ять пишемо лише коли мотор стоїть, бо запис гальмує кроки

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
}

void saveAll() {
  for (const Field& f : FIELDS) store.putFloat(f.key, f.at(config));
  unsaved = false;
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

// Залізо для команд, що приходять через USB.
struct Usb {
  uint32_t ms() { return millis(); }
  void write(const char* s) { Serial.write((const uint8_t*)s, strlen(s)); }
  int room() { return Serial.availableForWrite(); }
  bool linked() { return Serial; }
  Snapshot snapshot() { return now; }
  bool reg(uint8_t a, uint32_t& v) { return tmc::read(Serial1, millis, 0, a, v); }
  const char* trouble(uint32_t v) { return tmc::trouble(v); }
  void changed() { configChanged(); }
  bool calibrate(char c) { return ::calibrate(c); }
  bool driver() { applyDriver(); return driverOk; }
  void wifi(bool on) { web::wanted = on; }
} usb;
Shell<Usb> shell(usb, feeder, config);

void setup() {
  gpio_set_level((gpio_num_t)PIN_EN, 1);  // мотор вимкнено ще до налаштування виводу
  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_STEP, OUTPUT);
  pinMode(PIN_DIR, OUTPUT);
  pinMode(LED, OUTPUT);
  pinMode(SWITCH_IN, INPUT_PULLUP);
  pinMode(BUTTON, INPUT_PULLUP);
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
  applyDriver();
  shell.event("boot", driverOk ? "TMC2209 відповідає, список команд: help" : "TMC2209 не відповідає, перевірте 24 В, UART та адресу 0");
  web::begin();
  web::config = config;

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTick);
  timerAlarm(timer, 1000000 / TICK_HZ, true, 0);
}

void loop() {
  static uint32_t last = micros();
  static float buttonS = 0, bootS = 0;
  static bool button = false, boot = false, wifiShown = false;
  uint32_t us = micros();
  if (us - last < 2000) return;  // 500 разів за секунду
  float dt = (us - last) * 1e-6f;
  last = us;

  float vr = volts(HALL_REAR), vf = volts(HALL_FRONT), pos = 0;
  bool raw = digitalRead(BUTTON) == LOW;
  buttonS = raw == button ? 0 : buttonS + dt;
  if (buttonS > 0.03f) { button = raw; buttonS = 0; }

  raw = digitalRead(BOOT) == LOW;
  bootS = raw == boot ? 0 : bootS + dt;
  if (bootS > 0.05f) {
    boot = raw;
    bootS = 0;
    if (boot) web::wanted = !web::wanted;
  }
  if (web::wanted != wifiShown) {
    wifiShown = web::wanted;
    rgbLedWrite(RGB_LED, 0, 0, wifiShown ? 30 : 0);
    shell.event("wifi", wifiShown ? "увімкнено, http://192.168.4.1" : "вимкнено");
  }

  bool filament = digitalRead(SWITCH_IN) == FILAMENT_LEVEL;
  bool posOk = config.carriage.position(vr, vf, pos);
  float fed = fedMm();
  now = {pos, now.speed, fed, vr, vf, posOk, filament, driverOk, button, wifiShown};
  for (int i = 0; i < 64 && Serial.available(); i++) shell.put(Serial.read());
  shell.tick();

  float v = feeder.update(dt, filament, button && driverOk, posOk, pos, fed);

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
  char todo = 0;
  bool fresh = false;
  if (xSemaphoreTake(web::lock, 0)) {
    web::live = {feeder.state, pos, v, fed, posOk, filament, driverOk};
    todo = web::command;
    web::command = 0;
    if (web::changed) { config = web::config; web::changed = false; fresh = true; }
    else if (toPage) { web::config = config; toPage = false; }
    xSemaphoreGive(web::lock);
  }
  if (todo == 's') feeder.stop();
  else if (todo) calibrate(todo);
  if (fresh) { feeder.cfg = config.feed; newDriver = unsaved = true; }
  if (newDriver && stepRate == 0) applyDriver();
  if (unsaved && stepRate == 0) saveAll();

  // Світить: подача. Блимає: потрібна увага.
  bool trouble = !driverOk || feeder.state == State::Jam || feeder.state == State::NoSensor;
  digitalWrite(LED, trouble ? (millis() / 200) % 2 : on);
}
