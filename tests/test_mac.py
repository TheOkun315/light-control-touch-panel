"""A panel looking for the Mac after its address changed, against a stand-in for HouseLights, on this Mac.

    python3 panel/tests/test_mac.py        (needs 127.0.0.1's UDP port 7704, which a stand-in can share with HouseLights)
"""
import contextlib, hashlib, hmac, os, socket, subprocess, tempfile, time, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PANEL = os.path.join(tempfile.mkdtemp(), "mac")
KEY = "00112233445566778899aabbccddeeff"


def answer(number, here="127.0.0.1", port=7701, key=KEY):
    return f"HOUSELIGHTS:{port}:" + hmac.new(key.encode(), f"mac:{number}:{here}:{port}".encode(), hashlib.sha256).hexdigest()


class LookingForTheMac(unittest.TestCase):
    def setUp(self):
        self.house = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.house.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.house.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
        self.house.bind(("127.0.0.1", 7704))
        self.house.settimeout(14)
        self.panel = subprocess.Popen([PANEL], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        os.set_blocking(self.panel.stdout.fileno(), False)
        self.tell(f"KEY {KEY}")

    def tearDown(self):
        self.panel.kill(), self.panel.wait(), self.panel.stdin.close(), self.panel.stdout.close(), self.house.close()

    def tell(self, line):
        self.panel.stdin.write(line.encode() + b"\n"), self.panel.stdin.flush()

    def said(self, within=1.0):
        until = time.time() + within
        while time.time() < until:
            line = self.panel.stdout.readline()
            if line:
                return line.decode().strip()
            time.sleep(0.01)

    def asked(self):
        text, panel = self.house.recvfrom(200)
        what, chip, number = text.decode().split(":")
        self.assertEqual((what, chip, len(number)), ("HOUSELIGHTS?", "A1B2C3D4E5F6", 32))
        return number, panel

    def test_the_proof_is_the_one_houselights_makes(self):
        # The same numbers as in whereis.rs.
        self.assertEqual(answer("0123456789abcdef0123456789abcdef", "192.168.1.20"), "HOUSELIGHTS:7701:0c0c2d8d7c45a6ceba21dd68522fbcb5a5bfbb24ce8bb4d73b3096626105729b")

    def test_it_asks_everyone_and_then_one_by_one(self):
        began = time.time()
        self.tell("LOOK 127.0.0.9 255.255.255.0")
        # 127.0.0.1 hears only what is sent to it alone.
        self.asked()
        self.assertTrue(7.9 < time.time() - began < 8.8, time.time() - began)

    def test_a_larger_network_is_searched_whole(self):
        self.tell("LOOK 127.0.2.9 255.255.252.0")
        self.asked()
        self.tell("STOP")

    def test_a_smaller_one_only_where_it_reaches(self):
        self.tell("LOOK 127.0.0.200 255.255.255.128")
        self.house.settimeout(10.5)
        with self.assertRaises(TimeoutError):
            self.house.recv(200)

    def test_it_believes_only_houselights(self):
        self.tell("LOOK 127.0.0.9 255.255.255.0")
        number, panel = self.asked()
        lies = [
            "", "HOUSELIGHTS:", "HOUSELIGHTS:7701", "HOUSELIGHTS:7701:", f"HOUSELIGHTS::{'0' * 64}", "x" * 200,
            answer(number, key="f" * 32),                       # another HouseLights
            answer("0" * 32),                                   # an answer from before
            answer(number, here="127.0.0.5"),                   # the real one, passed on from somewhere else
            answer(number).replace(":7701:", ":7702:"),         # the port changed on the way
            answer(number, port=70000),
        ]
        for lie in lies:
            self.house.sendto(lie.encode(), panel)
        self.assertIsNone(self.said(0.5))
        self.house.sendto(answer(number, port=8080).encode(), panel)
        self.assertEqual(self.said(), "#found 127.0.0.1 8080")
        # Once found it is quiet, and a new search signs a new number.
        self.tell("STOP")
        time.sleep(0.2)
        self.house.setblocking(False)
        with contextlib.suppress(BlockingIOError):
            while True:
                self.house.recv(200)
        time.sleep(1)
        with self.assertRaises(BlockingIOError):
            self.house.recv(200)

    def test_an_address_is_typed_like_on_a_phone(self):
        for keys, typed in {
            "192168120": "192.168.120.",  # the points come by themselves after three digits
            "192168120<<<.20": "192.168.1.20", "10.0.0.7": "10.0.0.7", "192.168.1.300": "192.168.1.30",
            "..1..2": "1.2", "10.0.0.7.": "10.0.0.7", "010.0.0.1": "0.0.0.1", "<<": "", "192.168.178.203": "192.168.178.203",
        }.items():
            self.tell(f"TYPE {keys}")
            whole = typed.count(".") == 3 and not typed.endswith(".") and not typed.startswith("0")
            self.assertEqual(self.said(), f"{typed} {'ok' if whole else 'no'}".strip() if typed else "no", keys)
        for keys in ("127.0.0.1", "224.0.0.1", "192.168.1"):
            self.tell(f"TYPE {keys}")
            self.assertTrue(self.said().endswith(" no"), keys)


if __name__ == "__main__":
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Werror", "-O1", "-DMAC_SWEEP_STEP_MS=8", "-fsanitize=address,undefined", os.path.join(HERE, "mac_host.cpp"), "-o", PANEL], check=True)
    unittest.main()
