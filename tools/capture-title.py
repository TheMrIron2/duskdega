#!/usr/bin/env python3
"""Configure and record one no-input Duskdega title run through PS3 Lab."""

import argparse
from contextlib import suppress
from datetime import datetime
import math
from pathlib import Path
import re
import socket
import time


TRACE_FLIPS = 18000
SETTINGS = re.compile(
    r"frame rate 60 fps, scene hold (?:on|off), Twin enabled ([01]) ready [01] wanted [01], "
    r"v-sync on, internal (\d+)p, output (\d+)p,.* EFB copies (scaled|native),"
    r".* skipped stages: none,.* menu closed$"
)


class Lab:
    def __init__(self, connection, log):
        self.connection = connection
        self.log = log
        self.pending = b""

    def send(self, *commands):
        for command in commands:
            print(f"> {command}", file=self.log, flush=True)
        self.connection.sendall(("\n".join(commands) + "\n").encode("ascii"))

    def read(self, deadline):
        while time.monotonic() < deadline:
            line, separator, remaining = self.pending.partition(b"\n")
            if separator:
                self.pending = remaining
                wire = line.decode("utf-8", errors="replace")
                print(wire, file=self.log, flush=True)
                return wire
            try:
                data = self.connection.recv(4096)
            except socket.timeout:
                continue
            if not data:
                raise ConnectionError("PS3 Lab closed the connection")
            self.pending += data
        return None

    def wait_for(self, *prefixes, timeout):
        deadline = time.monotonic() + timeout
        while (wire := self.read(deadline)) is not None:
            payload = wire.split(" ", 2)[-1] if wire.startswith("L ") else wire
            if payload.startswith(prefixes):
                return payload
        return None


def verify_mode(lab, args):
    expected = (
        str(int(not args.no_twin)), str(args.height), str(args.height),
        "native" if args.native_copies else "scaled",
    )
    confirmed = 0
    status = None
    deadline = time.monotonic() + 30
    while confirmed < 2 and time.monotonic() < deadline:
        lab.send("status")
        status = lab.wait_for("lab: status: ", "lab: output ", timeout=3)
        if status and status.startswith("lab: output "):
            raise RuntimeError(status)
        match = SETTINGS.search(status) if status and "BENCH (no limiter)" not in status else None
        confirmed = confirmed + 1 if match and match.groups() == expected else 0
        if confirmed < 2:
            time.sleep(1)
    if confirmed != 2:
        raise RuntimeError(f"requested mode did not settle with the SELECT menu closed and all stages enabled"
                           f" (last status: {status})")
    print(status, flush=True)


def capture(lab, args):
    if not lab.wait_for("HELLO ps3lab/1 project=dusklight ", timeout=5):
        raise RuntimeError("no Duskdega PS3 Lab greeting")
    lab.send(f"out {args.height}", "status")
    output = lab.wait_for("lab: output ", "lab: status: ", timeout=10)
    if not output or output.startswith("lab: output "):
        raise RuntimeError(output or "the console did not acknowledge the output request")
    lab.send(
        "bench 0", "fps 60", "vsync 1", f"res {args.height}",
        f"opt twin {int(not args.no_twin)}", f"opt copies {int(not args.native_copies)}",
        f"opt gpuprof {int(args.gpu_profile)}",
    )
    try:
        configured = lab.wait_for(f"lab: command: opt gpuprof {int(args.gpu_profile)}",
                                  "lab: output ", timeout=10)
        if not configured or configured.startswith("lab: output "):
            raise RuntimeError(configured or "the console did not acknowledge the configuration")
        verify_mode(lab, args)
        if args.gpu_profile:
            lab.send("stages")
        lab.send(f"presenttrace {TRACE_FLIPS}")
        started = lab.wait_for("lab: present trace started", "lab: present trace already running",
                               "lab: could not allocate present trace", timeout=10)
        if not started or not started.startswith("lab: present trace started"):
            raise RuntimeError(started or "the console did not acknowledge the trace")
        print("Recording. Press Ctrl+C after the last title loop to save the CSV.", flush=True)
        end = args.seconds if args.seconds is not None else 900
        prefixes = ("lab: present trace saved ", "lab: present trace write failed", "lab: could not open ")
        try:
            result = lab.wait_for(*prefixes, timeout=end)
        except KeyboardInterrupt:
            result = None
        if result is None:
            lab.send("presenttrace 0")
            result = lab.wait_for(*prefixes, timeout=30)
        if not result or not result.startswith(prefixes[0]):
            raise RuntimeError(result or "the console did not confirm that the CSV was saved")
        print(result)
    finally:
        if args.gpu_profile:
            with suppress(OSError):
                lab.send("opt gpuprof 0")
                lab.wait_for("lab: command: opt gpuprof 0", timeout=3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="PS3 IP address or hostname")
    parser.add_argument("--port", type=int, default=40404, help="PS3 Lab TCP port (default: 40404)")
    parser.add_argument("--height", type=int, choices=(720, 1080), default=1080,
                        help="matched internal/output resolution (default: 1080)")
    parser.add_argument("--no-twin", action="store_true", help="use conventional interpolation")
    parser.add_argument("--native-copies", action="store_true", help="use native EFB copy resolution")
    parser.add_argument("--gpu-profile", action="store_true", help="record GPU stage timings")
    parser.add_argument("--seconds", type=float, help="save after this many seconds instead of waiting for Ctrl+C")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    if args.seconds is not None and (not math.isfinite(args.seconds) or args.seconds <= 0):
        parser.error("--seconds must be positive and finite")

    directory = Path(__file__).resolve().parents[1] / "build-ps3-title-runs"
    directory.mkdir(exist_ok=True)
    variant = "conventional" if args.no_twin else "twin"
    copies = "native-copies" if args.native_copies else "scaled-copies"
    profile = "gpu" if args.gpu_profile else "no-gpu"
    name = f"{datetime.now():%Y%m%d-%H%M%S-%f}-{args.height}p-{variant}-{copies}-{profile}.log"
    path = directory / name
    try:
        with socket.create_connection((args.host, args.port), timeout=10) as connection:
            connection.settimeout(0.25)
            with path.open("x", encoding="utf-8") as log:
                print(f"Saving lab output to {path}", flush=True)
                capture(Lab(connection, log), args)
    except (OSError, RuntimeError) as error:
        parser.exit(1, f"capture-title: {error}\n")


if __name__ == "__main__":
    main()
