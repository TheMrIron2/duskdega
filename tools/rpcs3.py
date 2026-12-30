#!/usr/bin/env python3
"""Run Duskdega in a private RPCS3 and drive it through the PS3 Lab link.

    python tools/rpcs3.py <out-dir> <step>...

Steps run in order:
    wait:<seconds>             let the game run
    until:<text>[:<seconds>]   wait for a log line that contains the text (default 60 s)
    pad:<BUTTON[+BUTTON]>[:ms] hold buttons (START, CROSS, UP, ...)
    stick:<lx>,<ly>[:ms]       hold the left stick (0..255, 128 is the centre)
    shot:<name>                save the game's own 1080p picture as <out-dir>/<name>.png
    window:<name>              save RPCS3's window, which also shows the overlay (Windows only)
    anything else              sent as a lab command, e.g. "warp F_SP103 1 0"

RPCS3 lives in .ps3-sdk/rpcs3 with the installed package and a disc image under
dev_hdd0/game/DUSK00001/USRDIR. Only the RPCS3 process started here is stopped.
"""
import pathlib
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
RPCS3 = ROOT / ".ps3-sdk" / "rpcs3"
GAME = RPCS3 / "dev_hdd0/game/DUSK00001"
JOB = RPCS3 / "dev_hdd0/tmp/ps3lab/job.cfg"
PORT = 40555  # not the lab's default, so that another emulator can keep that one
BUTTONS = {name: 1 << bit for bit, name in enumerate(
    "SELECT L3 R3 START UP RIGHT DOWN LEFT L2 R2 L1 R1 TRIANGLE CIRCLE CROSS SQUARE".split())}


class Lab:
    def __init__(self, process, log):
        self.process, self.log = process, log
        self.lines, self.seen, self.lost = [], 0, False
        deadline = time.monotonic() + 180  # the first boot compiles the PPU code
        while True:
            if process.poll() is not None or time.monotonic() > deadline:
                raise SystemExit("rpcs3: no lab link")
            if not JOB.exists():  # RPCS3 empties /dev_hdd0/tmp when it starts
                JOB.parent.mkdir(parents=True, exist_ok=True)
                JOB.write_bytes(f"job=rpcs3\nport={PORT}\n".encode())
            try:
                self.socket = socket.create_connection(("127.0.0.1", PORT), 1)
                self.socket.settimeout(None)
                break
            except OSError:
                time.sleep(0.5)
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        try:
            for line in self.socket.makefile(encoding="utf-8", errors="replace"):
                self.log.write(line)
                self.log.flush()
                self.lines.append(line.rstrip())
        except OSError:
            pass
        self.lost = True

    def send(self, line):
        self.socket.sendall((line + "\n").encode())

    def until(self, text, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            while self.seen < len(self.lines):
                line = self.lines[self.seen]
                self.seen += 1
                if text in line:
                    return line
            if self.lost:
                raise SystemExit(f"rpcs3: the game stopped while waiting for: {text}")
            time.sleep(0.05)
        raise SystemExit(f"rpcs3: timed out waiting for: {text}")


def capture_window(pid, path):
    import ctypes
    from ctypes import wintypes as w
    user, gdi = ctypes.WinDLL("user32"), ctypes.WinDLL("gdi32")
    user.SetProcessDPIAware()
    windows = []

    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def visit(window, _):
        owner, area = w.DWORD(), w.RECT()
        user.GetWindowThreadProcessId(window, ctypes.byref(owner))
        user.GetClientRect(window, ctypes.byref(area))
        if owner.value == pid and user.IsWindowVisible(window):
            windows.append((area.right * area.bottom, window, area.right, area.bottom))
        return True

    user.EnumWindows(visit, 0)
    _, window, width, height = max(windows)
    user.GetDC.restype = gdi.CreateCompatibleDC.restype = w.HDC
    gdi.CreateCompatibleBitmap.restype = w.HBITMAP
    user.GetDC.argtypes, user.ReleaseDC.argtypes = [w.HWND], [w.HWND, w.HDC]
    user.PrintWindow.argtypes = [w.HWND, w.HDC, w.UINT]
    gdi.CreateCompatibleDC.argtypes = gdi.DeleteDC.argtypes = [w.HDC]
    gdi.CreateCompatibleBitmap.argtypes = [w.HDC, ctypes.c_int, ctypes.c_int]
    gdi.SelectObject.argtypes, gdi.DeleteObject.argtypes = [w.HDC, w.HGDIOBJ], [w.HGDIOBJ]
    gdi.GetDIBits.argtypes = [w.HDC, w.HBITMAP, w.UINT, w.UINT, ctypes.c_void_p, ctypes.c_void_p, w.UINT]
    screen = user.GetDC(window)
    memory, bitmap = gdi.CreateCompatibleDC(screen), gdi.CreateCompatibleBitmap(screen, width, height)
    previous = gdi.SelectObject(memory, bitmap)
    user.PrintWindow(window, memory, 3)  # the client area, with what the GPU drew
    gdi.SelectObject(memory, previous)
    info = ctypes.create_string_buffer(struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 32, *[0] * 6))
    pixels = ctypes.create_string_buffer(width * height * 4)
    gdi.GetDIBits(memory, bitmap, 0, height, pixels, info, 0)
    gdi.DeleteObject(bitmap)
    gdi.DeleteDC(memory)
    user.ReleaseDC(window, screen)
    rgb = bytearray(width * height * 3)
    for channel in range(3):
        rgb[channel::3] = pixels.raw[2 - channel::4]
    rows = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def step(lab, out, text):
    print(">", text, flush=True)
    kind, _, rest = text.partition(":")
    if kind == "wait":
        time.sleep(float(rest))
    elif kind == "until":
        match = re.fullmatch(r"(.*?)(?::(\d+))?", rest)
        print("  ", lab.until(match[1], int(match[2] or 60)))
    elif kind == "pad":
        names, _, ms = rest.partition(":")
        lab.send(f"PAD 0 {sum(BUTTONS[n] for n in names.split('+')):x} {ms or 150}")
        time.sleep(int(ms or 150) / 1000 + 0.15)
    elif kind == "stick":
        where, _, ms = rest.partition(":")
        x, y = where.split(",")
        lab.send(f"STICK 0 {x} {y} 128 128 {ms or 500}")
        time.sleep(int(ms or 500) / 1000 + 0.15)
    elif kind == "shot":
        lab.seen = len(lab.lines)
        lab.send("shot")
        line = lab.until("saved to ", 20)
        name = re.search(r"Dusklight_[^/ ,]+\.png", line)[0]
        shutil.move(GAME / "screenshots" / name, out / f"{rest}.png")
    elif kind == "window":
        capture_window(lab.process.pid, out / f"{rest}.png")
    else:
        lab.send(text)


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    out = pathlib.Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    process = subprocess.Popen([RPCS3 / "rpcs3.exe", "--no-gui", GAME / "USRDIR/EBOOT.BIN"], cwd=RPCS3)
    try:
        with open(out / "lab.log", "w", encoding="utf-8") as log:
            lab = Lab(process, log)
            for text in sys.argv[2:]:
                step(lab, out, text)
    finally:
        process.terminate()
        process.wait(20)


if __name__ == "__main__":
    main()
