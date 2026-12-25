#!/usr/bin/env python3
"""Зв'язок зі стендом автоподавача через USB або Wi-Fi. Для USB потрібен pyserial: pip install pyserial

  python tools/feeder.py status
  python tools/feeder.py get [НАЗВА]
  python tools/feeder.py set run 0.55
  python tools/feeder.py log --seconds 20            стан у CSV, теку logs створить сам
  python tools/feeder.py feed 100 15 --near          рух: лише коли біля стенда хтось є (канал B: --channel b)
  python tools/feeder.py auto --seconds 30 --near    подача за кареткою, потім стоп
  python tools/feeder.py stop
  python tools/feeder.py raw "regs"                  будь-яка команда прошивки
  python tools/feeder.py monitor                     звичайний текстовий режим, вихід Ctrl+C

  python tools/feeder.py wifi client "Моя мережа"    пароль спитає окремо і в лог не запише
  python tools/feeder.py user add test viewer           пароль спитає окремо
  python tools/feeder.py --host podavach.local login    увійти через Wi-Fi: спитає ім'я та пароль
  python tools/feeder.py --host podavach.local key --update   раз увести ім'я та пароль, далі вхід не потрібен
  python tools/feeder.py --host podavach.local status   те саме через Wi-Fi (без log і monitor)
  python tools/feeder.py --host podavach.local update --allow   адмін ще раз вводить пароль: 10 хвилин на оновлення
  python tools/feeder.py --host podavach.local update           прошити .pio/build/feeder/firmware.bin через Wi-Fi

Порт знаходиться сам, або --port COM5. Відповідь друкується як JSON, код виходу 1 означає помилку.
Увесь обмін пишеться в logs/. З Python: with Feeder() as f: f.send("status")
"""
import argparse
import csv
import getpass
import html
import json
import re
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    serial = None  # для --help і зв'язку через Wi-Fi не потрібен

ESPRESSIF = 0x303A
LOGS = Path(__file__).resolve().parent.parent / "logs"
MOVES = ("feed", "auto", "jog")
FIRMWARE = LOGS.parent / ".pio" / "build" / "feeder" / "firmware.bin"
KEYS = Path.home() / ".feeder-keys.json"  # постійні ключі: поза репозиторієм, нікому не показувати
SESSIONS = Path.home() / ".feeder-sessions.json"  # лише тимчасові ключі входу, не паролі


class FeederError(Exception):
    pass


def trouble(m):
    """Автоматика вимкнулась або стала через помилку."""
    what, detail = m.get("event"), m.get("detail", "")
    return (what == "mode" and detail != "автоматика") or (what == "state" and detail[2:] in ("JAM", "NO_SENSOR", "NOT_LOADED")) \
        or (what == "swap" and detail in ("NOT_REACHED", "SLIP", "NO_SENSOR"))


def need_serial():
    if serial is None:
        raise FeederError("немає pyserial: python -m pip install pyserial")


def find_port():
    ports = [p.device for p in list_ports.comports() if p.vid == ESPRESSIF]
    if not ports:
        raise FeederError("плату не знайдено: перевірте кабель або вкажіть --port (список: ports)")
    if len(ports) > 1:
        raise FeederError("знайдено кілька плат, вкажіть --port: " + ", ".join(ports))
    return ports[0]


def open_port(name):
    need_serial()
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
            words = text.lower().split()
            if words[:1] in (["wifi"], ["user"], ["tg"]) and len(words) > 2:
                text = words[0] + " ***"  # паролів у лог не пишемо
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
        raise FeederError(f"немає відповіді на «{command.split()[0]}»")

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

    def feed(self, mm, speed=10, channel="a"):
        """Подає mm і чекає на кінець. Повертає подію: move_ok або move_stopped."""
        try:
            self.send(f"{channel} feed {mm:g} {speed:g}")
            m = self.listen(abs(mm) / min(speed, 5) + 10, lambda m: m.get("event") in ("move_ok", "move_stopped") and m["detail"][0] == channel.upper())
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
            self.send("auto on")
            self.listen(seconds, trouble)
            return self.send("status")
        finally:
            self._stop_quietly()

    def _stop_quietly(self):
        try:
            self.send("stop")
        except FeederError as e:
            print(f"УВАГА: стоп не підтверджено ({e}). Вимкніть 24 В.", file=sys.stderr)


def stored(file):
    try:
        return json.loads(file.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def store(file, host, value):
    known = stored(file)
    known.pop(host, None)
    if value:
        known[host] = value
    file.touch(mode=0o600)
    file.write_text(json.dumps(known), encoding="utf-8")


def auth(host):
    """Постійний ключ, а якщо його немає, тимчасовий вхід."""
    key = stored(KEYS).get(host)
    return {"X-Feeder-Key": key} if key else {"Cookie": f"sid={stored(SESSIONS).get(host, '')}"}


def no_entry(host):
    if host in stored(KEYS):
        return "плата не приймає збережений ключ, створіть новий: python tools/feeder.py --host АДРЕСА key"
    return "потрібен вхід: python tools/feeder.py --host АДРЕСА key (назавжди) або login (до вимкнення плати)"


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_):
        return None


def post(host, path, body, headers=None, timeout=5):
    """Повертає відповідь, навіть якщо це відмова або переспрямування."""
    try:
        return urllib.request.build_opener(NoRedirect).open(urllib.request.Request(f"http://{host}{path}", body, headers or {}), timeout=timeout)
    except urllib.error.HTTPError as e:
        return e
    except OSError as e:
        raise FeederError(f"немає зв'язку з {host}: {e}")


def login(host, name, password):
    """Входить і запам'ятовує тимчасовий ключ. Діє, доки плату не вимкнуть, або 12 годин без запитів."""
    body = urllib.parse.urlencode({"name": name, "pass": password}).encode()
    r = post(host, "/login", body)
    cookie = r.headers.get("Set-Cookie", "")
    if r.code != 303 or not cookie.startswith("sid="):
        raise FeederError("забагато спроб, зачекайте 5 секунд" if r.code == 429 else "неправильне ім'я або пароль")
    store(SESSIONS, host, cookie[4:].split(";")[0])
    if host in stored(KEYS):
        store(KEYS, host, None)  # інакше ключ мав би перевагу над новим входом


def create_key(host, name, password, can_update):
    r = post(host, "/key", urllib.parse.urlencode({"name": name, "pass": password, "update": int(can_update)}).encode())
    if r.code != 200:
        raise FeederError("неправильне ім'я або пароль" if r.code == 401 else refusal(host, r))
    store(KEYS, host, r.read().decode().strip())


class HttpFeeder(Feeder):
    """Ті самі команди через Wi-Fi: POST /cli, один рядок на запит."""

    def __init__(self, host, on_state=None, on_event=None):
        self.url = f"http://{host}/cli"
        self.host, self.auth = host, auth(host)
        self.on_state, self.on_event, self.log = on_state, on_event, None
        self.send("json on")

    def close(self):
        pass

    def send(self, command, timeout=5):
        try:
            q = urllib.request.Request(self.url, command.encode(), {"Content-Type": "text/plain", **self.auth})
            with urllib.request.urlopen(q, timeout=timeout) as r:
                lines = r.read().decode("utf-8").splitlines()
        except urllib.error.HTTPError as e:
            if e.code == 401:
                raise FeederError(no_entry(self.host))
            raise FeederError(f"плата відповіла {e.code} на «{command.split()[0]}»")
        except OSError as e:
            raise FeederError(f"немає зв'язку з {self.url}: {e}")
        for m in map(json.loads, lines):
            if m["type"] == "reply":
                if not m["ok"]:
                    raise FeederError(m["error"])
                return m.get("data", {})
        raise FeederError("порожня відповідь")

    def listen(self, seconds, until=None):
        """Подій через HTTP немає, тож питаємо стан і складаємо їх самі."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            s = self.send("status")
            if self.on_state:
                self.on_state(s)
            events = [("mode", "автоматика" if s["auto"] else "ручний режим"), ("swap", s["swap"])]
            for c in "ab":
                events.append(("state", f"{c.upper()} {s['state_' + c]}"))
                if s["state_" + c] != "MANUAL" and s["move_" + c]:
                    events.append(("move_ok" if s["move_ok_" + c] else "move_stopped", f"{c.upper()} {s['move_' + c]}"))
            events = [{"type": "event", "event": e, "detail": d} for e, d in events]
            for m in events:
                if until and until(m):
                    return m
            time.sleep(0.3)  # рідше ніж раз на 2 с не можна: прошивка зупинить ручну подачу
        return None


def refusal(host, r):
    """Причина зі сторінки відмови."""
    if r.code == 401 or r.code == 303 and r.headers.get("Location") == "/login":
        return no_entry(host)
    if r.code == 404:
        return "у прошивці на платі цього ще немає, спершу оновіть її"
    text = re.search(r"</h1><p>(.*?)</p>", r.read().decode("utf-8", "replace"), re.S)
    return html.unescape(re.sub("<.*?>", "", text[1])) if text else f"плата відповіла {r.code}"


def allow_update(host, password):
    r = post(host, "/update/allow", urllib.parse.urlencode({"pass": password}).encode(), auth(host))
    if r.code != 303 or r.headers.get("Location") != "/update":
        raise FeederError(refusal(host, r))


def update(host, file, wait=240):
    """Надсилає прошивку й чекає, доки плата перевірить нову версію. Повертає status."""
    try:
        data = Path(file).read_bytes()
    except OSError as e:
        raise FeederError(f"файл не прочитано, спершу зберіть прошивку: {e}")
    before = HttpFeeder(host).send("status")
    if "slot" not in before:
        raise FeederError("у цій прошивці ще немає оновлення через Wi-Fi, прошийте її раз через USB")
    edge = "----feeder-firmware"
    body = f'--{edge}\r\nContent-Disposition: form-data; name="file"; filename="firmware.bin"\r\nContent-Type: application/octet-stream\r\n\r\n'.encode()
    body += data + f"\r\n--{edge}--\r\n".encode()
    print(f"Надсилаю {len(data) // 1024} КБ, зараз на платі {before['fw']}", file=sys.stderr)
    r = post(host, "/update", body, {"Content-Type": f"multipart/form-data; boundary={edge}", **auth(host)}, timeout=120)
    if r.code != 200:
        raise FeederError(refusal(host, r))
    print("Записано. Плата перезапускається й перевіряє нову версію, не вимикайте живлення", file=sys.stderr)
    time.sleep(min(5, wait / 4))
    end = time.monotonic() + wait
    problem = "плата не відповідає"
    while time.monotonic() < end:
        try:
            s = HttpFeeder(host).send("status")
            if s["slot"] == before["slot"]:
                if s["rolled"]:
                    raise SystemExit("Помилка: нова версія не запустилась, плата повернулась до " + s["fw"])
                problem = "плата ще працює на попередній версії"
            elif not s["trial"]:
                return s
            else:
                problem = "плата ще перевіряє нову версію"
        except FeederError as e:
            problem = str(e)
        time.sleep(1)
    raise FeederError(f"оновлення не підтверджено: {problem}")


def quoted(word):
    return '"' + word.replace("\\", "\\\\").replace('"', '\\"') + '"'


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
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port")
    p.add_argument("--host", help="адреса плати у Wi-Fi: podavach.local або 192.168.4.1")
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
    q.add_argument("--channel", choices=("a", "b"), default="a")
    q.add_argument("--near", action="store_true", help="біля стенда хтось є і готовий вимкнути 24 В")
    q = sub.add_parser("auto")
    q.add_argument("--seconds", type=float, default=30)
    q.add_argument("--near", action="store_true", help="біля стенда хтось є і готовий вимкнути 24 В")
    q = sub.add_parser("log")
    q.add_argument("--seconds", type=float, default=10)
    q.add_argument("--ms", type=int, default=100)
    q.add_argument("--out", type=Path)
    q = sub.add_parser("wifi", help="без параметрів: стан")
    q.add_argument("mode", nargs="?", choices=("ap", "client", "name", "on", "off", "reset"))
    q.add_argument("ssid", nargs="?")
    sub.add_parser("login", help="вхід через Wi-Fi, лише з --host")
    q = sub.add_parser("key", help="створити постійний ключ замість входу, лише з --host")
    q.add_argument("--update", action="store_true", help="дозволити з цим ключем оновлювати прошивку без пароля (лише адмін)")
    q = sub.add_parser("user", help="без параметрів: перелік")
    q.add_argument("action", nargs="?", choices=("add", "pass", "role", "name", "on", "off", "del"))
    q.add_argument("name", nargs="?", default="")
    q.add_argument("value", nargs="?", default="", help="роль для add і role, нове ім'я для name")
    q = sub.add_parser("update", help="прошити через Wi-Fi, лише з --host")
    q.add_argument("file", nargs="?", type=Path, default=FIRMWARE)
    q.add_argument("--allow", action="store_true", help="ввести пароль адміна, без цього плата файл не прийме")
    q = sub.add_parser("raw")
    q.add_argument("text")
    a = p.parse_args()

    if a.host and a.cmd in ("log", "monitor", "ports"):
        raise FeederError(f"{a.cmd} працює лише через USB")
    if a.cmd == "ports":
        need_serial()
        for x in list_ports.comports():
            print(x.device, x.description, "← плата" if x.vid == ESPRESSIF else "")
        return
    if a.cmd == "login":
        if not a.host:
            raise FeederError("вхід потрібен лише через Wi-Fi: додайте --host")
        login(a.host, input("Ім'я: "), getpass.getpass("Пароль: "))
        return print("Увійшли")
    if a.cmd == "key":
        if not a.host:
            raise FeederError("ключ потрібен лише через Wi-Fi: додайте --host")
        create_key(a.host, input("Ім'я: "), getpass.getpass("Пароль: "), a.update)
        return print(f"Ключ збережено в {KEYS}. Входити більше не треба")
    if a.cmd == "update":
        if not a.host:
            raise FeederError("update працює через Wi-Fi: додайте --host. Через USB: pio run -t upload")
        if a.allow:
            allow_update(a.host, getpass.getpass("Пароль того, хто увійшов: "))
            return print("Дозволено. Тепер 10 хвилин можна запустити update без --allow")
        return print(json.dumps(update(a.host, a.file), ensure_ascii=False, indent=1))
    if a.cmd == "monitor":
        return monitor(a.port)
    if a.cmd in MOVES and not a.near:
        raise FeederError("мотор рухатиметься: додайте --near, якщо людина біля стенда це підтвердила")
    if a.cmd == "raw" and (a.text.split() or [""])[0].lower() in MOVES:
        raise FeederError("для руху є команди feed та auto")

    if a.cmd == "wifi":
        a.text = f"wifi {a.mode or ''}"
        if a.mode in ("ap", "client"):
            if not a.ssid:
                raise FeederError(f"потрібна назва мережі: wifi {a.mode} НАЗВА")
            words = [a.ssid, getpass.getpass("Пароль мережі: ")]
            a.text += "".join(" " + quoted(w) for w in words)
        elif a.mode == "name":
            if not a.ssid:
                raise FeederError("потрібне ім'я в адресі: wifi name podavach")
            a.text += " " + quoted(a.ssid)

    if a.cmd == "user":
        words = ["user", a.action or "", a.name]
        if a.action in ("add", "pass"):
            words.append(quoted(getpass.getpass("Пароль користувача: ")))
        a.text = " ".join(words + [a.value]).strip()

    show = lambda m: print(json.dumps(m, ensure_ascii=False), file=sys.stderr)
    with HttpFeeder(a.host, on_event=show) if a.host else Feeder(a.port, on_event=show) as f:
        if a.cmd == "feed":
            r = f.feed(a.mm, a.speed, a.channel)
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
                        "raw": getattr(a, "text", ""), "wifi": getattr(a, "text", ""), "user": getattr(a, "text", "")}.get(a.cmd, a.cmd))
        print(json.dumps(r, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8")  # консоль Windows
    try:
        main()
    except FeederError as e:
        sys.exit(f"Помилка: {e}")
    except KeyboardInterrupt:
        sys.exit(130)
