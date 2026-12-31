"""A room panel and the hub's real program, without LightUsher, on this Mac.

    python3 panel/tests/test_rooms.py        (TCP port 7703 has to be free)
"""
import os, socket, subprocess, sys, tempfile, threading, time, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../hub/firmware/host"))
os.environ["HUB_PORT"] = "7703"  # where a panel looks for it
import test_hub
from test_hub import KEY, Lines, proof

PANEL = os.path.join(tempfile.mkdtemp(), "rooms")
HELLO = "HELLO:houselights-hub:4:A1B2C3D4E5F6:main:Hall"


class ARoomWithoutTheMac(unittest.TestCase):
    program = test_hub.HUB
    start, stop, type, on_wifi = (getattr(test_hub.TheHub, name) for name in ("start", "stop", "type", "on_wifi"))

    def panel(self, key=KEY, call="127.0.0.1"):
        run = subprocess.Popen([PANEL], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        os.set_blocking(run.stdout.fileno(), False)
        lines = Lines(lambda: run.stdout.read() or (time.sleep(0.02) or b""))
        lines.tell = lambda text: (run.stdin.write(text.encode() + b"\n"), run.stdin.flush())
        self.addCleanup(lambda: (run.kill(), run.wait(), run.stdin.close(), run.stdout.close()))
        lines.tell(f"KEY {key}")
        lines.tell(f"CALL {call} {HELLO}")
        return lines

    def light(self):
        """A double switch, as the hub names it and as a button."""
        self.type("PAIR:60")
        address = self.usb.until("LIGHT:")[6:22]
        return address, f"l_{address.lower()}"

    def test_it_finds_the_hub_and_switches_the_room(self):
        self.on_wifi(HUB_KEEP="1")
        address, button = self.light()
        panel = self.panel()
        self.assertIsNone(panel.until("#there", 0.6), "a panel with the show's buttons has no business with a hub")
        panel.tell(f"ROOM room_all {button}_1 {button}_2")
        self.assertTrue(panel.until("#there"))
        self.assertTrue(panel.until("HUB:"))
        panel.tell(f"PRESS {button}_1")
        self.assertEqual(panel.until("ACK:"), f"ACK:{button}_1")
        self.assertEqual(panel.until(f"STATE:{button}_1:1"), f"STATE:{button}_1:1")
        self.assertEqual(panel.until("STATE:room_all"), "STATE:room_all:1")
        # Any light on: the room's button turns all off; then all on.
        for state in ("0", "1"):
            panel.tell("PRESS room_all")
            self.assertEqual(panel.until("ACK:"), "ACK:room_all")
            for half in ("1", "2") if state == "1" else ("1",):
                self.assertTrue(panel.until(f"STATE:{button}_{half}:{state}"))
        # Somebody else switches it: the panel hears it.
        self.type(f"SET:{address}:2:off")
        self.assertTrue(panel.until(f"STATE:{button}_2:0"))
        panel.tell("PRESS l_00000000000000ff_1")
        self.assertEqual(panel.until("ERR:"), "ERR:l_00000000000000ff_1:No connection to the hub", "not one of this room")
        self.assertIsNone(panel.until("ERR:", 5), "every light answered in time")
        # LightUsher is back: the hub is left alone at once, and found again when it goes.
        panel.tell("WANT 0")
        self.assertTrue(panel.until("#gone"))
        panel.tell(f"PRESS {button}_1")
        self.assertTrue(panel.until("ERR:"))
        panel.tell("WANT 1")
        self.assertTrue(panel.until("#there"))
        self.stop()
        self.assertTrue(panel.until("#gone"))

    def test_a_stranger_gets_nothing_from_it(self):
        self.on_wifi()
        for key in ("f" * 32,):
            panel = self.panel(key)
            panel.tell("ROOM l_00158d0001a2b3c4_1")
            self.assertIsNone(panel.until("#there", 1.5), "another key")
        # A hub that is gone, and then the real one.
        self.type("NET:\t\t")
        panel = self.panel()
        panel.tell("ROOM l_00158d0001a2b3c4_1")
        self.assertIsNone(panel.until("#there", 1))
        self.type(f"NET:Church\tlong enough\t{KEY}")
        for _ in range(8):
            panel.tell(f"CALL 127.0.0.1 {HELLO}")
            if panel.until("#there", 1):
                break
        else:
            self.fail("not found again")

    def test_it_knows_where_the_hub_was(self):
        self.on_wifi()
        for kept, call in (("127.0.0.1", "127.0.0.9"), ("127.0.0.9", "127.0.0.1")):
            panel = self.panel(call=call)
            panel.tell(f"KEEP {kept}")
            panel.tell("ROOM l_00158d0001a2b3c4_1")
            self.assertEqual(panel.until("#found", 5), "#found 127.0.0.1", "where it was, else where it calls from")

    def test_it_goes_back_to_the_main_hub(self):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as any_way:
            any_way.connect(("192.0.2.1", 9))  # sends nothing: it only asks for this Mac's own address
            here = any_way.getsockname()[0]
        helper = socket.create_server((here, 7703))
        self.addCleanup(helper.close)

        def serve():
            c, _ = helper.accept()
            lines = c.makefile("rw")
            print(f"HELLO:houselights-hub:4:FFFF:extra:Office\nCHALLENGE:{'12' * 16}", file=lines, flush=True)
            _, said, own = lines.readline().strip().split(":")
            assert said == proof(f"room:{'12' * 16}:{here}")
            print("OK:key:" + proof("house:" + own), file=lines, flush=True)
            for line in lines:
                print("LIGHTS:0" if line == "LIGHTS\n" else "HELLO:houselights-hub:4:FFFF:extra:Office", file=lines, flush=True)
            lines.close(), c.close()

        serving = threading.Thread(target=serve, daemon=True)
        serving.start()
        self.on_wifi()
        panel = self.panel(call=here)
        panel.tell("WANT 0")
        panel.tell(f"CALL {here} HELLO:houselights-hub:4:FFFF:extra:Office")
        panel.tell("ROOM l_00158d0001a2b3c4_1")
        panel.tell("WANT 1")
        self.assertTrue(panel.until("HUB:"), "the helper will do")
        self.assertIsNone(panel.until("#found", 1), "but it is not the one to remember")
        panel.tell(f"CALL 127.0.0.1 {HELLO}")
        self.assertEqual(panel.until("#found", 6), "#found 127.0.0.1")
        self.assertTrue(panel.until("HUB:"))
        serving.join(3)
        self.assertFalse(serving.is_alive())

    def test_a_hub_without_zigbee_says_so(self):
        self.on_wifi(HUB_NO_ZIGBEE="1")
        panel = self.panel()
        panel.tell("ROOM l_00158d0001a2b3c4_1")
        self.assertTrue(panel.until("HUB:"))
        panel.tell("PRESS l_00158d0001a2b3c4_1")
        self.assertEqual(panel.until("ERR:"), "ERR:l_00158d0001a2b3c4_1:The hub could not switch it")


if __name__ == "__main__":
    subprocess.run(["bash", os.path.join(HERE, "../../hub/firmware/host/run.sh"), "--build"], check=True)
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-O1", "-DROOMS_BACK_MS=1500", "-fsanitize=address,undefined", os.path.join(HERE, "rooms_host.cpp"), "-o", PANEL], check=True)
    unittest.main()
