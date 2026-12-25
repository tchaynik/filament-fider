"""Перевіряє tools/feeder.py з емулятором стенда, без плати. Linux або WSL:
g++ -std=c++17 -o emulator test/emulator.cpp && python3 test/tool_test.py ./emulator"""
import os
import pty
import subprocess
import sys
import threading
import time
import tty
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import feeder  # noqa: E402

a, b = pty.openpty()
tty.setraw(a)
tty.setraw(b)
board = subprocess.Popen([sys.argv[1]], stdin=a, stdout=a)
try:
    port = os.ttyname(b)
    with feeder.Feeder(port, log=False) as f:
        f.listen(0.3)  # датчики проходять фільтр
        assert f.send("status")["state_a"] == "EMPTY"
        assert len(f.send("get")) == 19
        assert f.send("set run 9")["run"]["value"] == 0.7  # межа струму діє
        for wrong in ("set nope 1", "feed 9999", "дурниця", "b status", "c feed 5", "b feed 100", "x" * 200):
            try:
                f.send(wrong, timeout=1)
            except feeder.FeederError:
                continue
            raise AssertionError(wrong)
        f.listen(0.3)
        t = time.monotonic()
        assert f.feed(30, 10)["event"] == "move_ok" and 3 < time.monotonic() - t < 4
        assert abs(f.send("status")["fed_a"] - 30) < 0.1
        assert f.feed(-10, 10, "b")["event"] == "move_ok" and abs(f.send("status")["fed_b"] + 10) < 0.1
        rows = []
        f.on_state = rows.append
        f.send("watch 50")
        f.listen(1)
        f.send("watch off")
        assert len(rows) > 10
        # зв'язок зник під час руху: прошивка зупиняється сама
        f.send("feed 200 10")
        f.listen(0.2)
        time.sleep(3)
        s = f.send("status")
        assert s["state_a"] == "EMPTY" and 30 < s["fed_a"] < 55, s
        assert f.auto(1)["state_a"] == "FEED"
        assert f.send("status")["state_a"] == "EMPTY" and not f.send("status")["auto"]
    tool = [sys.executable, feeder.__file__, "--port", port]
    run = lambda *x: subprocess.run(tool + list(x), capture_output=True, text=True)
    r = run("status")
    assert r.returncode == 0 and '"state_a": "EMPTY"' in r.stdout, r
    assert run("feed", "10").returncode == 1  # без --near не рухається
    assert run("raw", "feed 10").returncode == 1
    assert run("set", "nope", "1").returncode == 1
    r = run("feed", "-5", "10", "--near")
    assert r.returncode == 0, r
    r = run("log", "--seconds", "1", "--out", "/tmp/state.csv")
    assert r.returncode == 0 and len(open("/tmp/state.csv").readlines()) > 5, r
    # Wi-Fi: той самий емулятор за HTTP, як у web.h
    link = feeder.Feeder(port, log=False)

    class Page(BaseHTTPRequestHandler):
        key = None
        allowed, asked, end = False, None, {"slot": "app1", "trial": 0, "fw": "new"}

        def do_POST(self):
            line = self.rfile.read(int(self.headers["Content-Length"]))
            if self.path == "/login":
                good = line == b"name=admin&pass=a%26+b"
                self.send_response(303 if good else 401)
                if good:
                    self.send_header("Set-Cookie", "sid=" + "a" * 32 + "; HttpOnly")
                    self.send_header("Location", "/")
                self.end_headers()
                return
            if self.path.startswith("/update") and self.headers["Cookie"] == "sid=" + "a" * 32:
                if self.path == "/update/allow":
                    Page.allowed = line == b"pass=a%26+b"
                    self.send_response(303 if Page.allowed else 403)
                    self.send_header("Location", "/update")
                    self.end_headers()
                    return None if Page.allowed else self.wfile.write("<h1>Ні</h1><p>Неправильний пароль.</p>".encode())
                good = Page.allowed and b"\r\n\r\nFIRMWARE\r\n--" in line
                self.send_response(200 if good else 400)
                self.end_headers()
                Page.asked = 0 if good else None
                return self.wfile.write(b"ok" if good else "<h1>Ні</h1><p>Причина: спершу введіть <b>пароль</b>.</p>".encode())
            if self.path == "/key":
                Page.key = "k" * 32 if line == b"name=admin&pass=a%26+b&update=1" else None
                self.send_response(200 if Page.key else 401)
                self.end_headers()
                return self.wfile.write((Page.key or "").encode())
            if self.headers["X-Feeder-Key"]:
                known = self.headers["X-Feeder-Key"] == Page.key and not self.headers["Cookie"]
                self.headers.replace_header("X-Feeder-Key", "")
                self.headers["Cookie"] = "sid=" + ("a" * 32 if known else "")
            if self.headers["Cookie"] != "sid=" + "a" * 32:
                self.send_response(401)
                self.end_headers()
                return
            link.s.write(line + b"\n")
            while True:
                m = link._read()
                if m and m["type"] == "reply":
                    break
            if Page.asked is not None and "slot" in m.get("data", {}):  # після оновлення: перевірка, потім підсумок
                Page.asked += 1
                m["data"].update({"slot": "app1", "trial": 1} if Page.asked < 3 else Page.end)
            body = (feeder.json.dumps(m) + "\n").encode()
            self.send_response(200)
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    web = HTTPServer(("127.0.0.1", 0), Page)
    threading.Thread(target=web.serve_forever, daemon=True).start()
    host = f"127.0.0.1:{web.server_port}"
    feeder.SESSIONS = Path("/tmp/feeder-sessions-test.json")
    feeder.SESSIONS.unlink(missing_ok=True)
    feeder.KEYS = Path("/tmp/feeder-keys-test.json")
    feeder.KEYS.unlink(missing_ok=True)
    for wrong in (lambda: feeder.HttpFeeder(host), lambda: feeder.login(host, "admin", "nope")):
        try:
            wrong()
        except feeder.FeederError:
            continue
        raise AssertionError("увійшло без пароля")
    feeder.login(host, "admin", "a& b")
    assert "b" not in feeder.SESSIONS.read_text()
    with feeder.HttpFeeder(host) as f:
        fed = f.send("status")["fed_a"]
        assert f.feed(10, 10)["event"] == "move_ok" and abs(f.send("status")["fed_a"] - fed - 10) < 0.1
        assert f.feed(-5, 10, "b")["event"] == "move_ok"
        assert f.auto(1)["state_a"] == "FEED" and f.send("status")["state_a"] == "EMPTY"
        f.send('wifi client "a \\"b" 12345678')
        f.send("wifi name Feeder-2")
        assert f.send("wifi")["ssid"] == 'a "b' and f.send("wifi")["host"] == "feeder-2"
    image = Path("/tmp/firmware-test.bin")
    image.write_bytes(b"FIRMWARE")

    def fails(what, text):
        try:
            what()
        except (feeder.FeederError, SystemExit) as e:
            assert text in str(e), e
        else:
            raise AssertionError("мало не вийти: " + text)

    fails(lambda: feeder.allow_update(host, "nope"), "Неправильний пароль")
    fails(lambda: feeder.update(host, image), "спершу введіть пароль")
    feeder.allow_update(host, "a& b")
    assert feeder.update(host, image, wait=12)["fw"] == "new"
    Page.asked, Page.end = None, {"slot": "", "rolled": 1}
    fails(lambda: feeder.update(host, image, wait=12), "повернулась")
    Page.asked = None
    fails(lambda: feeder.create_key(host, "admin", "nope", True), "неправильне")
    feeder.create_key(host, "admin", "a& b", True)
    feeder.SESSIONS.unlink()
    assert feeder.HttpFeeder(host).send("status")["fw"] and "a& b" not in feeder.KEYS.read_text()
    Page.key = "x" * 32
    fails(lambda: feeder.HttpFeeder(host), "не приймає збережений ключ")
    feeder.login(host, "admin", "a& b")
    assert feeder.HttpFeeder(host).send("status")["fw"]
    web.shutdown()
finally:
    board.kill()
print("усе пройшло")
