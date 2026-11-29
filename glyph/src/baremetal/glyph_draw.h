/* glyph_draw.h — /draw and /app: the model writes a Glyph program, Glyph runs it.
 *
 * /draw REQUEST asks for a drawing, /app REQUEST for an interface. Both use
 * the same loop with different settings (glyph_draw_ops: prompt templates,
 * token budget, message tag, a source prefix). The loop is portable (no
 * kernel calls, no libc) so the host tests it with a fake model
 * (tests/unit.c); glyph_repl.c wires it to the inference kernel. One run:
 *
 *  1. Fill the primer template ({REQUEST}) and generate a reply.
 *  2. glyph_extract the program from the reply (prose, fences, list markers
 *     are dropped; the program is loaded into the scratch VM, so the limits
 *     and checks of glyph_load apply to model output like any other source).
 *  3. On a code error, fill the repair template ({REQUEST}, {PROGRAM},
 *     {ERROR} as "line L: message") and generate again, at most
 *     GLYPH_DRAW_RETRIES more times. A reply with no program at all is not
 *     retried: decoding is greedy, so the same prompt gives the same reply.
 *  4. Run the program (ops->run) with ops->prefix prepended (/draw uses
 *     "DOTS\n", so turtle figures are drawn in half-cell dots and keep their
 *     proportions). It executes under the step budget. The program is
 *     printed as the model wrote it.
 */
#ifndef GLYPH_DRAW_H
#define GLYPH_DRAW_H

#include <stdint.h>
#include "glyph.h"

#define GLYPH_DRAW_RETRIES     2      /* repair attempts after the first reply */
#define GLYPH_DRAW_MAX_TOKENS  128    /* tokens per /draw reply (64 cut Qwen3-1.7B off) */
#define GLYPH_APP_MAX_TOKENS   192    /* tokens per /app reply: interfaces are longer */
#define GLYPH_DRAW_MAX_REQUEST 160    /* bytes of request text */
#define GLYPH_DRAW_PROMPT      4096   /* prompt buffer */
#define GLYPH_DRAW_REPLY       4096   /* reply buffer */
#define GLYPH_DRAW_PREFIX      16     /* longest ops->prefix */

typedef struct glyph_draw_ops {
    /* Generate at most max_tokens tokens in reply to prompt, into out
     * (NUL-terminated, < cap). Returns its length. */
    uint64_t (*generate)(void *user, const char *prompt, uint32_t max_tokens, char *out, uint64_t cap);
    /* Run the program; returns a Glyph status. */
    int (*run)(void *user, const char *src, uint64_t len);
    void (*out)(void *user, const char *text);
    void *user;
    const char *primer;   /* templates; a trailing newline is ignored */
    const char *repair;
    const char *tag;      /* "draw" or "app": messages are "[tag] ..." */
    const char *verb;     /* "drawing" or "running" */
    const char *example;  /* for the usage line, e.g. "a star" */
    const char *prefix;   /* prepended to the program when it runs ("" for none) */
    uint32_t    max_tokens;
} glyph_draw_ops;

/* Returns GLYPH_OK when a program was drawn, else the last error code.
 * GLYPH_E_ARG (an empty or too long request, or a template that does not fit)
 * means nothing was generated. */
int glyph_draw(const glyph_draw_ops *ops, glyph_vm *scratch, const char *request);

/* Fill {REQUEST}, {PROGRAM}, {ERROR} in tmpl into out (cap bytes). Values are
 * inserted once, never rescanned. Returns the length, or -1 if it did not fit. */
int glyph_draw_fill(char *out, int cap, const char *tmpl, const char *request,
                    const char *program, const char *error);

#endif
