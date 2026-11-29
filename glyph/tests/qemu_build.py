#!/usr/bin/env python3
"""The build loop at boot, end to end under QEMU, against the Linux build.

  python3 -I glyph/tests/qemu_build.py [--demo] [MODEL.asmbin] [REQUEST] [OUTDIR]
  (run from the repository root after `make os inference` and `make -C glyph`)

1. Linux reference: `glyph build --headless --print-tokens` (build/asm-llm,
   the same conversation as token ids) gives every turn's prompt and
   generated token ids for REQUEST.
2. build/asm-llm-os.elf boots in QEMU with build=1 print_tokens=1 and lands in
   the build loop ("build> ").
3. REQUEST is typed: every turn's PROMPT_TOKENS and GEN_TOKENS must equal
   Linux's, and the kernel must take as many turns.
4. If Linux ran the app, the kernel runs it on VGA: keys are typed into it
   (15, TAB, 80, TAB, ENTER), ESC returns to "build> ".
Screenshots and OUTDIR/inference-build.gif (boot, request, the model writing
the tool call, the app, the app in use, back at build>) go to OUTDIR
(default glyph/docs/screenshots); the COM1 transcript to glyph/docs/build-serial.txt.

--demo boots with build=1 only (no token ids on the screen) and records the
same screens without comparing tokens: the clean recording for the docs.
"""
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qemu_kernel import Kernel  # noqa: E402

ARGS = sys.argv[1:]
DEMO = ARGS[:1] == ["--demo"]
if DEMO:
    ARGS = ARGS[1:]
MODEL = ARGS[0] if ARGS else "models/qwen3-1.7b-q8_0.asmbin"
REQUEST = ARGS[1] if len(ARGS) > 1 else "a tip calculator"
OUT = ARGS[2] if len(ARGS) > 2 else "glyph/docs/screenshots"
SMP = os.cpu_count() or 4
failures = 0
frames = []


def check(label, ok, detail=""):
    global failures
    print(("PASS " if ok else "FAIL ") + label + (f"  ({detail})" if detail else ""))
    failures += 0 if ok else 1


def frame(k, tmp, label):
    ppm = os.path.join(tmp, f"frame{len(frames):02d}.ppm")
    k.mon_cmd(f"screendump {ppm}")
    frames.append(ppm)
    print(f"  frame {len(frames)}: {label}")


os.makedirs(OUT, exist_ok=True)
print(f"Linux reference: glyph build {REQUEST!r}")
r = subprocess.run(["glyph/build/glyph", "build", "--headless", "--print-tokens", MODEL],
                   input=REQUEST + "\n", capture_output=True, text=True)
turns = list(zip(re.findall(r"PROMPT_TOKENS:([0-9,]*)", r.stderr), re.findall(r"GEN_TOKENS:([0-9,]*)", r.stderr)))
ran = "[build] running it" in r.stdout
print(r.stdout)
print(f"  {len(turns)} turn(s); the app {'ran' if ran else 'did not run'}")

with tempfile.TemporaryDirectory() as tmp:
    k = Kernel(tmp, "build=1" if DEMO else "print_tokens=1 build=1", MODEL, SMP, OUT)
    t0 = time.time()
    pos = k.wait_for(r"build> ", 0, 900).end()
    check("boots into the build loop", "say what to build" in k.text())
    time.sleep(1)
    frame(k, tmp, "boot: the build loop")
    k.ser.sendall(REQUEST.encode())
    time.sleep(2)
    frame(k, tmp, f"typed {REQUEST}")
    k.ser.sendall(b"\r")
    m = k.wait_for(r"(\"program\")|GEN_TOKENS:", pos, 6 * 3600)
    if m.group(1):
        k.wait_for(r"\\nON |GEN_TOKENS:", m.end(), 6 * 3600)
        frame(k, tmp, "the model writes the tool call (streamed as it decodes)")
    for i, (ptoks, gtoks) in enumerate(turns):
        if DEMO:                                                # no token ids printed: wait for the turn's end
            m = k.wait_for(r"</tool_call>|\[build\]", pos, 6 * 3600)
            pos = m.end()
            continue
        m = k.wait_for(r"PROMPT_TOKENS:([0-9,]+).*?GEN_TOKENS:([0-9,]*)", pos, 6 * 3600)
        print(f"  turn {i + 1} after {time.time() - t0:.0f} s")
        check(f"turn {i + 1}: prompt tokens identical to Linux", m.group(1) == ptoks)
        check(f"turn {i + 1}: generated tokens identical to Linux", m.group(2) == gtoks, f"GEN_TOKENS:{m.group(2)}")
        pos = m.end()
    if ran:
        m = k.wait_for(r"\[build\] running it \(ESC returns\)", pos, 600)
        time.sleep(3)
        frame(k, tmp, "Glyph runs the app")
        k.shot("vm-18-build-app")
        k.keys("1", "5", "tab", "8", "0", "tab", "ret")
        frame(k, tmp, "typed 15, 80 and pressed the button")
        k.shot("vm-19-build-app-used")
        k.keys("esc")
        pos = m.end()
    m = k.wait_for(r"build> ", pos, 600)
    if not DEMO:
        check("back at build> after the request", "PROMPT_TOKENS" not in k.text()[pos:m.start()],
              f"{len(turns)} turn(s), as on Linux")
    time.sleep(1)
    frame(k, tmp, "ESC: back at build>")
    k.shot("vm-20-build-after")
    with open(os.path.join(OUT, "..", "build-demo-serial.txt" if DEMO else "build-serial.txt"), "w") as f:
        f.write(k.text().replace("\r\n", "\n"))
    k.quit()
    print(f"  total {time.time() - t0:.0f} s")
    gif = os.path.join(OUT, "inference-build.gif")
    cmd = ["convert", "-loop", "0"]
    for i, f in enumerate(frames):
        cmd += ["-delay", "500" if i == len(frames) - 1 else "220", f]
    subprocess.run(cmd + ["-layers", "Optimize", gif], check=True)
    print(f"  wrote {gif} ({len(frames)} frames)")

print(f"{failures} failed")
sys.exit(1 if failures else 0)
