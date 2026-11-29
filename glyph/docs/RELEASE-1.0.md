# Glyph 1.0

**Boot a machine. Say what you want. A language model writes a small program, and the machine runs it. No operating system.**

Glyph is two things that only make sense together:

- **A tiny programming language** for interactive text-screen programs. It is
  a Turing-complete LOGO: turtle graphics, procedures, recursion, plus
  windows, buttons and text fields. A whole app is typically 10–20 lines.
- **A loop that runs at boot.** On a bare-metal machine running a language
  model directly on the hardware, you type what you want. The model calls one
  tool, `run(program)`. Glyph runs the program, or hands the error back to the
  model, until you have your app.

There is no operating system, no files, no processes and no graphics stack.
There is a CPU, a VGA text screen, a keyboard, a language model in assembly,
and an interpreter of about 4,200 lines of freestanding C.

This document describes release 1.0: what it does, how it works, how it was
verified, what it cannot do yet, and where it goes next.

---

## Contents

1. [The idea](#1-the-idea)
2. [What is in 1.0](#2-what-is-in-10)
3. [Screens](#3-screens)
4. [The language in ten minutes](#4-the-language-in-ten-minutes)
5. [How it works](#5-how-it-works)
6. [Verification](#6-verification)
7. [What the model can do today](#7-what-the-model-can-do-today)
8. [Building and running](#8-building-and-running)
9. [Limits and known issues](#9-limits-and-known-issues)
10. [Roadmap](#10-roadmap)
11. [Project layout](#11-project-layout)
12. [Licence, credits and lineage](#12-licence-credits-and-lineage)

---

## 1. The idea

A computer that boots straight into a conversation with a model, and builds
whatever you ask for, using exactly what it needs and nothing else.

```
power on
  └─ the kernel loads the model into memory
       └─ build>  "a tip calculator"
            └─ model:  run("SCREEN 30 7  PANEL ...  ON go [SET tip ...]")
                 ├─ the program has an error → the error goes back to the model,
                 │                             which sends a fixed program
                 └─ it runs → you use the app on screen → ESC
                      └─ build>  "add a reset button"      (same conversation)
```

Three design rules hold everything together:

- **Radically small.** The language is a small set of atomic commands plus
  global variables and callable procedures. Anything bigger is built from
  those. The runtime does no allocation, has no libc, and every buffer is a
  fixed size.
- **Deterministic and bounded.** Every program has hard resource limits and a
  step budget. A bad program, whoever wrote it, ends in a diagnostic, never a
  crash or a hang. Decoding is greedy, so the same request always gives the
  same program.
- **One implementation everywhere.** The same interpreter core runs on Linux
  and on bare metal and produces byte-identical results. The same build loop
  runs in the kernel and on Linux, and produces the same model tokens.

## 2. What is in 1.0

**The language** ([SPEC.md](SPEC.md))
- Turing-complete LOGO: procedures with inputs, `OUTPUT`, recursion,
  `IF`/`IFELSE`/`WHILE`/`REPEAT`, integer arithmetic, strings, arrays.
- Turtle graphics on a text screen, in whole cells or in half-cell dots
  (`DOTS`) that keep shapes in proportion.
- Drawing commands: text, lines and boxes that join like a real text UI.
- Interfaces: windows and group boxes (`PANEL`), text (`LABEL`), input fields
  with hints (`FIELD`), buttons (`BUTTON`), and event handlers (`ON`).
- A 1990s DOS look out of the box (double-framed windows, shadows, coloured
  buttons) on the VGA character set. The program never says how anything
  looks.
- Diagnostics with exact positions that say how to fix the mistake, for people
  and models alike.

**The runtime**
- One freestanding C99 core, about 4,200 lines and 65 KB of code, with no
  external symbols. One program's whole state is an 85 KB structure.
- A Linux command-line tool: run, check, replay, test, dump, extract, build.
- A bare-metal adapter that drives the same core through the host kernel's
  VGA, PS/2 keyboard and serial drivers, writing straight to VGA text memory.
- A standalone bootable Glyph kernel (104 KB) with every example built in.

**Inside the inference kernel** (the fork's Phase 2 kernel, Qwen3 in pure
x86-64 assembly)
- **The build loop at boot** (`build=1`): request → tool call → run → error
  back to the model or app to the user → next request, in one conversation.
- `/glyph NAME` runs a built-in program; `/glyphtest` runs the conformance
  corpus on bare metal; `/draw` and `/app` ask the model for one drawing or one
  app.
- The kernel changes are small: a hook that hands REPL lines to Glyph, two
  hooks that let Glyph ask the model for a reply (`glyph_generate`,
  `glyph_chat`), and the `build=1` boot option.

**Tooling and evidence**
- 726 unit checks, a 49-program conformance corpus and 11 examples with
  expected transcripts, ASan/UBSan, Valgrind, libFuzzer.
- QEMU harnesses that check bare metal against Linux byte for byte, and the
  kernel's model tokens against the Linux build's.
- Prompt evaluation tools, and every evaluation's raw output.

## 3. Screens

Every screen below is the emulated VGA text screen of a real kernel under QEMU
(`screendump`), unless marked as the Linux terminal. Keys were typed on the
emulated PS/2 keyboard.

### 3.1 The build loop at boot

The machine boots straight into the loop (`build=1`). You type what you want;
Qwen3-1.7B, running in the kernel, answers with a `run` tool call; Glyph runs
the program on the VGA screen; you use it; ESC brings you back. Recorded under
QEMU with software emulation, where this one request took three hours; on
hardware it takes seconds.

| Boot | The request | The model writes the tool call |
|---|---|---|
| ![](screenshots/release/build-1.png) | ![](screenshots/release/build-2.png) | ![](screenshots/release/build-3.png) |

| Glyph runs the app | In use: 15% of 80 | ESC: back at `build>` |
|---|---|---|
| ![](screenshots/release/build-4.png) | ![](screenshots/release/build-5.png) | ![](screenshots/release/build-6.png) |

Animated: [inference-build.gif](screenshots/release/inference-build.gif).
This is the clean recording (`tests/qemu_build.py --demo`, 11,050 s under
emulation); the verification run, which also prints every token id, passed
separately (§6). The boot banner's "Qwen3-0.6B" is a fixed string in the
fork's kernel; the model loaded is Qwen3-1.7B (1753 MiB, 28 layers).

The model's whole reply, as it streamed:

```
<tool_call>
{"name": "run", "arguments": {"program": "SCREEN 30 7\nSET tip 0\nPANEL w 0 0 30 7 \"Tip\"\nFIELD f1 2 2 6 \"Amount\"\nFIELD f2 2 4 6 \"Tip Rate\"\nBUTTON b1 12 2 \"Tip\" go\nLABEL out 12 4 :tip\nON go [SET tip (NUMBER :f1) * (NUMBER :f2) / 100]"}}
</tool_call>
```

That is this program, which Glyph ran:

```
SCREEN 30 7
SET tip 0
PANEL w 0 0 30 7 "Tip"
FIELD f1 2 2 6 "Amount"
FIELD f2 2 4 6 "Tip Rate"
BUTTON b1 12 2 "Tip" go
LABEL out 12 4 :tip
ON go [SET tip (NUMBER :f1) * (NUMBER :f2) / 100]
```

Every token the kernel generated was checked against the Linux build: they are
identical (§6).

### 3.2 Interfaces

**The demo**: a counter, a greeting field, a lock that disables controls, and
a turtle emblem that turns 15° each time you press Spin.

![The Glyph demo on bare metal](screenshots/vm-05-demo.png)

| Spin 0 | Spin 1 | Spin 2 | Spin 3 |
|---|---|---|---|
| ![](screenshots/release/spin-0.png) | ![](screenshots/release/spin-1.png) | ![](screenshots/release/spin-2.png) | ![](screenshots/release/spin-3.png) |

Animated: [spin.gif](screenshots/release/spin.gif). The emblem is six petals,
each a triangle, drawn by two procedures:

```
TO petal :size REPEAT 3 [FD :size RT 120] END
TO emblem :size REPEAT 6 [petal :size RT 60] END
ON turn [ADD angle 15 ADD spins 1 redraw]
```

**A form with a selection box.** Glyph has no list component. A selection box
is one button per option, a label per option showing `(•)` or `( )`, and one
procedure ([examples/order.glyph](../examples/order.glyph)):

| Start: cursor in Name | "Ada" typed | TAB TAB TAB, ENTER: Large | TAB, ENTER: Order |
|---|---|---|---|
| ![](screenshots/release/form-1-start.png) | ![](screenshots/release/form-2-typed.png) | ![](screenshots/release/form-3-selected.png) | ![](screenshots/release/form-4-ordered.png) |

```
PANEL sz 2 4 20 6 "Size"
LABEL r1 4 5 :r1
BUTTON s1 8 5 "Small" small
...
TO pick :n
  SET r1 "( )" SET r2 "( )" SET r3 "( )"
  IF :n = 1 [SET r1 "(•)" SET size "Small"]
  IF :n = 2 [SET r2 "(•)" SET size "Medium"]
  IF :n = 3 [SET r3 "(•)" SET size "Large"]
END
ON large pick 3
```

**The adder** — the first app the project was asked for — and what it says
when you type letters instead of a number:

| 12 + 30 | "ten" instead of a number |
|---|---|
| ![](screenshots/vm-06-adder.png) | ![](screenshots/vm-07-adder-letters.png) |

### 3.3 Drawing with the turtle

**A recursive tree**, drawn in half-cell dots, with `fib 20` and `12!`
computed by recursive procedures above it:

![A recursive tree on bare metal](screenshots/vm-09-tree-dots.png)

```
TO tree :len :depth
  IF :depth = 0 [STOP]
  FD :len
  LT 30 tree :len * 3 / 4 :depth - 1
  RT 60 tree :len * 3 / 4 :depth - 1
  LT 30 BK :len
END
```

**A wheel of rings** — six rings of twelve sides, turned 60° apart:

![A wheel of rings on bare metal](screenshots/vm-15-spiral-dots.png)

```
TO side FD 5 RT 30 END
TO ring REPEAT 12 side END
TO wheel REPEAT 6 [ring RT 60] END
wheel
```

**Lines and boxes that join**, as a text UI's do:

![Drawing primitives on bare metal](screenshots/vm-08-drawing.png)

### 3.4 Computation

**A Turing machine** written in Glyph. The transition table is data in arrays,
so the same program runs any two-symbol machine with up to four states. Here
the 4-state busy beaver, one step at a time, then run to the halt: 107 steps,
13 ones, the known result
([examples/turing.glyph](../examples/turing.glyph)).

| Start | Step 1 | Step 3 | Step 6 | Halted |
|---|---|---|---|---|
| ![](screenshots/release/turing-0.png) | ![](screenshots/release/turing-1.png) | ![](screenshots/release/turing-3.png) | ![](screenshots/release/turing-6.png) | ![](screenshots/release/turing-halt.png) |

Animated: [turing.gif](screenshots/release/turing.gif).

**Rule 110**, a cellular automaton proven Turing complete (Cook, 2004),
computed in Glyph:

![Rule 110 on bare metal](screenshots/vm-04-rule110.png)

Both are checked cell for cell against independent Python implementations
(`make reference`).

### 3.5 Inside the inference kernel

The standalone Glyph kernel boots to a menu of the built-in programs:

![The program menu of the bootable Glyph kernel](screenshots/vm-03-menu.png)

Inside the inference kernel, Glyph runs between chat turns: `/glyph demo`,
the Turing machine, then a question to the model in the same session
(recorded with Qwen3-0.6B).

![Glyph inside the inference kernel](screenshots/inference-glyph.gif)

`/draw a hexagon`: the model writes `REPEAT 6 [FD 10 RT 60]` and Glyph draws
it (recorded with Qwen3-0.6B).

![/draw a hexagon](screenshots/inference-draw.gif)

### 3.6 When something is wrong

Diagnostics give the line, the column and the fix (Linux terminal):

![Diagnostics](screenshots/09-diagnostics.png)

## 4. The language in ten minutes

The full reference is [SPEC.md](SPEC.md). This is the shape of it.

### Programs

A program is a list of declarations and statements. It is loaded in one go
(lex, parse, compile to bytecode, check), then its top-level statements run
once, then it waits for input. Each input runs at most one handler to
completion. Nothing runs in the background: no timers, no threads.

```
SCREEN 34 7                       ; screen size in character cells
SET count 0                       ; a global variable
PANEL frame 0 0 34 7 "Counter"    ; a window at column 0, row 0, 34 wide, 7 high
LABEL val 9 2 :count              ; shows the current value of count
BUTTON inc 9 4 "+1" up            ; pressing it fires the action "up"
ON up ADD count 1                 ; the handler for "up"
```

### Values and variables

- Values are integers (±999,999,999, saturating) or strings (up to 63
  characters, UTF-8 in, VGA characters out). Comparisons give 1 or 0.
- `SET name value` assigns a global. `:name` reads it. Globals persist across
  inputs. A field's text is the global with the field's name.
- Inside a procedure, its inputs and `LOCAL` names are local; everything else
  is global.
- `ARRAY name size` declares a global array of integers; `ITEM` and
  `SETITEM` read and write it.

### Procedures and control

```
TO fact :n
  IF :n = 0 [OUTPUT 1]
  OUTPUT :n * fact :n - 1
END
```

`IF`, `IFELSE`, `REPEAT`, `WHILE`, `STOP`, `OUTPUT`. Procedures can be called
before they are defined and can recurse 64 deep. This is the only structure in
the language, and it is enough: the Turing machine, Rule 110 and the
selection box are all globals plus procedures.

### Drawing

- **Turtle:** `FD`, `BK`, `RT`, `LT`, `PU`, `PD`, `SETXY`, `HOME`, `SETH`.
  With `DOTS`, the turtle draws in half-cell dots (`▀ ▄ █`), so circles stay
  round.
- **Text and shapes:** `TEXT x y value`, `LINE`, `BOX`, `RECT`, `COLOR fg bg`
  (the 16 VGA colours), `CLEAR`. Lines and boxes join where they meet.

### Interfaces and input

| Declaration | What it is |
|---|---|
| `PANEL id x y w h "title"` | A window (double frame, shadow); inside another panel, a group box |
| `LABEL id x y text` or `:var` | Fixed text, or a variable's value, re-read on every redraw |
| `FIELD id x y width "hint"` | A text input; its text is the global `id` |
| `BUTTON id x y "caption" action` | A button that fires `action` |
| `ON action [ ... ]` | What happens when `action` fires |
| `ENABLE id` / `DISABLE id` | Turn a control on or off |

How input works:

1. Buttons and fields take focus in the order they are declared. TAB moves
   to the next one.
2. Typed characters go into the focused field; BACKSPACE deletes.
3. ENTER or SPACE on a button fires its action; ENTER in a field fires the
   field's action, if it has one.
4. The handler runs to completion and changes variables.
5. The screen is redrawn, and every label bound to a variable shows its new
   value.

### Limits

Everything has a documented limit with its own error: 16 KB of source, 4,096
tokens, 32 procedures, 32 handlers, 32 components, 32 globals, 2,048 array
cells, call depth 64, and 100,000 steps per input by default. Breaking a limit
gives a diagnostic, never undefined behaviour (SPEC §11).

## 5. How it works

### Architecture

```
            ┌──────────────────────────────────────────────┐
            │  Glyph core  (src/core, freestanding C99)     │
            │  lexer → parser → bytecode → VM · turtle ·    │
            │  components · events · renderer · extractor   │
            └───────────────┬──────────────────────────────┘
                            │ backend: poll_key, draw_row, status
          ┌─────────────────┼────────────────────────────┐
          ▼                 ▼                            ▼
   Linux terminal     bare-metal adapter           conformance harness
   (src/host)         (src/baremetal/glyph_bm.c)   (event script → transcript)
                      VGA 0xB8000 · PS/2 · COM1
                            │
                            ▼
               the build loop  (src/baremetal/glyph_loop.c)
               model ← glyph_chat (kernel.asm) · tool call → run → result
```

- **The core never does I/O.** A platform supplies a small table of callbacks:
  read a key, draw a row of cells, show a status line.
- **Cells are VGA cells.** A cell is a character byte and a colour byte,
  exactly as VGA text memory holds them. On bare metal the adapter copies
  cells straight to `0xB8000`; on Linux they become UTF-8.
- **Model output is untrusted input.** A program from the model goes through
  the same loader, limits and step budget as any other program.

### The build loop

One conversation, kept in the model's KV cache between turns, in Qwen's
tool-call format:

```
user:   <instructions: the run tool and the Glyph rules>
        User: a tip calculator
model:  <tool_call>
        {"name": "run", "arguments": {"program": "SCREEN 30 7\n..."}}
        </tool_call>
user:   <tool_response>
        error: line 8: a LABEL shows one value, text or one :variable; ...
        </tool_response>
model:  <tool_call> ...the fixed program... </tool_call>
        (it runs; you use it; ESC)
user:   <tool_response>
        ok
        screen:
        ╔ Tip ═══ ... the app's screen as text ...
        </tool_response>
        User: add a reset button
```

- A program that fails to load or start, or fails while you use it, goes
  straight back to the model with the error.
- A program that works runs until you press ESC. Then it is your turn, and
  the "ok" and the app's screen go to the model with your next request.
- At most four runs per request. The loop also stops if the model sends the
  same program twice.

The instructions are a text file ([tools/build_instructions.txt](../tools/build_instructions.txt))
assembled into the kernel, so the file you edit is the file the kernel uses.

### Same tokens everywhere

`glyph build` on Linux runs the same loop with the fork's Linux build of the
model. It replays the whole conversation as token ids, in exactly the form the
kernel's KV cache holds it. Decoding is greedy, so the kernel and Linux
produce the same tokens. `tests/qemu_build.py` checks that, turn by turn.
Prompts are therefore developed in seconds on Linux, and the result holds
under emulation or on hardware.

## 6. Verification

Run on 2026-11-29 unless stated otherwise.

| Check | How | Result |
|---|---|---|
| Unit tests | `make test` | 726 checks pass |
| Conformance corpus and examples | `make test` | 49/49 and 11/11 transcripts identical to the expected |
| Address and undefined-behaviour sanitizers | `make sanitize` | clean |
| Memory errors and leaks | `make valgrind` | clean |
| Core is freestanding | `make freestanding` | no external symbols |
| Kernel links | `make baremetal-link kernel-link` | Phase 2 and Phase 4 kernels link with Glyph; Multiboot headers intact |
| Bare metal = Linux | `make qemu-test` | 60/60 transcripts byte-identical to Linux (49 corpus programs, 11 examples) |
| Glyph inside the inference kernel | `tests/qemu_inference_glyph.py` | 8/8 checks pass: the model's answers are token-identical to Linux before and after Glyph runs; `/glyphtest` inside the inference kernel 60/60; the Turing machine halts at 107 steps with 13 ones; ESC returns to the chat |
| The build loop at boot | `tests/qemu_build.py` | pass, 0 failures: booted into the loop; the turn's prompt and all generated tokens identical to Linux; the app ran on VGA and computed 15% of 80 = 12; ESC returned to `build>`. 10,840 s under emulation ([build-serial.txt](build-serial.txt)) |
| Fuzzing | `make fuzz` | 26,718 inputs in 120 s through the extractor, the tool-call decoder, the loader and the event loop; no crash |
| Turing-completeness demonstrations | `make reference` | the Turing machine and Rule 110 match independent Python implementations cell for cell |

All QEMU runs: QEMU 8.2, software emulation (TCG, no KVM), 4 vCPUs, 3 GiB,
the real Qwen3-1.7B (Q8_0) weights, unless stated otherwise.

## 7. What the model can do today

Measured with Qwen3-1.7B, without fine-tuning, greedy decoding, on 12
requests per test (raw output in [app-eval.txt](app-eval.txt) and
[draw-eval.txt](draw-eval.txt)).

| Task | Result |
|---|---|
| Write a native tool call with a valid, escaped Glyph program | in every turn tried so far (about ten) |
| Write an app that loads, starts and has every control usable | 8 of 12 (7 on the first try) |
| Write an app that does what was asked (judged by eye) | 2 of 12: a tip calculator and a shopping total |
| Fix its program from the error message | rarely; it usually resends the same program |
| Draw a figure (`/draw`) that runs | 8 of 12 |

So the machinery works end to end, and the model is the weak link. The
release is built so that a stronger model drops in: the loop, the tool format
and the interpreter do not depend on which model it is.

## 8. Building and running

Requirements: a C99 compiler, GNU make, NASM, binutils. For the QEMU tests:
`qemu-system-x86_64`, ImageMagick and Python 3. The model needs the fork's
`scripts/export_weights.py` to produce an `.asmbin` file.

```
make -C glyph                      # build/glyph, the Linux tool
make -C glyph test                 # unit tests, corpus, examples
make -C glyph check-all            # plus sanitizers, valgrind, link checks, references

glyph/build/glyph run glyph/examples/demo.glyph        # in a terminal
glyph/build/glyph replay glyph/examples/order.glyph glyph/examples/order.events

make -C glyph glyph-os qemu-run APP=turing             # the standalone kernel in QEMU

make os inference                                      # the inference kernel (fork root)
glyph/build/glyph build models/qwen3-1.7b-q8_0.asmbin  # the build loop on Linux
qemu-system-x86_64 -machine pc -cpu max -m 3G -smp 4 \
  -kernel build/asm-llm-os.elf -initrd models/qwen3-1.7b-q8_0.asmbin \
  -append build=1                                      # boot into the build loop
```

## 9. Limits and known issues

- **The model.** Qwen3-1.7B writes valid tool calls but rarely the right app,
  and seldom fixes its own errors. See §7.
- **Speed under emulation.** Without KVM, the 1.7B model takes 20–30 seconds
  per token, so one request takes hours. On hardware it is seconds.
- **One form per app.** A program cannot hide or show controls, so an app is
  one screen of up to 32 controls.
- **Text only.** No lists, no scrolling, no multi-line fields, no timers or
  animation; everything happens in response to input.
- **No persistence.** Apps live until you leave them; nothing is saved.
- **Context.** The conversation lives in the model's 2,048-token context. When
  it fills, the kernel starts a new chat and the instructions are lost.
- **The 27B kernel.** Glyph links into the fork's Phase 4 (27B) kernel, but
  the hooks that let Glyph ask the model for a reply are not there yet.
- **Not verified on hardware.** Every bare-metal result so far is under QEMU.

## 10. Roadmap

1. **The 27B model in the loop.** Add the two model hooks to the Phase 4
   kernel and verify on real hardware.
2. **Fine-tuning.** Teach the model Glyph and the loop, with training data
   checked by the interpreter. The instructions then shrink to a line.
3. **Switching forms.** Two atomic commands, `SHOW id` and `HIDE id`, so a
   procedure can switch between forms (an owner decision).
4. **Keeping what you built.** Saving and loading programs.
5. **Hardware.** Repeat every QEMU check on a physical machine.

## 11. Project layout

| Path | What it is |
|---|---|
| `src/core/` | The interpreter core: lexer, parser, bytecode VM, turtle, components, renderer, extractor (freestanding C99) |
| `src/host/` | The Linux tool: terminal backend, `glyph build` |
| `src/baremetal/` | Bare-metal adapter, the build loop, `/draw` and `/app`, the REPL hook, the standalone kernel's `kernel_main`, asm shims |
| `include/` | Public headers and limits |
| `examples/` | Example programs with input scripts and expected transcripts |
| `tests/` | Unit tests, conformance corpus, fuzzer, QEMU harnesses, reference checks |
| `tools/` | Prompt files, evaluation and screenshot tools |
| `docs/` | Specification, architecture, decisions, backend notes, evaluations, screenshots |

## 12. Licence, credits and lineage

**Licence.** Glyph lives today inside a fork of `alesha-pro`'s bare-metal
inference project, which is MIT licensed (Copyright © 2026 Alexey Fateev).
Before Glyph becomes a project of its own, its licence and copyright holder
need to be decided; that is an owner decision and is not settled by this
release.

**Credits.**
- [nanochess/bootLogo](https://github.com/nanochess/bootLogo): the LOGO Glyph
  starts from.
- UCBLogo (Brian Harvey): procedures, inputs, `OUTPUT`, the semantics Glyph
  follows.
- Turbo Vision (Borland): the look Glyph follows. No code is used.
- PDCurses (public domain): the reference for the VGA character set table.
- Qwen3 (Alibaba): the models.
- The fork's bare-metal kernel and its pure-assembly transformer: the machine
  Glyph runs on.

**Lineage.** Glyph grew out of germination GM-CI-003, experiment EXP-003, in
`Pointhairedboss/germinations`. The design record is
[DECISIONS.md](DECISIONS.md): every decision, deviation and owner ruling,
numbered.
