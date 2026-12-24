#!/usr/bin/env python3
"""Зв'язок зі стендом автоподавача через USB. Потрібен pyserial: pip install pyserial

  python tools/feeder.py status
  python tools/feeder.py get [НАЗВА]
  python tools/feeder.py set run 0.55
  python tools/feeder.py log --seconds 20            стан у CSV, теку logs створить сам
  python tools/feeder.py feed 100 15 --near          рух: лише коли біля стенда хтось є
  python tools/feeder.py auto --seconds 30 --near    подача за кареткою, потім стоп
  python tools/feeder.py stop
  python tools/feeder.py raw "regs"                  будь-яка команда прошивки
  python tools/feeder.py monitor                     звичайний текстовий режим, вихід Ctrl+C

Порт знаходиться сам, або --port COM5. Відповідь друкується як JSON, код виходу 1 означає помилку.
Увесь обмін пишеться в logs/. З Python: with Feeder() as f: f.send("status")
"""
import argparse
import csv
import json
import sys
import threading
import time
from pathlib import Path

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("Немає pyserial: python -m pip install pyserial")

ESPRESSIF = 0x303A
LOGS = Path(__file__).resolve().parent.parent / "logs"
MOVES = ("feed", "auto")


class FeederError(Exception):
    pass


def find_port():
    ports = [p.device for p in list_ports.comports() if p.vid == ESPRESSIF]
    if not ports:
        raise FeederError("плату не знайдено: перевірте кабель або вкажіть --port (список: ports)")
    if len(ports) > 1:
        raise FeederError("знайдено кілька плат, вкажіть --port: " + ", ".join(ports))
    return ports[0]


def open_port(name):
    s = serial.Serial()
    s.port = name or find_port()
    s.baudrate = 115200
    s.timeout = 0.1
    s.write_timeout = 2
    s.dtr = s.rts = False  # інакше плата може перезавантажитись
    try:
        s.open()
    except serial.SerialException as e:
        raise FeederError(f"порт {s.port} не відкрився, можливо, його тримає монітор порту: {e}")
    return s


class Feeder:
    """on_state(dict) отримує телеметрію після watch, on_event(dict) події."""

    def __init__(self, port=None, on_state=None, on_event=None, log=True):
        self.on_state, self.on_event = on_state, on_event
        self.last_event = None
        self.n = 0
        self.buf = b""
        self.s = open_port(port)
        self.log = None
        if log:
            LOGS.mkdir(exist_ok=True)
            self.log = open(LOGS / time.strftime("usb-%Y-%m-%d.log"), "a", encoding="utf-8")
        try:
            self.s.write(b"\n")
            for attempt in range(3):  # після ввімкнення плата мовчить близько 2 с
                try:
                    self.send("json on", timeout=2)
                    return
                except FeederError:
                    if attempt == 2:
                        raise FeederError("плата не відповідає: перевірте, чи прошито стенд")
        except BaseException:
            self._shut()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self):
        try:
            self.s.write(b"watch off\njson off\n")
            self.s.flush()
        except serial.SerialException:
            pass
        self._shut()

    def _shut(self):
        self.s.close()
        if self.log:
            self.log.close()

    def _note(self, mark, text):
        if self.log:
            self.log.write(f"{time.strftime('%H:%M:%S')} {mark} {text}\n")
            self.log.flush()

    def _read(self):
        """Один розібраний рядок або None, якщо нового немає."""
        try:
            self.buf += self.s.read(self.s.in_waiting or 1)
        except serial.SerialException as e:
            raise FeederError(f"зв'язок із платою зник: {e}")
        if b"\n" not in self.buf:
            return None
        line, self.buf = self.buf.split(b"\n", 1)
        text = line.decode("utf-8", "replace").strip()
        if not text:
            return None
        self._note("<", text)
        try:
            m = json.loads(text)
        except ValueError:
            return None  # рядок, надісланий ще до режиму json
        if not isinstance(m, dict):
            return None
        if m.get("type") == "state" and self.on_state:
            self.on_state(m)
        if m.get("type") == "event":
            self.last_event = m
            if self.on_event:
                self.on_event(m)
        return m

    def send(self, command, timeout=3):
        """Надсилає команду, чекає на відповідь. Повертає data або кидає FeederError."""
        self.n += 1
        self._note(">", command)
        try:
            self.s.write(f"#{self.n} {command}\n".encode())
        except serial.SerialException as e:
            raise FeederError(f"зв'язок із платою зник: {e}")
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            m = self._read()
            if m and m.get("type") == "reply" and m.get("id") == self.n:
                if not m["ok"]:
                    raise FeederError(m["error"])
                return m.get("data", {})
        raise FeederError(f"немає відповіді на «{command}»")

    def listen(self, seconds, until=None):
        """Читає телеметрію й підтримує зв'язок. Зупиняється раніше, якщо until(повідомлення) істинне."""
        end = time.monotonic() + seconds
        ping = 0
        while time.monotonic() < end:
            if time.monotonic() - ping > 0.5:  # без рядків понад 2 с прошивка зупиняє ручну подачу
                ping = time.monotonic()
                self.s.write(b"ping\n")
            m = self._read()
            if m and until and until(m):
                return m
        return None

    def feed(self, mm, speed=10):
        """Подає mm і чекає на кінець. Повертає подію: move_ok або move_stopped."""
        try:
            self.send(f"feed {mm:g} {speed:g}")
            m = self.listen(abs(mm) / min(speed, 5) + 10, lambda m: m.get("event") in ("move_ok", "move_stopped"))
        except BaseException:
            self._stop_quietly()
            raise
        if not m:
            self._stop_quietly()
            raise FeederError("рух не завершився вчасно, мотор зупинено")
        return m

    def auto(self, seconds):
        """Подача за кареткою, наприкінці завжди стоп."""
        try:
            self.send("auto")
            self.listen(seconds, lambda m: m.get("event") == "state" and m["detail"] in ("JAM", "NO_SENSOR", "DONE", "EMPTY"))
            return self.send("status")
        finally:
            self._stop_quietly()

    def _stop_quietly(self):
        try:
            self.send("stop")
        except FeederError as e:
            print(f"УВАГА: стоп не підтверджено ({e}). Вимкніть 24 В.", file=sys.stderr)


def monitor(port):
    s = open_port(port)
    s.write(b"\njson off\nhelp\n")

    def show():
        while s.is_open:
            try:
                sys.stdout.write(s.read(s.in_waiting or 1).decode("utf-8", "replace"))
                sys.stdout.flush()
            except (serial.SerialException, OSError, TypeError):
                return

    threading.Thread(target=show, daemon=True).start()
    try:
        for line in sys.stdin:
            s.write(line.encode())
    finally:
        s.close()


def main():
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8")  # консоль Windows
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port")
    sub = p.add_subparsers(dest="cmd", required=True)
    for name in ("ports", "status", "stop", "monitor"):
        sub.add_parser(name)
    sub.add_parser("get").add_argument("name", nargs="?", default="")
    q = sub.add_parser("set")
    q.add_argument("name")
    q.add_argument("value")
    q = sub.add_parser("feed")
    q.add_argument("mm", type=float)
    q.add_argument("speed", type=float, nargs="?", default=10)
    q.add_argument("--near", action="store_true", help="біля стенда хтось є і готовий вимкнути 24 В")
    q = sub.add_parser("auto")
    q.add_argument("--seconds", type=float, default=30)
    q.add_argument("--near", action="store_true", help="біля стенда хтось є і готовий вимкнути 24 В")
    q = sub.add_parser("log")
    q.add_argument("--seconds", type=float, default=10)
    q.add_argument("--ms", type=int, default=100)
    q.add_argument("--out", type=Path)
    q = sub.add_parser("raw")
    q.add_argument("text")
    a = p.parse_args()

    if a.cmd == "ports":
        for x in list_ports.comports():
            print(x.device, x.description, "← плата" if x.vid == ESPRESSIF else "")
        return
    if a.cmd == "monitor":
        return monitor(a.port)
    if a.cmd in MOVES and not a.near:
        raise FeederError("мотор рухатиметься: додайте --near, якщо людина біля стенда це підтвердила")
    if a.cmd == "raw" and (a.text.split() or [""])[0].lower() in MOVES:
        raise FeederError("для руху є команди feed та auto")

    with Feeder(a.port, on_event=lambda m: print(json.dumps(m, ensure_ascii=False), file=sys.stderr)) as f:
        if a.cmd == "feed":
            r = f.feed(a.mm, a.speed)
            print(json.dumps(f.send("status"), ensure_ascii=False, indent=1))
            if r["event"] != "move_ok":
                raise FeederError(r["detail"])
            return
        if a.cmd == "auto":
            r = f.auto(a.seconds)
        elif a.cmd == "log":
            LOGS.mkdir(exist_ok=True)
            out = a.out or LOGS / time.strftime("state-%Y-%m-%d-%H%M%S.csv")
            rows = []
            f.on_state = rows.append
            f.send(f"watch {a.ms}")
            try:
                f.listen(a.seconds)
            finally:
                f.send("watch off")
                if rows:
                    keys = list(dict.fromkeys(k for r in rows for k in r if k != "type"))
                    with open(out, "w", newline="", encoding="utf-8") as h:
                        w = csv.DictWriter(h, keys, extrasaction="ignore")
                        w.writeheader()
                        w.writerows(rows)
            r = {"rows": len(rows), "file": str(out)}
        else:
            r = f.send({"get": f"get {getattr(a, 'name', '')}", "set": f"set {getattr(a, 'name', '')} {getattr(a, 'value', '')}",
                        "raw": getattr(a, "text", "")}.get(a.cmd, a.cmd))
        print(json.dumps(r, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    try:
        main()
    except FeederError as e:
        sys.exit(f"Помилка: {e}")
    except KeyboardInterrupt:
        sys.exit(130)
