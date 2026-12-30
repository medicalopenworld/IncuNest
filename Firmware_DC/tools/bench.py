#!/usr/bin/env python3
"""Bench driver for IncuNest-DC: the board and the display over the bench network.

Finds both devices by MAC in the ARP table of the PC (the hotspot hands out new
addresses now and then), reads their /debug/state, forces or releases alarms
on the board, touches the display, takes screenshots and uploads firmware.

Development aid only: it talks to the bench HTTP server of the DC firmware
(CONFIG_INCUNEST_DC_BENCH_NET). Credentials from INCUNEST_BENCH_USER and
INCUNEST_BENCH_PASS (defaults: the bench ones).

    python bench.py state                  # both states, short
    python bench.py sim force=3            # one line to the board's /debug/sim
    python bench.py touch 700 40           # touch the display
    python bench.py shot out.png           # display screenshot
    python bench.py flash-display app.bin  # upload over WiFi and wait for the link
    python bench.py flash-board app.bin    # the same for the motherBoard

The motherBoard takes only signed images (sdkconfig.defaults, signed
updates): flash-board signs the image first with the key named by
INCUNEST_DC_SIGNING_KEY (a local file, never in the repository), with the
espsecure of ESP-IDF. Without that variable the image goes as it is.

As a module: `import bench; b = bench.Bench(); b.touch(700, 40)`.
"""

import base64
import http.client
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request

BOARD_MAC = "10-bd-a3-53-74-50"    # V19 of the bench
DISPLAY_MAC = "98-88-e0-11-cc-64"  # display ...CC:64 of the bench


def _auth_header():
    user = os.environ.get("INCUNEST_BENCH_USER", "incunest")
    # No default: the boards refuse to serve HTTP with the public "changeme"
    # (incunest_dc_bench); the password is the one set in the local sdkconfig.
    password = os.environ.get("INCUNEST_BENCH_PASS")
    if not password:
        sys.exit("set INCUNEST_BENCH_PASS to the bench HTTP password of the local sdkconfig")
    return "Basic " + base64.b64encode(f"{user}:{password}".encode()).decode()


def find_ip(mac):
    out = subprocess.run(["arp", "-a"], capture_output=True, text=True).stdout
    for line in out.splitlines():
        if mac.lower() in line.lower():
            m = re.search(r"(\d+\.\d+\.\d+\.\d+)", line)
            if m:
                return m.group(1)
    return None


class Bench:
    def __init__(self, board_ip=None, display_ip=None):
        self.board = board_ip or find_ip(BOARD_MAC)
        self.display = display_ip or find_ip(DISPLAY_MAC)
        self._auth = _auth_header()

    # --- HTTP -------------------------------------------------------------
    def _req(self, ip, path, data=None, ctype="text/plain", timeout=10):
        req = urllib.request.Request(f"http://{ip}{path}", data=data, method="POST" if data is not None else "GET")
        req.add_header("Authorization", self._auth)
        if data is not None:
            req.add_header("Content-Type", ctype)
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.read()

    def state(self, which="display"):
        ip = self.display if which == "display" else self.board
        return json.loads(self._req(ip, "/debug/state"))

    def hmi(self):
        return self.state("display")["hmi"]

    def board_state(self):
        return self.state("board")["board"]

    # --- board ------------------------------------------------------------
    def sim(self, line):
        return self._req(self.board, "/debug/sim", line.encode())

    def inject(self, line):
        return self._req(self.board, "/debug/inject", line.encode())

    # --- display ----------------------------------------------------------
    def touch(self, x, y, ms=150, settle=0.4):
        self._req(self.display, "/debug/act", f"touch {x} {y} {ms}".encode())
        time.sleep(ms / 1000 + settle)

    def freeze(self, ms):
        return self._req(self.display, "/debug/act", f"freeze {ms}".encode())

    def vitsim(self, seconds):
        """A made-up pulse oximeter on the display for so many seconds."""
        return self._req(self.display, "/debug/act", f"vitsim {seconds}".encode())

    def press(self, x, y, ms):
        """A touch held for ms, without waiting for it to end."""
        return self._req(self.display, "/debug/act", f"touch {x} {y} {ms}".encode())

    def drag(self, x0, y0, x1, y1, ms=600, settle=0.6):
        """A finger moved in a straight line (scrolls a list)."""
        self._req(self.display, "/debug/act", f"drag {x0} {y0} {x1} {y1} {ms}".encode())
        time.sleep(ms / 1000 + settle)

    def image(self):
        """The screen as a PIL image (RGB)."""
        import io
        from PIL import Image
        data = self._req(self.display, "/debug/screenshot", timeout=30)
        return Image.open(io.BytesIO(data)).convert("RGB")

    def shot(self, path):
        data = self._req(self.display, "/debug/screenshot", timeout=30)  # a BMP
        if path.lower().endswith(".png"):
            try:
                import io
                from PIL import Image
                Image.open(io.BytesIO(data)).save(path)
                return path
            except ImportError:
                path = path[:-4] + ".bmp"
        with open(path, "wb") as f:
            f.write(data)
        return path

    def flash_display(self, image, timeout=120):
        with open(image, "rb") as f:
            body = f.read()
        print(self._req(self.display, "/update", body, "application/octet-stream", timeout=180).decode().strip())
        time.sleep(8)
        return self.wait_link(timeout)

    def flash_board(self, image, timeout=120):
        image = sign_image(image)
        with open(image, "rb") as f:
            body = f.read()
        print(self._upload_slowly(self.board, "/update", body).strip())
        time.sleep(10)
        return self.wait_link(timeout)

    def _upload_slowly(self, ip, path, body, piece=4096, pause=0.06, timeout=180):
        """POST of a firmware image at the pace the board can write it.

        The board writes the flash as the image arrives, and every flash
        operation stops both cores of the ESP32-S3. An image that arrives as
        fast as the network gives it leaves the rest of the firmware a few
        per cent of the time for some 20 s: the link with the display is
        declared lost and the task watchdog restarts the board (finding
        PRB-137). One piece and a pause give the other tasks their time.
        """
        conn = http.client.HTTPConnection(ip, timeout=timeout)
        try:
            conn.putrequest("POST", path)
            conn.putheader("Authorization", self._auth)
            conn.putheader("Content-Type", "application/octet-stream")
            conn.putheader("Content-Length", str(len(body)))
            conn.endheaders()
            for at in range(0, len(body), piece):
                conn.send(body[at:at + piece])
                time.sleep(pause)
            r = conn.getresponse()
            text = r.read().decode(errors="replace")
            if r.status != 200:
                raise OSError("HTTP %d: %s" % (r.status, text.strip()))
            return text
        finally:
            conn.close()

    def wait_link(self, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            try:
                link = self.hmi()["link"]
                if link.get("alive") and link.get("state_known"):
                    return True
            except (OSError, urllib.error.URLError, ValueError, KeyError):
                pass
            time.sleep(2)
        return False

    def wait(self, predicate, timeout=10, every=0.3):
        end = time.time() + timeout
        while time.time() < end:
            try:
                if predicate():
                    return True
            except (OSError, urllib.error.URLError, ValueError, KeyError):
                pass
            time.sleep(every)
        return False


def sign_image(image):
    """Signs image with INCUNEST_DC_SIGNING_KEY (Secure Boot V2, RSA) into
    <image>.signed.bin and returns that path; the image itself if no key."""
    key = os.environ.get("INCUNEST_DC_SIGNING_KEY")
    if not key:
        return image
    tool = shutil.which("espsecure") or shutil.which("espsecure.exe")
    cmd = [tool] if tool else [sys.executable, "-m", "espsecure"]
    out = image + ".signed.bin"
    subprocess.run(cmd + ["sign-data", "--version", "2", "--keyfile", key, "--output", out, image],
                   check=True, stdout=subprocess.DEVNULL)
    return out


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    b = Bench()
    cmd, args = argv[0], argv[1:]
    if cmd == "ips":
        print(f"board {b.board}  display {b.display}")
    elif cmd == "state":
        h = b.hmi()
        st = b.board_state()
        print(json.dumps({"display": {"link": h["link"]["alive"], "state": h["state"], "ui": h["ui"]},
                          "board": {"alarms": st["alarms"], "heater": st.get("heater")}}, indent=1))
    elif cmd == "sim":
        print(b.sim(" ".join(args)).decode().strip())
    elif cmd == "inject":
        print(b.inject(" ".join(args)).decode().strip())
    elif cmd == "touch":
        b.touch(int(args[0]), int(args[1]), int(args[2]) if len(args) > 2 else 150)
    elif cmd == "freeze":
        print(b.freeze(int(args[0])).decode().strip())
    elif cmd == "shot":
        print(b.shot(args[0]))
    elif cmd == "flash-board":
        print("link back" if b.flash_board(args[0]) else "NO LINK")
    elif cmd == "flash-display":
        print("link back" if b.flash_display(args[0]) else "NO LINK")
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
