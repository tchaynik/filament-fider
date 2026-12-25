// Користувачі, ролі та входи через Wi-Fi. Без Arduino, щоб перевірити на ПК.
// Паролі не зберігаються: лише сіль і хеш, їх рахує makeSecret у web.h.
#pragma once
#include <stdint.h>
#include <string.h>

// Кожна наступна роль може все, що й попередня.
enum class Role : uint8_t { None, Viewer, Operator, Expert, Admin };

const char* const ROLE_KEYS[] = {"none", "viewer", "operator", "expert", "admin"};
const char* const ROLE_NAMES[] = {"", "перегляд", "оператор", "експерт", "адмін"};

inline Role roleOf(const char* s) {
  for (int i = 1; i <= 4; i++) if (!strcmp(s, ROLE_KEYS[i])) return (Role)i;
  return Role::None;
}

struct Secret {
  uint8_t salt[16] = {}, hash[32] = {};
};

inline bool sameBytes(const void* a, const void* b, size_t n) {  // час не залежить від того, де відмінність
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= ((const uint8_t*)a)[i] ^ ((const uint8_t*)b)[i];
  return !d;
}

struct User {
  char name[17] = "";
  Role role = Role::None;  // None: місце вільне
  bool on = true;          // вимкнений лишається у списку, але увійти не може
  Secret secret;
};

// Назва й пароль у допустимих межах? Повертає причину відмови або nullptr.
inline const char* badName(const char* s) {
  size_t n = strlen(s);
  bool ok = n >= 1 && n <= 16;
  for (; *s; s++) ok &= (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '-' || *s == '.';
  return ok ? nullptr : "ім'я: від 1 до 16 латинських літер, цифр або знаків . _ -";
}
inline const char* badPassword(const char* s) {
  size_t n = strlen(s);
  for (const char* p = s; *p; p++) if ((uint8_t)*p < 32 || *p == 127) return "недозволений символ у паролі";
  return n >= 4 && n <= 63 ? nullptr : "пароль: від 4 до 63 символів";
}

// Лежить у пам'яті плати як є, тож зміна полів потребує нового VERSION.
struct Users {
  static const int MAX = 8;
  static const uint8_t VERSION = 1;
  uint8_t version = VERSION;
  User list[MAX];  // перше місце завжди в основного admin: його пароль повертає BOOT

  Users() {
    strcpy(list[0].name, "admin");
    list[0].role = Role::Admin;
  }

  User* find(const char* name) {
    for (User& u : list) if (u.role != Role::None && !strcmp(u.name, name)) return &u;
    return nullptr;
  }
  const char* add(const char* name, Role role, const Secret& s) {
    if (const char* e = badName(name)) return e;
    if (role == Role::None) return "роль: viewer, operator, expert або admin";
    if (find(name)) return "таке ім'я вже є";
    for (User& u : list) {
      if (u.role != Role::None) continue;
      u = User();
      strcpy(u.name, name);
      u.role = role;
      u.secret = s;
      return nullptr;
    }
    return "забагато користувачів, можна до 8";
  }
  const char* setSecret(const char* name, const Secret& s) {
    User* u = find(name);
    if (!u) return "немає такого користувача";
    u->secret = s;
    return nullptr;
  }
  // me: хто це робить. Сам собі адмін може змінити лише пароль. Для USB порожній рядок.
  const char* setRole(const char* name, Role role, const char* me) {
    User* u = find(name);
    if (!u) return "немає такого користувача";
    if (role == Role::None) return "роль: viewer, operator, expert або admin";
    if (role == u->role) return nullptr;
    if (const char* e = locked(*u, me)) return e;
    u->role = role;
    return nullptr;
  }
  const char* setOn(const char* name, bool on, const char* me) {
    User* u = find(name);
    if (!u) return "немає такого користувача";
    if (!on) if (const char* e = locked(*u, me)) return e;
    u->on = on;
    return nullptr;
  }
  const char* rename(const char* name, const char* to, const char* me) {
    User* u = find(name);
    if (!u) return "немає такого користувача";
    if (const char* e = badName(to)) return e;
    if (!strcmp(name, to)) return nullptr;
    if (const char* e = locked(*u, me)) return e;
    if (find(to)) return "таке ім'я вже є";
    strcpy(u->name, to);
    return nullptr;
  }
  const char* remove(const char* name, const char* me) {
    User* u = find(name);
    if (!u) return "немає такого користувача";
    if (const char* e = locked(*u, me)) return e;
    *u = User();
    return nullptr;
  }
  // Дані з пам'яті плати придатні?
  bool valid() const {
    if (version != VERSION || strcmp(list[0].name, "admin") || list[0].role != Role::Admin || !list[0].on) return false;
    for (const User& u : list) if (u.role > Role::Admin || !memchr(u.name, 0, sizeof u.name)) return false;
    return true;
  }

 private:
  const char* locked(const User& u, const char* me) const {
    if (&u == &list[0]) return "основному admin можна змінити лише пароль";
    if (!strcmp(u.name, me)) return "зі своїм записом так не можна, лише змінити пароль";
    return nullptr;
  }
};

// Одна дія над списком, літера з cli::Request::what.
inline const char* editUser(Users& list, char what, const char* name, Role role, const Secret& s, const char* to, const char* me) {
  switch (what) {
    case 'a': return list.add(name, role, s);
    case 'p': return list.setSecret(name, s);
    case 'l': return list.setRole(name, role, me);
    case 'n': return list.rename(name, to, me);
    case 'd': return list.remove(name, me);
    case '0': case '1': return list.setOn(name, what == '1', me);
  }
  return "невідома дія";
}

// Постійні ключі для програм, не більше одного на користувача. Самого ключа плата не знає, лише хеш.
// Ключ належить тому, чия сіль: переживає нове ім'я, а новий пароль чи видалення користувача його скасовують.
// Лежить у пам'яті плати як є, тож зміна полів потребує нового VERSION.
struct AccessKeys {
  static const uint8_t VERSION = 1;
  uint8_t version = VERSION;
  struct Key {
    bool used = false, update = false;  // update: можна оновлювати прошивку без повторного пароля
    uint8_t salt[16] = {}, hash[32] = {};
  } list[Users::MAX];

  Key* of(const User& u) {
    for (Key& k : list) if (k.used && u.role != Role::None && !memcmp(k.salt, u.secret.salt, sizeof k.salt)) return &k;
    return nullptr;
  }
  void put(Users& users, const User& u, const uint8_t (&hash)[32], bool update) {
    Key* place = of(u);
    for (Key& k : list) if (!place && !owner(users, k)) place = &k;  // користувачів не більше, ніж місць
    if (!place) return;
    place->used = true;
    place->update = update;
    memcpy(place->salt, u.secret.salt, sizeof place->salt);
    memcpy(place->hash, hash, sizeof hash);
  }
  void drop(const User& u) { if (Key* k = of(u)) *k = Key(); }
  User* who(Users& users, const uint8_t (&hash)[32], bool& update) {
    User* found = nullptr;
    for (Key& k : list) {
      if (!k.used || !sameBytes(k.hash, hash, sizeof hash)) continue;
      User* u = owner(users, k);
      if (u && u->on) { found = u; update = k.update; }
    }
    return found;
  }

 private:
  User* owner(Users& users, const Key& k) {
    if (k.used) for (User& u : users.list) if (u.role != Role::None && !memcmp(k.salt, u.secret.salt, sizeof k.salt)) return &u;
    return nullptr;
  }
};

// Хто зараз увійшов. Живе лише в оперативній пам'яті: після вимкнення треба увійти знову.
struct Sessions {
  static const uint32_t IDLE_MS = 12 * 3600 * 1000;
  struct Session {
    char token[33] = "", name[17] = "";
    uint8_t salt[16] = {};  // новий пароль має нову сіль, тож старі входи перестають діяти
    uint32_t seen = 0;
  } list[8];

  void open(const char* token, const User& u, uint32_t ms) {
    Session* s = &list[0];
    for (Session& x : list) {
      if (!x.token[0]) { s = &x; break; }
      if (ms - x.seen > ms - s->seen) s = &x;  // місць немає: витісняємо найдавніший
    }
    strcpy(s->token, token);
    strcpy(s->name, u.name);
    memcpy(s->salt, u.secret.salt, sizeof s->salt);
    s->seen = ms;
  }
  User* who(const char* token, Users& users, uint32_t ms) {
    if (strlen(token) != 32) return nullptr;
    User* found = nullptr;
    for (Session& s : list) {
      if (!s.token[0] || !sameBytes(token, s.token, 32)) continue;
      User* u = users.find(s.name);
      if (u && u->on && ms - s.seen <= IDLE_MS && !memcmp(u->secret.salt, s.salt, sizeof s.salt)) { s.seen = ms; found = u; }
      else s = Session();
    }
    return found;
  }
  void close(const char* token) {
    for (Session& s : list) if (!strcmp(s.token, token)) s = Session();
  }
};
