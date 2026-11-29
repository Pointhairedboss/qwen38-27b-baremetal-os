/* glyph_loop.h — the build loop: the user asks, the model calls one tool,
 * run(program), Glyph runs it and reports back, until the user has what they
 * asked for.
 *
 * One chat, kept by the model between turns (Qwen's tool-call format):
 *
 *   user:   instructions, then "User: " and the request      (first turn only)
 *   model:  <tool_call>{"name": "run", "arguments": {"program": "..."}}</tool_call>
 *   user:   <tool_response>error: line L: message</tool_response>
 *   model:  another call (or a message to the user)
 *   ...
 *   user:   <tool_response>ok, the screen</tool_response> User: the next request
 *
 * A program that does not load or start, or that fails while the user uses
 * it, goes straight back to the model with the error. A program that works
 * runs for the user until ESC; then it is the user's turn, and the "ok" and
 * the app's screen as text go to the model with the user's next request.
 *
 * Portable: no kernel calls, no libc. The inference kernel (glyph_repl.c) and
 * the Linux CLI (glyph build) supply the operations; tests/unit.c drives it
 * with a fake model.
 */
#ifndef GLYPH_LOOP_H
#define GLYPH_LOOP_H

#include <stdint.h>
#include "glyph.h"

#define GLYPH_LOOP_MAX_TOKENS 512    /* per model reply */
#define GLYPH_LOOP_MAX_CALLS  4      /* tool calls per request */
#define GLYPH_LOOP_TEXT       8192   /* one user turn */
#define GLYPH_LOOP_REPLY      8192   /* one model reply */

typedef struct glyph_loop_ops {
    /* Add a user turn to the chat and generate the model's reply (it streams
     * to the screen) into out, NUL-terminated, < cap. Returns its length. */
    uint64_t (*chat)(void *user, const char *text, uint32_t max_tokens, char *out, uint64_t cap);
    /* The user's next line into buf, NUL-terminated. < 0 when input ends. */
    int (*readline)(void *user, char *buf, uint32_t cap);
    /* Run the loaded vm for the user until ESC. *err gets the first error of
     * an input (code GLYPH_OK if none). */
    void (*run)(void *user, glyph_vm *vm, glyph_diag *err);
    void (*out)(void *user, const char *text);
    void *user;
    const char *instructions;
} glyph_loop_ops;

/* Runs until readline reports the end of input. */
void glyph_loop(const glyph_loop_ops *ops, glyph_vm *vm);

/* The "program" string of the first tool call in reply, JSON-decoded into
 * out (UTF-8, NUL-terminated). Returns its length, or -1 if there is none. */
int glyph_loop_program(const char *reply, char *out, int cap);

#endif
