#!/usr/bin/env python3
"""/draw or /app in the Qwen inference kernel: an end-to-end check under QEMU.

  python3 -I glyph/tests/qemu_draw.py [--app] MODEL.asmbin [REQUEST] [OUTDIR]
  (run from the repository root after `make os inference` and `make -C glyph`)

With --app the same checks run for /app (an interface instead of a drawing);
after the app opens, "12" and ENTER are typed into it before ESC.

1. Linux reference: the /draw loop of glyph_draw.c run on build/asm-llm and
   `glyph extract` (tools/draw_eval.py reference()): every prompt, its prompt
   and generated token IDs, and the extracted program.
2. build/asm-llm-os.elf boots in QEMU with the model (REPL, print_tokens=1).
3. "/draw" alone prints the usage line and generates nothing.
4. "/draw REQUEST": each generation's PROMPT_TOKENS and GEN_TOKENS are
   identical to Linux, the kernel makes the same number of attempts, the
   drawing appears on VGA (screenshot), ESC returns, the program printed after
   "[draw] program:" is the Linux extraction, and "[draw] back to asm-llm".
5. A question afterwards: tokens identical to Linux (the chat works after /draw).
VGA screenshots go to OUTDIR (default glyph/docs/screenshots), and the same
run is recorded as OUTDIR/inference-draw.gif (or inference-app.gif): boot, the
typed request, the reply streaming, the result, ESC. Needs ImageMagick.
"""
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import draw_eval  # noqa: E402
from qemu_kernel import Kernel  # noqa: E402

ARGS = sys.argv[1:]
APP = ARGS[:1] == ["--app"]
if APP:
    ARGS = ARGS[1:]
CMD = "app" if APP else "draw"
VERB = "running" if APP else "drawing"
TOKENS = draw_eval.APP_MAX_TOKENS if APP else draw_eval.MAX_TOKENS
MODEL = ARGS[0] if ARGS else "models/qwen3-1.7b-q8_0.asmbin"
REQUEST = ARGS[1] if len(ARGS) > 1 else ("an app that adds two numbers" if APP else "a hexagon")
OUT = ARGS[2] if len(ARGS) > 2 else "glyph/docs/screenshots"
SHOT1, SHOT2 = ("vm-16-app", "vm-17-app-after") if APP else ("vm-13-draw", "vm-14-draw-after")
QUESTION = "What is the capital of France? Answer in one word."
SMP = os.cpu_count() or 4

failures = 0
frames = []


def frame(k, tmp, label):
    """A GIF frame: the VGA screen now."""
    ppm = os.path.join(tmp, f"frame{len(frames):02d}.ppm")
    k.mon_cmd(f"screendump {ppm}")
    frames.append(ppm)
    print(f"  frame {len(frames)}: {label}")


def check(label, ok, detail=""):
    global failures
    print(("PASS " if ok else "FAIL ") + label + (f"  ({detail})" if detail else ""))
    failures += 0 if ok else 1


primer = open(f"glyph/tools/{CMD}_primer.txt").read()
repair = open(f"glyph/tools/{CMD}_repair.txt").read()
os.makedirs(OUT, exist_ok=True)
with tempfile.TemporaryDirectory() as tmp:
    print(f"Linux reference for /{CMD} {REQUEST!r} (build/asm-llm + glyph extract):")
    ref = draw_eval.reference(MODEL, primer, repair, REQUEST, tmp, tokens=TOKENS)
    for i, a in enumerate(ref):
        print(f"  attempt {i + 1}: {a['text'].strip()!r}")
        print(f"    GEN_TOKENS:{a['gen_tokens']}  extract: " + ("ok" if a["code"] == 0 else a["error"]))
    want = ref[-1]["program"] if ref[-1]["code"] == 0 else None
    _, q_ptoks, q_gtoks = draw_eval.generate(MODEL, QUESTION, 12, with_tokens=True)

    k = Kernel(tmp, "print_tokens=1 shutdown=0", MODEL, SMP, OUT)      # straight to the REPL
    t0 = time.time()
    print("Kernel (build/asm-llm-os.elf) booting under QEMU ...")
    pos = k.wait_for(r"asm-llm> ", 0, 600).end()
    time.sleep(1)
    frame(k, tmp, "boot: banner and asm-llm> prompt")

    k.send(f"/{CMD}")
    m = k.wait_for(rf"\[{CMD}\] usage: /{CMD} WHAT.*?asm-llm> ", pos, 120)
    check(f"/{CMD} with no request prints the usage and generates nothing",
          "PROMPT_TOKENS" not in k.text()[pos:m.end()] and "new chat" not in k.text()[pos:m.end()])
    pos = m.end()

    k.ser.sendall(f"/{CMD} {REQUEST}".encode())                       # typed, ENTER after the frame
    time.sleep(2)
    frame(k, tmp, f"typed /{CMD} {REQUEST}")
    k.ser.sendall(b"\r")
    t1 = time.time()
    gens = []
    # frames of the first reply streaming: when the program starts, and near its end
    first = "PANEL" if APP else "REPEAT|FD"
    m = k.wait_for(rf"({first})|GEN_TOKENS:", pos, 4 * 3600)      # whichever comes first
    if m.group(1):
        frame(k, tmp, "the model writes the program (streamed as it decodes)")
        m = k.wait_for(r"(\nON |\])|GEN_TOKENS:", m.end(), 4 * 3600)
        if m.group(1):
            time.sleep(20)
            frame(k, tmp, "...and finishes it")
    for i, a in enumerate(ref):
        m = k.wait_for(r"PROMPT_TOKENS:([0-9,]+).*?GEN_TOKENS:([0-9,]*)", pos, 4 * 3600)
        gens.append((m.group(1), m.group(2)))
        print(f"  generation {i + 1} after {time.time() - t1:.0f} s")
        check(f"/{CMD} generation {i + 1}: prompt tokens identical to Linux", m.group(1) == a["prompt_tokens"])
        check(f"/{CMD} generation {i + 1}: generated tokens identical to Linux", m.group(2) == a["gen_tokens"],
              f"GEN_TOKENS:{m.group(2)}")
        pos = m.end()
    if want is not None:
        m = k.wait_for(rf"\[{CMD}\] {VERB} it \(ESC returns\)", pos, 600)
        time.sleep(3)
        frame(k, tmp, "Glyph draws it" if not APP else "Glyph runs the app")
        if APP:
            k.keys("1", "2", "ret")                                    # use it: type into the first control
            frame(k, tmp, "typed 12 and ENTER into the app")
        k.shot(SHOT1)
        k.keys("esc")
        m2 = k.wait_for(rf"\[{CMD}\] program:\r?\n(.*?)\[{CMD}\] (done|the program stopped).*?"
                        rf"\[{CMD}\] back to asm-llm \(new chat\).*?asm-llm> ", m.end(), 600)
        got = m2.group(1).replace("\r\n", "\n")
        check(f"/{CMD} ran the program Linux extracted, ESC returned", got == want, repr(got))
        k.shot(SHOT2)
        frame(k, tmp, "ESC: the program, and back at asm-llm>")
    else:
        m2 = k.wait_for(rf"\[{CMD}\] back to asm-llm \(new chat\).*?asm-llm> ", pos, 600)
        check(f"/{CMD} gave up as Linux did (no working program)", f"[{CMD}] {VERB} it" not in k.text()[pos:m2.end()])
    check(f"/{CMD} made as many attempts as Linux", "PROMPT_TOKENS" not in k.text()[pos:m2.start()],
          f"{len(ref)} attempt(s)")
    pos = m2.end()

    t2 = time.time()
    k.send(QUESTION)
    m = k.wait_for(r"PROMPT_TOKENS:([0-9,]+).*?GEN_TOKENS:([0-9,]*)", pos, 7200)
    print(f"  REPL answer after {time.time() - t2:.0f} s")
    check(f"question after /{CMD}: prompt tokens identical to Linux", m.group(1) == q_ptoks)
    check(f"question after /{CMD}: answer tokens identical to Linux", m.group(2) == q_gtoks, f"GEN_TOKENS:{m.group(2)}")
    k.wait_for(r"asm-llm> ", m.end(), 600)
    transcript = k.text()
    with open(os.path.join(OUT, "..", f"{CMD}-serial.txt"), "w") as f:
        f.write(transcript.replace("\r\n", "\n"))
    k.quit()
    print(f"  total {time.time() - t0:.0f} s")
    gif = os.path.join(OUT, f"inference-{CMD}.gif")
    cmd = ["convert", "-loop", "0"]
    for i, f in enumerate(frames):
        cmd += ["-delay", "500" if i == len(frames) - 1 else "220", f]
    subprocess.run(cmd + ["-layers", "Optimize", gif], check=True)
    print(f"  wrote {gif} ({len(frames)} frames)")

print("--- serial console (excerpt) ---")
print(transcript[-2500:])
print(f"{failures} failed")
sys.exit(1 if failures else 0)
