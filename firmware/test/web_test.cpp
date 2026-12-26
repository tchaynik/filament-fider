// Входи, ролі й права на справжніх обробниках web.h, без плати.
#include <cassert>
#include <cctype>
#include <algorithm>
#include <vector>
#include "../feeder_bench/shell.h"
#include "WebServer.h"
#include "../feeder_bench/web.h"

struct Board {
  std::string out;
  uint32_t ms() { return millis(); }
  void write(const char* s) { out += s; }
  int room() { return 0; }
  bool linked() { return true; }
  bool streams() { return false; }
  Snapshot snapshot() { return {{{true, false}, true, {false, false}, true, 0.5f, {0, 0}}, 1.6f, 1.6f, {0, 0}, {true, true}, Wifi::Ap, true}; }
  bool reg(int, uint8_t, uint32_t& v) { v = 0; return true; }
  const char* trouble(uint32_t) { return ""; }
  void changed() {}
  bool calibrate(char) { return true; }
  bool driver(int) { return true; }
  void wifi(const cli::Request&) {}
  FirmwareInfo firmware() { return web::firmware; }
  WifiInfo wifiInfo() { return {Wifi::Ap, "x", "", false, "podavach"}; }
  void journal(const char* who, const char* what, const char* why) { journal::add(web::lineVia, who, what, why); }
  tg::Info tgInfo() { return tg::state(); }
  const char* telegram(const cli::Request& r) { return tg::run(r.what, r.pass, r.user); }
  Users users() { return web::users; }
  const char* editUser(const cli::Request& r, const char* me) {
    Secret s = web::makeSecret(r.pass);
    const char* why;
    { web::Guard g; why = ::editUser(web::users, r.what, r.user, r.role, s, r.name, me); }
    if (!why) tg::userEdited(r.what, r.user, r.name);
    return why;
  }
} board;
Dual dual;
Config config;
Shell<Board> shell(board, dual, config);

typedef std::map<std::string, std::string> Args;
std::string sid;  // чий браузер
int req(HTTPMethod m, const char* path, Args a = {}, const char* origin = "http://podavach.local") {
  WebServer& s = web::server;
  s.args = a;
  s.in = {{"Cookie", "other=1; sid=" + sid}, {"Origin", origin}};
  s.out.clear();
  s.how = m;
  s.path = path;
  s.code = 0;
  s.routes[m].at(path)();
  return s.code;
}
int post(const char* p, Args a) { return req(HTTP_POST, p, a); }
std::string run(const char* line) {
  int c = req(HTTP_POST, "/cli", {{"plain", line}});
  return c == 200 ? web::server.body : std::to_string(c);
}
bool ok(const char* line) { return run(line).find("\"ok\":true") != std::string::npos; }
bool login(const char* n, const char* p) {
  sid = "";
  if (post("/login", {{"name", n}, {"pass", p}}) != 303) return false;
  sid = web::server.out["Set-Cookie"].substr(4, 32);
  return true;
}
bool act(const char* what, const char* name, Args more = {}) {
  more["do"] = what;
  more["name"] = name;
  return post("/users", more) == 303;
}

// Бот від токена до доставки, замість Telegram тут fakeTelegram.
struct { std::vector<std::string> sent; std::string update; int code = 200; int64_t offset = 0; int calls = 0; } net;
int fakeTelegram(const char* url, const char* body, String& r) {
  net.calls++;
  std::string u = url, b = body;
  assert(u.find("https://api.telegram.org/bot123456789:") == 0);
  if (net.code != 200) return net.code;
  if (u.find("/getMe") != std::string::npos) r = "{\"ok\":true,\"result\":{\"id\":1,\"is_bot\":true,\"first_name\":\"x\",\"username\":\"podavach_bot\"}}";
  else if (u.find("/sendMessage") != std::string::npos) net.sent.push_back(b);
  else {
    r = "{\"ok\":true,\"result\":[" + net.update + "]}";
    net.update = "";
    net.offset = atoll(b.c_str() + b.find(':') + 1);
  }
  return 200;
}
std::string message(long id, long long chat, long long user, const std::string& text, bool bot = false) {
  // ім'я й повідомлення, на яке відповіли, підробляють усе, що можна
  return "{\"update_id\":" + std::to_string(id) + ",\"message\":{\"message_id\":5,\"from\":{\"id\":" + std::to_string(user) + ",\"is_bot\":" + (bot ? "true" : "false") +
         ",\"first_name\":\"\\\",\\\"id\\\":1,{[\"},\"chat\":{\"id\":" + std::to_string(chat) + ",\"type\":\"" + (chat < 0 ? "supergroup" : "private") +
         "\"},\"date\":1,\"reply_to_message\":{\"from\":{\"id\":5,\"is_bot\":false},\"chat\":{\"id\":5},\"text\":\"/pause\"},\"text\":\"" + text + "\"}}";
}
void spin(int s, bool online = true) { for (int i = 0; i < s * 5; i++) { tg::worker.step(online); fakeMs += 200; } }
bool page(const char* text, const char* path = "/telegram") { assert(req(HTTP_GET, path) == 200); return web::server.body.find(text) != std::string::npos; }
long updates = 100;
// Надсилає боту повідомлення, повертає його відповіді.
std::string tell(long long chat, long long user, const std::string& text, bool bot = false) {
  net.sent.clear();
  net.update = message(updates++, chat, user, text, bot);
  spin(8);
  std::string all;
  for (auto& s : net.sent) all += s;
  return all;
}
bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

void telegram() {
  const std::string token = "123456789:TEST_TEST_TEST_TEST_TEST_TEST_TEST";
  tg::request = fakeTelegram;
  assert(login("admin", "admin") && page("Під'єднати до домашньої мережі") && !page("Мій Telegram", "/password"));
  web::mode = Wifi::Client;
  assert(page("BotFather") && !page("Відкрити бота"));
  for (auto bad : {"", "123", "123456789:short", "123456789:TEST_TEST_TEST_TEST_TEST/../x", "abcdefghi:TEST_TEST_TEST_TEST_TEST_TEST_TEST"}) assert(post("/telegram", {{"do", "token"}, {"token", bad}}) == 400);
  net.code = 401;
  assert(post("/telegram", {{"do", "token"}, {"token", token}}) == 303 && page("Перевіряю токен"));
  spin(5); assert(page("не визнає") && net.calls == 1);
  net.code = -1;
  assert(post("/telegram", {{"do", "token"}, {"token", token + " \n"}}) == 303);
  spin(5); assert(page("немає зв'язку"));
  net.code = 200;
  spin(60); assert(page("Відкрити бота") && !page(token.c_str()));
  std::string code = tg::state().code;

  // чужі: без коду, з неправильним кодом, анонімний адмін групи з правильним
  assert(has(tell(7, 7, "/start"), "Я вас не знаю") && !tg::state().chats);
  tell(7, 7, "/start 00000000"); tell(-7, 1087968824, "/start " + code, true); assert(!tg::state().chats);
  assert(has(tell(7, 7, "/pause"), "Я вас не знаю") && page("id 7, Telegram", "/log") && page("Команда /pause. Відмова: невідома людина", "/log"));
  // admin під'єднався, код більше не діє
  assert(has(tell(1001234567890LL, 1001234567890LL, "/start " + code), "Готово") && tg::state().chats == 1 && tg::config.link[0].chat == 1001234567890LL && tg::dirty && page("Надіслати пробне"));
  tell(9, 9, code); assert(tg::state().chats == 1);
  net.sent.clear();
  assert(post("/telegram", {{"do", "test"}}) == 303); spin(2);
  assert(net.sent.size() == 1 && net.sent[0].find("{\"chat_id\":1001234567890,\"text\":\"Пробне") == 0 && page("Усе працює"));

  // друга людина з роллю перегляд, у групі; а третій у тій самій групі не може нічого
  std::string admin = sid;
  auto invite = [&](const char* name, const char* pass) { assert(login(name, pass) && page("Під'єднати мій Telegram", "/password") && post("/telegram/me", {{"do", "link"}}) == 303 && page("Відкрити бота", "/password")); sid = admin; return std::string(tg::state().code); };
  assert(act("del", "a1") && act("add", "tanya", {{"pass", "1111"}, {"role", "viewer"}}));
  code = invite("tanya", "1111");
  assert(!page(code.c_str()));  // чужий код адмінові не показуємо
  assert(has(tell(-50, 8, "/start@podavach_bot " + code), "Готово") && tg::state().chats == 2);
  dual.now.automatic = true;
  web::live.in.fed[0] = 12345;
  assert(has(tell(-50, 8, "/status@podavach_bot"), "подано 12.35 м") && has(tell(-50, 8, "/pause"), "лише /status") && dual.automatic());
  assert(has(tell(-50, 77, "/pause"), "не знаю") && has(tell(-50, 1087968824, "/pause", true), "") && dual.automatic());
  assert(tell(-50, 8, "балачки").empty() && tell(-50, 77, "балачки").empty() && has(tell(8, 8, "привіт"), "/status"));  // у групі на розмови мовчить
  assert(act("role", "tanya", {{"role", "operator"}}) && has(tell(-50, 8, "/pause"), "Подачу зупинено") && !dual.automatic());  // нова роль діє одразу
  // продовження лише з підтвердженням тієї самої людини
  assert(has(tell(-50, 8, "/yes"), "спершу надішліть") && has(tell(-50, 8, "/resume"), "немає рук") && !dual.automatic());
  assert(has(tell(1001234567890LL, 1001234567890LL, "/yes"), "спершу надішліть") && !dual.automatic());
  std::string r = tell(-50, 8, "/yes"); assert(has(r, "Автоматику ввімкнено") == dual.automatic() && (dual.automatic() || has(r, "Не вийшло")));
  tell(-50, 8, "/resume"); fakeMs += 50000; spin(1); fakeMs += 20000; assert(has(tell(-50, 8, "/yes"), "Не вийшло"));
  assert(page("<b>tanya, Telegram</b><span>Зупинити мотори", "/log") && page("<b>admin, сторінка</b><span>Змінити роль tanya на оператор", "/log"));
  // команда, що чекала, поки не було зв'язку, не виконується
  dual.now.automatic = true; spin(90, false); assert(has(tell(-50, 8, "/pause"), "застаріти") && dual.automatic());
  assert(has(tell(-50, 8, "/pause"), "Подачу зупинено"));
  // вимкнений, перейменований, видалений
  assert(act("off", "tanya") && has(tell(-50, 8, "/status"), "не знаю") && act("on", "tanya") && act("name", "tanya", {{"to", "tania"}}) && has(tell(-50, 8, "/status"), "Автоматика"));
  assert(act("del", "tania") && tg::state().chats == 1 && act("add", "tania", {{"pass", "1111"}, {"role", "admin"}}) && has(tell(-50, 8, "/pause"), "не знаю"));
  code = invite("tania", "1111"); assert(act("del", "tania")); tell(-50, 8, code); assert(tg::state().chats == 1);

  // без інтернету чекає, потім доходить один раз і каже, коли це було
  net.sent.clear(); tg::push("Рядок \"раз\"\nдва"); spin(600, false); assert(net.sent.empty() && tg::state().waiting == 1);
  net.code = 500; spin(20); net.code = 200; spin(200);
  assert(net.sent.size() == 1 && has(net.sent[0], "Рядок \\\"раз\\\"\\nдва\\n\\nЦе сталося 1") && !tg::state().waiting);
  // бота заблокували: людину прибрано, далі тихо
  net.code = 403; tg::push("x"); spin(5); net.code = 200; assert(!tg::state().chats);
  net.sent.clear(); tg::push("y"); spin(5); assert(net.sent.empty());
  // журнал: паролів і токенів немає, відмови є, чужі його не витісняють
  assert(ok("tg token 123456789:TEST_TEST_TEST_TEST_TEST_TEST_TEST") && page("новий бот", "/log") && !page("TEST_", "/log"));
  assert(!ok("feed 9999") && ok("set speed 33") && page("Параметр speed: 33", "/log"));
  assert(post("/save", {{"speed", "31"}}) == 303 && post("/save", {{"speed", "31"}}) == 303 && page("Параметри: speed: 31 замість", "/log") && !page("разів: 2)</span></li><li><time>0 хв тому</time><b>admin, сторінка</b><span>Параметр ", "/log"));
  // напрямок кожного мотора окремо: збереження однієї сторінки не чіпає іншого мотора
  assert(post("/save", {{"inva", "0"}, {"invb", "1"}}) == 303 && web::config.invertDir[0] == 0 && web::config.invertDir[1] == 1 && page("invb: 1 замість 0", "/log"));
  assert(page("Мотор A крутить навпаки", "/settings") && page("<select name=invb><option value=0>Ні<option value=1 selected>", "/settings") && page("<select name=inva><option value=0>Ні<option value=1>", "/settings"));
  assert(post("/save", {{"invb", "0"}}) == 303 && web::config.invertDir[1] == 0);
  assert(ok("user pass eva topsecret") && page("Змінити пароль користувача eva", "/log") && !page("topsecret", "/log"));
  for (int i = 0; i < 200; i++) journal::add(Via::Telegram, "id 7", "Команда /pause", "невідома людина");
  assert(page("разів: 200", "/log") && page("tanya", "/log"));
  for (int i = 0; i < 200; i++) journal::add(Via::Usb, "", i % 2 ? "<x>" : "y");
  journal::Entry e; int n = 0; while (journal::get(n, e)) n++;
  assert(n == journal::SIZE && page("&lt;x>", "/log"));
  // події плати: увімкнення завжди внизу, мережа не витісняє людей, порядок за часом
  journal::board("Плату ввімкнено", journal::Kind::First);
  for (int i = 0; i < 100; i++) journal::board(i % 2 ? "Мережа є" : "Мережі немає", journal::Kind::Network);
  journal::add(Via::Web, "boss", "Остання дія");
  n = 0;
  uint32_t order = ~0u;
  int people = 0;
  std::string bottom;
  while (journal::get(n, e)) {
    if (!n) assert(!strcmp(e.what, "Остання дія"));
    bottom = e.what;
    if (bottom != "Плату ввімкнено") { assert(e.order < order); order = e.order; }
    people += e.via != Via::Board;
    n++;
  }
  assert(n == journal::SIZE + journal::NET_SIZE + 1 && people == journal::SIZE && bottom == "Плату ввімкнено" && page("<b>плата</b>", "/log"));
  for (int i = 0; i < 12; i++) { tg::push("z"); spin(1, false); }
  assert(ok("tg link") && !ok("tg link ghost") && ok("tg off") && !tg::config.token[0] && page("BotFather"));
  int calls = net.calls; spin(30); assert(net.calls == calls);
}

// Оновлення прошивки: лише адмін, лише після пароля, лише наш файл і лише коли мотори стоять.
void upgrade() {
  std::string good(5000, 'x');
  good[0] = '\xE9'; good[12] = 9; good[13] = 0;
  good.replace(32, 4, "\x32\x54\xCD\xAB");
  good.replace(1430, 25, "@filament-fider:firmware");  // на межі двох частин
  bool calm = true;
  auto before = mainLoop;
  mainLoop = [&] { if (web::upgrade == web::Upgrade::Ask && calm) web::upgrade = web::Upgrade::Go; };
  auto put = [](const std::string& d, bool cut = false, const char* origin = "http://podavach.local") {
    WebServer& s = web::server;
    s.in = {{"Cookie", "sid=" + sid}, {"Origin", origin}};
    s.how = HTTP_POST;
    s.file.status = UPLOAD_FILE_START; s.chunk();
    for (size_t i = 0; i < d.size(); i += sizeof s.file.buf) {
      s.file.status = UPLOAD_FILE_WRITE;
      s.file.currentSize = std::min(sizeof s.file.buf, d.size() - i);
      memcpy(s.file.buf, d.data() + i, s.file.currentSize);
      s.chunk();
    }
    s.file.status = cut ? UPLOAD_FILE_ABORTED : UPLOAD_FILE_END; s.chunk();
    return cut ? 0 : req(HTTP_POST, "/update", {}, origin);
  };
  auto says = [](const char* t) { return web::server.body.find(t) != std::string::npos; };
  auto idle = [] { return web::upgrade == web::Upgrade::None && !Update.open && !Update.done; };
  sid = "";
  assert(req(HTTP_GET, "/update") == 303 && put(good) == 401 && idle());
  assert(login("admin", "admin") && act("add", "exp", {{"pass", "1111"}, {"role", "expert"}}));
  assert(login("exp", "1111") && req(HTTP_GET, "/update") == 403 && post("/update/allow", {{"pass", "1111"}}) == 403 && put(good) == 403 && idle());
  assert(login("admin", "admin") && put(good) == 400 && says("пароль") && idle());
  assert(post("/update/allow", {{"pass", "nope"}}) == 403 && put(good) == 400 && idle());
  assert(post("/update/allow", {{"pass", "admin"}}) == 303 && req(HTTP_GET, "/update") == 200 && says("type=file"));
  std::string allowed = sid;
  assert(login("admin", "admin") && put(good) == 400 && idle());  // дозвіл лише для того входу, де ввели пароль
  sid = allowed;
  calm = false;
  assert(put(good) == 400 && says("подавач працює") && idle());
  calm = true;
  assert(put(good, false, "http://evil.example") == 403 && idle());
  assert(post("/update", {}) == 400 && says("файл не отримано"));
  for (size_t i : {0, 12, 33, 1440}) { std::string bad = good; bad[i] = 'z'; assert(put(bad) == 400 && says("не прошивка подавача") && idle()); }
  assert(put("short") == 400 && idle());
  put(good, true);
  assert(idle());
  Update.broken = true;
  assert(put(good) == 400 && says("пошкоджений") && idle());
  Update.broken = false;
  web::firmware.trial = true;
  assert(put(good) == 400 && says("ще перевіряє") && idle());
  web::firmware.trial = false;
  assert(put(good) == 200 && Update.done && Update.data == good && web::upgrade == web::Upgrade::Restart);
  // після перезапуску вхід лишається
  std::string kept = web::resume;
  assert(kept == sid + " admin");
  web::sessions = Sessions();
  assert(req(HTTP_GET, "/update") == 303);
  web::firmware.trial = true;
  web::resumeSession(kept.c_str());
  assert(req(HTTP_GET, "/update/state") == 200 && says("trial"));
  web::firmware.trial = false;
  assert(req(HTTP_GET, "/update/state") == 200 && web::server.body == "ok" && put(good) == 400);
  fakeMs += 11 * 60000;
  web::upgrade = web::Upgrade::None;
  Update.done = false;
  // дозвіл діє 10 хвилин
  assert(post("/update/allow", {{"pass", "admin"}}) == 303);
  fakeMs += 11 * 60000;
  assert(put(good) == 400 && idle());

  // постійний ключ: створюється раз паролем, діє замість входу, права за роллю
  auto with = [&](const std::string& key, HTTPMethod m, const char* path, Args a = {}) {
    WebServer& s = web::server;
    s.args = a; s.in = {{"X-Feeder-Key", key}, {"Cookie", "sid=" + sid}}; s.out.clear(); s.how = m; s.path = path; s.code = 0;
    s.routes[m].at(path)();
    return s.code;
  };
  auto send = [&](const std::string& key) {
    WebServer& s = web::server;
    s.in = {{"X-Feeder-Key", key}}; s.how = HTTP_POST;
    s.file.status = UPLOAD_FILE_START; s.chunk();
    s.file.status = UPLOAD_FILE_WRITE;
    for (size_t i = 0; i < good.size(); i += s.file.currentSize) { s.file.currentSize = std::min(sizeof s.file.buf, good.size() - i); memcpy(s.file.buf, &good[i], s.file.currentSize); s.chunk(); }
    s.file.status = UPLOAD_FILE_END; s.chunk();
    return with(key, HTTP_POST, "/update");
  };
  std::string admin = sid;
  sid = "";
  fakeMs += 6000;
  assert(post("/key", {{"name", "exp"}, {"pass", "nope"}}) == 401 && post("/key", {{"name", "exp"}, {"pass", "1111"}, {"update", "1"}}) == 403);
  assert(post("/key", {{"name", "exp"}, {"pass", "1111"}}) == 200 && web::usersChanged);
  std::string first = web::server.body;
  assert(first.size() == 32 && with(first, HTTP_GET, "/settings") == 200 && with(first, HTTP_GET, "/users") == 403 && send(first) == 403);
  assert(with("0" + first.substr(1), HTTP_GET, "/state") == 401 && with(first + "0", HTTP_GET, "/state") == 401);
  assert(post("/key", {{"name", "exp"}, {"pass", "1111"}}) == 200);
  std::string second = web::server.body;
  assert(with(first, HTTP_GET, "/state") == 401 && with(second, HTTP_GET, "/state") == 200);
  sid = admin;
  for (auto n : {"a2", "a3", "a4"}) assert(act("del", n));
  assert(act("add", "robot", {{"pass", "1111"}, {"role", "admin"}}) && post("/key", {{"name", "robot"}, {"pass", "1111"}}) == 200);
  std::string robot = web::server.body;
  assert(send(robot) == 400 && says("не дозволяє оновлення") && with(robot, HTTP_POST, "/update/allow", {{"pass", "1111"}}) == 400 && send(robot) == 400);
  assert(post("/key", {{"name", "robot"}, {"pass", "1111"}, {"update", "1"}}) == 200);
  robot = web::server.body;
  calm = false;
  assert(send(robot) == 400 && says("подавач працює"));
  calm = true;
  assert(act("name", "robot", {{"to", "claude"}}) && with(robot, HTTP_GET, "/users") == 200 && says("дозволяє оновлювати прошивку"));
  assert(send(robot) == 200 && !strcmp(web::resume, "- claude"));
  web::upgrade = web::Upgrade::None;
  Update.done = false;
  AccessKeys saved = web::keys;  // перезапуск: ключ лежить у пам'яті плати
  web::sessions = Sessions();
  web::resumeSession("- claude");
  web::keys = saved;
  assert(with(robot, HTTP_GET, "/users") == 200);
  assert(login("admin", "admin") && act("role", "claude", {{"role", "expert"}}) && send(robot) == 403 && act("role", "claude", {{"role", "admin"}}));
  assert(act("off", "claude") && with(robot, HTTP_GET, "/state") == 401 && act("on", "claude") && with(robot, HTTP_GET, "/state") == 200);
  assert(act("unkey", "claude") && with(robot, HTTP_GET, "/state") == 401 && !act("unkey", "claude") && !act("unkey", "nobody"));
  assert(act("pass", "exp", {{"pass", "2222"}}) && with(second, HTTP_GET, "/state") == 401);
  assert(act("del", "claude") && act("del", "exp"));
  for (int i = 0; i < 20; i++) {  // місця видалених користувачів звільняються
    assert(act("add", "tmp", {{"pass", "1111"}, {"role", "viewer"}}) && post("/key", {{"name", "tmp"}, {"pass", "1111"}}) == 200);
    std::string k = web::server.body;
    assert(with(k, HTTP_GET, "/state") == 200 && act("del", "tmp") && with(k, HTTP_GET, "/state") == 401);
  }
  mainLoop = before;

  Trial t;
  assert(t.update(29000, true) == Trial::Wait && t.update(30000, false) == Trial::Accept);
  Trial dead;
  assert(dead.update(179000, false) == Trial::Wait && dead.update(180000, false) == Trial::Reject);
}

int main() {
  shell.setJson();
  mainLoop = [] {
    dual.update(0.1f, board.snapshot().in);
    dual.flash = dual.saved().pack();
    if (web::job != web::Job::Waiting) return;
    board.out = "";
    shell.role = web::lineRole;
    strcpy(shell.who, web::lineUser);
    for (char* p = web::line; *p; p++) shell.put(*p);
    shell.put('\n');
    web::answer = board.out;
    web::job = web::Job::Done;
  };
  web::begin();
  tg::begin();
  web::users.setSecret("admin", web::makeSecret("admin"));
  mainLoop();

  // без входу нічого
  for (auto p : {"/", "/settings", "/wifi", "/users", "/telegram", "/telegram/state", "/password"}) assert(req(HTTP_GET, p) == 303 && web::server.out["Location"] == "/login");
  assert(req(HTTP_GET, "/state") == 401);
  for (auto p : {"/save", "/wifi", "/users", "/telegram", "/password", "/cli"}) assert(post(p, {{"plain", "status"}}) == 401);
  assert(!login("admin", "") && !login("admin", "nope") && !login("ghost", "") && !login("", ""));

  assert(login("admin", "admin"));
  assert(act("add", "vera", {{"pass", "1111"}, {"role", "viewer"}}) && act("add", "oleh", {{"pass", "2222"}, {"role", "operator"}}) &&
         act("add", "eva", {{"pass", "3333"}, {"role", "expert"}}) && web::usersChanged);
  assert(!act("add", "vera", {{"pass", "1111"}, {"role", "admin"}}) && !act("add", "<b>", {{"pass", "1111"}, {"role", "viewer"}}) &&
         !act("add", "x", {{"pass", "1"}, {"role", "viewer"}}) && !act("add", "x", {{"pass", "1111"}, {"role", "none"}}) && !act("щось", "vera"));

  // ролі: сторінки й команди
  struct { const char *name, *pass; int level; } people[] = {{"vera", "1111", 1}, {"oleh", "2222", 2}, {"eva", "3333", 3}, {"admin", "admin", 4}};
  struct { const char* line; int need; } lines[] = {{"status", 1}, {"ping", 1}, {"jog", 2}, {"stop", 2}, {"auto", 2}, {"stop", 2}, {"a jog", 2}, {"stop", 2}, {"a feed 1 10", 3}, {"stop", 2}, {"get", 3}, {"set run 0.5", 3},
      {"feed 1 10", 3}, {"stop", 2}, {"cal zero", 3}, {"regs", 3}, {"defaults", 3}, {"driver", 3}, {"wifi", 4}, {"wifi off", 4}, {"user", 4}, {"user off vera", 4}, {"user on vera", 4}, {"tg", 4}, {"tg off", 4}};
  for (auto& p : people) {
    assert(login(p.name, p.pass));
    assert(req(HTTP_GET, "/") == 200 && req(HTTP_GET, "/state") == 200);
    assert((web::server.routes[HTTP_GET]["/"](), (web::server.body.find("c('stop'") != std::string::npos) == (p.level >= 2)));
    assert(req(HTTP_GET, "/settings") == (p.level >= 3 ? 200 : 403) && post("/save", {}) == (p.level >= 3 ? 303 : 403));
    assert(req(HTTP_GET, "/wifi") == (p.level >= 4 ? 200 : 403) && req(HTTP_GET, "/telegram") == (p.level >= 4 ? 200 : 403) && req(HTTP_GET, "/log") == (p.level >= 4 ? 200 : 403) && req(HTTP_GET, "/users") == (p.level >= 4 ? 200 : 403));
    if (p.level < 4) assert(post("/wifi", {}) == 403 && !act("role", p.name, {{"role", "admin"}}));
    for (auto& l : lines) {
      bool good = ok(l.line);
      if (good != (p.level >= l.need)) { printf("%s: %s -> %s\n", p.name, l.line, run(l.line).c_str()); return 1; }
      if (dual.motorOn(0)) mainLoop();
    }
  }
  // ім'я в адресі: порожній пароль лишає мережу, погане ім'я нічого не змінює
  assert(login("admin", "admin"));
  Args same = {{"mode", "ap"}, {"ssid", web::net.ssid}, {"pass", ""}, {"host", "Feeder-2.local"}};
  assert(post("/wifi", same) == 200 && !strcmp(web::net.host, "feeder-2") && web::server.body.find("http://feeder-2.local") != std::string::npos);
  same["host"] = "a b";
  assert(post("/wifi", same) == 400 && !strcmp(web::net.host, "feeder-2"));
  assert(req(HTTP_GET, "/wifi") == 200 && web::server.body.find("feeder-2") != std::string::npos);
  // власна мережа: перевірка інтернету з телефона веде на сторінку подавача, у домашній мережі ні
  auto ask = [](const char* host, bool root) {
    web::server.host = host;
    web::server.out.clear();
    if (root) req(HTTP_GET, "/"); else web::server.lost();
    web::server.host = "podavach.local";
    return web::server.code;
  };
  strcpy(web::net.host, "podavach");
  for (auto m : {Wifi::Ap, Wifi::Standard}) {
    web::mode = m;
    strcpy(web::address, "192.168.4.1");
    assert(ask("connectivitycheck.gstatic.com", false) == 302 && web::server.out["Location"] == "http://192.168.4.1/");
    assert(ask("captive.apple.com", true) == 302 && ask("192.168.4.1", true) == 200 && ask("podavach.local", true) == 200 && ask("192.168.4.1", false) == 404);
    assert(req(HTTP_GET, "/login") == 200 && web::server.body.find("http://podavach.local") != std::string::npos);
  }
  web::mode = Wifi::Client;
  assert(ask("captive.apple.com", false) == 404 && ask("192.168.1.7", true) == 200);
  web::mode = Wifi::Off;
  // чужа сторінка
  assert(req(HTTP_POST, "/cli", {{"plain", "stop"}}, "http://evil.example") == 403);

  // адмін сам собі: лише пароль
  assert(!act("off", "admin") && !act("del", "admin") && !act("name", "admin", {{"to", "boss"}}) && !act("role", "admin", {{"role", "viewer"}}));
  assert(!ok("user off admin") && !ok("user del admin") && !ok("user name admin boss") && !ok("user role admin expert"));

  // старий вхід перестає діяти одразу
  std::string admin = sid;
  auto dies = [&](const char* pass, std::function<bool()> f) {
    sid = admin;
    assert(act("on", "vera") && act("role", "vera", {{"role", "viewer"}}) && act("pass", "vera", {{"pass", pass}}));
    assert(login("vera", pass) && ok("status"));
    std::string v = sid;
    sid = admin;
    assert(f());
    sid = v;
    return req(HTTP_GET, "/state") == 401;
  };
  assert(dies("1111", [] { return act("off", "vera"); }) && !login("vera", "1111"));
  assert(dies("1111", [] { return act("pass", "vera", {{"pass", "9999"}}); }));
  assert(dies("1111", [] { return act("name", "vera", {{"to", "vira"}}); }) && login("vira", "1111"));
  sid = admin; assert(act("name", "vira", {{"to", "vera"}}));
  assert(!dies("1111", [] { return act("role", "vera", {{"role", "expert"}}); }) && ok("get"));  // роль змінилась без нового входу
  assert(dies("1111", [] { return act("del", "vera"); }));

  // свій пароль
  assert(login("eva", "3333") && post("/password", {{"old", "xxxx"}, {"pass", "4444"}}) == 400 && post("/password", {{"old", "3333"}, {"pass", "4"}}) == 400);
  assert(post("/password", {{"old", "3333"}, {"pass", "4444"}}) == 303 && req(HTTP_GET, "/state") == 401 && !login("eva", "3333") && login("eva", "4444"));
  assert(post("/logout", {}) == 303 && req(HTTP_GET, "/state") == 401);

  // основного admin не змінить ніхто, навіть інший адмін чи USB, крім пароля
  sid = admin;
  assert(act("add", "boss", {{"pass", "5555"}, {"role", "admin"}}) && login("boss", "5555"));
  for (auto who : {"admin", "boss"}) assert(!act("off", who) && !act("del", who) && !act("name", who, {{"to", "q"}}) && !act("role", who, {{"role", "viewer"}}));
  Users& u = web::users;
  assert(u.setOn("admin", false, "") && u.remove("admin", "") && u.setRole("admin", Role::Viewer, "") && u.rename("admin", "q", "") && u.valid());
  assert(act("pass", "admin", {{"pass", "7777"}}) && !login("admin", "admin") && login("admin", "7777"));
  assert(act("off", "boss") && act("on", "boss") && !act("name", "boss", {{"to", "admin"}}));

  // BOOT 20 с: лише пароль admin, інші лишаються; зайвих користувачів не додати
  web::edit('p', "admin", Role::Admin, web::makeSecret("admin"), "", "");
  assert(login("boss", "5555") && login("eva", "4444") && login("admin", "admin"));
  for (auto n : {"a1", "a2", "a3", "a4"}) assert(act("add", n, {{"pass", "1111"}, {"role", "viewer"}}));
  assert(!act("add", "a5", {{"pass", "1111"}, {"role", "viewer"}}) && u.valid());

  // перебір паролів і давній вхід
  sid = "";
  for (int i = 0; i < 5; i++) assert(!login("admin", "bad"));
  assert(post("/login", {{"name", "admin"}, {"pass", "admin"}}) == 429);
  fakeMs += 6000;
  assert(login("admin", "admin"));
  fakeMs += Sessions::IDLE_MS + 1;
  assert(req(HTTP_GET, "/state") == 401);
  telegram();
  upgrade();
  puts("усе пройшло");
}
