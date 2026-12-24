"""Перевіряє tools/feeder.py з емулятором стенда, без плати. Linux або WSL:
g++ -std=c++17 -o emulator test/emulator.cpp && python3 test/tool_test.py ./emulator"""
import os
import pty
import subprocess
import sys
import time
import tty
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
        assert f.send("status")["state"] == "EMPTY"
        assert len(f.send("get")) == 17
        assert f.send("set run 9")["run"]["value"] == 0.7  # межа струму діє
        for wrong in ("set nope 1", "feed 9999", "дурниця", "x" * 90):
            try:
                f.send(wrong, timeout=1)
            except feeder.FeederError:
                continue
            raise AssertionError(wrong)
        t = time.monotonic()
        assert f.feed(30, 10)["event"] == "move_ok" and 3 < time.monotonic() - t < 4
        assert abs(f.send("status")["fed"] - 30) < 0.1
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
        assert s["state"] == "EMPTY" and 30 < s["fed"] < 55, s
        assert f.auto(1)["state"] == "FEED"
        assert f.send("status")["state"] == "EMPTY"
    tool = [sys.executable, feeder.__file__, "--port", port]
    run = lambda *x: subprocess.run(tool + list(x), capture_output=True, text=True)
    r = run("status")
    assert r.returncode == 0 and '"state": "EMPTY"' in r.stdout, r
    assert run("feed", "10").returncode == 1  # без --near не рухається
    assert run("raw", "feed 10").returncode == 1
    assert run("set", "nope", "1").returncode == 1
    r = run("feed", "-5", "10", "--near")
    assert r.returncode == 0, r
    r = run("log", "--seconds", "1", "--out", "/tmp/state.csv")
    assert r.returncode == 0 and len(open("/tmp/state.csv").readlines()) > 5, r
finally:
    board.kill()
print("усе пройшло")
