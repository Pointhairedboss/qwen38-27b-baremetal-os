#!/usr/bin/env python3
"""Measure how often the model writes a working Glyph program for /draw or /app.

  python3 -I glyph/tools/draw_eval.py [--app] [--primer FILE] [--repair FILE]
          [--model M] [--tokens N] [--retries R] [--save DIR] [REQUEST ...]
  (run from the repository root after `make` and `make -C glyph`)

/draw (default): a program "works" if it loads, starts and draws something.
/app (--app): a program works if it loads and starts, has at least one button
or field, and every control can be used without an error: each field gets
"12" typed and ENTER, then each button is clicked.

Uses the Linux build (build/asm-llm), which is token-identical to the
inference kernel (greedy, no-think, chat template), so the numbers carry over
to /draw in the kernel. For each request: fill the primer, generate, run
`glyph extract`; on a code error fill the repair prompt with the diagnostic
and try again, up to --retries times, as /draw does (a reply with no program
at all is not retried: decoding is greedy, so it would repeat). A program that loads is
replayed and its canvas shown. Prints one line per request and a summary.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

DEFAULT_REQUESTS = ["a square", "a triangle", "a star", "a hexagon", "a staircase",
                    "a spiral", "a house", "a circle", "the letter L", "a zigzag line",
                    "a plus sign", "a big square and a small square"]
APP_REQUESTS = ["a counter", "a tip calculator", "an app that adds two numbers",
                "a greeting form that asks for a name", "a Celsius to Fahrenheit converter",
                "a scoreboard for two teams", "a light switch", "a vote counter for yes and no",
                "a times table for a number", "a login form", "a shopping total for three prices",
                "a quiz with one question"]


MAX_TOKENS = 128         # GLYPH_DRAW_MAX_TOKENS
APP_MAX_TOKENS = 192     # GLYPH_APP_MAX_TOKENS
RETRIES = 2              # GLYPH_DRAW_RETRIES


def fill(template, **kw):
    """glyph_draw_fill: one pass, values never rescanned, trailing newlines dropped."""
    def value(m):
        v = kw.get(m.group(1))
        return "" if v is None else v.rstrip("\n")
    return re.sub(r"\{(REQUEST|PROGRAM|ERROR)\}", value, template.rstrip("\r\n"))


def generate(model, prompt, tokens, with_tokens=False):
    r = subprocess.run(["./build/asm-llm", "-m", model, "-t", str(os.cpu_count() or 4),
                        "-n", str(tokens), "-p", prompt] + (["--print-tokens"] if with_tokens else []),
                       capture_output=True)
    text = r.stdout.decode("utf-8", "replace")
    if not with_tokens:
        return text
    err = r.stderr.decode(errors="replace")
    return (text, re.search(r"PROMPT_TOKENS:([0-9,]+)", err).group(1),
            re.search(r"GEN_TOKENS:([0-9,]*)", err).group(1))


def extract(text, tmp):
    path = os.path.join(tmp, "out.txt")
    with open(path, "w") as f:
        f.write(text)
    r = subprocess.run(["glyph/build/glyph", "extract", path], capture_output=True, text=True)
    err = r.stderr.strip()
    # "extracted:L:C: error CODE: msg" -> "line L: msg", the form /draw sends back
    if err.startswith("extracted:"):
        line = err.split(":")[1]
        err = f"line {line}: " + err.split(": ", 2)[-1]
    elif err.startswith("error "):
        err = err.split(": ", 1)[-1]
    return r.returncode, r.stdout, err


def canvas(program, tmp):
    path = os.path.join(tmp, "p.glyph")
    with open(path, "w") as f:
        f.write(program)
    r = subprocess.run(["glyph/build/glyph", "replay", path], capture_output=True, text=True)
    rows = [l[3:] for l in r.stdout.splitlines() if len(l) > 2 and l[2] == "|"]
    ink = sum(len(l) - l.count(" ") for l in rows)
    used = [l.rstrip() for l in rows if l.strip()]
    return ink, used, ("main: ok" in r.stdout)


def app_check(program, tmp):
    """Load, start, then use every control. Returns (works, controls, problem, frame)."""
    path = os.path.join(tmp, "a.glyph")
    with open(path, "w") as f:
        f.write(program)
    dump = subprocess.run(["glyph/build/glyph", "dump", path], capture_output=True, text=True).stdout
    comps = re.findall(r"^component \d+ (BUTTON|FIELD) (\S+) ", dump, re.M)
    events = ["frame"]
    for kind, name in comps:
        if kind == "FIELD":
            events += [f"click {name}", 'type "12"', "key ENTER"]
    events += [f"click {name}" for kind, name in comps if kind == "BUTTON"]
    events += ["frame", "state"]
    r = subprocess.run(["glyph/build/glyph", "replay", path, "-"], input="\n".join(events) + "\n",
                       capture_output=True, text=True)
    out = r.stdout
    frames = out.split("@ frame\n")
    first = [l[3:].rstrip() for l in frames[1].splitlines() if len(l) > 2 and l[2] == "|"] if len(frames) > 1 else []
    if "main: ok" not in out:
        return False, len(comps), "start failed: " + (out.splitlines()[1] if len(out.splitlines()) > 1 else ""), first
    if not comps:
        return False, 0, "no buttons or fields", first
    bad = [l for l in out.splitlines() if l.startswith("@ ") and "-> error" in l]
    if bad:
        return False, len(comps), "control error: " + bad[0][2:], first
    return True, len(comps), "", first


def reference(model, primer, repair, request, tmp, tokens=MAX_TOKENS, retries=RETRIES):
    """The /draw loop of glyph_draw.c on the Linux build. Returns one dict per
    generation: prompt, prompt_tokens, gen_tokens, text, code, program, error."""
    request = request.strip(" \t")
    prompt, out = fill(primer, REQUEST=request), []
    while True:
        text, ptoks, gtoks = generate(model, prompt, tokens, with_tokens=True)
        code, prog, err = extract(text, tmp)
        out.append(dict(prompt=prompt, prompt_tokens=ptoks, gen_tokens=gtoks, text=text,
                        code=code, program=prog, error=err))
        if code == 0 or not prog.strip() or len(out) > retries:
            return out
        prompt = fill(repair, REQUEST=request, PROGRAM=prog, ERROR=err)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--app", action="store_true", help="evaluate /app instead of /draw")
    ap.add_argument("--primer")
    ap.add_argument("--repair")
    ap.add_argument("--model", default="models/qwen3-1.7b-q8_0.asmbin")
    ap.add_argument("--tokens", type=int)
    ap.add_argument("--retries", type=int, default=RETRIES)
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--save", metavar="DIR", help="write each request's last program to DIR/NN.glyph")
    ap.add_argument("requests", nargs="*")
    a = ap.parse_args()
    kind = "app" if a.app else "draw"
    a.primer = a.primer or f"glyph/tools/{kind}_primer.txt"
    a.repair = a.repair or f"glyph/tools/{kind}_repair.txt"
    a.tokens = a.tokens or (APP_MAX_TOKENS if a.app else MAX_TOKENS)
    primer = open(a.primer).read()
    repair = open(a.repair).read() if os.path.exists(a.repair) else None
    reqs = a.requests or (APP_REQUESTS if a.app else DEFAULT_REQUESTS)
    ok = first = 0
    if a.save:
        os.makedirs(a.save, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for num, req in enumerate(reqs, 1):
            prompt = fill(primer, REQUEST=req)
            tries = 0
            while True:
                text = generate(a.model, prompt, a.tokens)
                code, prog, err = extract(text, tmp)
                if tries == 0:
                    first_text = text
                # /draw asks for a fix only when there is a program with an error
                if code == 0 or not prog.strip() or repair is None or tries >= a.retries:
                    break
                tries += 1
                prompt = fill(repair, REQUEST=req, PROGRAM=prog, ERROR=err)
            if code == 0 and a.app:
                good, ink, problem, used = app_check(prog, tmp)       # ink = number of controls
                if not good:
                    err = problem
            elif code == 0:
                ink, used, ran = canvas(prog, tmp)
                good = ran and ink > 0
            else:
                ink, used, good = 0, [], False
            ok += good
            first += good and tries == 0
            if a.save:
                with open(os.path.join(a.save, f"{num:02d}.glyph"), "w") as f:
                    f.write(f"; {req} ({'works' if good else 'fails: ' + (err or 'draws nothing')})\n" + prog)
            flat = " | ".join(prog.strip().splitlines()) if prog.strip() else "-"
            if a.app:
                flat = flat[:150] + ("…" if len(flat) > 150 else "")
            label = "controls" if a.app else "ink"
            print(f"{'OK ' if good else 'BAD'} tries={tries + 1} {label}={ink:3d}  {req!r:32} {flat}"
                  + ("" if good else f"   [{err or 'draws nothing'}]"))
            if not a.quiet:
                print("    model: " + repr(first_text.strip())[:200])
                if tries:
                    print("    last:  " + repr(text.strip())[:200])
                for line in used[:14]:
                    print("    " + line)
            sys.stdout.flush()
    what = "work (load, have controls, every control usable)" if a.app else "drew something"
    print(f"{ok}/{len(reqs)} {what} ({first} on the first try)")


if __name__ == "__main__":
    main()
