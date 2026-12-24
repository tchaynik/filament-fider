// Стенд автоподавача: ESP32-S3 SuperMini, один TMC2209 з екструдером Creality K1, каретка, вхідний мікроперемикач.
// Плата в Arduino IDE: "ESP32S3 Dev Module", USB CDC On Boot: Enabled.
#include <Preferences.h>
#include "feeder.h"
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
const float MM_PER_REV = 6.9;                 // нитки за оберт мотора екструдера K1 (rotation_distance у прошивці K1)
const bool FILAMENT_LEVEL = LOW;              // рівень на вході, коли нитка є

const float STEPS_PER_MM = 200 * tmc::MICROSTEPS / MM_PER_REV;  // 231,9
const uint32_t TICK_HZ = 40000;

Feeder feeder;
Carriage carriage;
Preferences store;
hw_timer_t* timer;
bool driverOk = false;
Config config;
bool newDriver = false;  // струм і напрямок міняємо лише на стоячому моторі
bool unsaved = false;  // у пам'ять пишемо лише коли мотор стоїть, бо запис гальмує кроки

// Кроки рахує переривання, тому швидкість не залежить від решти програми.
volatile uint32_t stepRate = 0;  // кроків за секунду
volatile uint32_t stepCount = 0;

void ARDUINO_ISR_ATTR onTick() {
  static uint32_t acc = 0;
  static bool high = false;
  if (high) { digitalWrite(PIN_STEP, LOW); high = false; }
  acc += stepRate;
  if (acc >= TICK_HZ) {
    acc -= TICK_HZ;
    digitalWrite(PIN_STEP, HIGH);
    high = true;
    stepCount = stepCount + 1;
  }
}

float volts(int pin) {
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(pin);
  return mv / 8000.0f;
}

void startDriver() {
  driverOk = tmc::begin(Serial1, millis, 0, config.runAmps, config.holdAmps, R_SENSE);
  Serial.println(driverOk ? "TMC2209: OK" : "TMC2209: немає відповіді. Перевірте 24 В, UART та адресу 0.");
}

void help() {
  Serial.println("n: магніт знято (нуль)  0: каретка позаду  1: каретка попереду  s: стоп  d: драйвер  ?: довідка");
}

void load() {
  carriage.restRear = store.getFloat("rr", carriage.restRear);
  carriage.restFront = store.getFloat("rf", carriage.restFront);
  carriage.atRear = store.getFloat("a0", carriage.atRear);
  carriage.atFront = store.getFloat("a1", carriage.atFront);
  for (const Field& f : FIELDS) f.at(config) = store.getFloat(f.key, f.at(config));
}

void saveAll() {
  store.putFloat("rr", carriage.restRear);
  store.putFloat("rf", carriage.restFront);
  store.putFloat("a0", carriage.atRear);
  store.putFloat("a1", carriage.atFront);
  for (const Field& f : FIELDS) store.putFloat(f.key, f.at(config));
  unsaved = false;
}

void applyDriver() {
  newDriver = false;
  digitalWrite(PIN_DIR, config.invertDir > 0.5f ? HIGH : LOW);
  startDriver();
}

void command(char c, float vr, float vf) {
  float r;
  if (c == 'n') {
    carriage.restRear = vr; carriage.restFront = vf;
    unsaved = true;
    Serial.println("Нуль датчиків прийнято");
  } else if (c == '0' || c == '1') {
    if (!carriage.ratio(vr, vf, r)) { Serial.println("Магніта не видно"); return; }
    (c == '0' ? carriage.atRear : carriage.atFront) = r;
    unsaved = true;
    Serial.printf("Точку %c прийнято: %.2f\n", c, r);
  } else if (c == 's') {
    feeder.stop();
  } else if (c == 'd') startDriver();
  else if (c == '?') help();
}

void setup() {
  gpio_set_level((gpio_num_t)PIN_EN, 1);  // мотор вимкнено ще до налаштування виводу
  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_STEP, OUTPUT);
  pinMode(PIN_DIR, OUTPUT);
  pinMode(LED, OUTPUT);
  pinMode(SWITCH_IN, INPUT_PULLUP);
  pinMode(BUTTON, INPUT_PULLUP);
  pinMode(BOOT, INPUT_PULLUP);

  Serial.begin(115200);
  Serial1.begin(115200, SERIAL_8N1, TMC_RX, TMC_TX);
  store.begin("feeder", false);
  load();

  delay(1500);  // щоб монітор порту встиг під'єднатись
  feeder.cfg = config.feed;
  applyDriver();
  help();
  web::begin();
  web::config = config;

  timer = timerBegin(1000000);
  timerAttachInterrupt(timer, &onTick);
  timerAlarm(timer, 1000000 / TICK_HZ, true, 0);
}

void loop() {
  static uint32_t last = micros(), lastPrint = 0;
  static float buttonS = 0, bootS = 0;
  static bool button = false, boot = false, wifiShown = false;
  uint32_t now = micros();
  if (now - last < 2000) return;  // 500 разів за секунду
  float dt = (now - last) * 1e-6f;
  last = now;

  float vr = volts(HALL_REAR), vf = volts(HALL_FRONT), pos = 0;
  while (Serial.available()) command(Serial.read(), vr, vf);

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
  }

  bool filament = digitalRead(SWITCH_IN) == FILAMENT_LEVEL;
  bool posOk = carriage.position(vr, vf, pos);
  float fed = stepCount / STEPS_PER_MM;
  float v = feeder.update(dt, filament, button && driverOk, posOk, pos, fed);

  bool on = driverOk && feeder.motorOn();
  stepRate = on ? (uint32_t)(v * STEPS_PER_MM) : 0;
  digitalWrite(PIN_EN, on ? LOW : HIGH);

  // Обмін зі сторінкою. Швидкості діють одразу, струм і напрямок після зупинки мотора.
  char todo = 0;
  bool fresh = false;
  if (xSemaphoreTake(web::lock, 0)) {
    web::live = {feeder.state, pos, on ? v : 0.0f, fed, posOk, filament, driverOk};
    todo = web::command;
    web::command = 0;
    if (web::changed) { config = web::config; web::changed = false; fresh = true; }
    xSemaphoreGive(web::lock);
  }
  if (todo) command(todo, vr, vf);
  if (fresh) { feeder.cfg = config.feed; newDriver = unsaved = true; }
  if (newDriver && stepRate == 0) applyDriver();
  if (unsaved && stepRate == 0) saveAll();

  // Світить: подача. Блимає: потрібна увага.
  bool trouble = !driverOk || feeder.state == State::Jam || feeder.state == State::NoSensor;
  digitalWrite(LED, trouble ? (millis() / 200) % 2 : on);

  if (millis() - lastPrint >= 200) {
    lastPrint = millis();
    Serial.printf("%s нитка=%d каретка=%.2f%s швидкість=%.1f подано=%.0f холл=%.2f/%.2f\n",
                  name(feeder.state), filament, pos, posOk ? "" : "?", on ? v : 0.0f, fed, vr, vf);
  }
}
