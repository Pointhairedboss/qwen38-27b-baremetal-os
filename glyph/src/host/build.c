/* build.c — `glyph build`: the build loop (src/baremetal/glyph_loop.c) on Linux.
 *
 *   glyph build [--headless] [--print-tokens] [--llm PATH] MODEL.asmbin [INSTRUCTIONS]
 *   (run from the fork's root; defaults: build/asm-llm and
 *   glyph/tools/build_instructions.txt, the file the kernel embeds)
 *
 * The model is the fork's Linux build, run once per turn with the whole
 * conversation as token ids (--tokens), in exactly the form the inference
 * kernel keeps it in its KV cache: each user turn is
 *   <|im_start|>user\n TEXT <|im_end|>\n<|im_start|>assistant\n<think>\n\n</think>\n\n
 * and each reply is followed by <|im_end|>\n. Decoding is greedy, so a run
 * here gives the same tokens as the kernel. Requests are read from stdin;
 * apps run in this terminal (--headless: they only start, for scripted runs).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "glyph_loop.h"
#include "term.h"

int cmd_build(int argc, char **argv);

#define CTX       2048            /* the kernel's default context (ctx=) */
#define IM_START  151644
#define IM_END    151645
#define T_USER    872
#define T_ASSIST  77091
#define T_NL      198
#define T_NL2     271
#define THINK_ON  151667
#define THINK_OFF 151668

static const char *g_llm = "build/asm-llm", *g_model;
static int g_headless, g_print_tokens;
static uint32_t g_conv[CTX + 64];
static int g_nconv;
static char g_csv[(CTX + 64) * 8];
static char g_err[1 << 17];
static char g_instructions[GLYPH_LOOP_TEXT];
static glyph_vm g_build_vm;

/* Run argv; its stdout into out (echoed to ours if echo), stderr into g_err. */
static int run_llm(char *const argv[], char *out, size_t cap, int echo)
{
    int p[2], status;
    size_t n = 0, e;
    FILE *ef = tmpfile();
    pid_t pid;
    if (!ef || pipe(p) != 0) return -1;
    fflush(stdout);
    pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        dup2(p[1], 1);
        dup2(fileno(ef), 2);
        close(p[0]); close(p[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(p[1]);
    for (;;) {
        char buf[256];
        ssize_t k = read(p[0], buf, sizeof buf);
        if (k <= 0) break;
        if (echo) { fwrite(buf, 1, (size_t)k, stdout); fflush(stdout); }
        if (n + (size_t)k < cap) { memcpy(out + n, buf, (size_t)k); n += (size_t)k; }
    }
    close(p[0]);
    out[n < cap ? n : cap - 1] = 0;
    waitpid(pid, &status, 0);
    rewind(ef);
    e = fread(g_err, 1, sizeof g_err - 1, ef);
    g_err[e] = 0;
    fclose(ef);
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

/* The comma-separated ids after `key` in g_err, appended to g_conv. */
static int take_ids(const char *key)
{
    const char *s = strstr(g_err, key);
    int n = 0;
    if (!s) return -1;
    s += strlen(key);
    while (*s >= '0' && *s <= '9') {
        uint32_t v = 0;
        while (*s >= '0' && *s <= '9') v = v * 10 + (uint32_t)(*s++ - '0');
        if (g_nconv < CTX + 63) g_conv[g_nconv++] = v;
        n++;
        if (*s == ',') s++;
    }
    return n;
}

static void push(uint32_t t) { if (g_nconv < CTX + 63) g_conv[g_nconv++] = t; }

static uint64_t b_chat(void *user, const char *text, uint32_t max_tokens, char *out, uint64_t cap)
{
    static char scratch[4096];
    char ntok[16], nthreads[16];
    int start = g_nconv, i, len, nturn;
    char *tok_argv[] = { (char *)g_llm, "-m", (char *)g_model, "--raw", "-n", "1", "-t", nthreads,
                         "--print-tokens", "-p", (char *)text, 0 };
    char *gen_argv[] = { (char *)g_llm, "-m", (char *)g_model, "-n", ntok, "-t", nthreads,
                         "--print-tokens", "--tokens", g_csv, 0 };
    (void)user;
    snprintf(nthreads, sizeof nthreads, "%ld", sysconf(_SC_NPROCESSORS_ONLN));
    snprintf(ntok, sizeof ntok, "%u", max_tokens);
    /* the turn, as the kernel's chat template builds it */
    push(IM_START); push(T_USER); push(T_NL);
    if (run_llm(tok_argv, scratch, sizeof scratch, 0) != 0 || take_ids("PROMPT_TOKENS:") < 0) {
        fprintf(stderr, "glyph build: %s failed to tokenize\n", g_llm);
        exit(1);
    }
    push(IM_END); push(T_NL); push(IM_START); push(T_ASSIST); push(T_NL);
    push(THINK_ON); push(T_NL2); push(THINK_OFF); push(T_NL2);
    nturn = g_nconv - start;
    if (start > 0 && start + nturn + 64 >= CTX) {               /* as the kernel: a full context restarts */
        memmove(g_conv, g_conv + start, (size_t)nturn * sizeof g_conv[0]);
        g_nconv = nturn;
        printf("[context full: new chat]\n");
    }
    if (g_print_tokens) {                                       /* as the kernel's print_tokens=1 */
        fprintf(stderr, "PROMPT_TOKENS:");
        for (i = g_nconv - nturn; i < g_nconv; i++) fprintf(stderr, i > g_nconv - nturn ? ",%u" : "%u", g_conv[i]);
        fprintf(stderr, "\n");
    }
    len = 0;
    for (i = 0; i < g_nconv; i++)
        len += snprintf(g_csv + len, sizeof g_csv - (size_t)len, i ? ",%u" : "%u", g_conv[i]);
    start = g_nconv;
    if (run_llm(gen_argv, out, cap, 1) != 0 || take_ids("GEN_TOKENS:") < 0) {
        fprintf(stderr, "glyph build: %s failed to generate\n", g_llm);
        exit(1);
    }
    if (g_print_tokens) {
        fprintf(stderr, "GEN_TOKENS:");
        for (i = start; i < g_nconv; i++) fprintf(stderr, i > start ? ",%u" : "%u", g_conv[i]);
        fprintf(stderr, "\n");
    }
    push(IM_END); push(T_NL);
    return strlen(out);
}

static int b_readline(void *user, char *buf, uint32_t cap)
{
    size_t n;
    (void)user;
    fflush(stdout);
    if (!fgets(buf, (int)cap, stdin)) return -1;
    n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    if (g_headless) printf("%s\n", buf);                        /* echo scripted input */
    return (int)n;
}

static glyph_diag *g_first_err;            /* where b_error records the first error */

static void b_error(void *user, const glyph_diag *d)
{
    (void)user;
    if (g_first_err && g_first_err->code == GLYPH_OK) *g_first_err = *d;
}

static void b_run(void *user, glyph_vm *vm, glyph_diag *err)
{
    glyph_backend be;
    glyph_result r;
    (void)user;
    if (g_headless || term_open() != 0) {                       /* start only */
        glyph_start(vm, &r);
        return;
    }
    term_backend(&be);
    be.error = b_error;
    g_first_err = err;
    glyph_run_interactive(vm, &be, 0);
    g_first_err = 0;
    term_close();
}

static void b_out(void *user, const char *text) { (void)user; fputs(text, stdout); }

int cmd_build(int argc, char **argv)
{
    glyph_loop_ops ops;
    const char *instr = "glyph/tools/build_instructions.txt";
    FILE *f;
    size_t n;
    while (argc > 0 && argv[0][0] == '-') {
        if (strcmp(argv[0], "--headless") == 0) { g_headless = 1; argc--; argv++; }
        else if (strcmp(argv[0], "--print-tokens") == 0) { g_print_tokens = 1; argc--; argv++; }
        else if (strcmp(argv[0], "--llm") == 0 && argc > 1) { g_llm = argv[1]; argc -= 2; argv += 2; }
        else break;
    }
    if (argc < 1 || argc > 2) {
        fprintf(stderr, "usage: glyph build [--headless] [--print-tokens] [--llm PATH] MODEL.asmbin [INSTRUCTIONS]\n");
        return 2;
    }
    g_model = argv[0];
    if (argc == 2) instr = argv[1];
    f = fopen(instr, "rb");
    if (!f) { fprintf(stderr, "glyph build: cannot read %s\n", instr); return 2; }
    n = fread(g_instructions, 1, sizeof g_instructions - 1, f);
    fclose(f);
    g_instructions[n] = 0;
    ops.chat = b_chat;
    ops.readline = b_readline;
    ops.run = b_run;
    ops.out = b_out;
    ops.user = 0;
    ops.instructions = g_instructions;
    glyph_loop(&ops, &g_build_vm);
    printf("\n");
    return 0;
}
