#!/usr/bin/env python3
"""Connects the Lightkey touch panel (USB) to Lightkey (OSC).

  python3 helper.py                     run (this is what starts at login)
  python3 helper.py --check             check config.json and show what every button sends
  python3 helper.py --send house_full   press a button without the panel
  python3 helper.py --ports             show the USB serial devices
  python3 helper.py --wifi              give the plugged-in panels the Wi-Fi network, so they work without a cable
  python3 helper.py --wifi-off          make the plugged-in panels forget it

config.json holds everything: the buttons on the screen and the OSC message each one sends, and (for panels on Wi-Fi)
"wifi": {"pin": "4 to 8 digits", "port": 7702}. With  "buttons": "lightkey"  the buttons are the cues on the Live page of
the project that is open in Lightkey, and follow it (lightkey_project.py). Edits reach the panel within
a second or two, without a restart. Any number of panels can be plugged in; they show the same buttons.
The program has no windows and never takes focus.
"""
import argparse
import getpass
import json
import logging
import logging.handlers
import os
import re
import socket
import subprocess
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
# In the repository pyserial is in panel/tools/vendor; the built project and an installed helper have both in vendor/.
for wheel in [*(HERE / "vendor").glob("*.whl"), *(HERE / "../../panel/tools/vendor").glob("*.whl")]:  # pure Python
    sys.path.insert(0, str(wheel))

import serial  # noqa: E402
import lightkey_project  # noqa: E402
from pythonosc.osc_message_builder import OscMessageBuilder  # noqa: E402
from serial.tools import list_ports  # noqa: E402

LOG_FILE = Path.home() / "Library/Logs/LightkeyPanel/helper.log"
PANEL_CHIPS = {(0x1A86, 0x7523): "2.8-inch panel (CH340; the 2.4-inch has it too)", (0x303A, 0x1001): "4-inch panel (ESP32-S3)"}
HELLO = "HELLO:lightkey-panel:"
NEW_HELLO = "HELLO:houselights-panel:"  # panel program 36 and later
HELLO_TIMEOUT = 6.0    # a port that says nothing for this long is not the panel (it needs about 1.5 s to start)
PANEL_LOST = 10.0      # the panel says hello every second
NOT_PANEL_PAUSE = 60.0
COLORS = {"amber": "FFB02E", "orange": "FF7A3D", "red": "E5383B", "pink": "F0609E", "purple": "9B6BFF",
          "blue": "3D8BFF", "teal": "1FB8A6", "green": "35B86B", "grey": "8A93A0", "white": "E8ECF2"}
ICONS = set("bulb half bulb_off blackout sun moon contrast flare spotlight power door people community music "
            "piano mic announce book pray church heart star celebrate theater video water fire snow palette "
            "coffee home event play pause stop".split())  # pictures in icons.png
MAX_BUTTONS, MAX_LAYOUT = 12, 3500  # what the panel can hold
WIFI_PORT = 7702        # LightUsher uses 7701, so both can run on one Mac
WIFI_TIMEOUT = 5.0      # a Wi-Fi panel that stops halfway through a request holds up only itself, for this long
WIFI_ATTEMPTS, WIFI_LOCKOUT = 5, 60.0  # wrong PINs before a device waits, and how long
WIFI_REQUEST_LIFE = 120.0  # Wi-Fi settings waiting for a plugged-in panel are dropped after this (they hold a password)
WIFI_CLIENTS = 16       # Wi-Fi requests answered at once; more are closed straight away (a real church has a few panels)

log = logging.getLogger("helper")
PANELS_NOW, WIFI_NOW = {}, {}  # the boards connected by USB, and when each on Wi-Fi was last heard


class ConfigError(Exception):
    pass


def easy_pin(pin):
    """The same as LightUsher: one digit repeated (0000), counting up or down (1234, 4321), or a run repeated (1212)."""
    digits = [int(c) for c in pin]
    if len(digits) < 2:
        return False
    steps = {(b - a) % 10 for a, b in zip(digits, digits[1:])}
    counting = steps in ({1}, {9})
    repeated = any(len(digits) % n == 0 and digits == digits[:n] * (len(digits) // n) for n in range(1, len(digits)))
    return counting or repeated


# ---------------------------------------------------------------- config

def parse_message(text):
    """"/output/master 0.5" -> ("/output/master", [0.5]); written the way Lightkey's manual writes it."""
    if not isinstance(text, str):
        raise ConfigError(f"expected text in quotes, got {text!r}")
    parts = text.split()
    if not parts or not parts[0].startswith("/"):
        raise ConfigError(f'"{text}" must start with /')
    args = []
    for word in parts[1:]:
        try:
            args.append(float(word))
        except ValueError:
            if "/" in word[1:]:
                raise ConfigError(f'"{text}" has a space inside a name: write _ instead (Front_Lights, not Front Lights)')
            args.append(word)
    return parts[0], args


def parse_button(item):
    """One line of "buttons" -> a dict with its messages parsed and its color as RRGGBB."""
    if not isinstance(item, dict) or not re.fullmatch(r"[a-z0-9_]{1,24}", str(item.get("id", ""))):
        raise ConfigError(f'every button needs an "id" of small letters, numbers and _ only: {item!r}')
    name = item["id"]
    unknown = set(item) - {"id", "label", "icon", "color", "group", "send", "send_off"}
    if unknown:
        raise ConfigError(f'button "{name}": unknown word {sorted(unknown)[0]!r}')
    button = {"id": name}
    for key, default in (("label", name), ("icon", ""), ("group", "")):
        button[key] = str(item.get(key, default))
        if re.search(r"[\t\r\n]", button[key]):
            raise ConfigError(f'button "{name}": no tabs or line breaks in "{key}"')
    if button["icon"] and button["icon"] not in ICONS:
        raise ConfigError(f'button "{name}": there is no icon "{button["icon"]}"; use one of {", ".join(sorted(ICONS))}')
    color = str(item.get("color", "grey")).lower()
    button["color"] = COLORS.get(color, color.lstrip("#").upper())
    if not re.fullmatch(r"[0-9A-F]{6}", button["color"]):
        raise ConfigError(f'button "{name}": color must be one of {", ".join(COLORS)}, or like "#FF8800"')
    for key in ("send", "send_off"):
        value = item.get(key, "")
        items = value if isinstance(value, list) else [value] if value != "" else []
        try:
            button[key] = [parse_message(m) for m in items]
        except ConfigError as e:
            raise ConfigError(f'button "{name}": {e}')
        button[key + "_text"] = ";".join(" ".join(m.split()) for m in items)
    if button["send_off"] and not button["send"]:
        raise ConfigError(f'button "{name}" has "send_off" but no "send"')
    return button


def fnv1a(text):  # the same as Layout::hash in the firmware
    h = 2166136261
    for byte in text.encode("utf-8"):
        h = (h ^ byte) * 16777619 & 0xFFFFFFFF
    return h


class Config:
    """config.json, read again whenever it changes. A broken edit is logged and the last good version stays in use."""

    def __init__(self, path):
        self.path = Path(path)
        self.stamp = None
        self.lock = threading.Lock()
        self.follows = None  # with "buttons": "lightkey", what it says about the project: (path or "auto", names left out)
        self.project, self.project_stamp, self.project_problem = None, None, None
        self.made = None  # the buttons made from the project
        self.load()

    def made_file(self):
        return self.path.resolve().with_name("project-buttons.json")

    def look_at_project(self):
        """Finds the project and makes the buttons again when it is another one or has been saved. True when they are new."""
        if not self.follows:
            return False
        where, leave_out = self.follows
        path = lightkey_project.find_project() if where == "auto" else Path(where).expanduser()
        problem = None
        try:
            if path is None:
                raise lightkey_project.ProjectError("no Lightkey project was found on this Mac")
            try:
                stamp = (str(path), path.stat().st_mtime_ns, self.follows)
            except OSError as e:
                raise lightkey_project.ProjectError(str(e))
            if stamp == self.project_stamp:
                return False
            page, cues = lightkey_project.read_page(path)
            made, no_room = lightkey_project.buttons_from(cues, leave_out, MAX_BUTTONS)
            if not made:
                raise lightkey_project.ProjectError(f'its Live page "{page}" has no cue buttons')
        except lightkey_project.ProjectError as e:
            problem = f"{path.name if path else 'Lightkey'}: {e}"
        if problem:
            if problem != self.project_problem:  # once, not every few seconds
                log.error("keeping the buttons as they are: %s", problem)
            self.project_problem = problem
            return False
        self.project, self.project_stamp, self.project_problem, self.made = path, stamp, None, made
        log.info('buttons from %s, Live page "%s": %s', path.name, page, ", ".join(b["label"] for b in made))
        if no_room:
            log.warning("no room on the panel for: %s", ", ".join(no_room))
        try:
            self.made_file().write_text(json.dumps(made, ensure_ascii=False), encoding="utf-8")
        except OSError:
            pass
        return True

    def follow(self):
        """Every few seconds, from the helper's own thread."""
        if self.look_at_project():
            with self.lock:
                self.stamp = None  # the next refresh puts them on the panels

    def project_items(self, data):
        where, leave_out = data.get("lightkey_project", "auto"), data.get("leave_out", [])
        if not isinstance(where, str) or not isinstance(leave_out, list) or not all(isinstance(n, str) for n in leave_out):
            raise ConfigError('"lightkey_project" must be "auto" or a project file, and "leave_out" a list of cue names')
        self.follows = (where, tuple(leave_out))
        if self.made is None or (self.project_stamp and self.project_stamp[2] != self.follows):
            self.look_at_project()
        if self.made is None:
            try:  # what they were last time
                self.made = json.loads(self.made_file().read_text(encoding="utf-8"))
            except (OSError, ValueError):
                pass
        return self.made or [{"id": "none", "label": "No Lightkey project found"}]

    def load(self):
        stamp = self.path.stat().st_mtime_ns
        try:
            text = self.path.read_text(encoding="utf-8")
            data = json.loads(text.replace("\u201c", '"').replace("\u201d", '"'))  # TextEdit types curly quotes
        except json.JSONDecodeError as e:
            raise ConfigError(f"{self.path.name} line {e.lineno}: {e.msg} (often a missing comma or quote)")
        if not isinstance(data, dict) or not (isinstance(data.get("buttons"), list) or data.get("buttons") == "lightkey"):
            raise ConfigError(f'{self.path.name} needs a "buttons" list, or "buttons": "lightkey"')
        if data["buttons"] == "lightkey":
            items = self.project_items(data)
        else:
            items, self.follows = data["buttons"], None
        buttons = {}
        for item in items:
            button = parse_button(item)
            if button["id"] in buttons:
                raise ConfigError(f'two buttons have the id "{button["id"]}"')
            buttons[button["id"]] = button
        if not 1 <= len(buttons) <= MAX_BUTTONS:
            raise ConfigError(f"there can be 1 to {MAX_BUTTONS} buttons, not {len(buttons)}")
        try:
            host, port = str(data.get("lightkey_host", "127.0.0.1")), int(data.get("lightkey_port", 21600))
            brightness = max(1, min(100, int(data.get("brightness", 60))))
        except (TypeError, ValueError):
            raise ConfigError('"lightkey_port" and "brightness" must be numbers')
        wifi = data.get("wifi") or {}
        if not isinstance(wifi, dict):
            raise ConfigError('"wifi" must look like {"pin": "4 to 8 digits", "port": 7702}')
        wifi_pin = str(wifi.get("pin", ""))
        if wifi_pin and not re.fullmatch(r"[0-9]{4,8}", wifi_pin):
            raise ConfigError('the Wi-Fi "pin" must be 4 to 8 digits')
        if wifi_pin and easy_pin(wifi_pin):
            raise ConfigError("that Wi-Fi PIN is too easy to guess (like 1234, 0000 or 1212); choose another")
        try:
            wifi_port = int(wifi.get("port", WIFI_PORT))
        except (TypeError, ValueError):
            raise ConfigError('the Wi-Fi "port" must be a number')
        if not 1024 <= wifi_port <= 65535:
            raise ConfigError('the Wi-Fi "port" must be from 1024 to 65535')
        language = str(data.get("language", "en")).lower()
        if language not in ("en", "es"):
            raise ConfigError('"language" must be "en" (English) or "es" (Spanish)')
        title = " ".join(str(data.get("title", "")).split())
        layout = f"S\t{brightness}\t{int(bool(data.get('upside_down')))}\t{title}\n"
        for b in buttons.values():
            layout += "\t".join(["B", b["id"], b["label"], b["icon"], b["color"], b["group"], b["send_text"],
                                 b["send_off_text"]]) + "\n"
        if len(layout.encode("utf-8")) > MAX_LAYOUT:
            raise ConfigError("all the button texts together are too long for the panel; shorten some")
        self.buttons, self.host, self.port, self.layout = buttons, host, port, layout
        self.wifi_pin, self.wifi_port, self.language = wifi_pin, wifi_port, language
        self.layout_hash = f"{fnv1a(layout):08x}"
        self.serial_port = data.get("serial_port")  # for tests: use exactly this device
        self.stamp = stamp

    def refresh(self):
        with self.lock:
            try:
                if self.path.stat().st_mtime_ns == self.stamp:
                    return
                self.load()
                log.info("the buttons were read again")
            except (OSError, ConfigError) as e:
                try:
                    stamp = self.path.stat().st_mtime_ns
                except OSError:
                    stamp = -1
                if stamp != self.stamp:  # complain once per edit
                    log.error("keeping the previous settings: %s", e)
                self.stamp = stamp


# ---------------------------------------------------------------- Lightkey

def send_osc(host, port, messages):
    """Sends over UDP. Raises ConnectionRefusedError when nothing on this Mac is listening on the port."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect((host, port))  # a connected socket reports "port closed"
        for address, args in messages:
            builder = OscMessageBuilder(address=address)
            for arg in args:
                builder.add_arg(arg, "f" if isinstance(arg, float) else "s")
            s.send(builder.build().dgram)
        s.settimeout(0.03)
        try:
            s.recv(1)
        except socket.timeout:
            pass  # silence is what a listening Lightkey sounds like


class Buttons:
    """What a press does, and which buttons are lit: the last one pressed in each group, and on/off buttons that are on.
    Kept in state.json, so every panel and --send agree. Lightkey cannot be asked, so this is what was SENT."""

    def __init__(self, config, state_path):
        self.config = config
        self.state_path = Path(state_path)
        self.lock = threading.Lock()

    def lit(self):
        try:
            saved = json.loads(self.state_path.read_text())
        except (OSError, ValueError):
            saved = []
        return {name for name in saved if name in self.config.buttons}

    def save(self, lit):
        temp = self.state_path.with_suffix(".tmp")
        temp.write_text(json.dumps(sorted(lit)))
        temp.replace(self.state_path)

    def forget(self):
        with self.lock:
            self.save(set())

    def press(self, name):
        """Returns None when sent, else a short reason for the panel's screen."""
        self.config.refresh()
        with self.lock:
            button = self.config.buttons.get(name)
            if button is None:
                log.error('"%s" is not in config.json', name)
                return "Not in config.json"
            if not button["send"]:
                log.warning('"%s" has no message in config.json', name)
                return "Nothing assigned yet"
            lit = self.lit()
            turn_off = bool(button["send_off"]) and name in lit
            messages = button["send_off"] if turn_off else button["send"]
            try:
                send_osc(self.config.host, self.config.port, messages)
            except ConnectionRefusedError:
                log.error('"%s" not sent: nothing is listening on %s:%d', name, self.config.host, self.config.port)
                return "Lightkey is not open"
            except OSError as e:
                log.error('"%s" not sent: %s', name, e)
                return "Could not send"
            if button["group"]:
                lit -= {n for n, b in self.config.buttons.items() if b["group"] == button["group"]}
            if turn_off:
                lit.discard(name)
            elif button["group"] or button["send_off"]:
                lit.add(name)
            self.save(lit)
        log.info('"%s" -> %s', name, "; ".join(" ".join([a, *map(str, args)]) for a, args in messages))
        return None


class LightkeyWatch(threading.Thread):
    """Looks every 3 seconds whether a program on this Mac has the OSC port open. Sends nothing to Lightkey."""

    def __init__(self, config, buttons):
        super().__init__(daemon=True)
        self.config, self.buttons = config, buttons
        self.up = True

    def check(self):
        if self.config.host not in ("127.0.0.1", "localhost"):
            return True  # another computer: cannot tell
        try:
            found = subprocess.run(["/usr/sbin/lsof", "-nP", "-t", f"-iUDP:{self.config.port}"],
                                   capture_output=True, timeout=10).stdout.strip()
        except (OSError, subprocess.TimeoutExpired):
            return True
        return bool(found)

    def run(self):
        while True:
            up = self.check()
            if up != self.up:
                log.info("Lightkey is %s", "listening" if up else "not listening (closed, or OSC is off)")
                if up:
                    self.buttons.forget()  # it has just been opened: nothing we sent before still counts
            self.up = up
            try:
                self.config.follow()
            except Exception:  # noqa: BLE001  the panels go on with the buttons they have
                log.exception("following the Lightkey project")
            time.sleep(3)


# ---------------------------------------------------------------- what every panel is told

def time_line():
    """The Mac's clock, for the lock screen (panel program 7 and later)."""
    return f"TIME:{int(time.time())}:{time.localtime().tm_gmtoff}"


def beat_lines(config, buttons, watch):
    """Once a second, USB or Wi-Fi: whether Lightkey is listening, which buttons are lit, and the language for the
    panel's own words (program 37 and later; older programs ignore it)."""
    lit = buttons.lit()
    return ([f"HB:{int(watch.up)}"] + [f"STATE:{name}:{int(name in lit)}" for name in config.buttons]
            + [f"LANG:{config.language}"])


class WifiRequest:
    """Wi-Fi settings waiting to be given to the panels plugged in by USB (helper.py --wifi writes them). The file holds
    the network's password, so it is readable by this user only and dropped after a couple of minutes."""

    def __init__(self, config_path):
        self.path = Path(config_path).resolve().with_name("wifi-request.json")
        self.sent_path = self.path.with_name("wifi-sent.json")
        self.lock = threading.Lock()  # every panel thread shares this one

    def write(self, line):
        self.sent_path.unlink(missing_ok=True)
        temp = self.path.with_suffix(".tmp")
        temp.touch(mode=0o600)
        temp.chmod(0o600)
        temp.write_text(json.dumps({"line": line, "at": time.time()}))
        temp.replace(self.path)

    def pending(self):
        """The NET line and when it was asked for, or None. Settings older than WIFI_REQUEST_LIFE are deleted."""
        try:
            data = json.loads(self.path.read_text())
        except (OSError, ValueError):
            return None
        if time.time() - data.get("at", 0) > WIFI_REQUEST_LIFE:
            self.tidy()
            return None
        return data["line"], data["at"]

    def tidy(self):
        """Removes settings left behind (expired, or from a --wifi that was interrupted), whether or not a panel is in."""
        for leftover in (self.path, self.path.with_suffix(".tmp")):
            try:
                if time.time() - leftover.stat().st_mtime > WIFI_REQUEST_LIFE:
                    leftover.unlink(missing_ok=True)
            except OSError:
                pass

    def sent(self, device):
        with self.lock:
            try:
                done = json.loads(self.sent_path.read_text())
            except (OSError, ValueError):
                done = []
            temp = self.sent_path.with_suffix(".tmp-sent")
            temp.write_text(json.dumps(sorted(set(done) | {device})))
            temp.replace(self.sent_path)

    def sent_to(self):
        try:
            return json.loads(self.sent_path.read_text())
        except (OSError, ValueError):
            return []


class WifiPanels(threading.Thread):
    """Answers panels on Wi-Fi the way LightUsher does: GET /api/panel every second, POST /api/panel/press for a tap,
    both with the PIN in X-PIN, and the same lines as over USB in reply. Off when config.json has no Wi-Fi PIN."""

    def __init__(self, config, buttons, watch):
        super().__init__(daemon=True, name="wifi")
        self.config, self.buttons, self.watch = config, buttons, watch
        self.misses, self.seen, self.lock = {}, {}, threading.Lock()

    def run(self):
        helper = self

        class Handler(BaseHTTPRequestHandler):
            timeout = WIFI_TIMEOUT  # a stalled read or write is dropped instead of waiting forever

            def setup(self):
                super().setup()
                # And the whole request, however slowly it trickles in, is cut off after twice that.
                self.cutoff = threading.Timer(2 * WIFI_TIMEOUT, self.cut)
                self.cutoff.daemon = True
                self.cutoff.start()

            def cut(self):
                try:
                    self.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

            def finish(self):
                self.cutoff.cancel()
                super().finish()

            def log_message(self, *args):
                pass

            def reply(self, status, text=""):
                body = text.encode("utf-8")
                self.send_response(status)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(body)

            def allowed(self):
                who, now = self.client_address[0], time.monotonic()
                with helper.lock:
                    count, last = helper.misses.get(who, (0, now))
                    if now - last > WIFI_LOCKOUT:
                        count = 0
                    if count >= WIFI_ATTEMPTS:
                        self.reply(429, "Too many wrong PINs; wait a minute")
                        return False
                    pin = helper.config.wifi_pin
                    if not pin or self.headers.get("X-PIN", "") != pin:
                        helper.misses[who] = (count + 1, now)
                        self.reply(401, "Wrong PIN")
                        return False
                    helper.misses.pop(who, None)
                return True

            def do_GET(self):
                path, _, query = self.path.partition("?")
                if path != "/api/panel":
                    return self.reply(404, "Not found")
                if not self.allowed():
                    return
                fields = dict(p.partition("=")[::2] for p in query.split("&") if p)
                helper.heard(self.client_address[0], fields.get("board", "")[:24], fields.get("v", "")[:8])
                helper.config.refresh()
                lines = []
                if fields.get("hash", "")[:8] != helper.config.layout_hash:
                    lines.append("LAYOUT\n" + helper.config.layout + "END:" + helper.config.layout_hash)
                lines += beat_lines(helper.config, helper.buttons, helper.watch) + [time_line()]
                self.reply(200, "\n".join(lines) + "\n")

            def do_POST(self):
                if self.path.partition("?")[0] != "/api/panel/press":
                    return self.reply(404, "Not found")
                if not self.allowed():
                    return
                try:
                    length = int(self.headers.get("Content-Length", "0"))
                except ValueError:
                    length = -1
                if not 0 < length <= 100:
                    return self.reply(400, "Bad request")
                name = self.rfile.read(length).decode("utf-8", "replace").strip()
                problem = helper.buttons.press(name)
                lines = [f"ERR:{name}:{problem}" if problem else f"ACK:{name}"]
                self.reply(200, "\n".join(lines + beat_lines(helper.config, helper.buttons, helper.watch)) + "\n")

        class Server(ThreadingHTTPServer):
            daemon_threads = True
            clients = threading.BoundedSemaphore(WIFI_CLIENTS)

            def process_request(self, request, client_address):
                if not self.clients.acquire(blocking=False):  # too many at once: close this one straight away
                    self.shutdown_request(request)
                    return
                super().process_request(request, client_address)

            def process_request_thread(self, request, client_address):
                try:
                    super().process_request_thread(request, client_address)
                finally:
                    self.clients.release()

        server, serving = None, None  # the listener, and the (pin on, port) it was opened for
        while True:
            self.config.refresh()
            wanted = (bool(self.config.wifi_pin), self.config.wifi_port)
            if server and wanted != serving:  # config.json changed: close, and open again on the new port if on
                server.shutdown()
                server.server_close()
                server = None
                log.info("panels on Wi-Fi: settings changed")
            if not server and wanted[0]:
                try:
                    server = Server(("0.0.0.0", wanted[1]), Handler)
                except OSError as e:
                    log.error("panels on Wi-Fi: cannot listen on port %d (%s); trying again in a minute", wanted[1], e)
                    time.sleep(60)
                    continue
                serving = wanted
                threading.Thread(target=server.serve_forever, daemon=True, name="wifi-server").start()
                log.info("listening for panels on Wi-Fi on port %d", wanted[1])
            time.sleep(2)

    def heard(self, address, board, version):
        with self.lock:
            if address not in self.seen or time.monotonic() - self.seen[address] > PANEL_LOST:
                log.info("panel on Wi-Fi: %s at %s (version %s)", board or "a panel", address, version or "?")
            self.seen[address] = WIFI_NOW[address] = time.monotonic()


# ---------------------------------------------------------------- the panel

def open_port(device):
    port = serial.Serial()
    port.port, port.baudrate, port.timeout, port.write_timeout, port.exclusive = device, 115200, 0.2, 1, True
    port.dtr = port.rts = False  # these two lines can hold the board in reset
    port.open()
    return port


class Panel(threading.Thread):
    """One connected panel, until it is unplugged."""

    def __init__(self, device, config, buttons, watch, wifi_request=None):
        super().__init__(daemon=True, name=device)
        self.device, self.config, self.buttons, self.watch = device, config, buttons, watch
        self.wifi_request = wifi_request
        self.is_panel = None  # True or False once known
        self.problem = None

    def run(self):
        try:
            with open_port(self.device) as port:
                self.talk(port)
        except (OSError, serial.SerialException) as e:
            self.problem = str(e)
        finally:
            PANELS_NOW.pop(self.device, None)

    def talk(self, port):
        opened = heard = time.monotonic()
        next_beat, layout_sent_at, pending = 0.0, -99.0, b""
        next_time, wifi_sent_for = 0.0, None

        def say(text):
            port.write((text + "\n").encode("utf-8"))

        while True:
            pending += port.read(port.in_waiting or 1)
            *lines, pending = pending.split(b"\n")
            pending = pending[-300:]
            now = time.monotonic()
            for raw in lines:
                line = raw.decode("ascii", "replace").strip()
                if line.startswith(NEW_HELLO):
                    line = HELLO + line[len(NEW_HELLO):]
                if line.startswith(HELLO):
                    heard = now
                    version, board, layout_hash = (line[len(HELLO):].split(":") + ["", "", ""])[:3]
                    if not self.is_panel:
                        self.is_panel = True
                        PANELS_NOW[self.device] = board
                        log.info("panel connected: %s on %s (version %s)", board, self.device, version)
                    self.config.refresh()
                    if layout_hash != self.config.layout_hash and now - layout_sent_at > 3:
                        layout_sent_at = now
                        log.info("sending the buttons to %s", self.device)
                        say("LAYOUT\n" + self.config.layout + "END:" + self.config.layout_hash)
                        next_beat = now + 0.5
                elif self.is_panel and line.startswith("BTN:"):
                    name = line[4:]
                    problem = self.buttons.press(name)
                    say(f"ERR:{name}:{problem}" if problem else f"ACK:{name}")
                    next_beat = 0.0
                elif line.startswith("#"):
                    log.debug("%s: %s", self.device, line)
            if not self.is_panel:  # say nothing until it has introduced itself
                if now - opened > HELLO_TIMEOUT:
                    self.is_panel = False
                    return
                continue
            if now - heard > PANEL_LOST:
                self.problem = "the panel went quiet"
                return
            if now >= next_beat:
                next_beat = now + 1
                say("\n".join(beat_lines(self.config, self.buttons, self.watch)))
            if now >= next_time:  # the clock for the lock screen, once a minute
                next_time = now + 60
                say(time_line())
            request = self.wifi_request.pending() if self.wifi_request else None
            if request and request[1] != wifi_sent_for:  # Wi-Fi settings from helper.py --wifi, once per request
                wifi_sent_for = request[1]
                say(request[0])
                self.wifi_request.sent(self.device)
                log.info("Wi-Fi settings %s %s", "cleared on" if request[0] == "NET:" else "sent to", self.device)


def candidates(config):
    """Only the two USB chips our panels have. USB-DMX interfaces are serial devices too, and must never be opened."""
    if config.serial_port:
        devices = config.serial_port
        return devices if isinstance(devices, list) else [devices]
    return [p.device for p in list_ports.comports() if (p.vid, p.pid) in PANEL_CHIPS]


def run_panels(config, buttons, watch, wifi_request=None):
    panels, retry_at, last_problem = {}, {}, {}
    while True:
        config.refresh()
        if wifi_request:
            wifi_request.tidy()  # a Wi-Fi password never waits on disk longer than WIFI_REQUEST_LIFE
        found = candidates(config)
        for table in (retry_at, last_problem):
            for device in set(table) - set(found):  # unplugged: start fresh
                del table[device]
        now = time.monotonic()
        for device, panel in list(panels.items()):
            if panel.is_alive():
                continue
            del panels[device]
            if panel.is_panel is False:
                log.info("%s is not a panel (no hello); looking again in a minute", device)
                retry_at[device] = now + NOT_PANEL_PAUSE
            elif panel.is_panel or panel.problem != last_problem.get(device):
                log.warning("%s: %s; will keep trying", device, panel.problem)
                last_problem[device] = panel.problem
        for device in found:
            if device not in panels and now >= retry_at.get(device, 0):
                panels[device] = Panel(device, config, buttons, watch, wifi_request)
                panels[device].start()
        time.sleep(1)


# ---------------------------------------------------------------- command line

def main():
    ap = argparse.ArgumentParser(description="Lightkey touch panel helper")
    ap.add_argument("--config", default=HERE / "config.json")
    ap.add_argument("--log", default=LOG_FILE, help="log file")
    ap.add_argument("--send", metavar="ID", help="press one button without the panel")
    ap.add_argument("--check", action="store_true", help="check config.json")
    ap.add_argument("--ports", action="store_true", help="show the USB serial devices")
    ap.add_argument("--wifi", action="store_true", help="give the plugged-in panels the Wi-Fi network")
    ap.add_argument("--wifi-off", action="store_true", help="make the plugged-in panels forget the Wi-Fi network")
    ap.add_argument("--app", action="store_true", help="for the Mac app: say every second what is going on, and end with it")
    args = ap.parse_args()

    if args.ports:
        for p in list_ports.comports():
            print(f"{p.device}  ->  {PANEL_CHIPS.get((p.vid, p.pid), 'not a panel, never opened')}")
        return 0

    Path(args.log).parent.mkdir(parents=True, exist_ok=True)
    handlers = [logging.handlers.RotatingFileHandler(args.log, maxBytes=1_000_000, backupCount=3)]
    if sys.stderr.isatty() or args.send:
        handlers.append(logging.StreamHandler())
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s", handlers=handlers)

    try:
        config = Config(args.config)
    except (OSError, ConfigError) as e:
        log.error("%s", e)
        print(f"PROBLEM: {e}", file=sys.stderr)
        return 1
    buttons = Buttons(config, Path(args.config).resolve().with_name("state.json"))

    if args.check:
        print(f"config.json is fine. Lightkey: {config.host}:{config.port}")
        if config.follows:
            print(f"Buttons from the project: {config.project or 'none found'}")
            if config.project_problem:
                print(f"PROBLEM: {config.project_problem}")
        for b in config.buttons.values():
            print(f"  {b['id']:12} {b['label']:14} {b['send_text'] or '(nothing assigned)'}")
            if b["send_off"]:
                print(f"  {'':12} {'  second tap':14} {b['send_off_text']}")
        return 0

    if args.wifi or args.wifi_off:
        return wifi_setup(config, Path(args.config), off=args.wifi_off)

    if args.send:
        problem = buttons.press(args.send)
        print(f"NOT SENT: {problem}" if problem else
              "Sent. Look in Lightkey's Window > External Control Log (OSC) to see what it did.")
        return 1 if problem else 0

    log.info("helper started")
    watch = LightkeyWatch(config, buttons)
    watch.start()
    WifiPanels(config, buttons, watch).start()
    if args.app:
        TellTheApp(config, buttons, watch).start()
    try:
        run_panels(config, buttons, watch, WifiRequest(args.config))
    except KeyboardInterrupt:
        return 0


class TellTheApp(threading.Thread):
    """With --app, for the Mac app that started this: a line of JSON a second on what is going on. Ends the helper when the app is
    gone, however it ended, so no helper is left holding the panels."""

    def __init__(self, config, buttons, watch):
        super().__init__(daemon=True, name="app")
        self.config, self.buttons, self.watch, self.parent = config, buttons, watch, os.getppid()

    def words(self):
        c = self.config
        return {"lightkey": self.watch.up, "panels": sorted(list(PANELS_NOW.values())), "wifi": len([t for t in list(WIFI_NOW.values()) if time.monotonic() - t < PANEL_LOST]),
                "project": str(c.project or ""), "problem": c.project_problem or "", "lit": sorted(self.buttons.lit()),
                "buttons": [{"id": b["id"], "label": b["label"], "color": b["color"]} for b in c.buttons.values()]}

    def run(self):
        while os.getppid() == self.parent:
            try:
                self.config.refresh()  # also when no panel is in to ask for it
                print(json.dumps(self.words()), flush=True)
            except (OSError, ValueError):
                break
            time.sleep(1)
        os._exit(0)


def this_macs_address():
    """The Mac's address on the local network, as panels on the same Wi-Fi will reach it. Sends nothing."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect(("192.0.2.1", 9))  # a documentation-only address: choosing a route sends no packet
            return s.getsockname()[0]
        except OSError:
            return None


def wifi_setup(config, config_path, off=False):
    """Hands the Wi-Fi network to the panels plugged in by USB, through the running helper (which holds their ports)."""
    request = WifiRequest(config_path)
    if off:
        line = "NET:"
    else:
        if not config.wifi_pin:
            print('First set a Wi-Fi PIN in config.json, like  "wifi": {"pin": "4826"}  (4 to 8 digits), then try again.')
            return 1
        address = this_macs_address()
        if not address:
            print("This Mac is not on a network. Join the church Wi-Fi (or plug in Ethernet) and try again.")
            return 1
        print("The panels use 2.4 GHz Wi-Fi. Type the network's name exactly, capital letters included.")
        network = input("Wi-Fi network: ").strip()
        password = getpass.getpass("Wi-Fi password (not shown; empty for an open network): ")
        if not network or "\t" in network + password or "\n" in network + password:
            print("That network name or password cannot be used.")
            return 1
        line = f"NET:{network}\t{password}\t{address}\t{config.wifi_port}\t{config.wifi_pin}"
    try:
        request.write(line)
        print("Waiting for the panels plugged in by USB (the helper must be running)…")
        first = None
        for _ in range(20):
            time.sleep(1)
            if request.sent_to() and first is None:
                first = time.monotonic()
            if first is not None and time.monotonic() - first > 4:  # a few seconds more, for other panels
                break
        done = request.sent_to()
    finally:
        request.path.unlink(missing_ok=True)  # the password does not stay on disk, even after Ctrl-C
        request.path.with_suffix(".tmp").unlink(missing_ok=True)
    if not done:
        print("No panel took it. Plug a panel in by USB, check the helper is running (install.sh), and try again.")
        return 1
    print(("Wi-Fi turned off on: " if off else "Sent to: ") + ", ".join(done))
    if not off:
        print("Once the panel's top bar says Wi-Fi, unplug it: it carries on over Wi-Fi."
              f" This Mac is {this_macs_address()}; give it a fixed address in the router so panels keep finding it.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
