/* glyph_loop.c — the build loop (glyph_loop.h). */
#include "glyph_loop.h"

static char g_text[GLYPH_LOOP_TEXT];
static char g_reply[GLYPH_LOOP_REPLY];
static char g_program[GLYPH_LOOP_REPLY];
static char g_last[GLYPH_LOOP_REPLY];                           /* the previous attempt */

static const char *find(const char *s, const char *end, const char *pat)
{
    for (; s < end; s++) {
        const char *a = s, *b = pat;
        while (a < end && *b && *a == *b) { a++; b++; }
        if (!*b) return s;
    }
    return 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int glyph_loop_program(const char *reply, char *out, int cap)
{
    const char *end = reply, *p, *k;
    int n = 0;
    while (*end) end++;
    p = find(reply, end, "<tool_call>");
    if (!p) return -1;
    k = find(p, end, "</tool_call>");
    if (k) end = k;
    k = find(p, end, "\"program\"");
    if (!k) return -1;
    k += 9;
    while (k < end && (*k == ' ' || *k == '\n' || *k == '\t' || *k == '\r')) k++;
    if (k >= end || *k++ != ':') return -1;
    while (k < end && (*k == ' ' || *k == '\n' || *k == '\t' || *k == '\r')) k++;
    if (k >= end || *k++ != '"') return -1;
    while (k < end && *k != '"') {
        char c = *k++, u[4];
        int ulen = 1, i;
        u[0] = c;
        if (c == '\\') {
            if (k >= end) return -1;
            switch (c = *k++) {
            case 'n': u[0] = '\n'; break;
            case 't': u[0] = '\t'; break;
            case 'r': u[0] = '\r'; break;
            case 'b': case 'f': u[0] = ' '; break;
            case '"': case '\\': case '/': u[0] = c; break;
            case 'u': {
                uint32_t cp = 0;
                for (i = 0; i < 4; i++) {
                    int h = (k < end) ? hexval(*k) : -1;
                    if (h < 0) return -1;
                    cp = cp * 16 + (uint32_t)h;
                    k++;
                }
                if (cp >= 0xD800 && cp <= 0xDFFF) {             /* surrogates: no VGA glyph */
                    cp = '?';
                    if (k + 5 < end && k[0] == '\\' && k[1] == 'u') k += 6;
                }
                ulen = glyph_utf8_encode(cp, u);
                break;
            }
            default: return -1;
            }
        }
        if (n + ulen >= cap) return -1;
        for (i = 0; i < ulen; i++) out[n++] = u[i];
    }
    if (k >= end) return -1;                                    /* unterminated string */
    out[n] = 0;
    return n;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void copy(char *dst, const char *src, int cap)
{
    int i = 0;
    while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

/* ---- the text of a user turn ------------------------------------------------ */
static int g_len;

static void put(const char *s)
{
    while (*s && g_len < GLYPH_LOOP_TEXT - 1) g_text[g_len++] = *s++;
    g_text[g_len] = 0;
}

static void put_int(int v)
{
    char d[12];
    int n = 0;
    if (v < 0) { put("-"); v = -v; }
    do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
    while (n) { char s[2] = { d[--n], 0 }; put(s); }
}

static void put_diag(const char *what, const glyph_diag *d)
{
    put(what);
    if (d->line > 0) { put("line "); put_int(d->line); put(": "); }
    put(d->msg);
}

/* The app's screen, one text line per row, trailing spaces and empty rows dropped. */
static int g_rows_kept;
static void screen_row(void *user, int y, const glyph_cell *cells, int w)
{
    int x, last = -1, i;
    (void)user;
    for (x = 0; x < w; x++) if ((cells[x] & 0xFF) != ' ' && (cells[x] & 0xFF) != 0) last = x;
    if (last < 0) return;
    while (g_rows_kept < y) { put("\n"); g_rows_kept++; }       /* empty rows in between */
    for (x = 0; x <= last; x++) {
        char u[5];
        int n = glyph_cp437_utf8((unsigned char)(cells[x] & 0xFF), u);
        if (g_len + n >= GLYPH_LOOP_TEXT - 32) return;
        for (i = 0; i < n; i++) g_text[g_len++] = u[i];
    }
    g_text[g_len] = 0;
    put("\n");
    g_rows_kept = y + 1;
}

/* Run the program in g_program; leaves the tool response in g_text.
 * Returns 1 if it ran for the user without an error. */
static int run_tool(const glyph_loop_ops *ops, glyph_vm *vm, int len)
{
    glyph_diag d, err;
    glyph_result r;
    int e;
    g_len = 0;
    put("<tool_response>\n");
    e = glyph_load(vm, g_program, (size_t)len, &d);
    if (!e) {
        e = glyph_start(vm, &r);                                /* does it start? */
        if (e) d = r.diag;
    }
    if (e) {
        put_diag("error: ", &d);
        ops->out(ops->user, "[build] ");
        ops->out(ops->user, g_text + 16);
        ops->out(ops->user, "\n");
    } else {
        glyph_load(vm, g_program, (size_t)len, &d);             /* fresh, for the user */
        ops->out(ops->user, "[build] running it (ESC returns)\n");
        err.code = GLYPH_OK;
        ops->run(ops->user, vm, &err);
        if (err.code != GLYPH_OK) put_diag("error while in use: ", &err);
        else put("ok");
        put("\nscreen:\n");
        g_rows_kept = 0;
        glyph_render(vm, screen_row, 0);
    }
    put("\n</tool_response>");
    return !e && err.code == GLYPH_OK;
}

void glyph_loop(const glyph_loop_ops *ops, glyph_vm *vm)
{
    static char line[512];
    int first = 1, pending = 0;     /* pending: g_text holds an "ok" for the next turn */
    ops->out(ops->user, "Glyph: say what to build. ESC leaves an app.\n");
    for (;;) {
        int calls;
        ops->out(ops->user, "\nbuild> ");
        if (ops->readline(ops->user, line, sizeof line) < 0) return;
        if (!line[0]) continue;
        if (!pending) g_len = 0;
        if (first) {                                            /* a trailing newline is ignored */
            put(ops->instructions);
            while (g_len && (g_text[g_len - 1] == '\n' || g_text[g_len - 1] == '\r')) g_text[--g_len] = 0;
        }
        if (first || pending) put("\n\nUser: ");
        put(line);
        first = pending = 0;
        for (calls = 0; ; calls++) {
            int len;
            ops->chat(ops->user, g_text, GLYPH_LOOP_MAX_TOKENS, g_reply, sizeof g_reply);
            len = glyph_loop_program(g_reply, g_program, sizeof g_program);
            if (len < 0) break;                                 /* a message to the user */
            if (calls >= GLYPH_LOOP_MAX_CALLS) {
                ops->out(ops->user, "[build] stopped after 4 tries; say what to change\n");
                break;
            }
            if (calls > 0 && same(g_program, g_last)) {
                ops->out(ops->user, "[build] the model sent the same program again; say what to change\n");
                break;
            }
            copy(g_last, g_program, sizeof g_last);
            if (run_tool(ops, vm, len)) {                       /* it works: over to the user */
                pending = 1;
                break;
            }
        }
    }
}
