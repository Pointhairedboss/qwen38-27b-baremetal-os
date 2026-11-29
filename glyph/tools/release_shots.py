#!/usr/bin/env python3
"""Sequences of VGA screens for the release notes, from the bootable Glyph kernel.

  python3 -I tools/release_shots.py [OUTDIR]     (default docs/screenshots/release)
  (run in glyph/ after `make glyph-os`)

- spin-0..4.png and spin.gif: the demo's turtle emblem turned 15 degrees per
  press of Spin (the emblem has 6-fold symmetry, so 4 presses loop).
- turing-0..N.png and turing.gif: the Turing machine from its start, a step at
  a time, then run to the halt.
Keys go in as PS/2 scancodes (QEMU monitor sendkey); screens are QEMU
screendumps of VGA text memory. Needs qemu-system-x86_64 and ImageMagick.
"""
import os
import socket
import subprocess
import sys
import tempfile
import time

OUT = sys.argv[1] if len(sys.argv) > 1 else "docs/screenshots/release"
KERNEL = "build/glyph-os.elf"


class VM:
    def __init__(self, cmdline, tmp):
        self.tmp = tmp
        sock = os.path.join(tmp, "mon.sock")
        self.proc = subprocess.Popen([
            "qemu-system-x86_64", "-machine", "pc", "-cpu", "max", "-m", "256M",
            "-no-reboot", "-display", "none", "-vga", "std", "-serial", "null",
            "-monitor", f"unix:{sock},server,nowait", "-kernel", KERNEL, "-append", cmdline])
        for _ in range(100):
            if os.path.exists(sock):
                break
            time.sleep(0.05)
        self.mon = socket.socket(socket.AF_UNIX)
        self.mon.connect(sock)
        self.prompt()
        time.sleep(2.0)

    def prompt(self):
        buf = b""
        while not buf.endswith(b"(qemu) "):
            chunk = self.mon.recv(4096)
            if not chunk:
                return
            buf += chunk

    def cmd(self, line):
        self.mon.sendall(line.encode() + b"\n")
        self.prompt()

    def keys(self, *names):
        for k in names:
            self.cmd(f"sendkey {k}")
            time.sleep(0.25)
        time.sleep(0.6)

    def shot(self, name):
        ppm = os.path.join(self.tmp, name + ".ppm")
        self.cmd(f"screendump {ppm}")
        png = os.path.join(OUT, name + ".png")
        subprocess.run(["convert", ppm, "-filter", "point", "-resize", "200%", png], check=True)
        print("captured", png)
        return png

    def close(self):
        self.mon.sendall(b"quit\n")
        self.proc.wait(timeout=10)


def gif(frames, name, delay):
    cmd = ["convert", "-loop", "0"]
    for f in frames:
        cmd += ["-delay", str(delay), f]
    subprocess.run(cmd + ["-layers", "Optimize", os.path.join(OUT, name)], check=True)
    print("wrote", os.path.join(OUT, name))


os.makedirs(OUT, exist_ok=True)
with tempfile.TemporaryDirectory() as tmp:
    vm = VM("app=demo", tmp)
    vm.keys("tab", "tab", "tab", "tab")                   # dec, inc, reset, name -> Spin
    spin = [vm.shot("spin-0")]
    for i in range(1, 5):
        vm.keys("ret")
        spin.append(vm.shot(f"spin-{i}"))
    vm.close()
gif(spin[:4], "spin.gif", 40)

with tempfile.TemporaryDirectory() as tmp:
    vm = VM("app=turing", tmp)
    turing = [vm.shot("turing-0")]
    vm.keys("tab", "tab", "tab")                          # BB-2, BB-3, BB-4 -> Step
    for i in range(1, 7):
        vm.keys("ret")
        turing.append(vm.shot(f"turing-{i}"))
    vm.keys("tab", "ret")                                 # Run to the halt
    turing.append(vm.shot("turing-halt"))
    vm.close()
gif(turing, "turing.gif", 120)
