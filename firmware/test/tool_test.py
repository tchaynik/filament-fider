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
            if self.headers["Cookie"] != "sid=" + "a" * 32:
                self.send_response(401)
                self.end_headers()
                return
            link.s.write(line + b"\n")
            while True:
                m = link._read()
                if m and m["type"] == "reply":
                    break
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
    web.shutdown()
finally:
    board.kill()
print("усе пройшло")
