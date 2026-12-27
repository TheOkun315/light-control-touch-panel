#!/usr/bin/env python3
"""python3 tests/test_panel.py   - the helper against a fake panel (a pseudo-terminal) and a real OSC listener."""
import json
import os
import plistlib
import pty
import re
import socket
import subprocess
import sys
import tempfile
import time
import tty
import unittest
import unittest.mock
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# The panel program: inside the built project, or panel/ beside this folder in the repository.
PANEL = ROOT if (ROOT / "firmware").is_dir() else ROOT.parent / "panel"
sys.path.insert(0, str(ROOT / "helper"))
import helper  # noqa: E402
import lightkey_project  # noqa: E402
from pythonosc.osc_message import OscMessage  # noqa: E402


class Rig:
    """A fake panel, a fake Lightkey and the real helper program running between them."""

    def __init__(self, dir_):
        self.dir = Path(dir_)
        self.lightkey = self.listen(0)
        self.udp_port = self.lightkey.getsockname()[1]
        self.master, self.slave = pty.openpty()
        tty.setraw(self.slave)
        config = json.loads((ROOT / "tests/config.json").read_text())
        self.master2, self.slave2 = pty.openpty()  # a second panel
        tty.setraw(self.slave2)
        os.set_blocking(self.master2, False)
        with socket.socket() as free:  # a free port for panels on Wi-Fi
            free.bind(("127.0.0.1", 0))
            self.wifi_port = free.getsockname()[1]
        config.update(lightkey_port=self.udp_port, serial_port=[os.ttyname(self.slave), os.ttyname(self.slave2)],
                      wifi={"pin": "4826", "port": self.wifi_port})
        self.config = self.dir / "config.json"
        self.config.write_text(json.dumps(config))
        os.set_blocking(self.master, False)
        self.buf = ""
        self.layout_hash = helper.Config(self.config).layout_hash
        self.start()

    @staticmethod
    def listen(port):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", port))
        s.settimeout(1)
        return s

    def start(self):
        self.proc = subprocess.Popen([sys.executable, ROOT / "helper/helper.py", "--config", self.config,
                                      "--log", self.dir / "helper.log"])

    def type(self, line):
        os.write(self.master, (line + "\n").encode())

    def expect(self, pattern, seconds=8, hello=True):
        end, next_hello = time.time() + seconds, 0
        while time.time() < end:
            if hello and time.time() > next_hello:
                next_hello = time.time() + 1
                self.type(f"HELLO:houselights-panel:2:test:{self.layout_hash}")
            try:
                self.buf += os.read(self.master, 4096).decode()
            except BlockingIOError:
                time.sleep(0.02)
            m = re.search(pattern, self.buf)
            if m:
                self.buf = self.buf[m.end():]
                return m.group(0)
        raise AssertionError(f"no {pattern!r}; got {self.buf!r}; log:\n{(self.dir / 'helper.log').read_text()}")

    def http(self, path, pin="4826", body=None, seconds=8):
        """A panel on Wi-Fi asking the helper; returns (status, text). Waits for the helper to start listening."""
        end = time.time() + seconds
        while True:
            request = urllib.request.Request(f"http://127.0.0.1:{self.wifi_port}{path}", data=body,
                                             headers={"X-PIN": pin}, method="POST" if body is not None else "GET")
            try:
                with urllib.request.urlopen(request, timeout=3) as answer:
                    return answer.status, answer.read().decode()
            except urllib.error.HTTPError as e:
                with e:
                    return e.code, e.read().decode()
            except (urllib.error.URLError, ConnectionError):
                if time.time() > end:
                    raise
                time.sleep(0.2)

    def osc(self):
        m = OscMessage(self.lightkey.recv(1024))
        return (m.address, *m.params)

    def stop(self):
        self.proc.kill()
        self.proc.wait()
        self.lightkey.close()
        for fd in (self.master, self.slave, self.master2, self.slave2):
            os.close(fd)


class EndToEnd(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.rig = Rig(self.tmp.name)

    def tearDown(self):
        self.rig.stop()
        self.tmp.cleanup()

    def test_button_to_osc_and_ack(self):
        r = self.rig
        r.expect("HB:")
        r.type("BTN:house_full")
        self.assertEqual(r.osc(), ("/live/selected/cue/House_Full/activate",))
        r.expect("ACK:house_full\n")
        r.type("BTN:house_off")
        self.assertEqual(r.osc(), ("/live/selected/cue/House_Full/deactivate",))
        self.assertEqual(r.osc(), ("/live/selected/cue/House_50/deactivate",))
        r.expect("ACK:house_off\n")

    def test_silent_until_the_panel_says_hello(self):
        with self.assertRaises(AssertionError):
            self.rig.expect(".", seconds=3, hello=False)

    def test_blackout_toggles_and_survives_a_helper_restart(self):
        r = self.rig
        r.expect("STATE:blackout:0")
        r.type("BTN:blackout")
        self.assertEqual(r.osc(), ("/output/master", 0.0))
        r.expect("STATE:blackout:1")
        r.proc.kill()
        r.proc.wait()
        r.buf = ""
        r.start()
        r.expect("STATE:blackout:1")
        r.type("BTN:blackout")
        self.assertEqual(r.osc(), ("/output/master", 1.0))
        r.expect("STATE:blackout:0")

    def test_lightkey_closed_is_reported_and_blackout_not_remembered(self):
        r = self.rig
        r.expect("HB:")
        r.lightkey.close()
        r.type("BTN:blackout")
        r.expect("ERR:blackout:Lightkey is not open\n")
        r.expect("HB:0", seconds=8)
        r.expect("STATE:blackout:0")
        r.lightkey = r.listen(r.udp_port)
        r.expect("HB:1", seconds=8)
        time.sleep(0.3)
        r.type("BTN:blackout")
        self.assertEqual(r.osc(), ("/output/master", 0.0))

    def test_config_edits_apply_without_restart_and_a_broken_edit_is_ignored(self):
        r = self.rig
        r.expect("HB:")
        good = json.loads(r.config.read_text())
        good["buttons"][7]["send"] = "/live/selected/cue/New/activate 2.5"
        r.config.write_text(json.dumps(good))
        r.type("BTN:spare")
        self.assertEqual(r.osc(), ("/live/selected/cue/New/activate", 2.5))
        r.config.write_text('{"buttons": [{"id": "spare" "send": "/y"}]}')
        r.type("BTN:spare")
        self.assertEqual(r.osc(), ("/live/selected/cue/New/activate", 2.5))

    def test_an_edit_reaches_the_screen(self):
        r = self.rig
        r.expect("HB:")
        self.assertNotIn("LAYOUT", r.buf)  # the panel already had these buttons
        config = json.loads(r.config.read_text())
        config["buttons"][0]["label"] = "Señal"
        r.config.write_text(json.dumps(config, ensure_ascii=False))
        got = r.expect(r"LAYOUT\n(.+\n)+?END:\w{8}\n")
        text = got[len("LAYOUT\n"):got.index("END:")]
        self.assertIn("\tSeñal\t", text)
        self.assertEqual(got.strip()[-8:], f"{helper.fnv1a(text):08x}")

    def test_groups_light_one_button_and_both_panels_agree(self):
        r = self.rig
        r.expect("HB:")
        r.type("BTN:worship")
        r.expect("STATE:worship:1")
        r.type("BTN:house_50")
        r.expect("STATE:house_50:1")
        r.type("BTN:sermon")
        r.expect("STATE:worship:0\nSTATE:sermon:1")
        r.master, r.master2, r.buf = r.master2, r.master, ""
        states = r.expect(r"HB:1\n(STATE:\w+:\d\n){8}")
        lit = re.findall(r"STATE:(\w+):1", states)
        self.assertEqual(lit, ["house_50", "sermon"])

    def test_unknown_and_empty_buttons(self):
        r = self.rig
        r.expect("HB:")
        r.type("BTN:nope")
        r.expect("ERR:nope:Not in config.json\n")
        r.type("BTN:spare")
        r.expect("ERR:spare:Nothing assigned yet\n")


class Wifi(unittest.TestCase):
    """Panels on Wi-Fi ask the helper the way they ask LightUsher, and get the same lines as over USB."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.rig = Rig(self.tmp.name)

    def tearDown(self):
        self.rig.stop()
        self.tmp.cleanup()

    def test_a_panel_on_wifi_gets_its_buttons_then_only_the_beat(self):
        r = self.rig
        status, text = r.http("/api/panel?hash=0&strips=1&v=36&board=es3c40p")
        self.assertEqual(status, 200)
        self.assertTrue(text.startswith("LAYOUT\nS\t60\t0\tLighting\nB\thouse_full\t"), text)
        self.assertIn(f"END:{r.layout_hash}\nHB:1\n", text)
        self.assertIn("STATE:blackout:0", text)
        self.assertRegex(text, r"TIME:\d+:-?\d+\n$")
        status, text = r.http(f"/api/panel?hash={r.layout_hash}&v=36&board=es3c40p")
        self.assertTrue(text.startswith("HB:1\n"), text)

    def test_a_tap_on_wifi_reaches_lightkey_and_lights_the_button_everywhere(self):
        r = self.rig
        status, text = r.http("/api/panel/press", body=b"blackout")
        self.assertEqual(status, 200)
        self.assertTrue(text.startswith("ACK:blackout\nHB:1\n"), text)
        self.assertIn("STATE:blackout:1", text)
        self.assertEqual(r.osc(), ("/output/master", 0.0))
        r.expect("STATE:blackout:1")  # the panel on USB agrees
        self.assertTrue(r.http("/api/panel/press", body=b"spare")[1].startswith("ERR:spare:Nothing assigned yet"))

    def test_wrong_pins_are_refused_then_locked_out_for_a_minute(self):
        r = self.rig
        for _ in range(5):
            self.assertEqual(r.http("/api/panel?hash=0", pin="1111")[0], 401)
        self.assertEqual(r.http("/api/panel?hash=0")[0], 429, "even the right PIN waits after five wrong ones")
        self.assertEqual(r.http("/other")[0], 404)

    def test_wifi_settings_reach_the_panel_on_usb_once(self):
        r = self.rig
        r.expect("HB:")
        request = helper.WifiRequest(r.config)
        request.write("NET:Church\tsecret\t192.168.1.20\t7702\t4826")
        r.expect("NET:Church\tsecret\t192.168.1.20\t7702\t4826\n")
        self.assertIn(os.ttyname(r.slave), request.sent_to())
        self.assertEqual(oct(request.path.stat().st_mode & 0o777), "0o600", "the password is for this user's eyes only")
        with self.assertRaises(AssertionError):
            r.expect("NET:", seconds=2)  # not again


class WifiUpkeep(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.rig = Rig(self.tmp.name)

    def tearDown(self):
        self.rig.stop()
        self.tmp.cleanup()

    def test_a_new_wifi_port_in_config_takes_effect_without_a_restart(self):
        r = self.rig
        self.assertEqual(r.http("/api/panel?hash=0")[0], 200)
        with socket.socket() as free:
            free.bind(("127.0.0.1", 0))
            new_port = free.getsockname()[1]
        config = json.loads(r.config.read_text())
        config["wifi"]["port"] = new_port
        r.config.write_text(json.dumps(config))
        old_port, r.wifi_port = r.wifi_port, new_port
        self.assertEqual(r.http("/api/panel?hash=0", seconds=10)[0], 200)
        r.wifi_port = old_port
        with self.assertRaises((urllib.error.URLError, ConnectionError)):
            r.http("/api/panel?hash=0", seconds=1)

    def test_a_forgotten_wifi_password_is_removed_even_with_no_panel(self):
        request = helper.WifiRequest(self.rig.config)
        request.write("NET:Church\tsecret\t10.0.0.2\t7702\t4826")
        old = time.time() - helper.WIFI_REQUEST_LIFE - 5
        os.utime(request.path, (old, old))
        end = time.time() + 5
        while request.path.exists() and time.time() < end:
            time.sleep(0.2)
        self.assertFalse(request.path.exists(), "the running helper removes it even when no panel takes it")


class Pieces(unittest.TestCase):
    def test_factory_layout_has_only_unassigned_blackout_and_panic(self):
        config = helper.Config(ROOT / "helper/config.json")
        self.assertEqual(list(config.buttons), ["blackout", "panic"])
        self.assertEqual([b["label"] for b in config.buttons.values()], ["Blackout", "Panic"])
        self.assertEqual([b["icon"] for b in config.buttons.values()], ["blackout", "stop"])
        self.assertEqual([b["color"] for b in config.buttons.values()], ["8F3038", "FF5148"])
        # LightUsher replaces the factory layout on connection. The separate Lightkey helper
        # has no Panic action or two-tap protocol: never ship a guessed OSC command there.
        self.assertTrue(all(not b["send"] and not b["send_off"] for b in config.buttons.values()))
        with tempfile.TemporaryDirectory() as d:
            generated = Path(d) / "default_layout.h"
            subprocess.run([sys.executable, PANEL / "firmware/tools/default_layout.py", "--output", generated], check=True)
            host = Path(d) / "layout.cpp"
            host.write_text(r'''#include "default_layout.h"
#include "layout.h"
#include <cassert>
#include <fstream>
#include <iterator>
int main(int argc, char **argv) {
    Layout factory;
    assert(factory.parse(DEFAULT_LAYOUT));
    assert(factory.buttons.size() == 2);
    assert(factory.buttons[0].label == "Blackout" && factory.buttons[1].label == "Panic");
    assert(factory.buttons[0].icon && factory.buttons[1].icon);
    std::ifstream input(argv[1]);
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    Layout actions;
    assert(actions.parse(text));
    assert(actions.buttons[0].id == "@blackout" && actions.buttons[1].id == "@panic");
    assert(actions.buttons[0].send.empty() && actions.buttons[1].send.empty());
    assert(actions.buttons[0].color == 0x8F3038 && actions.buttons[1].color == 0xFF5148);
}
''')
            exe = Path(d) / "layout"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Werror", "-I", PANEL / "firmware/include", host, "-o", exe], check=True)
            subprocess.run([exe, PANEL / "firmware/preview/sample-layout.txt"], check=True)

    def test_wifi_pins_like_houselights(self):
        for pin in ("1234", "4321", "0000", "1212", "7890", "123123"):
            self.assertTrue(helper.easy_pin(pin), pin)
        for pin in ("4826", "1357", "90210"):
            self.assertFalse(helper.easy_pin(pin), pin)
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "config.json"
            base = json.loads((ROOT / "tests/config.json").read_text())
            for wifi, problem in (({"pin": "1234"}, "too easy"), ({"pin": "12"}, "4 to 8 digits"), ({"pin": "4826", "port": 80}, "1024")):
                path.write_text(json.dumps({**base, "wifi": wifi}))
                with self.assertRaises(helper.ConfigError) as caught:
                    helper.Config(path)
                self.assertIn(problem, str(caught.exception))

    def test_messages(self):
        self.assertEqual(helper.parse_message("/output/master 0.5"), ("/output/master", [0.5]))
        self.assertEqual(helper.parse_message("/live/selected/cue/*/dimmer neutral")[1], ["neutral"])
        for bad in ("output/master", "", "/live/Main Page/cue/X/activate"):
            with self.assertRaises(helper.ConfigError):
                helper.parse_message(bad)

    def test_curly_quotes_from_textedit(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "config.json"
            f.write_text('{“buttons”: [{“id”: "a", "send": "/x"}]}', encoding="utf-8")
            self.assertEqual(helper.Config(f).buttons["a"]["send"], [("/x", [])])

    def test_the_panels_are_told_the_language(self):
        class Up:
            up = True

        class Lit:
            def lit(self):
                return set()

        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "config.json"
            f.write_text(json.dumps({"buttons": [{"id": "a", "send": "/x"}]}))
            self.assertEqual(helper.beat_lines(helper.Config(f), Lit(), Up())[-1], "LANG:en")
            f.write_text(json.dumps({"language": "ES", "buttons": [{"id": "a", "send": "/x"}]}))
            self.assertEqual(helper.beat_lines(helper.Config(f), Lit(), Up())[-1], "LANG:es")
            f.write_text(json.dumps({"language": "fr", "buttons": [{"id": "a", "send": "/x"}]}))
            with self.assertRaisesRegex(helper.ConfigError, "language"):
                helper.Config(f)

    def test_mistakes_are_explained(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "config.json"
            for buttons, word in (([{"id": "A B"}], "small letters"), ([{"id": "a", "icon": "bulbb"}], "no icon"),
                                  ([{"id": "a", "color": "brown"}], "color"), ([{"id": "a", "sent": "/x"}], "sent"),
                                  ([{"id": "a"}, {"id": "a"}], "two buttons"), ([], "1 to 12"),
                                  ([{"id": "a", "send": "/live/Main Page/cue/X/activate"}], "space inside a name")):
                f.write_text(json.dumps({"buttons": buttons}))
                with self.assertRaisesRegex(helper.ConfigError, word):
                    helper.Config(f)

    def test_only_the_panels_usb_chips_are_opened(self):
        class P:
            def __init__(self, device, vid, pid):
                self.device, self.vid, self.pid = device, vid, pid

        class C:
            serial_port = None

        real = helper.list_ports.comports
        helper.list_ports.comports = lambda: [
            P("/dev/cu.usbserial-EN1", 0x0403, 0x6001),  # ENTTEC DMX USB Pro (FTDI)
            P("/dev/cu.usbserial-310", 0x1A86, 0x7523), P("/dev/cu.usbmodem3101", 0x303A, 0x1001),
            P("/dev/cu.Bluetooth-Incoming-Port", None, None)]
        try:
            self.assertEqual(helper.candidates(C), ["/dev/cu.usbserial-310", "/dev/cu.usbmodem3101"])
        finally:
            helper.list_ports.comports = real

    def test_icon_names_match_the_firmware(self):
        header = (PANEL / "firmware/include/fonts_generated.h").read_text()
        self.assertEqual(helper.ICONS, set(re.findall(r'\{"(\w+)", 0x', header)))

    def test_wifi_encoder_matches_python_osc(self):
        samples = ["/output/master 0", "/output/master 0.35", "/live/selected/cue/Walk-in/activate",
                   "/live/*/cue/Red/activate 2.5", "/live/selected/cue/*/dimmer neutral", "/abc"]
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "osc"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Werror", "-I", PANEL / "firmware/include", ROOT / "tests/osc_host.cpp", "-o", exe], check=True)
            out = subprocess.run([exe, *samples, "no slash"], capture_output=True, text=True, check=True).stdout
        want = []
        for s in samples:
            address, args = helper.parse_message(s)
            b = helper.OscMessageBuilder(address=address)
            for a in args:
                b.add_arg(a, "f" if isinstance(a, float) else "s")
            want.append(b.build().dgram.hex())
        self.assertEqual(out.split("\n")[:-1], want + [""])


def save_project(path, buttons, page="Main"):
    """A project file with only what the helper reads: one Live page of (cue, color, x, y) buttons, 120 x 36 as Lightkey's are."""
    uid = plistlib.UID
    objects = ["$null", {"$classname": "LXCpanButton"}, {"$classname": "LXControlPanel"}]

    def add(thing):
        objects.append(thing)
        return uid(len(objects) - 1)

    items = [add({"$class": uid(1), "cue": add({"name": add(name)}), "colorName": add(color) if color else uid(0),
                  "rect": add(f"{{{{{x}, {y}}}, {{120, 36}}}}")}) for name, color, x, y in buttons]
    page = add({"$class": uid(2), "name": add(page), "items": add({"NS.objects": items})})
    top = {"livePanels": add({"NS.objects": [page]}), "selectedLivePanel": page}
    temp = Path(path).with_suffix(".tmp")
    temp.write_bytes(plistlib.dumps({"$objects": objects, "$top": top}, fmt=plistlib.FMT_BINARY))
    temp.replace(path)


class FromTheProject(unittest.TestCase):
    """"buttons": "lightkey": the cues on the Live page of the project."""

    def setUp(self):
        self.dir = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.project, self.config = self.dir / "Weekly.lightkeyproj", self.dir / "config.json"

    def made(self, buttons, **kw):
        save_project(self.project, buttons)
        return lightkey_project.buttons_from(lightkey_project.read_page(self.project)[1], **kw)

    def test_names_order_colors_and_groups(self):
        made, left = self.made([("SERMON", "Turquoise", 245, 31), ("WALK IN", "Indigo", 125, 31), ("Oración", None, 125, 67),
                                ("Fog / Haze", None, 600, 300), ("WALK IN", None, 365, 31)])
        self.assertEqual([b["id"] for b in made], ["walk_in", "sermon", "oracion", "fog_haze"])
        self.assertEqual(made[0]["send"], "/live/selected/cue/WALK_IN/activate")
        self.assertEqual(made[3]["send"], "/live/selected/cue/Fog_?_Haze/activate")
        self.assertEqual((made[1]["icon"], made[1]["color"], made[2]["icon"]), ("book", "teal", "pray"))
        # Touching buttons are one group; one standing alone goes off again with a second tap.
        self.assertEqual(len({b["group"] for b in made[:3]}), 1)
        self.assertNotIn("group", made[3])
        self.assertEqual(made[3]["send_off"], "/live/selected/cue/Fog_?_Haze/deactivate")
        self.assertEqual(left, [])
        for button in made:
            helper.parse_button(button)

    def test_corners_do_not_make_a_group(self):
        made, _ = self.made([("A", None, 0, 0), ("B", None, 120, 36)])
        self.assertTrue(all("group" not in b for b in made))

    def test_more_cues_than_fit(self):
        cues = [(f"Cue {n}", None, 0, n * 36) for n in range(15)]
        made, left = self.made(cues, leave_out=["cue 0"])
        self.assertEqual((made[0]["label"], len(made), left), ("Cue 1", 12, ["Cue 13", "Cue 14"]))

    def test_the_buttons_follow_a_saved_project_and_survive_a_broken_one(self):
        save_project(self.project, [("Walk in", None, 0, 0)])
        self.config.write_text(json.dumps({"buttons": "lightkey", "lightkey_project": str(self.project)}))
        config = helper.Config(self.config)
        self.assertEqual(list(config.buttons), ["walk_in"])
        before = config.layout_hash
        time.sleep(0.02)
        save_project(self.project, [("Walk in", None, 0, 0), ("Worship", None, 120, 0)])
        config.follow()
        config.refresh()
        self.assertEqual(list(config.buttons), ["walk_in", "worship"])
        self.assertNotEqual(config.layout_hash, before)
        self.project.write_bytes(b"half a file")
        with self.assertLogs("helper", "ERROR") as logged:
            config.follow()
            config.follow()
        config.refresh()
        self.assertEqual((len(logged.output), list(config.buttons)), (1, ["walk_in", "worship"]))
        # The Mac starts with the project out of reach: the buttons it had last time.
        with self.assertLogs("helper", "ERROR"):
            self.assertEqual(list(helper.Config(self.config).buttons), ["walk_in", "worship"])

    def test_another_project_opened_in_lightkey(self):
        other = self.dir / "Christmas.lightkeyproj"
        save_project(self.project, [("Walk in", None, 0, 0)])
        save_project(other, [("Manger", None, 0, 0)])
        self.config.write_text(json.dumps({"buttons": "lightkey"}))
        with unittest.mock.patch.object(lightkey_project, "find_project", side_effect=[self.project, other, None]):
            config = helper.Config(self.config)
            self.assertEqual(list(config.buttons), ["walk_in"])
            config.follow()
            config.refresh()
            self.assertEqual(list(config.buttons), ["manger"])
            with self.assertLogs("helper", "ERROR"):
                config.follow()
            config.refresh()
            self.assertEqual(list(config.buttons), ["manger"])
        # Back to a list written by hand.
        time.sleep(0.02)
        self.config.write_text(json.dumps({"buttons": [{"id": "mine"}]}))
        config.refresh()
        config.follow()
        self.assertEqual(list(config.buttons), ["mine"])

    def test_the_project_used_last_is_the_one(self):
        a, b = self.project, self.dir / "Christmas.lightkeyproj"
        for path, when in ((a, 2000), (b, 1000)):
            save_project(path, [("A", None, 0, 0)])
            os.utime(path, (when, when))
        said = {"mdfind": f"{a}\n{b}\n", "pgrep": "", "mdls": "(null)"}
        with unittest.mock.patch.object(lightkey_project, "run", side_effect=lambda *c: said[Path(c[0]).name]):
            self.assertEqual(lightkey_project.find_project(), a)
            said.update(pgrep="77\n", lsof=f"p77\nn{b}\n")  # Lightkey has this one open
            self.assertEqual(lightkey_project.find_project(), b)


if __name__ == "__main__":
    unittest.main()
