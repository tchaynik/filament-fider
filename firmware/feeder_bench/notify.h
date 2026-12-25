// Про що повідомляти людину і як розмовляти з Telegram. Без Arduino, щоб перевірити на ПК. Надсилає telegram.h.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dual.h"

struct Note {
  char text[320];
  uint32_t ms;  // коли сталося
};

// Дивиться на обидва канали й каже, коли людині час підійти. Лише в автоматиці: у ручному режимі людина поруч.
class Watcher {
 public:
  // Викликати щоциклу. true: у text нове повідомлення.
  bool update(float dt, const Dual& d, bool common, const bool filament[2], char (&text)[320]) {
    bool was = auto_;
    int from = active_;
    auto_ = d.automatic();
    active_ = d.now.active;
    if (was && from >= 0) {
      if (auto_ && active_ == !from) return say(text, "Котушка %c закінчилась, друк іде з котушки %c.\n%s", 'A' + from, 'A' + active_,
                                                filament[from] ? "Нова котушка вже в резерві." : "Заправте нову котушку в резерв, щоб друк не зупинився наступного разу.");
      if (!auto_ && active_ < 0) return say(text, "Автоматика вимкнулась: спільний датчик C перестав бачити нитку.\nЯкщо ви самі витягли нитку, все гаразд. Якщо ні, перевірте датчик C і котушку %c.", 'A' + from);
    }
    if (empty_.update(dt, auto_ && d.now.phase != Phase::Own && d.swap.state == Swap::WaitClear && !common && !filament[0] && !filament[1], 2))
      return say(text, "Нитка закінчилась, резервної котушки немає. Принтеру надіслано сигнал паузи.\nЗаправте котушку в канал A або B. Якщо принтер став на паузу, продовжте друк на ньому.");
    int i = d.owner() < 0 ? 0 : d.owner();
    bool jam = false;
    for (int k = 0; k < 2; k++) if (d.ch[k].state == State::Jam) { jam = true; i = k; }
    // Затор одразу після ввімкнення автоматики ще 15 с може виявитись хвостом нитки, див. Dual.
    if (jam_.update(dt, auto_ && jam, 16)) return say(text, "Затор у каналі %c, подачу зупинено.\nПеревірте котушку й трубку, потім натисніть кнопку %c на подавачі.", 'A' + i, 'A' + i);
    if (fault_.update(dt, auto_ && d.swap.fault(), 3)) {
      const char* why = d.swap.state == Swap::NotReached ? "нова нитка не дійшла до виходу, перевірте, чи не застряг кінчик"
                        : d.swap.state == Swap::Slip     ? "мотор прослизає, перевірте притиск нитки"
                                                         : "каретку не видно, перевірте магніт і датчики Холла";
      return say(text, "Подачу зупинено: %s.\nПотім натисніть кнопку будь-якого каналу на подавачі.", why);
    }
    if (driver_.update(dt, auto_ && !d.ready[i], 5)) return say(text, "Драйвер мотора %c не відповідає, подачу зупинено.\nПеревірте живлення 24 В і дроти.", 'A' + i);
    return false;
  }

 private:
  // Спрацьовує один раз, коли умова протрималась hold секунд. Знову лише після 10 с без неї.
  struct Alarm {
    float on = 0, off = 0;
    bool sent = false;
    bool update(float dt, bool now, float hold) {
      if (now) { on += dt; off = 0; } else { off += dt; on = 0; }
      if (off > 10) sent = false;
      if (sent || on < hold) return false;
      return sent = true;
    }
  };
  Alarm empty_, jam_, fault_, driver_;
  bool auto_ = false;
  int active_ = -1;

  template <class... A>
  static bool say(char (&t)[320], const char* f, A... a) { snprintf(t, sizeof t, f, a...); return true; }
  static bool say(char (&t)[320], const char* f) { snprintf(t, sizeof t, "%s", f); return true; }
};

// Хто під'єднав свій Telegram. Права щоразу беруться зі списку користувачів за іменем login.
struct TgLink {
  int64_t user = 0;  // людина в Telegram, 0: вільно
  int64_t chat = 0;  // куди писати: особистий чат або група
  char login[17] = "";
};
struct TgConfig {
  static const int LINKS = 8;
  char token[64] = "";
  TgLink link[LINKS];

  int count() const { int n = 0; for (auto& l : link) n += l.user != 0; return n; }
  const TgLink* find(int64_t user) const { for (auto& l : link) if (user && l.user == user) return &l; return nullptr; }
  bool add(int64_t user, int64_t chat, const char* login) {
    TgLink* to = const_cast<TgLink*>(find(user));
    for (auto& l : link) if (!to && !l.user) to = &l;
    if (!to) return false;
    to->user = user;
    to->chat = chat;
    snprintf(to->login, sizeof to->login, "%s", login);
    return true;
  }
  void remove(const char* login) { for (auto& l : link) if (!strcmp(l.login, login)) l = TgLink(); }
  void removeChat(int64_t chat) { for (auto& l : link) if (l.chat == chat) l = TgLink(); }
  void rename(const char* from, const char* to) { for (auto& l : link) if (l.user && !strcmp(l.login, from)) snprintf(l.login, sizeof l.login, "%s", to); }
};

// Токен іде в адресу запиту, тому дозволено лише символи, які бувають у токенах.
inline const char* badToken(const char* t) {
  const char* c = strchr(t, ':');
  size_t n = strlen(t);
  bool good = c && c - t >= 5 && n - (c - t) > 20 && n < sizeof(TgConfig::token) && strspn(t, "0123456789") == size_t(c - t) &&
              strspn(c + 1, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") == strlen(c + 1);
  return good ? nullptr : "це не схоже на токен: він має вигляд 123456789:AAH... і довжину близько 46 символів";
}

// Відповіді Telegram. Шукаємо поле саме на своєму рівні: у повідомлення вкладено й чуже, на яке відповіли.
namespace tgjson {
inline const char* skipString(const char* p) {
  for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
  return *p ? p + 1 : p;
}
inline const char* skipSpace(const char* p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }
inline const char* skipValue(const char* p) {
  if (*p == '"') return skipString(p);
  int depth = 0;
  while (*p) {
    if (*p == '"') { p = skipString(p); continue; }
    if (*p == '{' || *p == '[') depth++;
    else if (*p == '}' || *p == ']') { if (!depth) return p; if (!--depth) return p + 1; }
    else if (*p == ',' && !depth) return p;
    p++;
  }
  return p;
}
// Значення поля об'єкта або nullptr.
inline const char* get(const char* obj, const char* key) {
  if (!obj || *obj != '{') return nullptr;
  size_t n = strlen(key);
  for (const char* p = skipSpace(obj + 1); *p == '"';) {
    const char *k = p + 1, *e = skipString(p);
    p = skipSpace(e);
    if (*p != ':') return nullptr;
    p = skipSpace(p + 1);
    if (size_t(e - 1 - k) == n && !strncmp(k, key, n)) return p;
    p = skipSpace(skipValue(p));
    if (*p == ',') p = skipSpace(p + 1);
  }
  return nullptr;
}
inline int64_t number(const char* v) { return v ? strtoll(v, nullptr, 10) : 0; }
inline bool word(const char* v, char* out, size_t size) {
  out[0] = 0;
  if (!v || *v != '"') return false;
  size_t n = strcspn(++v, "\"");
  if (n >= size) return false;
  memcpy(out, v, n);
  out[n] = 0;
  return true;
}

struct Update { int64_t id = 0, chat = 0, user = 0; bool group = false; char text[80] = "", arg[80] = ""; };  // text: команда без / й імені бота
inline bool update(const char* s, Update& u) {
  const char* r = get(s, "result");
  if (!r || *r != '[') return false;
  r = skipSpace(r + 1);
  u.id = number(get(r, "update_id"));
  if (!u.id) return false;
  const char *m = get(r, "message"), *from = get(m, "from"), *bot = get(from, "is_bot"), *type = get(get(m, "chat"), "type");
  u.chat = number(get(get(m, "chat"), "id"));
  u.group = type && strncmp(type, "\"private\"", 9);
  if (bot && *bot == 'f') u.user = number(get(from, "id"));  // анонімні адміни групи всі пишуть від одного бота, їх не розрізнити
  char t[80];
  if (!word(get(m, "text"), t, sizeof t)) return true;
  char* p = t;
  if (*p == '\\') p++;  // "\/start"
  if (*p != '/') { snprintf(u.arg, sizeof u.arg, "%s", p); return true; }
  size_t n = strcspn(++p, " @");
  snprintf(u.text, sizeof u.text, "%.*s", (int)n, p);
  p += strcspn(p, " ");
  while (*p == ' ') p++;
  snprintf(u.arg, sizeof u.arg, "%s", p);
  return true;
}

// Текст як рядок JSON, без лапок навколо.
inline void escape(const char* s, char* out, size_t size) {
  size_t n = 0;
  for (; *s && n + 3 < size; s++) {
    if (*s == '\n') { out[n++] = '\\'; out[n++] = 'n'; continue; }
    if (*s == '"' || *s == '\\') out[n++] = '\\';
    out[n++] = *s;
  }
  out[n] = 0;
}
}  // namespace tgjson
