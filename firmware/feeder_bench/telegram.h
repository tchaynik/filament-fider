// Telegram-бот: сповіщення й кілька команд. Окрема задача: повільний інтернет не гальмує ні мотори, ні сторінку.
// Керувати може лише людина, яка під'єднала свій Telegram зі сторінки подавача, з тими самими правами, що й там.
// Токен і під'єднаних зберігає в пам'яті плати головний цикл, у репозиторії їх немає.
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include "journal.h"
#include "notify.h"
#include "users.h"

namespace tg {
enum class Bot : uint8_t { None, Checking, Ok, BadToken };

struct Info {
  Bot bot = Bot::None;
  char name[33] = "";          // ім'я бота без @
  char code[9] = "";           // одноразовий код, порожній, коли нікого не чекаємо
  char login[17] = "";         // чий це код
  int chats = 0, waiting = 0;  // waiting: скільки повідомлень ще не надіслано
  bool online = false, delivered = false;
  const char* error = "";      // чому не вийшло останнє
};

SemaphoreHandle_t lock;  // захищає все до порожнього рядка
TgConfig config;
Info info;
bool dirty = false;      // config треба записати, це робить головний цикл
uint32_t version = 0;    // зростає, коли змінили токен
uint32_t codeAt = 0;
bool codeFresh = false;

QueueHandle_t queue;
// Надсилає запит і повертає код HTTP, або -1, якщо зв'язку немає. Справжній у https.h.
int (*request)(const char* url, const char* body, String& reply) = nullptr;
// Решта подавача, задає web.h. Роль None: такого користувача немає або його вимкнено.
Role (*roleFor)(const char* login) = nullptr;
bool (*execute)(const char* line, Role role, const char* login, String& answer) = nullptr;
String (*describe)() = nullptr;

struct Guard {
  Guard() { xSemaphoreTake(lock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(lock); }
};

// Не чекає: можна викликати з головного циклу.
bool push(const char* text) {
  Note n;
  strlcpy(n.text, text, sizeof n.text);
  n.ms = millis();
  return xQueueSend(queue, &n, 0);
}

Info state() { Guard g; Info i = info; i.chats = config.count(); return i; }

void openCode(const char* login) {  // під Guard
  strlcpy(info.login, login, sizeof info.login);
  uint8_t r[4];
  esp_fill_random(r, sizeof r);
  snprintf(info.code, sizeof info.code, "%02x%02x%02x%02x", r[0], r[1], r[2], r[3]);
  codeAt = millis();
  codeFresh = true;
}

// Повертає причину відмови або nullptr.
const char* setToken(const char* t, const char* login) {
  if (const char* why = badToken(t)) return why;
  Guard g;
  config = TgConfig();
  strlcpy(config.token, t, sizeof config.token);
  info = Info();
  info.bot = Bot::Checking;
  openCode(login);
  version++;
  dirty = true;
  return nullptr;
}
// Код діє 15 хвилин і лише раз. Хто надішле його боту, той отримає права користувача login.
const char* link(const char* login) {
  if (roleFor(login) == Role::None) return "немає такого користувача";
  Guard g;
  if (!config.token[0]) return "спершу вставте токен";
  openCode(login);
  info.error = "";
  return nullptr;
}
void unlink(const char* login) {
  {
    Guard g;
    config.remove(login);
    if (!strcmp(info.login, login)) info.code[0] = 0;
    dirty = true;
  }
}
// Після зміни в списку користувачів: видалений не має лишити права наступному з тим самим іменем.
void userEdited(char what, const char* login, const char* to) {
  if (what != 'd' && what != 'n') return;
  Guard g;
  if (what == 'd') config.remove(login); else config.rename(login, to);
  if (!strcmp(info.login, login)) info.code[0] = 0;
  dirty = true;
}
const char* test() {
  {
    Guard g;
    if (!config.count()) return "спершу під'єднайте свій Telegram";
    info.delivered = false;
    info.error = "";
  }
  return push("Пробне повідомлення: подавач на зв'язку.") ? nullptr : "черга повідомлень повна";
}
void off() {
  Guard g;
  config = TgConfig();
  info = Info();
  version++;
  dirty = true;
}

// Команди USB та HTTP: t(токен), l(під'єднати чат), p(пробне), 0(вимкнути).
const char* run(char what, const char* token, const char* login) {
  if (what == 't') return setToken(token, login);
  if (what == 'l') return link(login);
  if (what == 'p') return test();
  off();
  return nullptr;
}

// Усе, що робить задача. step() викликають часто, він сам вирішує, чи час для запиту.
class Worker {
 public:
  void step(bool online) {
    TgConfig c;
    Bot bot;
    bool code;
    uint32_t now = millis();
    {
      Guard g;
      if (info.code[0] && now - codeAt > CODE_MS) info.code[0] = 0;
      c = config;
      bot = info.bot;
      code = info.code[0];
      if (version != seen_) { seen_ = version; count_ = fails_ = 0; pause_ = 0; heard_ = false; }
      if (codeFresh) { codeFresh = false; pause_ = 0; }
      if (c.token[0] && bot == Bot::None) bot = info.bot = Bot::Checking;
      info.online = online;
      info.waiting = count_;
    }
    for (Note n; xQueueReceive(queue, &n, 0);) if (c.count()) add(n);
    while (count_ && now - list_[0].n.ms > OLD_MS) drop();
    if (!c.token[0] || !online || bot == Bot::BadToken || now - last_ < pause_) return;
    if (bot == Bot::Checking) check(c);
    else if (count_) deliver(c);
    else if (code || c.count()) listen(c);
    else return;
    last_ = millis();
  }

 private:
  static const uint32_t CODE_MS = 15 * 60000, OLD_MS = 12 * 3600000, LATE_MS = 2 * 60000, GAP_MS = 60000, SURE_MS = 60000;
  static const int MAX = 8;
  struct Item { Note n; uint8_t done; };  // done: кому вже надіслано, біт на людину
  Item list_[MAX];
  int count_ = 0, fails_ = 0;
  uint32_t seen_ = 0, last_ = 0, pause_ = 0;
  int64_t offset_ = 0;
  bool heard_ = false;       // чи читали вже повідомлення без перерви у зв'язку
  uint32_t heardAt_ = 0, refusedAt_ = 0, sureAt_ = 0;
  int64_t sure_ = 0;         // хто просив продовжити й має підтвердити

  void add(const Note& n) {
    if (count_ == MAX) drop();  // без інтернету лишаємо найновіші
    list_[count_++] = {n, 0};
  }
  void drop() { for (int i = 1; i < count_; i++) list_[i - 1] = list_[i]; count_--; }

  int call(const TgConfig& c, const char* method, const char* body, String& reply) {
    char url[128];
    snprintf(url, sizeof url, "https://api.telegram.org/bot%s/%s", c.token, method);
    return request(url, body, reply);
  }
  // Спільне для всіх запитів. true: можна продовжувати.
  bool good(int code) {
    if (code == 200) { fails_ = 0; pause_ = 300; return true; }
    const char* why = code == 401 || code == 404 ? "Telegram не визнає цей токен"
                      : code == 409              ? "цим ботом уже користується інша програма, створіть для подавача окремого"
                      : code == 403              ? "бота заблоковано в Telegram"
                      : code < 0                 ? "немає зв'язку з Telegram, пробую ще"
                                                 : "Telegram тимчасово відмовив, пробую ще";
    if (fails_ < 6) fails_++;
    pause_ = 2000u << fails_;  // від 4 с до 2 хв
    Guard g;
    if (version != seen_) return false;
    info.error = why;
    if (code == 401 || code == 404) info.bot = Bot::BadToken;
    return false;
  }

  void check(const TgConfig& c) {
    String r;
    char name[33];
    if (!good(call(c, "getMe", "{}", r)) || !tgjson::word(tgjson::get(tgjson::get(r.c_str(), "result"), "username"), name, sizeof name)) return;
    String ignore;
    call(c, "setMyCommands", "{\"commands\":[{\"command\":\"status\",\"description\":\"Що зараз відбувається\"},{\"command\":\"pause\",\"description\":\"Зупинити подачу\"},"
         "{\"command\":\"resume\",\"description\":\"Продовжити подачу\"},{\"command\":\"help\",\"description\":\"Що вміє бот\"}]}", ignore);
    Guard g;
    if (version != seen_) return;
    strcpy(info.name, name);
    info.bot = Bot::Ok;
    info.error = "";
  }

  int say(const TgConfig& c, int64_t chat, const char* text) {
    char safe[1000], body[1100];
    tgjson::escape(text, safe, sizeof safe);
    snprintf(body, sizeof body, "{\"chat_id\":%lld,\"text\":\"%s\"}", (long long)chat, safe);
    String r;
    return call(c, "sendMessage", body, r);
  }

  void deliver(const TgConfig& c) {
    Item& m = list_[0];
    char text[420];
    uint32_t age = millis() - m.n.ms;
    strcpy(text, m.n.text);
    if (age > LATE_MS) snprintf(text, sizeof text, "%s\n\nЦе сталося %lu хв тому, раніше не було зв'язку.", m.n.text, (unsigned long)(age / 60000));
    for (int i = 0; i < TgConfig::LINKS; i++) {
      const TgLink& l = c.link[i];
      if (!l.user || (m.done >> i & 1) || roleFor(l.login) == Role::None) continue;
      bool twice = false;  // двоє з однієї групи: одне повідомлення
      for (int k = 0; k < i; k++) twice |= c.link[k].chat == l.chat && (m.done >> k & 1);
      int code = twice ? 200 : say(c, l.chat, text);
      if (code == 403 || code == 400) {  // чат видалено або бота заблоковано: іншим це не заважає
        good(403);
        pause_ = 300;
        journal::add(Via::Telegram, l.login, "Telegram від'єднано: бота заблоковано або чат видалено");
        Guard g;
        if (version == seen_) { config.removeChat(l.chat); dirty = true; }
      } else if (!good(code)) return;
      else { Guard g; info.delivered = true; info.error = ""; }
      m.done |= 1 << i;
    }
    drop();
  }

  void listen(const TgConfig& c) {
    // Після ввімкнення або перерви бачимо лише останнє з давніх повідомлень, і команду з нього не виконуємо.
    bool stale = !heard_ || millis() - heardAt_ > GAP_MS;
    char body[120];
    snprintf(body, sizeof body, "{\"offset\":%lld,\"limit\":1,\"timeout\":%d,\"allowed_updates\":[\"message\"]}", (long long)(stale ? -1 : offset_), stale ? 0 : 10);
    String r;
    tgjson::Update u;
    if (!good(call(c, "getUpdates", body, r))) return;
    { Guard g; info.error = ""; }
    heard_ = true;
    heardAt_ = millis();
    if (!tgjson::update(r.c_str(), u)) { if (stale) offset_ = 0; return; }
    offset_ = u.id + 1;
    if (u.chat && u.user) answer(c, u, stale);
  }

  void answer(const TgConfig& c, const tgjson::Update& u, bool stale) {
    if (join(c, u)) return;
    const TgLink* l = c.find(u.user);
    Role role = l ? roleFor(l->login) : Role::None;
    auto is = [&](const char* s) { return !strcmp(u.text, s); };
    bool known = is("status") || is("pause") || is("resume") || is("yes");
    if (role == Role::None) {
      char who[28];
      snprintf(who, sizeof who, "id %lld", (long long)u.user);
      if (known) {
        char what[120];
        snprintf(what, sizeof what, "Команда /%s", u.text);
        journal::add(Via::Telegram, who, what, "невідома людина");
      }
      if ((known || is("start")) && millis() - refusedAt_ > 5000) {
        refusedAt_ = millis();
        say(c, u.chat, "Я вас не знаю. Увійдіть на сторінку подавача, відкрийте Профіль і під'єднайте Telegram.");
      }
      return;
    }
    if (!known) {
      if (u.text[0] || !u.group) say(c, u.chat, "/status що зараз відбувається\n/pause зупинити подачу\n/resume продовжити подачу");
      return;
    }
    if (is("status")) {
      say(c, u.chat, describe().c_str());
      return;
    }
    const char* did = is("pause") ? "Команда /pause" : "Команда /resume";
    char what[200];
    auto refuse = [&](const char* why, bool write = true) {
      if (write) journal::add(Via::Telegram, l->login, did, why);
      snprintf(what, sizeof what, "Не вийшло: %s.", why);
      say(c, u.chat, what);
    };
    if (stale) return refuse("зв'язку не було, команда могла застаріти, надішліть ще раз");
    if (role < Role::Operator) return refuse("ваша роль дозволяє лише /status");
    bool sure = sure_ == u.user && millis() - sureAt_ < SURE_MS;
    if (is("pause")) sure_ = 0;
    if (is("resume")) {
      sure_ = u.user;
      sureAt_ = millis();
      say(c, u.chat, "Мотори можуть рушити. Якщо біля шестерень немає рук, надішліть /yes протягом хвилини.");
      return;
    }
    if (is("yes")) {
      if (!sure) return refuse("спершу надішліть /resume");
      sure_ = 0;
    }
    String reply;
    char error[120] = "";
    if (!execute(is("pause") ? "stop" : "auto on", role, l->login, reply)) return refuse("подавач зайнятий, спробуйте ще раз");
    const char* ok = tgjson::get(reply.c_str(), "ok");
    if (!ok || *ok != 't') {
      tgjson::word(tgjson::get(reply.c_str(), "error"), error, sizeof error);
      return refuse(error[0] ? error : "подавач відмовив", false);  // цю відмову вже записав shell.h
    }
    say(c, u.chat, is("pause") ? "Подачу зупинено, автоматику вимкнено. Принтер про це не знає: якщо він друкує, поставте на паузу і його.\nПродовжити: /resume" : "Автоматику ввімкнено.");
  }

  // Код зі сторінки: /start КОД за посиланням або просто код.
  bool join(const TgConfig& c, const tgjson::Update& u) {
    if (!u.arg[0] || (u.text[0] && strcmp(u.text, "start"))) return false;
    char login[17];
    {
      Guard g;
      if (version != seen_ || !info.code[0] || strcmp(info.code, u.arg)) return false;
      strcpy(login, info.login);
      info.code[0] = 0;
      if (!config.add(u.user, u.chat, login)) { info.error = "під'єднано вже 8 людей, більше не можна"; return true; }
      dirty = true;
      info.error = "";
    }
    journal::add(Via::Telegram, login, u.group ? "Telegram під'єднано, сповіщення йдуть у групу" : "Telegram під'єднано");
    say(c, u.chat, "Готово, подавач під'єднано. Сюди приходитимуть повідомлення про котушки й затори.\n/status покаже, що зараз відбувається.");
    return true;
  }
};
Worker worker;

void task(void*) {
  bool clock = false;
  for (;;) {
    bool online = WiFi.status() == WL_CONNECTED;
    if (online && !clock) { clock = true; configTime(0, 0, "pool.ntp.org"); }  // час лише для журналу
    worker.step(online);
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
void begin() {
  lock = xSemaphoreCreateMutex();
  queue = xQueueCreate(4, sizeof(Note));
}
void start() { xTaskCreatePinnedToCore(task, "telegram", 12288, nullptr, 1, nullptr, 0); }
}  // namespace tg
