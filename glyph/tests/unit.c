/* unit.c — unit tests for the Glyph shared core.
 *
 * Expected values are derived by hand from docs/SPEC.md (positions, cells,
 * step counts), not captured from the implementation. Each section matches a
 * required test category. Build and run: `make unit`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "glyph.h"
#include "glyph_backend.h"
#include "glyph_draw.h"
#include "glyph_loop.h"

static glyph_vm vm;
static glyph_diag diag;
static glyph_result res;
static int failures, checks;
static const char *current;

#define CHECK(c) do { checks++; if (!(c)) { failures++; \
    printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, current, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long a_ = (long long)(a), b_ = (long long)(b); checks++; \
    if (a_ != b_) { failures++; printf("  FAIL %s:%d [%s] %s == %lld, expected %lld\n", \
    __FILE__, __LINE__, current, #a, a_, b_); } } while (0)
#define CHECK_CODE(a, code) do { int a_ = (a); checks++; if (a_ != (code)) { failures++; \
    printf("  FAIL %s:%d [%s] got %s (%s), expected %s\n", __FILE__, __LINE__, current, \
    glyph_code_name(a_), diag.msg[0] ? diag.msg : res.diag.msg, glyph_code_name(code)); } } while (0)
#define TEST(name) static void name(void)
#define RUN(name) do { current = #name; name(); } while (0)

/* ---- helpers ---------------------------------------------------------------- */
static int load(const char *src) { return glyph_load(&vm, src, strlen(src), &diag); }

static int run(const char *src)
{
    int e = load(src);
    if (e) return e;
    return glyph_start(&vm, &res);
}

static char grid[GLYPH_MAX_H][GLYPH_MAX_W + 1];
static unsigned char gattr[GLYPH_MAX_H][GLYPH_MAX_W];

static void grab_row(void *u, int y, const glyph_cell *cells, int w)
{
    int x;
    (void)u;
    for (x = 0; x < w; x++) { grid[y][x] = (char)GLYPH_CELL_CH(cells[x]); gattr[y][x] = GLYPH_CELL_ATTR(cells[x]); }
    grid[y][w] = 0;
}

static void render(void) { memset(grid, 0, sizeof grid); glyph_render(&vm, grab_row, 0); }

/* Row y of the last render from column x, as UTF-8 (cells are CP437). */
static const char *utf8_row(int y, int x)
{
    static char out[GLYPH_MAX_W * 3 + 1];
    int n = 0, i, len = (int)strlen(grid[y]);
    for (i = x; i < len; i++) n += glyph_cp437_utf8((unsigned char)grid[y][i], out + n);
    out[n] = 0;
    return out;
}

/* Rendered text of row y from column x starts with the UTF-8 string s. */
static int row_is(int y, int x, const char *s) { render(); return strncmp(utf8_row(y, x), s, strlen(s)) == 0; }

/* Row y (already rendered) is exactly s. */
static int row_eq(int y, const char *s) { return strcmp(utf8_row(y, 0), s) == 0; }

/* The canvas cell at (x, y) shows the UTF-8 character s. */
static int cell_is(int x, int y, const char *s)
{
    char u[5];
    u[glyph_cp437_utf8(GLYPH_CELL_CH(glyph_canvas_cell(&vm, x, y)), u)] = 0;
    return strcmp(u, s) == 0;
}

static char canvas_ch(int x, int y) { return (char)GLYPH_CELL_CH(glyph_canvas_cell(&vm, x, y)); }

static int sint(const char *name) { return glyph_state_int(&vm, glyph_state_find(&vm, name)); }
static const char *sstr(const char *name) { return glyph_state_str(&vm, glyph_state_find(&vm, name)); }

static void turtle(int *x, int *y, int *h, int *p) { glyph_turtle(&vm, x, y, h, p); }

static int count_canvas(char ch)
{
    int x, y, n = 0;
    for (y = 0; y < glyph_height(&vm); y++)
        for (x = 0; x < glyph_width(&vm); x++) n += canvas_ch(x, y) == ch;
    return n;
}

static char big[GLYPH_MAX_SOURCE + 64];

static const char *repeat_src(const char *unit, int times, const char *tail)
{
    size_t u = strlen(unit), i;
    big[0] = 0;
    for (i = 0; i < (size_t)times && (i + 1) * u < sizeof big - 64; i++) memcpy(big + i * u, unit, u + 1);
    strcat(big, tail);
    return big;
}

/* ---- 1. lexer and parser ------------------------------------------------- */
TEST(lex_case_and_comments)
{
    int x, y, h, p;
    CHECK_CODE(run("; a comment\nfd 3 ; trailing\n  Rt 90\n"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 9); CHECK_EQ(h, 90);
}

TEST(lex_numbers)
{
    int x, y, h, p;
    CHECK_CODE(run("FD -5"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 17);
    CHECK_CODE(run("FD - 5"), GLYPH_OK);                 /* unary minus on an expression */
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 17);
    CHECK_CODE(load("FD 1000000000"), GLYPH_E_NUMBER);
    CHECK_CODE(load("SET x 999999999"), GLYPH_OK);
    CHECK_CODE(load("FD 12abc"), GLYPH_E_NUMBER);
}

TEST(lex_strings_and_names)
{
    char s[128];
    CHECK_CODE(load("TEXT 0 0 \"abc"), GLYPH_E_STRING);
    CHECK_CODE(load("TEXT 0 0 \"ab\ncd\""), GLYPH_E_STRING);
    memset(s, 0, sizeof s);
    strcpy(s, "TEXT 0 0 \""); memset(s + 10, 'a', 63); strcat(s, "\"");
    CHECK_CODE(load(s), GLYPH_OK);
    strcpy(s, "TEXT 0 0 \""); memset(s + 10, 'a', 64); s[74] = 0; strcat(s, "\"");
    CHECK_CODE(load(s), GLYPH_E_STR_LEN);
    CHECK_CODE(load("SET abcdefghijklmno 1"), GLYPH_OK);
    CHECK_CODE(load("SET abcdefghijklmnop 1"), GLYPH_E_NAME_LEN);
    CHECK_CODE(load("SET x :"), GLYPH_E_SYNTAX);
}

TEST(lex_bad_characters_and_positions)
{
    CHECK_CODE(load("FD 1\nRT 2 @"), GLYPH_E_CHAR);
    CHECK_EQ(diag.line, 2); CHECK_EQ(diag.col, 6);
    /* strings take UTF-8; it becomes CP437 (VGA) characters */
    CHECK_CODE(run("TEXT 0 0 \"caf\xc3\xa9 \xe2\x99\xa5 \xf0\x9f\x98\x80\""), GLYPH_OK);   /* café ♥ 😀 */
    CHECK_EQ((unsigned char)canvas_ch(3, 0), 0x82);                 /* é */
    CHECK_EQ((unsigned char)canvas_ch(5, 0), 0x03);                 /* ♥ */
    CHECK_EQ((unsigned char)canvas_ch(7, 0), '?');                  /* no VGA glyph for emoji */
    CHECK_CODE(load("TEXT 0 0 \"\xff\""), GLYPH_E_CHAR);             /* not UTF-8 */
    CHECK_CODE(load("TEXT 0 0 \"\xe2\x94\""), GLYPH_E_CHAR);         /* truncated */
    CHECK_CODE(load("TEXT 0 0 \"\xc0\xaf\""), GLYPH_E_CHAR);         /* overlong */
    CHECK_CODE(load("TEXT 0 0 \"\xe0\x80\xaf\""), GLYPH_E_CHAR);     /* overlong */
    CHECK_CODE(load("TEXT 0 0 \"\xed\xa0\x80\""), GLYPH_E_CHAR);     /* surrogate */
    CHECK_CODE(load("TEXT 0 0 \"\xf4\x90\x80\x80\""), GLYPH_E_CHAR); /* above U+10FFFF */
    CHECK_CODE(load("TEXT 0 0 \"\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88"
                    "\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88"
                    "\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\""), GLYPH_OK);  /* 22 chars, 66 bytes */
    CHECK_CODE(load("FD 1 ; caf\xc3\xa9 \xe2\x80\x94 ok in a comment\nFD 2"), GLYPH_OK);
    CHECK_CODE(load("FD 1 ; bell \x07 is not"), GLYPH_E_CHAR);
    {
        static const char nul[] = { 'F', 'D', ' ', '1', 0, 'P', 'U' };
        CHECK_CODE(glyph_load(&vm, nul, sizeof nul, &diag), GLYPH_E_CHAR);
    }
}

TEST(parse_structure_errors)
{
    CHECK_CODE(load("FD 1 ]"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("REPEAT 2 [FD 1\nRT 3"), GLYPH_E_UNCLOSED);
    CHECK_EQ(diag.line, 1); CHECK_EQ(diag.col, 10);
    CHECK_CODE(load("TO sq FD 1"), GLYPH_E_UNCLOSED);
    CHECK_CODE(load("END"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("REPEAT 2 [BUTTON b 0 0 \"x\" a]"), GLYPH_E_TOPLEVEL);
    CHECK_CODE(load("TO a TO b END END"), GLYPH_E_TOPLEVEL);
    CHECK_CODE(run("FD \"far\""), GLYPH_E_TYPE);      /* inputs are expressions, typed at run time */
    CHECK_CODE(load("FD"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("SET fd 1"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("REPEAT 3"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("5"), GLYPH_E_SYNTAX);
}

TEST(parse_link_errors)
{
    CHECK_CODE(load("FD 1\n  wiggle"), GLYPH_E_UNKNOWN);
    CHECK_EQ(diag.line, 2); CHECK_EQ(diag.col, 3);
    CHECK_CODE(load("FD 1\nJUMP 5"), GLYPH_E_UNKNOWN);      /* not "expected a command" */
    CHECK_EQ(diag.line, 2); CHECK_EQ(diag.col, 1);
    CHECK_CODE(load("TO sq END sq 5"), GLYPH_E_SYNTAX);     /* procedures take no inputs */
    CHECK_CODE(load("FD :len"), GLYPH_E_UNDEFINED);
    CHECK_CODE(load("ADD n 1"), GLYPH_E_UNDEFINED);
    CHECK_CODE(load("ENABLE ghost"), GLYPH_E_UNDEFINED);
    CHECK_CODE(load("LABEL l 0 0 \"x\"\nDISABLE l"), GLYPH_E_KIND);
    CHECK_CODE(load("BUTTON b 0 0 \"x\" go"), GLYPH_E_UNDEFINED);
    /* earliest link error wins: line 2 before line 3 */
    CHECK_CODE(load("FD 1\nBUTTON b 0 0 \"x\" go\nFD :never"), GLYPH_E_UNDEFINED);
    CHECK_EQ(diag.line, 2);
    /* unknown commands are found while parsing, before linking */
    CHECK_CODE(load("FD 1\nBUTTON b 0 0 \"x\" go\nnope"), GLYPH_E_UNKNOWN);
    CHECK_EQ(diag.line, 3);
    /* forward reference to a procedure is fine */
    CHECK_CODE(load("sq\nTO sq FD 1 END"), GLYPH_OK);
}

TEST(parse_redefinitions)
{
    CHECK_CODE(load("TO a END TO a END"), GLYPH_E_REDEFINE);
    CHECK_CODE(load("TO fd END"), GLYPH_E_REDEFINE);
    CHECK_CODE(load("ON x PU ON x PD"), GLYPH_E_REDEFINE);
    CHECK_CODE(load("SCREEN 10 5 SCREEN 10 5"), GLYPH_E_REDEFINE);
    CHECK_CODE(load("LABEL a 0 0 1 LABEL a 1 1 2"), GLYPH_E_REDEFINE);
}

/* ---- 2. LOGO commands and turtle state --------------------------------------- */
TEST(turtle_home_and_moves)
{
    int x, y, h, p;
    CHECK_CODE(run(""), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 40); CHECK_EQ(y, 12); CHECK_EQ(h, 0); CHECK_EQ(p, 1);

    CHECK_CODE(run("FD 5"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 40); CHECK_EQ(y, 7);
    CHECK(canvas_ch(40, 12) == '*' && canvas_ch(40, 8) == '*');
    CHECK(canvas_ch(40, 7) == ' ');                  /* final position not plotted */
    CHECK_EQ(count_canvas('*'), 5);

    CHECK_CODE(run("BK 3"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 15);
    CHECK(canvas_ch(40, 12) == '*' && canvas_ch(40, 14) == '*' && canvas_ch(40, 15) == ' ');

    CHECK_CODE(run("RT 90 FD 4"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 44); CHECK_EQ(y, 12); CHECK_EQ(h, 90);
    CHECK(canvas_ch(43, 12) == '*' && canvas_ch(44, 12) == ' ');
}

TEST(turtle_headings)
{
    int x, y, h, p;
    CHECK_CODE(run("LT 90"), GLYPH_OK);   turtle(&x, &y, &h, &p); CHECK_EQ(h, 270);
    CHECK_CODE(run("RT 450"), GLYPH_OK);  turtle(&x, &y, &h, &p); CHECK_EQ(h, 90);
    CHECK_CODE(run("LT -90"), GLYPH_OK);  turtle(&x, &y, &h, &p); CHECK_EQ(h, 90);
    CHECK_CODE(run("RT -30"), GLYPH_OK);  turtle(&x, &y, &h, &p); CHECK_EQ(h, 330);
    CHECK_CODE(run("RT 999999999"), GLYPH_OK); turtle(&x, &y, &h, &p); CHECK_EQ(h, 999999999 % 360);
    CHECK_CODE(run("RIGHT 10 LEFT 20"), GLYPH_OK); turtle(&x, &y, &h, &p); CHECK_EQ(h, 350);
}

TEST(turtle_pen)
{
    int x, y, h, p;
    CHECK_CODE(run("PU FD 3 PD FD 2"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 7); CHECK_EQ(p, 1);
    CHECK_EQ(count_canvas('*'), 2);
    CHECK(canvas_ch(40, 9) == '*' && canvas_ch(40, 8) == '*' && canvas_ch(40, 10) == ' ');
    CHECK_CODE(run("PENUP"), GLYPH_OK); turtle(&x, &y, &h, &p); CHECK_EQ(p, 0);
    CHECK_CODE(run("FD -2 FORWARD 0 BACK 0"), GLYPH_OK); turtle(&x, &y, &h, &p); CHECK_EQ(y, 14);
}

TEST(turtle_diagonal_fixed_point)
{
    /* 45 degrees: step = (46341, -46341)/65536. Hand-computed plots:
     * (40,12), (41,11), (41,11); end (42,10). */
    int x, y, h, p;
    CHECK_CODE(run("RT 45 FD 3"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 42); CHECK_EQ(y, 10);
    CHECK(canvas_ch(40, 12) == '*' && canvas_ch(41, 11) == '*');
    CHECK_EQ(count_canvas('*'), 2);
}

TEST(turtle_clearscreen_and_color)
{
    int x, y, h, p;
    CHECK_CODE(run("SETCOLOR 4 FD 1 RT 90 PU FD 3 CLEARSCREEN"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 40); CHECK_EQ(y, 12); CHECK_EQ(h, 0); CHECK_EQ(p, 1);
    CHECK_EQ(count_canvas('*'), 0);
    CHECK_CODE(run("SETCOLOR 4 FD 1"), GLYPH_OK);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 40, 12)), 0x04);
    CHECK_CODE(run("COLOR 14 1 FD 1 SETCOLOR 2 FD 1"), GLYPH_OK);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 40, 12)), 0x1E);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 40, 11)), 0x12);
    CHECK_CODE(run("COLOR 16 0"), GLYPH_E_RANGE);
    CHECK_CODE(run("COLOR 1 8"), GLYPH_E_RANGE);
}

TEST(turtle_clamp)
{
    int x, y, h, p;
    /* 5000 steps north, far beyond the 4096-cell clamp */
    CHECK_CODE(run("REPEAT 5 [FD 1000]"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, -4096);
}

/* ---- 3. REPEAT and procedures --------------------------------------------- */
static void check_square(void)
{
    int x, y, h, p;
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 40); CHECK_EQ(y, 12); CHECK_EQ(h, 0);
    CHECK_EQ(count_canvas('*'), 8);
    CHECK(canvas_ch(40, 10) == '*' && canvas_ch(42, 10) == '*' && canvas_ch(42, 12) == '*');
    CHECK(canvas_ch(41, 11) == ' ');
}

TEST(repeat_forms)
{
    int x, y, h, p;
    CHECK_CODE(run("REPEAT 4 [FD 2 RT 90]"), GLYPH_OK);
    check_square();
    /* 1 REPEAT + 4 iterations + 4 * (FD 1+2, RT 1) = 21 */
    CHECK_EQ(res.steps, 21);
    CHECK_CODE(run("REPEAT 0 [FD 5]"), GLYPH_OK);
    CHECK_EQ(count_canvas('*'), 0);
    CHECK_CODE(run("REPEAT 3 REPEAT 2 FD 1"), GLYPH_OK);
    turtle(&x, &y, &h, &p); CHECK_EQ(y, 6);
    CHECK_CODE(run("[FD 1 [FD 1]] REPEAT 2 []"), GLYPH_OK);
    turtle(&x, &y, &h, &p); CHECK_EQ(y, 10);
    CHECK_CODE(run("REPEAT -1 FD 1"), GLYPH_E_RANGE);
    CHECK_CODE(run("REPEAT 10001 PU"), GLYPH_E_RANGE);
}

TEST(procedures)
{
    int x, y, h, p;
    CHECK_CODE(run("TO sq [REPEAT 4 [FD 2 RT 90]] END\nsq"), GLYPH_OK);
    check_square();
    CHECK_CODE(run("TO side FD 2 RT 90 END TO sq REPEAT 4 side END sq"), GLYPH_OK);
    check_square();
    /* a procedure is only run when called */
    CHECK_CODE(run("TO up FD 5 END"), GLYPH_OK);
    turtle(&x, &y, &h, &p); CHECK_EQ(y, 12);
    /* bootLogo README example: three procedures, nested calls */
    CHECK_CODE(run("TO CURVE REPEAT 4 [LT 10 FD 10] END\n"
                   "TO PETAL [CURVE LT 140 CURVE] END\n"
                   "TO FLOWER REPEAT 4 [PETAL LT 50] END\n"
                   "FLOWER RT 180 FD 50 RT 140 PETAL PU FD 50\n"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(p, 0);
    CHECK(count_canvas('*') > 50);
}

TEST(procedure_depth)
{
    CHECK_CODE(run("TO a a END a"), GLYPH_E_DEPTH);
    CHECK_CODE(run("TO a b END TO b a END a"), GLYPH_E_DEPTH);
    /* 16 nested calls are allowed */
    CHECK_CODE(run("TO p1 p2 END TO p2 p3 END TO p3 p4 END TO p4 p5 END TO p5 p6 END "
                   "TO p6 p7 END TO p7 p8 END TO p8 p9 END TO p9 p10 END TO p10 p11 END "
                   "TO p11 p12 END TO p12 p13 END TO p13 p14 END TO p14 p15 END "
                   "TO p15 p16 END TO p16 FD 1 END p1"), GLYPH_OK);
}

/* ---- 4. drawing ------------------------------------------------------------------ */
TEST(drawing_text_line)
{
    CHECK_CODE(run("SCREEN 20 6 TEXT 1 1 \"hi\" SET n -42 TEXT 5 1 :n TEXT 18 2 \"abcdef\""), GLYPH_OK);
    CHECK(row_is(1, 1, "hi  -42"));
    CHECK(row_is(2, 18, "ab"));
    CHECK_EQ(strlen(grid[2]), 20);
    CHECK_CODE(run("SCREEN 20 8 LINE 1 1 5 1 LINE 0 2 0 5 LINE 2 3 4 5 LINE 9 3 7 5 LINE 10 0 13 1"), GLYPH_OK);
    CHECK(row_is(1, 1, "─────"));
    CHECK(cell_is(0, 2, "│") && cell_is(0, 5, "│"));
    CHECK(canvas_ch(2, 3) == '\\' && canvas_ch(3, 4) == '\\' && canvas_ch(4, 5) == '\\');
    CHECK(canvas_ch(9, 3) == '/' && canvas_ch(7, 5) == '/');
    /* Bresenham (10,0)-(13,1): 4 cells, '*' */
    CHECK_EQ(count_canvas('*'), 4);
    CHECK(canvas_ch(10, 0) == '*' && canvas_ch(13, 1) == '*');
}

TEST(drawing_rect_box_clear)
{
    int x, y, h, p;
    CHECK_CODE(run("SCREEN 10 6 COLOR 15 4 RECT -2 -2 4 4 BOX 3 1 4 3"), GLYPH_OK);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 0, 0)), 0x4F);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 1, 1)), 0x4F);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 2, 2)), 0x07);
    CHECK(row_is(1, 3, "┌──┐"));
    CHECK(row_is(2, 3, "│  │"));
    CHECK(row_is(3, 3, "└──┘"));
    CHECK_CODE(run("SCREEN 10 6 FD 2 COLOR 0 2 CLEAR"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 1);
    CHECK_EQ(count_canvas('*'), 0);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 9, 5)), 0x20);
    CHECK_CODE(run("BOX 1 1 1 5"), GLYPH_E_RANGE);
    CHECK_CODE(run("TEXT 1001 0 \"x\""), GLYPH_E_RANGE);
    CHECK_CODE(run("LINE 0 0 0 -1001"), GLYPH_E_RANGE);
    CHECK_CODE(run("RECT 0 0 -1 3"), GLYPH_E_RANGE);
}

TEST(drawing_line_joins)
{
    /* crossing lines, a line meeting a box, two boxes sharing an edge */
    CHECK_CODE(run("SCREEN 20 8 LINE 0 2 10 2 LINE 5 0 5 4"), GLYPH_OK);
    CHECK(cell_is(5, 2, "┼") && cell_is(5, 0, "│") && cell_is(4, 2, "─"));
    CHECK_CODE(run("SCREEN 20 8 BOX 0 0 6 4 LINE 0 2 3 2"), GLYPH_OK);
    CHECK(cell_is(0, 2, "├") && cell_is(1, 2, "─") && cell_is(3, 2, "─"));
    CHECK_CODE(run("SCREEN 20 8 BOX 0 0 5 3 BOX 4 0 5 3"), GLYPH_OK);
    CHECK(cell_is(4, 0, "┬") && cell_is(4, 1, "│") && cell_is(4, 2, "┴"));
    CHECK(cell_is(0, 0, "┌") && cell_is(8, 2, "┘"));
    CHECK_CODE(run("SCREEN 20 8 BOX 0 0 5 5 BOX 2 2 5 5"), GLYPH_OK);   /* overlapping boxes */
    CHECK(cell_is(4, 2, "┼") && cell_is(2, 4, "┼"));             /* the two crossings */
    CHECK(cell_is(4, 4, "┘") && cell_is(2, 2, "┌"));             /* corners inside the other box */
    /* text over a line replaces it; a line over text replaces the text */
    CHECK_CODE(run("SCREEN 20 8 LINE 0 0 9 0 TEXT 3 0 \"x\" LINE 2 1 2 0"), GLYPH_OK);
    CHECK(cell_is(3, 0, "x") && cell_is(2, 0, "┬"));
    /* one-cell lines */
    CHECK_CODE(run("SCREEN 20 8 LINE 4 4 4 4"), GLYPH_OK);
    CHECK(cell_is(4, 4, "─"));
}

TEST(turtle_dots)
{
    int x, y, h, p;
    /* home is the middle in dots: (w/2, h) on a w x 2h grid */
    CHECK_CODE(run("SCREEN 20 10 DOTS"), GLYPH_OK);
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 10);
    CHECK_EQ(y, 10);
    /* FD 4 north from dot y 10: dots 10, 9, 8, 7 (draw-then-advance) ->
     * cell 5 top, cell 4 bottom + top, cell 3 bottom */
    CHECK_CODE(run("SCREEN 20 10 DOTS FD 4"), GLYPH_OK);
    CHECK(cell_is(10, 5, "▀") && cell_is(10, 4, "█") && cell_is(10, 3, "▄"));
    CHECK(cell_is(10, 2, " ") && cell_is(10, 6, " "));
    turtle(&x, &y, &h, &p);
    CHECK_EQ(y, 6);
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 10, 4)), 0x07);   /* pen grey on black */
    /* horizontal: one dot per column */
    CHECK_CODE(run("SCREEN 20 10 DOTS RT 90 FD 3"), GLYPH_OK);
    CHECK(cell_is(10, 5, "▀") && cell_is(11, 5, "▀") && cell_is(12, 5, "▀") && cell_is(13, 5, " "));
    /* two colours in one cell: top yellow, bottom red */
    CHECK_CODE(run("SCREEN 20 10 DOTS PU SETXY 2 2 PD COLOR 14 0 SETXY 2 2 FD 1 "
                   "PU SETXY 2 3 PD COLOR 4 0 FD 1"), GLYPH_OK);
    CHECK(cell_is(2, 1, "▀"));
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 2, 1)), 0x4E);   /* yellow over red */
    /* a dot over text replaces it; the background colour is COLOR's second input */
    CHECK_CODE(run("SCREEN 20 10 DOTS TEXT 0 0 \"ab\" COLOR 15 1 PU SETXY 0 1 PD FD 1"), GLYPH_OK);
    CHECK(cell_is(0, 0, "▄") && cell_is(1, 0, "b"));
    CHECK_EQ(GLYPH_CELL_ATTR(glyph_canvas_cell(&vm, 0, 0)), 0x1F);
    /* HOME, SETXY, XCOR/YCOR are in dots */
    CHECK_CODE(run("SCREEN 20 10 DOTS PU SETXY 3 17 SET a XCOR SET b YCOR HOME SET c YCOR"), GLYPH_OK);
    CHECK_EQ(sint("a"), 3);
    CHECK_EQ(sint("b"), 17);
    CHECK_EQ(sint("c"), 10);
    /* off-screen dots are clipped; DOTS may be repeated; without DOTS, '*' as before */
    CHECK_CODE(run("SCREEN 20 10 DOTS DOTS PU SETXY 0 0 PD BK 5 SETXY 30 30"), GLYPH_OK);
    CHECK_CODE(run("SCREEN 20 10 FD 2"), GLYPH_OK);
    CHECK(cell_is(10, 5, "*") && cell_is(10, 4, "*"));
    CHECK_CODE(load("DOTS 3"), GLYPH_E_SYNTAX);                  /* no inputs */
    CHECK_CODE(load("TO f DOTS END"), GLYPH_E_TOPLEVEL);
    /* inside a panel, empty halves take the panel colour and the dots stay */
    CHECK_CODE(run("SCREEN 20 10 DOTS PANEL p 0 0 20 10 \"P\" FD 1"), GLYPH_OK);
    render();
    CHECK_EQ((unsigned char)grid[5][10], 0xDF);                  /* ▀ */
    CHECK_EQ(gattr[5][10], 0x17);                                 /* grey dot on the panel's blue */
}

TEST(number_reporters)
{
    CHECK_CODE(run("SET a NUMBER \" -42 \" SET b NUMBER 7 SET c NUMBER \"+30\" "
                   "SET d NUMBER \"99999999999\" SET e NUMBER \"-99999999999\" "
                   "SET f (NUMBER \"12\") + (NUMBER \"30\")"), GLYPH_OK);
    CHECK_EQ(sint("a"), -42);
    CHECK_EQ(sint("b"), 7);
    CHECK_EQ(sint("c"), 30);
    CHECK_EQ(sint("d"), 999999999);                    /* saturates, like arithmetic */
    CHECK_EQ(sint("e"), -999999999);
    CHECK_EQ(sint("f"), 42);
    CHECK_CODE(run("SET p NUMBERP \"12\" SET q NUMBERP \"4x\" SET r NUMBERP \"\" SET s NUMBERP 5 "
                   "SET t NUMBERP \"-\" SET u NUMBERP \" 7 \" SET v NUMBERP \"1 2\""), GLYPH_OK);
    CHECK_EQ(sint("p"), 1);
    CHECK_EQ(sint("q"), 0);
    CHECK_EQ(sint("r"), 0);
    CHECK_EQ(sint("s"), 1);
    CHECK_EQ(sint("t"), 0);
    CHECK_EQ(sint("u"), 1);
    CHECK_EQ(sint("v"), 0);
    CHECK_CODE(run("SET a NUMBER \"ten\""), GLYPH_E_TYPE);
    CHECK(strstr(res.diag.msg, "\"ten\" is not a number") != 0);
    CHECK_CODE(load("SET number 1"), GLYPH_E_SYNTAX);  /* reserved word */
    /* the adder: field text (a string) to a sum */
    CHECK_CODE(run("FIELD a 0 0 6 go FIELD b 0 1 6 go SET sum 0 "
                   "ON go [IF AND NUMBERP :a NUMBERP :b [SET sum (NUMBER :a) + (NUMBER :b)]]"), GLYPH_OK);
    glyph_key(&vm, '1', &res); glyph_key(&vm, '2', &res); glyph_key(&vm, GLYPH_KEY_TAB, &res);
    glyph_key(&vm, '3', &res); glyph_key(&vm, '0', &res);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_OK);
    CHECK_EQ(sint("sum"), 42);
}

/* ---- 5. layout ---------------------------------------------------------------- */
TEST(layout_components)
{
    CHECK_CODE(run("SCREEN 30 6\n"
                   "PANEL p 0 0 30 6 \"Settings\"\n"
                   "LABEL l 2 1 \"Name:\"\n"
                   "FIELD name 8 1 6 save\n"
                   "BUTTON ok 2 3 \"OK\" save\n"
                   "BUTTON no 9 3 \"Cancel\" save\n"
                   "ON save PU\n"
                   "DISABLE no\n"), GLYPH_OK);
    render();
    CHECK(row_eq(0, "╔ Settings ══════════════════╗"));
    CHECK(row_eq(1, "║ Name: ►_·····◄             ║"));    /* focused field, blinking cursor */
    CHECK(row_eq(3, "║ ▐ OK ▌ ░ Cancel ░          ║"));    /* button; disabled button */
    CHECK(row_eq(5, "╚════════════════════════════╝"));
    CHECK_EQ(gattr[0][0], GLYPH_ATTR_PANEL);
    CHECK_EQ(gattr[0][2], GLYPH_ATTR_TITLE);
    CHECK_EQ(gattr[2][5], GLYPH_ATTR_BODY);                      /* panel interior */
    CHECK_EQ(gattr[1][2], 0x1F);                                 /* label: white on the panel's blue */
    CHECK_EQ(gattr[1][8], 0x1E);                                 /* focus marker: yellow on blue */
    CHECK_EQ(gattr[1][9], GLYPH_ATTR_CURSOR);
    CHECK_EQ(gattr[1][10], GLYPH_ATTR_FIELD);
    CHECK_EQ(gattr[3][2], 0x13);                                 /* half-block edge: cyan on blue */
    CHECK_EQ(gattr[3][3], GLYPH_ATTR_CONTROL);
    CHECK_EQ(gattr[3][9], 0x18);                                 /* disabled edge */
    CHECK_EQ(gattr[3][10], GLYPH_ATTR_DISABLED);
}

TEST(layout_title_truncation_and_clipping)
{
    CHECK_CODE(run("SCREEN 12 3 PANEL p 0 0 8 3 \"Very long title\" BUTTON b 9 1 \"Wide\" go ON go PU"), GLYPH_OK);
    render();
    CHECK(row_eq(0, "╔ Very ╗    "));
    CHECK(row_eq(1, "║      ║ ▐►W"));                  /* button clipped at the right edge */
    CHECK_EQ(gattr[1][8], GLYPH_ATTR_SHADOW);            /* window shadow, two cells wide */
    CHECK_EQ(gattr[2][2], GLYPH_ATTR_PANEL);
    CHECK_CODE(run("SCREEN 20 8 PANEL w 0 0 20 8 \"Win\" PANEL g 2 2 8 4 \"Grp\""), GLYPH_OK);
    render();
    CHECK(row_eq(2, "║ ┌ Grp ─┐         ║"));             /* a panel inside a panel is a group */
    CHECK(row_eq(5, "║ └──────┘         ║"));
    CHECK_EQ(gattr[3][10], GLYPH_ATTR_BODY);             /* groups cast no shadow */
    CHECK_EQ(gattr[6][4], GLYPH_ATTR_BODY);
}

TEST(layout_errors)
{
    CHECK_CODE(load("SCREEN 81 10"), GLYPH_E_RANGE);
    CHECK_CODE(load("SCREEN 10 25"), GLYPH_E_RANGE);
    CHECK_CODE(load("SCREEN 10 5 LABEL l 10 0 \"x\""), GLYPH_E_RANGE);
    CHECK_CODE(load("LABEL l 0 -1 \"x\""), GLYPH_E_RANGE);
    CHECK_CODE(load("PANEL p 0 0 1 5 \"x\""), GLYPH_E_RANGE);
    CHECK_CODE(load("FIELD f 0 0 64 a ON a PU"), GLYPH_E_RANGE);
    CHECK_CODE(load("LABEL l :x 0 \"x\""), GLYPH_E_SYNTAX);
    CHECK_CODE(load("BUTTON b 0 0 OK go"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("LABEL l 0 0 :missing"), GLYPH_E_UNDEFINED);
}

/* ---- 6. application state ---------------------------------------------------- */
TEST(state_set_add)
{
    CHECK_CODE(run("SET a 5 SET b \"hi\" SET c :a ADD c 10 ADD a -7"), GLYPH_OK);
    CHECK_EQ(sint("a"), -2);
    CHECK(strcmp(sstr("B"), "hi") == 0);
    CHECK_EQ(sint("c"), 15);
    CHECK_EQ(glyph_state_type(&vm, glyph_state_find(&vm, "b")), GLYPH_T_STR);
    CHECK_CODE(run("SET a 999999990 ADD a 100"), GLYPH_OK);
    CHECK_EQ(sint("a"), 999999999);
    CHECK_CODE(run("SET a -999999990 ADD a -100"), GLYPH_OK);
    CHECK_EQ(sint("a"), -999999999);
    CHECK_CODE(run("SET a 1 SET a \"x\" SET b 2 ADD b :a"), GLYPH_E_TYPE);
    CHECK_CODE(run("SET s \"x\" ADD s 1"), GLYPH_E_TYPE);
    CHECK_CODE(run("FD :n SET n 3"), GLYPH_E_UNSET);
    CHECK_CODE(run("ADD n 1 SET n 3"), GLYPH_E_UNSET);
    CHECK_CODE(run("SET s \"x\" FD :s"), GLYPH_E_TYPE);
    CHECK_EQ(glyph_state_find(&vm, "nothing"), -1);
}

TEST(state_change_tracking)
{
    CHECK_CODE(run("SET a 5 SET s \"x\" ON same [SET a 5 SET s \"x\"] ON diff [SET a 6] ON type [SET a \"5\"]"), GLYPH_OK);
    CHECK_EQ(res.changed, 2);
    CHECK_CODE(glyph_action(&vm, "same", &res), GLYPH_OK);
    CHECK_EQ(res.changed, 0);
    CHECK_CODE(glyph_action(&vm, "diff", &res), GLYPH_OK);
    CHECK_EQ(res.changed, 1);
    CHECK(glyph_state_dirty(&vm, glyph_state_find(&vm, "a")));
    CHECK_CODE(glyph_action(&vm, "type", &res), GLYPH_OK);
    CHECK_EQ(res.changed, 1);
}

TEST(state_limits)
{
    char src[2048];
    int i;
    src[0] = 0;
    for (i = 0; i < 32; i++) sprintf(src + strlen(src), "SET v%d %d\n", i, i);
    CHECK_CODE(run(src), GLYPH_OK);
    CHECK_EQ(glyph_state_count(&vm), 32);
    CHECK_EQ(sint("v31"), 31);
    strcat(src, "SET v32 0\n");
    CHECK_CODE(load(src), GLYPH_E_LIMIT);
}

/* ---- 7. buttons and fields ------------------------------------------------------- */
static const char *form =
    "SCREEN 40 6\n"
    "SET count 0\n"
    "LABEL hello 0 0 :name\n"
    "FIELD name 0 1 5 submit\n"
    "BUTTON inc 0 3 \"+\" up\n"
    "BUTTON off 6 3 \"off\" lock\n"
    "ON up ADD count 1\n"
    "ON submit SET count 100\n"
    "ON lock [DISABLE inc DISABLE off]\n";

TEST(focus_and_buttons)
{
    CHECK_CODE(run(form), GLYPH_OK);
    CHECK_EQ(glyph_focus(&vm), 1);                        /* the field */
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_OK);
    CHECK_EQ(res.focus, 2);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_OK);
    CHECK_EQ(sint("count"), 1);
    CHECK(strcmp(glyph_sym_name(&vm, res.action), "UP") == 0);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_SPACE, &res), GLYPH_OK);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_CR, &res), GLYPH_OK);
    CHECK_EQ(sint("count"), 3);
    CHECK_CODE(glyph_key(&vm, 'x', &res), GLYPH_IGNORED);  /* letters do nothing on a button */
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_OK);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_OK);   /* wraps to the field */
    CHECK_EQ(res.focus, 1);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_ESC, &res), GLYPH_IGNORED);
}

TEST(fields)
{
    CHECK_CODE(run(form), GLYPH_OK);
    CHECK(strcmp(sstr("name"), "") == 0);
    CHECK_CODE(glyph_key(&vm, 'B', &res), GLYPH_OK);
    CHECK_EQ(res.changed, 1);
    glyph_key(&vm, 'o', &res); glyph_key(&vm, ' ', &res); glyph_key(&vm, 'b', &res);
    glyph_key(&vm, '!', &res);
    CHECK(strcmp(sstr("name"), "Bo b!") == 0);
    CHECK_CODE(glyph_key(&vm, '?', &res), GLYPH_IGNORED);  /* width 5 reached */
    CHECK(row_is(0, 0, "Bo b!"));                       /* bound label */
    CHECK(row_is(1, 0, "►Bo b!◄"));                   /* full: no cursor */
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_BS, &res), GLYPH_OK);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_DEL, &res), GLYPH_OK);
    CHECK(strcmp(sstr("name"), "Bo ") == 0);
    CHECK(row_is(1, 0, "►Bo _·◄"));
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_OK);
    CHECK_EQ(sint("count"), 100);
    glyph_key(&vm, GLYPH_KEY_BS, &res); glyph_key(&vm, GLYPH_KEY_BS, &res); glyph_key(&vm, GLYPH_KEY_BS, &res);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_BS, &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_key(&vm, 200, &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_key(&vm, 7, &res), GLYPH_IGNORED);
}

TEST(field_hint_and_optional_action)
{
    /* FIELD id x y width "hint" [action]: the hint shows dimmed while empty */
    CHECK_CODE(run("SCREEN 30 4 FIELD amt 0 0 10 \"Amount\" FIELD tip 0 2 10 \"Tip %\" calc "
                   "SET r 0 ON calc SET r (NUMBER :amt) * (NUMBER :tip) / 100"), GLYPH_OK);
    CHECK(row_is(0, 0, "►_·········◄"));                       /* focused: cursor, no hint */
    CHECK(row_is(2, 0, "▐Tip %·····▌"));                      /* empty, not focused: hint */
    CHECK_EQ(gattr[2][1], GLYPH_ATTR_FIELD_OFF);
    CHECK_EQ(gattr[2][6], GLYPH_ATTR_FIELD);
    glyph_key(&vm, '8', &res); glyph_key(&vm, '0', &res);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_IGNORED);   /* no action: ENTER does nothing */
    CHECK(row_is(0, 0, "►80_·······◄"));
    glyph_key(&vm, GLYPH_KEY_TAB, &res);
    CHECK(row_is(0, 0, "▐80········▌"));                       /* typed text replaces the hint */
    glyph_key(&vm, '1', &res); glyph_key(&vm, '5', &res);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_OK);        /* calc */
    CHECK_EQ(sint("r"), 12);
    /* a field action needs no handler (ENTER is ignored); a button's still does */
    CHECK_CODE(run("FIELD a 0 0 5 go"), GLYPH_OK);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_IGNORED);
    CHECK_CODE(load("BUTTON b 0 0 \"x\" go"), GLYPH_E_UNDEFINED);
    CHECK(strstr(diag.msg, "add ON GO") != 0);
    /* without a hint the action is required; a reserved word after a hint ends the FIELD */
    CHECK_CODE(load("FIELD a 0 0 5"), GLYPH_E_SYNTAX);
    CHECK_CODE(run("FIELD a 0 0 5 \"x\" LABEL l 0 1 \"y\""), GLYPH_OK);
    CHECK_EQ(glyph_comp_count(&vm), 2);
    CHECK_CODE(load("FIELD a 0 0 5 \"x\" ADD"), GLYPH_E_SYNTAX);    /* ADD n: a statement, not an action */
    /* a reserved action name says which name to change */
    CHECK_CODE(load("BUTTON b 0 0 \"Add\" add ON add SET x 1"), GLYPH_E_SYNTAX);
    CHECK(strcmp(diag.msg, "action name ADD is a reserved word; rename the action here and in its ON, e.g. ADD1") == 0);
    CHECK_CODE(load("ON clear SET x 0"), GLYPH_E_SYNTAX);
    CHECK(strstr(diag.msg, "action name CLEAR is a reserved word") != 0);
    CHECK_CODE(load("SET add 1"), GLYPH_E_SYNTAX);                   /* other names: the general message */
    CHECK(strstr(diag.msg, "'ADD' is a reserved word and cannot be a name") != 0);
    /* decimals and borrowed conversions get a hint at what Glyph does instead */
    CHECK_CODE(load("SET f :c * 1.8 + 32"), GLYPH_E_CHAR);
    CHECK(strstr(diag.msg, "whole numbers; scale instead, e.g. :c * 9 / 5") != 0);
    CHECK_EQ(diag.col, 13);                                          /* at the "." */
    CHECK_CODE(load("SET a \"x\" SET n (STRING :a)"), GLYPH_E_UNKNOWN);
    CHECK(strcmp(diag.msg, "unknown procedure STRING; text needs no conversion, use the value as it is, e.g. :a") == 0);
    CHECK_CODE(load("SET a \"1\" SET n int :a"), GLYPH_E_UNKNOWN);
    CHECK(strstr(diag.msg, "INT; NUMBER makes a number from text") != 0);
    CHECK_CODE(load("SET score 0 ON go SET score score + 1 BUTTON b 0 0 \"+\" go"), GLYPH_E_UNKNOWN);
    CHECK(strcmp(diag.msg, "unknown procedure SCORE; to read the variable write :SCORE") == 0);
    CHECK_CODE(load("FIELD a 0 0 4 go ON go SET n a"), GLYPH_E_UNKNOWN);            /* a field too */
    CHECK(strstr(diag.msg, "write :A") != 0);
    CHECK_CODE(load("SET count 0 ON go [count = count + 1] BUTTON b 0 0 \"+\" go"), GLYPH_E_UNKNOWN);
    CHECK(strcmp(diag.msg, "unknown command COUNT; to change a variable use SET, e.g. SET COUNT :COUNT + 1") == 0);
    /* a declaration missing a part gets its form */
    CHECK_CODE(load("BUTTON b1 10 \"Team 1\" go"), GLYPH_E_SYNTAX);
    CHECK(strcmp(diag.msg, "BUTTON expects a number literal, found a string; write BUTTON id x y \"text\" action") == 0);
    CHECK_CODE(load("LABEL out"), GLYPH_E_SYNTAX);
    CHECK(strstr(diag.msg, "found end of program; write LABEL id x y :var") != 0);
    CHECK_CODE(load("PANEL w 0 0 30 \"Hi\""), GLYPH_E_SYNTAX);
    CHECK(strstr(diag.msg, "; write PANEL id x y w h \"title\"") != 0);
    CHECK_CODE(load("BUTTON add 0 0 \"x\" go"), GLYPH_E_SYNTAX);                  /* not a shape error */
    CHECK(strstr(diag.msg, "; write") == 0);
    /* a LABEL shows one value */
    CHECK_CODE(load("SET yes 0 SET no 0\nLABEL out 12 4 :yes :no"), GLYPH_E_SYNTAX);
    CHECK(strcmp(diag.msg, "a LABEL shows one value, text or one :variable; compute the rest in ON with SET") == 0);
    CHECK_EQ(diag.col, 21);
    CHECK_CODE(load("SET n 0\nLABEL r 2 4 :n * 2"), GLYPH_E_SYNTAX);
    CHECK(strstr(diag.msg, "a LABEL shows one value") != 0);
    CHECK_CODE(load("SET n 0 LABEL r 2 4 :n\n:n"), GLYPH_E_SYNTAX);                  /* next line: the usual error */
    CHECK(strstr(diag.msg, "a LABEL shows") == 0);
    /* # comments */
    CHECK_CODE(load("FD 1  # forward"), GLYPH_E_CHAR);
    CHECK(strcmp(diag.msg, "comments start with ; in Glyph, not #") == 0);
    CHECK_CODE(load("SET n frob 1"), GLYPH_E_UNKNOWN);
    CHECK(strcmp(diag.msg, "unknown procedure FROB") == 0);
    /* a long hint is cut to the field width */
    CHECK_CODE(run("FIELD a 0 0 3 \"Something long\" SET z 0 FIELD b 0 1 3 go"), GLYPH_OK);
    glyph_key(&vm, GLYPH_KEY_TAB, &res);
    CHECK(row_is(0, 0, "▐Som▌"));
}

TEST(field_holding_number)
{
    CHECK_CODE(run("FIELD f 0 0 6 go ON go PU SET f 42"), GLYPH_OK);
    CHECK(row_is(0, 0, "►42_···◄"));
    CHECK_CODE(glyph_key(&vm, '7', &res), GLYPH_OK);
    CHECK(strcmp(sstr("f"), "427") == 0);
    CHECK_EQ(glyph_state_type(&vm, glyph_state_find(&vm, "f")), GLYPH_T_STR);
}

TEST(clicks_and_disable)
{
    CHECK_CODE(run(form), GLYPH_OK);
    CHECK_CODE(glyph_click(&vm, "INC", &res), GLYPH_OK);
    CHECK_EQ(sint("count"), 1);
    CHECK_EQ(res.focus, 2);
    CHECK_CODE(glyph_click(&vm, "hello", &res), GLYPH_IGNORED);   /* label */
    CHECK_CODE(glyph_click(&vm, "nobody", &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_click(&vm, 0, &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_click(&vm, "name", &res), GLYPH_OK);
    CHECK_EQ(res.focus, 1);
    CHECK_CODE(glyph_click(&vm, "off", &res), GLYPH_OK);           /* disables inc and itself */
    CHECK_EQ(res.focus, 1);                                         /* moved to the field */
    CHECK(!glyph_comp_enabled(&vm, 2) && !glyph_comp_enabled(&vm, 3));
    CHECK_CODE(glyph_click(&vm, "inc", &res), GLYPH_IGNORED);
    CHECK(row_is(3, 0, "░ + ░ ░ off ░"));
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_OK);    /* only the field is left */
    CHECK_EQ(res.focus, 1);
}

TEST(focus_none)
{
    CHECK_CODE(run("BUTTON a 0 0 \"a\" x ON x [DISABLE a] ON y [ENABLE a]"), GLYPH_OK);
    CHECK_EQ(glyph_focus(&vm), 0);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_OK);
    CHECK_EQ(glyph_focus(&vm), -1);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_LF, &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_action(&vm, "y", &res), GLYPH_OK);
    CHECK_EQ(glyph_focus(&vm), -1);                     /* ENABLE does not move focus */
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_OK);
    CHECK_EQ(glyph_focus(&vm), 0);
    CHECK_CODE(run("LABEL l 0 0 \"no controls\""), GLYPH_OK);
    CHECK_EQ(glyph_focus(&vm), -1);
}

/* ---- 8. event dispatch ----------------------------------------------------------- */
TEST(dispatch_semantics)
{
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), res.status);  /* whatever state, no crash */
    glyph_init(&vm);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_E_STATE);
    CHECK_CODE(load("ON a PU"), GLYPH_OK);
    CHECK_CODE(glyph_action(&vm, "a", &res), GLYPH_E_STATE);      /* not started */
    CHECK_CODE(glyph_start(&vm, &res), GLYPH_OK);
    CHECK_CODE(glyph_start(&vm, &res), GLYPH_E_STATE);            /* only once */
    CHECK_CODE(glyph_action(&vm, "a", &res), GLYPH_OK);
    CHECK_EQ(res.steps, 1);
    CHECK_CODE(glyph_action(&vm, "b", &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_action(&vm, "a_name_that_is_far_too_long", &res), GLYPH_IGNORED);
    CHECK_CODE(glyph_action(&vm, 0, &res), GLYPH_IGNORED);
}

TEST(dispatch_handler_error_keeps_session)
{
    CHECK_CODE(run("SET n 0 ON bad [ADD n 1 FD 5000] ON good ADD n 10"), GLYPH_OK);
    CHECK_CODE(glyph_action(&vm, "bad", &res), GLYPH_E_RANGE);
    CHECK_EQ(res.diag.line, 1);
    CHECK_EQ(sint("n"), 1);                              /* no rollback */
    CHECK_CODE(glyph_action(&vm, "good", &res), GLYPH_OK);
    CHECK_EQ(sint("n"), 11);
}

TEST(dispatch_start_error_faults)
{
    CHECK_CODE(run("SET n 0 ON a ADD n 1\nFD 9999"), GLYPH_E_RANGE);
    CHECK_EQ(res.diag.line, 2);
    CHECK_EQ(glyph_last_diag(&vm)->code, GLYPH_E_RANGE);
    CHECK_CODE(glyph_action(&vm, "a", &res), GLYPH_E_FAULTED);
    CHECK_CODE(glyph_key(&vm, GLYPH_KEY_TAB, &res), GLYPH_E_FAULTED);
    CHECK_EQ(sint("n"), 0);
}

TEST(dispatch_determinism)
{
    static char a[65536], b[65536];
    const char *src = "SET n 0 BUTTON x 0 0 \"x\" go ON go [ADD n 3 RT 30 FD 4]";
    const char *script = "key ENTER\nclick x\naction go\nframe\nstate\n";
    glyph_buf ba, bb;
    glyph_buf_init(&ba, a, sizeof a);
    glyph_buf_init(&bb, b, sizeof b);
    CHECK_CODE(glyph_transcript(&vm, src, strlen(src), script, strlen(script), &ba), GLYPH_OK);
    CHECK_CODE(glyph_transcript(&vm, src, strlen(src), script, strlen(script), &bb), GLYPH_OK);
    CHECK(strcmp(a, b) == 0);
    CHECK(strstr(a, "  N = 9\n") != 0);
}

/* ---- 9. malformed input ------------------------------------------------------------ */
TEST(malformed_inputs)
{
    CHECK_CODE(run(""), GLYPH_OK);
    CHECK_CODE(run("; only a comment"), GLYPH_OK);
    CHECK_CODE(glyph_load(&vm, 0, 0, &diag), GLYPH_OK);
    CHECK_CODE(glyph_load(&vm, 0, 5, &diag), GLYPH_E_ARG);
    CHECK_CODE(glyph_load(0, "FD 1", 4, &diag), GLYPH_E_ARG);
    CHECK_CODE(load("[[[[["), GLYPH_E_UNCLOSED);
    CHECK_CODE(load("]]]]"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("REPEAT REPEAT REPEAT"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("TO"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("ON"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("ON x"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("PANEL"), GLYPH_E_SYNTAX);
    CHECK_CODE(load("\"unterminated"), GLYPH_E_STRING);
    /* failed load leaves an empty, usable vm */
    CHECK_CODE(glyph_start(&vm, &res), GLYPH_E_STATE);
    CHECK_CODE(run("FD 1"), GLYPH_OK);
}

/* ---- 10. resource limits ------------------------------------------------------------- */
TEST(limit_source_tokens_code)
{
    char *src = malloc(GLYPH_MAX_SOURCE + 2);
    memset(src, ' ', GLYPH_MAX_SOURCE + 1);
    CHECK_CODE(glyph_load(&vm, src, GLYPH_MAX_SOURCE, &diag), GLYPH_OK);
    CHECK_CODE(glyph_load(&vm, src, GLYPH_MAX_SOURCE + 1, &diag), GLYPH_E_SOURCE_SIZE);
    free(src);
    /* "[]" is two tokens and one instruction, so tokens run out first */
    CHECK_CODE(load(repeat_src("[] ", 2048, "")), GLYPH_OK);            /* 4096 tokens */
    CHECK_CODE(load(repeat_src("[] ", 2049, "")), GLYPH_E_TOKENS);
    /* 4094 PU + the final RET = 4095 instructions, the maximum */
    CHECK_CODE(load(repeat_src("PU ", GLYPH_MAX_CODE - 2, "")), GLYPH_OK);
    CHECK_CODE(load(repeat_src("PU ", GLYPH_MAX_CODE - 1, "")), GLYPH_E_CODE);
}

TEST(limit_nesting)
{
    char src[256];
    int i;
    src[0] = 0;
    for (i = 0; i < 16; i++) strcat(src, "[");
    strcat(src, "FD 1");
    for (i = 0; i < 16; i++) strcat(src, "]");
    CHECK_CODE(run(src), GLYPH_OK);
    src[0] = 0;
    for (i = 0; i < 17; i++) strcat(src, "[");
    CHECK_CODE(load(src), GLYPH_E_NEST);
    CHECK_CODE(load(repeat_src("REPEAT 1 ", 16, "FD 1")), GLYPH_OK);
    CHECK_CODE(load(repeat_src("REPEAT 1 ", 17, "FD 1")), GLYPH_E_NEST);
    CHECK_CODE(load(repeat_src("[", 5000, "")), GLYPH_E_NEST);
}

TEST(limit_tables)
{
    char src[8192];
    int i;
    src[0] = 0;
    for (i = 0; i < 129; i++) sprintf(src + strlen(src), "ENABLE n%d ", i);
    CHECK_CODE(load(src), GLYPH_E_NAMES);
    src[0] = 0;
    for (i = 0; i < 33; i++) sprintf(src + strlen(src), "TO p%d END ", i);
    CHECK_CODE(load(src), GLYPH_E_LIMIT);
    src[0] = 0;
    for (i = 0; i < 33; i++) sprintf(src + strlen(src), "ON h%d PU ", i);
    CHECK_CODE(load(src), GLYPH_E_LIMIT);
    src[0] = 0;
    for (i = 0; i < 33; i++) sprintf(src + strlen(src), "LABEL l%d 0 0 1 ", i);
    CHECK_CODE(load(src), GLYPH_E_LIMIT);
    CHECK_CODE(load(repeat_src("TEXT 0 0 \"123456789012345678901234567890123456789012345678901234567890123\"\n",
                               65, "")), GLYPH_E_STRPOOL);
}

/* ---- 11. execution budget ------------------------------------------------------------ */
TEST(budget)
{
    /* 1 + 10000 iterations + 10000 PU = 20001 steps */
    CHECK_CODE(run("REPEAT 10000 PU"), GLYPH_OK);
    CHECK_EQ(res.steps, 20001);
    CHECK_CODE(run("REPEAT 10000 [REPEAT 10000 []]"), GLYPH_E_BUDGET);
    CHECK_EQ(res.steps, GLYPH_DEFAULT_STEPS);
    CHECK_CODE(run("REPEAT 10000 [REPEAT 10000 [PU]]"), GLYPH_E_BUDGET);
    CHECK_CODE(run("REPEAT 200 [FD 1000]"), GLYPH_E_BUDGET);
    /* 1 + 100 * (1 iteration + 1 CLEAR + 1920 cells) = 192201 > 100000 */
    CHECK_CODE(run("REPEAT 100 [CLEAR]"), GLYPH_E_BUDGET);
}

TEST(budget_accounting)
{
    /* SCREEN 10 4: CLEAR costs 1 + 40 */
    CHECK_CODE(run("SCREEN 10 4 CLEAR"), GLYPH_OK);
    CHECK_EQ(res.steps, 41);
    CHECK_CODE(run("SCREEN 10 4 TEXT 0 0 \"abc\" LINE 0 0 3 0 RECT 0 0 2 2 BOX 0 0 3 3"), GLYPH_OK);
    /* 4 statements + 3 + 4 + 4 + 8 */
    CHECK_EQ(res.steps, 23);
    glyph_set_budget(&vm, 50);
    CHECK_CODE(load("FD 10 ON a FD 10"), GLYPH_OK);       /* budget survives load */
    CHECK_CODE(glyph_start(&vm, &res), GLYPH_OK);
    CHECK_CODE(glyph_action(&vm, "a", &res), GLYPH_OK);    /* fresh budget per entry */
    CHECK_CODE(glyph_action(&vm, "a", &res), GLYPH_OK);
    glyph_set_budget(&vm, 10);
    CHECK_CODE(glyph_action(&vm, "a", &res), GLYPH_E_BUDGET);
    glyph_set_budget(&vm, 0);                              /* 0 = default maximum */
    CHECK_CODE(run("REPEAT 10000 PU"), GLYPH_OK);
}

/* ---- 12. Turing-complete LOGO (v0.2) ------------------------------------------- */
TEST(tc_minus_rule)
{
    int x, y, h, p;
    CHECK_CODE(run("SCREEN 20 6 PU SETXY 10 -5"), GLYPH_OK);      /* two inputs */
    turtle(&x, &y, &h, &p);
    CHECK_EQ(x, 10); CHECK_EQ(y, -5);
    CHECK_CODE(run("SET a 7 SET b :a-5 SET c :a - 5 SET d 3*-2"), GLYPH_OK);
    CHECK_EQ(sint("b"), 2); CHECK_EQ(sint("c"), 2); CHECK_EQ(sint("d"), -6);
    CHECK_CODE(load("SET a 7 FD :a -5"), GLYPH_E_SYNTAX);          /* -5 starts a new input */
}

TEST(tc_procedures_and_output)
{
    CHECK_CODE(run("TO sq :n OUTPUT :n * :n END SET a sq sq 3"), GLYPH_OK);
    CHECK_EQ(sint("a"), 81);
    CHECK_CODE(run("TO five OUTPUT 5 END five SET a 1"), GLYPH_OK);   /* output discarded */
    CHECK_CODE(run("TO f :n IF :n > 0 [OUTPUT 1] END SET a f 0"), GLYPH_E_TYPE);
    CHECK_CODE(run("SET a 1 STOP SET a 2"), GLYPH_OK);                 /* STOP ends main */
    CHECK_EQ(sint("a"), 1);
    CHECK_CODE(run("IF 1 = 1 [SET a 1] [SET a 2]"), GLYPH_OK);         /* else list */
    CHECK_EQ(sint("a"), 1);
    CHECK_CODE(run("SET a 0 TO up ADD a 1 END REPEAT 3 up"), GLYPH_OK); /* global from a procedure */
    CHECK_EQ(sint("a"), 3);
    CHECK_CODE(load("TO f :x END SET y :x"), GLYPH_E_UNDEFINED);        /* inputs are not global */
}

TEST(tc_recursion_values)
{
    CHECK_CODE(run("TO fact :n IF :n = 0 [OUTPUT 1] OUTPUT :n * fact :n - 1 END SET a fact 10"), GLYPH_OK);
    CHECK_EQ(sint("a"), 3628800);
    CHECK_CODE(run("TO fib :n IF :n < 2 [OUTPUT :n] OUTPUT (fib :n - 1) + (fib :n - 2) END SET a fib 20"), GLYPH_OK);
    CHECK_EQ(sint("a"), 6765);
    /* 64 nested calls are allowed, the 65th is not */
    CHECK_CODE(run("TO d :n IF :n = 0 [OUTPUT 0] OUTPUT 1 + d :n - 1 END SET a d 63"), GLYPH_OK);
    CHECK_EQ(sint("a"), 63);
    CHECK_CODE(run("TO d :n IF :n = 0 [OUTPUT 0] OUTPUT 1 + d :n - 1 END SET a d 64"), GLYPH_E_DEPTH);
}

TEST(tc_arrays)
{
    CHECK_CODE(run("ARRAY v 5 SETITEM v 1 10 SETITEM v 5 50 SET s (ITEM v 1) + ITEM v 5"), GLYPH_OK);
    CHECK_EQ(sint("s"), 60);
    /* UCBLogo rule: a prefix reporter's input is a whole expression, so
     * this is ITEM v (1 + ITEM v 5) = ITEM v 51 */
    CHECK_CODE(run("ARRAY v 5 SETITEM v 5 50 SET s ITEM v 1 + ITEM v 5"), GLYPH_E_RANGE);
    CHECK_EQ(glyph_array_count(&vm), 1);
    CHECK_EQ(glyph_array_size(&vm, 0), 5);
    CHECK_EQ(glyph_array_item(&vm, glyph_array_find(&vm, "v"), 5), 50);
    CHECK_EQ(glyph_array_item(&vm, 0, 6), 0);
    CHECK(strcmp(glyph_array_name(&vm, 0), "V") == 0);
    CHECK_CODE(run("ARRAY v 5 SET s ITEM v 0"), GLYPH_E_RANGE);
    CHECK_CODE(run("ARRAY v 5 SETITEM v 1 \"x\""), GLYPH_E_TYPE);
    CHECK_CODE(load("ARRAY v 2049"), GLYPH_E_RANGE);
    CHECK_CODE(load("ARRAY v 2000 ARRAY w 49"), GLYPH_E_LIMIT);
    CHECK_CODE(load("ARRAY v 3 ARRAY v 3"), GLYPH_E_REDEFINE);
    CHECK_CODE(load("SET s ITEM nothing 1"), GLYPH_E_UNDEFINED);
}

TEST(tc_budget_ceiling)
{
    /* 1 + 2 * 300000 = 600001 steps: too many for the default budget */
    const char *loop = "SET i 0 WHILE :i < 300000 [ADD i 1]";
    CHECK_CODE(run(loop), GLYPH_E_BUDGET);
    glyph_set_budget(&vm, 1000000);
    CHECK_CODE(run(loop), GLYPH_OK);
    CHECK_EQ(res.steps, 600002);
    CHECK_EQ(sint("i"), 300000);
    glyph_set_budget(&vm, 4000000000u);                  /* clamped to the ceiling */
    CHECK_CODE(run("SET i 0 WHILE 1 [ADD i 1]"), GLYPH_E_BUDGET);
    CHECK_EQ(res.steps, GLYPH_MAX_STEPS);
    glyph_set_budget(&vm, 0);                            /* back to the default */
    CHECK_CODE(run(loop), GLYPH_E_BUDGET);
}

/* ---- shared runner over a scripted backend --------------------------------------------- */
typedef struct fake { const int *keys; int n, pos, rows, frames; char status[96]; } fake;
static int f_poll(void *u) { fake *f = u; return f->pos < f->n ? f->keys[f->pos++] : GLYPH_KEY_EOF; }
static void f_row(void *u, int y, const glyph_cell *c, int w) { fake *f = u; (void)y; (void)c; (void)w; f->rows++; }
static void f_begin(void *u, int w, int h) { fake *f = u; (void)w; (void)h; f->frames++; }
static void f_status(void *u, const char *t, int n) { fake *f = u; memcpy(f->status, t, (size_t)n); f->status[n] = 0; }

TEST(runner_loop)
{
    static const int keys[] = { GLYPH_KEY_TAB, GLYPH_KEY_NONE, GLYPH_KEY_LF, GLYPH_KEY_ESC, GLYPH_KEY_LF };
    fake f;
    glyph_backend be;
    memset(&f, 0, sizeof f); memset(&be, 0, sizeof be);
    f.keys = keys; f.n = 5;
    be.user = &f; be.poll_key = f_poll; be.draw_row = f_row; be.begin_frame = f_begin; be.status = f_status;
    CHECK_CODE(load("SCREEN 10 3 SET n 0 BUTTON a 0 0 \"a\" x BUTTON b 0 1 \"b\" y ON x ADD n 1 ON y ADD n 10"), GLYPH_OK);
    CHECK_CODE(glyph_run_interactive(&vm, &be, 0), GLYPH_OK);
    CHECK_EQ(f.frames, 3);                   /* start, TAB, ENTER; ESC exits */
    CHECK_EQ(f.rows, 9);
    CHECK_EQ(sint("n"), 10);
    CHECK(strncmp(f.status, "Y: ok", 5) == 0);
    CHECK_CODE(load("FD 5000"), GLYPH_OK);
    f.pos = 0; f.frames = 0;
    CHECK_CODE(glyph_run_interactive(&vm, &be, 0), GLYPH_E_RANGE);
    CHECK(strncmp(f.status, "start: error E_RANGE 1:1", 24) == 0);
    CHECK_CODE(glyph_run_interactive(&vm, 0, 0), GLYPH_E_ARG);
}

TEST(transcript_script_errors)
{
    static char out[8192];
    glyph_buf b;
    const char *src = "PU";
    glyph_buf_init(&b, out, sizeof out);
    CHECK_CODE(glyph_transcript(&vm, src, 2, "key NOPE\n", 9, &b), GLYPH_E_SYNTAX);
    CHECK(strstr(out, "script error: bad key") != 0);
    glyph_buf_init(&b, out, sizeof out);
    CHECK_CODE(glyph_transcript(&vm, src, 2, "dance\n", 6, &b), GLYPH_E_SYNTAX);
    glyph_buf_init(&b, out, 40);
    CHECK_CODE(glyph_transcript(&vm, src, 2, "frame\n", 6, &b), GLYPH_OK);
    CHECK(b.truncated && strlen(out) == 39);
    CHECK_CODE(glyph_transcript(0, src, 2, "", 0, &b), GLYPH_E_ARG);
}

/* ---- extracting a program from model output -------------------------------- */
static char xbuf[GLYPH_MAX_SOURCE + 2];
static size_t xlen;

static int extract(const char *text)
{
    return glyph_extract(&vm, text, strlen(text), xbuf, sizeof xbuf, &xlen, &diag);
}

TEST(extract_model_output)
{
    /* prose before the code (Qwen3-0.6B's actual answer to the one-shot primer) */
    CHECK_CODE(extract("The program for a square of side 6 would be:\n\nREPEAT 4 [FD 6 RT 90]\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 4 [FD 6 RT 90]\n") == 0);
    CHECK_EQ(xlen, 22);
    CHECK_CODE(glyph_start(&vm, &res), GLYPH_OK);                   /* it is loaded in vm */
    CHECK(canvas_ch(40, 12) == '*' && canvas_ch(40, 6) == '*' && canvas_ch(46, 6) == '*');
    /* Markdown fence with a language tag, prose after */
    CHECK_CODE(extract("Here is the program:\n```logo\nREPEAT 5 [FD 8 RT 144]\n```\nThis draws a star.\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 5 [FD 8 RT 144]\n") == 0);
    /* several fenced blocks: the one with the most code (Qwen3-1.7B's repair
     * replies quote the faulty line, then give the program) */
    CHECK_CODE(extract("The `BUTTON` line is wrong:\n```plaintext\nFD 1\n```\nCorrected:\n```\nPD\nFD 2\nRT 90\n```\n"),
               GLYPH_OK);
    CHECK(strcmp(xbuf, "PD\nFD 2\nRT 90\n") == 0);
    CHECK_CODE(extract("Before:\n```\nFD 1\n```\nAfter:\n```\nFD 2\n```\nOk.\n"), GLYPH_OK);   /* tie: later */
    CHECK(strcmp(xbuf, "FD 2\n") == 0);
    CHECK_CODE(extract("Here:\n```\nPD\nFD 3\nRT 90\nFD"), GLYPH_E_SYNTAX);    /* open fence: to the end */
    CHECK(strcmp(xbuf, "PD\nFD 3\nRT 90\nFD\n") == 0);
    CHECK_CODE(extract("FD 4\nRT 90\n```\n```\n"), GLYPH_OK);                  /* empty block: all text */
    CHECK(strcmp(xbuf, "FD 4\nRT 90\n") == 0);
    CHECK_CODE(extract("SCREEN 9 3\nThe output:\n```\n+--+\n```\n"), GLYPH_OK);  /* no code in it */
    CHECK(strcmp(xbuf, "SCREEN 9 3\n") == 0);
    /* numbered and bulleted lists */
    CHECK_CODE(extract("Sure! Here you go.\n1. PENDOWN\n2) FD 3\n- RT 90\n* FD 2\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "PENDOWN\nFD 3\nRT 90\nFD 2\n") == 0);
    /* empty think block, CRLF line ends, indentation */
    CHECK_CODE(extract("<think>\r\n\r\n</think>\r\n\r\n   REPEAT 3 [FD 5 RT 120]\r\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 3 [FD 5 RT 120]\n") == 0);
    /* prose that starts with a letter and mentions a Glyph word */
    CHECK_CODE(extract("To draw a square, use REPEAT.\nREPEAT 4 [FD 6 RT 90]\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 4 [FD 6 RT 90]\n") == 0);
    /* labels before the code ("a star: ", "Program: ") */
    CHECK_CODE(extract("a star: REPEAT 5 [FD 8 RT 144]\nProgram:   FD 2\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 5 [FD 8 RT 144]\nFD 2\n") == 0);
    CHECK_CODE(extract("TEXT 1 1 \"Score: 5\"\nFD 1 ; note: up\n"), GLYPH_OK);     /* not labels */
    CHECK(strcmp(xbuf, "TEXT 1 1 \"Score: 5\"\nFD 1 ; note: up\n") == 0);
    CHECK_CODE(extract("TO SQ :n\nFD :n\nEND\nSQ 3\n"), GLYPH_OK);                    /* ":n" is no label */
    CHECK(strcmp(xbuf, "TO SQ :n\nFD :n\nEND\nSQ 3\n") == 0);
    /* Markdown emphasis and inline code (Qwen3-0.6B's replies) */
    CHECK_CODE(extract("The correct answer is:  \n**REPEAT 3 [FD 1 RT 100]**  \n\nThis matches.\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 3 [FD 1 RT 100]\n") == 0);
    CHECK_CODE(extract("**a staircase: REPEAT 5 [FD 10 RT 15]**\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "REPEAT 5 [FD 10 RT 15]\n") == 0);
    CHECK_CODE(extract("Program: `FD 3`\n- `RT 90`\n__FD 1__\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "FD 3\nRT 90\nFD 1\n") == 0);
    CHECK_CODE(extract("The corrected program is: `Glyph is LOGO.`\n"), GLYPH_E_SYNTAX);   /* prose in code */
    CHECK_EQ(xlen, 0);
    CHECK_CODE(extract("`\n**\n* \n1. \n"), GLYPH_E_SYNTAX);                              /* degenerate */
    /* procedures survive intact; comments and strings with prose characters are code */
    CHECK_CODE(extract("TO SQ :n\nREPEAT 4 [FD :n RT 90] ; a square, really!\nEND\nSQ 5\nTEXT 1 1 \"Done, ok?\"\n"), GLYPH_OK);
    CHECK(strcmp(xbuf, "TO SQ :n\nREPEAT 4 [FD :n RT 90] ; a square, really!\nEND\nSQ 5\nTEXT 1 1 \"Done, ok?\"\n") == 0);

    /* a genuine code error is reported, not hidden (the model's real mistake) */
    CHECK_CODE(extract("REPEAT 4 TIMES [FD 6 RT 90]\n"), GLYPH_E_UNKNOWN);
    CHECK_EQ(diag.line, 1);
    CHECK_EQ(diag.col, 10);
    CHECK(strcmp(xbuf, "REPEAT 4 TIMES [FD 6 RT 90]\n") == 0);
    /* ...with its position in the extracted program */
    CHECK_CODE(extract("Here:\nFD 5\nRT 90\nFD [\n"), GLYPH_E_SYNTAX);
    CHECK_EQ(diag.line, 3);
    /* an error at the end of the text is a code error (here: FD missing its input) */
    CHECK_CODE(extract("FD\n"), GLYPH_E_SYNTAX);
    CHECK_EQ(diag.line, 2);
    CHECK(strstr(diag.msg, "not enough inputs") != 0);
    CHECK_CODE(extract("Here you go:\nREPEAT 4 [FD 6 RT 90\n"), GLYPH_E_UNCLOSED);
    CHECK_EQ(diag.line, 1);
    CHECK_EQ(diag.col, 10);
    CHECK(strcmp(xbuf, "REPEAT 4 [FD 6 RT 90\n") == 0);
    /* a line that starts with a Glyph word is code, even when it is wrong */
    CHECK_CODE(extract("RT 90 degrees\n"), GLYPH_E_UNKNOWN);
    CHECK_EQ(diag.line, 1);

    /* nothing usable */
    CHECK_CODE(extract("I cannot draw.\n"), GLYPH_E_SYNTAX);
    CHECK(strstr(diag.msg, "no Glyph program") != 0);
    CHECK_EQ(xlen, 0);
    CHECK_CODE(extract(""), GLYPH_E_SYNTAX);
    CHECK_CODE(extract("```\n```\n# Title\n42\n"), GLYPH_E_SYNTAX);
    CHECK_CODE(extract("Why? Because, well, it's late!\nOk.\n"), GLYPH_E_SYNTAX);

    /* arguments and size */
    xlen = 99;
    CHECK_CODE(glyph_extract(&vm, "FD 1", 4, xbuf, 4, &xlen, &diag), GLYPH_E_SOURCE_SIZE);
    CHECK_EQ(xlen, 0);                                   /* every return sets outlen */
    {   /* exact-size heap buffers, so ASan sees any write past the end */
        char *b5 = malloc(5), *b6 = malloc(6);
        CHECK_CODE(glyph_extract(&vm, "FD 1", 4, b5, 5, &xlen, &diag), GLYPH_E_SOURCE_SIZE);
        CHECK_CODE(glyph_extract(&vm, "FD 1", 4, b6, 6, &xlen, &diag), GLYPH_OK);
        CHECK(strcmp(b6, "FD 1\n") == 0);
        free(b5);
        free(b6);
    }
    CHECK_CODE(glyph_extract(&vm, "FD 1", 4, 0, 10, &xlen, &diag), GLYPH_E_ARG);
    CHECK_CODE(glyph_extract(0, "FD 1", 4, xbuf, sizeof xbuf, &xlen, &diag), GLYPH_E_ARG);
    {
        static char huge[GLYPH_MAX_SOURCE + 2];
        memset(huge, 'a', sizeof huge - 1);
        CHECK_CODE(glyph_extract(&vm, huge, sizeof huge - 1, xbuf, sizeof xbuf, &xlen, &diag), GLYPH_E_SOURCE_SIZE);
    }
    /* bounded: many prose lines are dropped one load each, then the code loads */
    {
        static char many[GLYPH_MAX_SOURCE];
        size_t n = 0;
        int i;
        for (i = 0; i < 500; i++) { memcpy(many + n, "Note line\n", 10); n += 10; }
        memcpy(many + n, "FD 4\n", 5); n += 5;
        CHECK_CODE(glyph_extract(&vm, many, n, xbuf, sizeof xbuf, &xlen, &diag), GLYPH_OK);
        CHECK(strcmp(xbuf, "FD 4\n") == 0);
    }
}

/* ---- /draw with a fake model ------------------------------------------------- */
typedef struct fake_model {
    const char *replies[4];
    int n_gen, n_run, run_status;
    uint32_t max_tokens;                        /* as passed to the last generate */
    char prompts[4][GLYPH_DRAW_PROMPT];
    char ran[256];
    char log[4096];
} fake_model;

static uint64_t fm_generate(void *u, const char *prompt, uint32_t max_tokens, char *out, uint64_t cap)
{
    fake_model *m = u;
    const char *r = m->replies[m->n_gen < 4 ? m->n_gen : 3];
    m->max_tokens = max_tokens;
    size_t n = strlen(r);
    if (m->n_gen < 4) snprintf(m->prompts[m->n_gen], sizeof m->prompts[0], "%s", prompt);
    m->n_gen++;
    if (n >= cap) n = cap - 1;
    memcpy(out, r, n);
    out[n] = 0;
    return n;
}

static int fm_run(void *u, const char *src, uint64_t len)
{
    fake_model *m = u;
    m->n_run++;
    snprintf(m->ran, sizeof m->ran, "%.*s", (int)len, src);
    return m->run_status;
}

static void fm_out(void *u, const char *t)
{
    fake_model *m = u;
    strncat(m->log, t, sizeof m->log - strlen(m->log) - 1);
}

static fake_model fm;
static glyph_vm draw_vm;

static int draw(const char *request, const char *r0, const char *r1, const char *r2)
{
    glyph_draw_ops ops;
    memset(&fm, 0, sizeof fm);
    fm.replies[0] = r0; fm.replies[1] = r1 ? r1 : r0; fm.replies[2] = r2 ? r2 : fm.replies[1];
    fm.replies[3] = fm.replies[2];
    ops.generate = fm_generate; ops.run = fm_run; ops.out = fm_out; ops.user = &fm;
    ops.primer = "Draw {REQUEST}.\n";
    ops.repair = "Fix {REQUEST}:\n{PROGRAM}\nError: {ERROR}\n";
    ops.tag = "draw"; ops.verb = "drawing"; ops.example = "a star"; ops.prefix = "DOTS\n";
    ops.max_tokens = GLYPH_DRAW_MAX_TOKENS;
    return glyph_draw(&ops, &draw_vm, request);
}

TEST(draw_fill_templates)
{
    char b[64];
    CHECK_EQ(glyph_draw_fill(b, sizeof b, "a {REQUEST} b\n\n", "star", 0, 0), 8);
    CHECK(strcmp(b, "a star b") == 0);
    /* values are inserted once, never rescanned; trailing newlines dropped */
    CHECK(glyph_draw_fill(b, sizeof b, "{REQUEST}|{PROGRAM}|{ERROR}|{OTHER}", "{PROGRAM}", "FD 1\n", "e") > 0);
    CHECK(strcmp(b, "{PROGRAM}|FD 1|e|{OTHER}") == 0);
    CHECK_EQ(glyph_draw_fill(b, 8, "{REQUEST}", "12345678", 0, 0), -1);
    CHECK_EQ(glyph_draw_fill(b, 8, "12345678", 0, 0, 0), -1);
    CHECK_EQ(glyph_draw_fill(b, 8, "1234567", 0, 0, 0), 7);
    CHECK_EQ(glyph_draw_fill(b, 8, "{ERROR}x", 0, 0, 0), 1);       /* missing value: empty */
}

TEST(draw_loop)
{
    /* first reply works: one generation, then the extracted program runs */
    CHECK_CODE(draw("  a square ", "Here is the program:\nREPEAT 4 [FD 6 RT 90]\n", 0, 0), GLYPH_OK);
    CHECK_EQ(fm.n_gen, 1);
    CHECK_EQ(fm.n_run, 1);
    CHECK(strcmp(fm.prompts[0], "Draw a square.") == 0);              /* request trimmed */
    CHECK(strcmp(fm.ran, "DOTS\nREPEAT 4 [FD 6 RT 90]\n") == 0);          /* run in dots */
    CHECK(strstr(fm.log, "[draw] drawing it (ESC returns)\n[draw] program:\nREPEAT 4 [FD 6 RT 90]\n[draw] done\n") != 0);
    /* a code error goes back to the model with the diagnostic */
    CHECK_CODE(draw("a square", "REPEAT 4 TIMES [FD 6 RT 90]", "REPEAT 4 [FD 6 RT 90]", 0), GLYPH_OK);
    CHECK_EQ(fm.n_gen, 2);
    CHECK_EQ(fm.n_run, 1);
    CHECK(strcmp(fm.prompts[1], "Fix a square:\nREPEAT 4 TIMES [FD 6 RT 90]\nError: line 1: unknown command TIMES") == 0);
    CHECK(strstr(fm.log, "error in the model's program: line 1: unknown command TIMES") != 0);
    /* at most 1 + GLYPH_DRAW_RETRIES replies; nothing runs */
    CHECK_CODE(draw("a square", "FD [", 0, 0), GLYPH_E_SYNTAX);         /* not enough inputs to FD */
    CHECK_EQ(fm.n_gen, 1 + GLYPH_DRAW_RETRIES);
    CHECK_EQ(fm.n_run, 0);
    CHECK(strstr(fm.log, "no working program") != 0);
    /* no program at all: not retried (greedy decoding would repeat it) */
    CHECK_CODE(draw("a square", "I am sorry, I cannot draw.", 0, 0), GLYPH_E_SYNTAX);
    CHECK_EQ(fm.n_gen, 1);
    CHECK_EQ(fm.n_run, 0);
    CHECK(strstr(fm.log, "no Glyph program found") != 0);
    /* a repair reply with no program stops the loop; the earlier program is
     * not reused (the reply is cut to the buffer, which extraction always fits) */
    {
        static char huge2[GLYPH_DRAW_REPLY * 2];
        memset(huge2, 'x', sizeof huge2 - 1);
        CHECK_CODE(draw("a square", "FD [", huge2, "FD 1"), GLYPH_E_SYNTAX);
        CHECK_EQ(fm.n_gen, 2);
        CHECK_EQ(fm.n_run, 0);
        CHECK(strstr(fm.log, "no Glyph program found") != 0);
    }
    /* the program's own runtime error is reported */
    memset(&fm, 0, sizeof fm);
    {
        glyph_draw_ops ops;
        fm.replies[0] = fm.replies[1] = fm.replies[2] = fm.replies[3] = "FD 1";
        fm.run_status = GLYPH_E_BUDGET;
        ops.generate = fm_generate; ops.run = fm_run; ops.out = fm_out; ops.user = &fm;
        ops.primer = "{REQUEST}"; ops.repair = "{REQUEST}";
        ops.tag = "draw"; ops.verb = "drawing"; ops.example = "a star"; ops.prefix = "DOTS\n";
        ops.max_tokens = GLYPH_DRAW_MAX_TOKENS;
        CHECK_CODE(glyph_draw(&ops, &draw_vm, "x"), GLYPH_E_BUDGET);
        CHECK(strstr(fm.log, "stopped with an error") != 0);
    }
    /* requests: empty, blank, too long */
    CHECK_CODE(draw("", "FD 1", 0, 0), GLYPH_E_ARG);
    CHECK_EQ(fm.n_gen, 0);
    CHECK(strstr(fm.log, "usage: /draw") != 0);
    CHECK_CODE(draw("   ", "FD 1", 0, 0), GLYPH_E_ARG);
    CHECK_CODE(draw(0, "FD 1", 0, 0), GLYPH_E_ARG);
    {
        char longreq[GLYPH_DRAW_MAX_REQUEST + 2];
        memset(longreq, 'a', sizeof longreq - 1);
        longreq[sizeof longreq - 1] = 0;
        CHECK_CODE(draw(longreq, "FD 1", 0, 0), GLYPH_E_ARG);
        CHECK_EQ(fm.n_gen, 0);
        longreq[GLYPH_DRAW_MAX_REQUEST] = 0;
        CHECK_CODE(draw(longreq, "FD 1", 0, 0), GLYPH_OK);
    }
    /* a reply longer than the buffer is cut, not overrun */
    {
        static char huge[GLYPH_DRAW_REPLY * 2];
        memset(huge, ' ', sizeof huge - 1);
        memcpy(huge, "FD 2\n", 5);
        CHECK_CODE(draw("a line", huge, 0, 0), GLYPH_OK);
        CHECK(strcmp(fm.ran, "DOTS\nFD 2\n") == 0);
    }
}

TEST(app_loop)
{
    /* /app: same loop, its own tag, verb, no prefix, a larger token budget */
    glyph_draw_ops ops;
    const char *app = "a counter: SCREEN 20 5\nSET n 0\nPANEL w 0 0 20 5 \"Count\"\n"
                      "LABEL v 2 2 :n\nBUTTON up 2 3 \"+1\" inc\nON inc ADD n 1\n";
    memset(&fm, 0, sizeof fm);
    fm.replies[0] = fm.replies[1] = fm.replies[2] = fm.replies[3] = app;
    ops.generate = fm_generate; ops.run = fm_run; ops.out = fm_out; ops.user = &fm;
    ops.primer = "App: {REQUEST}"; ops.repair = "Fix {REQUEST}: {ERROR}";
    ops.tag = "app"; ops.verb = "running"; ops.example = "a tip calculator"; ops.prefix = "";
    ops.max_tokens = GLYPH_APP_MAX_TOKENS;
    CHECK_CODE(glyph_draw(&ops, &draw_vm, "a counter"), GLYPH_OK);
    CHECK_EQ(fm.max_tokens, GLYPH_APP_MAX_TOKENS);
    CHECK(strncmp(fm.ran, "SCREEN 20 5\n", 12) == 0);              /* label stripped, no prefix */
    CHECK(strstr(fm.log, "[app] asking the model for a Glyph program\n[app] running it (ESC returns)\n") != 0);
    CHECK(strstr(fm.log, "[app] done\n") != 0);
    memset(&fm, 0, sizeof fm);
    CHECK_CODE(glyph_draw(&ops, &draw_vm, ""), GLYPH_E_ARG);
    CHECK(strstr(fm.log, "[app] usage: /app WHAT, e.g. /app a tip calculator\n") != 0);
    /* a reserved word used as a name goes back to the model with the diagnostic */
    memset(&fm, 0, sizeof fm);
    fm.replies[0] = "FIELD a 0 0 5 add\nON add SET x 1\n";
    fm.replies[1] = fm.replies[2] = fm.replies[3] = "FIELD a 0 0 5 sum\nON sum SET x 1\n";
    CHECK_CODE(glyph_draw(&ops, &draw_vm, "an adder"), GLYPH_OK);
    CHECK_EQ(fm.n_gen, 2);
    CHECK(strstr(fm.prompts[1], "line 1: action name ADD is a reserved word; rename the action here "
                                "and in its ON, e.g. ADD1") != 0);
    /* a prefix longer than the limit is refused */
    ops.prefix = "DOTS DOTS DOTS DOTS DOTS\n";
    CHECK_CODE(glyph_draw(&ops, &draw_vm, "x"), GLYPH_E_ARG);
}

/* ---- the build loop with a fake model ---------------------------------------- */
typedef struct fake_chat {
    const char *replies[8], *lines[4];
    int n_chat, n_line, n_run;
    char texts[8][2048];
    char log[4096];
    const char *fail_key;                       /* a key that makes the app fail in use */
} fake_chat;

static uint64_t fc_chat(void *u, const char *text, uint32_t max_tokens, char *out, uint64_t cap)
{
    fake_chat *c = u;
    const char *r = c->replies[c->n_chat < 8 ? c->n_chat : 7];
    size_t n = strlen(r);
    (void)max_tokens;
    if (c->n_chat < 8) snprintf(c->texts[c->n_chat], sizeof c->texts[0], "%s", text);
    c->n_chat++;
    if (n >= cap) n = cap - 1;
    memcpy(out, r, n);
    out[n] = 0;
    return n;
}

static int fc_readline(void *u, char *buf, uint32_t cap)
{
    fake_chat *c = u;
    if (c->n_line >= 4 || !c->lines[c->n_line]) return -1;
    snprintf(buf, cap, "%s", c->lines[c->n_line++]);
    return (int)strlen(buf);
}

static void fc_run(void *u, glyph_vm *v, glyph_diag *err)
{
    fake_chat *c = u;
    glyph_result r;
    c->n_run++;
    glyph_start(v, &r);
    if (c->fail_key && glyph_action(v, c->fail_key, &r) >= GLYPH_E_ARG) *err = r.diag;
}

static void fc_out(void *u, const char *t)
{
    fake_chat *c = u;
    size_t n = strlen(c->log);
    snprintf(c->log + n, sizeof c->log - n, "%s", t);
}

TEST(build_loop)
{
    static glyph_vm loop_vm;
    static fake_chat c;
    glyph_loop_ops ops;
    char prog[256];
    /* the program in a tool call, JSON-decoded */
    CHECK_EQ(glyph_loop_program("<tool_call>\n{\"name\": \"run\", \"arguments\": {\"program\": "
                                "\"FD 1\\nTEXT 0 0 \\\"a\\\\b\\\" \\u2665\"}}\n</tool_call>", prog, sizeof prog), 23);
    CHECK(strcmp(prog, "FD 1\nTEXT 0 0 \"a\\b\" \xE2\x99\xA5") == 0);
    CHECK_EQ(glyph_loop_program("no call here", prog, sizeof prog), -1);
    CHECK_EQ(glyph_loop_program("<tool_call>{\"name\": \"run\"}</tool_call>", prog, sizeof prog), -1);
    CHECK_EQ(glyph_loop_program("<tool_call>{\"program\": \"FD 1", prog, sizeof prog), -1);      /* cut off */
    CHECK_EQ(glyph_loop_program("<tool_call>{\"program\": \"\\q\"}", prog, sizeof prog), -1);   /* bad escape */
    CHECK_EQ(glyph_loop_program("<tool_call>{\"program\": \"FD 1 RT 90\"}", prog, 6), -1);      /* too long */
    CHECK_EQ(glyph_loop_program("<tool_call>{\"program\" : \"FD 2\"}", prog, sizeof prog), 4);   /* no close tag */

    /* error -> fixed -> works; then the user's next request carries the ok */
    memset(&c, 0, sizeof c);
    c.replies[0] = "<tool_call>{\"name\": \"run\", \"arguments\": {\"program\": \"LABEL r 0 0 :n\"}}</tool_call>";
    c.replies[1] = "<tool_call>{\"name\": \"run\", \"arguments\": {\"program\": "
                   "\"SCREEN 10 2 SET n 7 LABEL r 0 0 :n\"}}</tool_call>";
    c.replies[2] = "Sure, done.";
    c.lines[0] = "a number";
    c.lines[1] = "";
    c.lines[2] = "bigger";
    ops.chat = fc_chat; ops.readline = fc_readline; ops.run = fc_run; ops.out = fc_out;
    ops.user = &c; ops.instructions = "RULES\n";
    glyph_loop(&ops, &loop_vm);
    CHECK_EQ(c.n_chat, 3);
    CHECK_EQ(c.n_run, 1);
    CHECK(strcmp(c.texts[0], "RULES\n\nUser: a number") == 0);
    CHECK(strcmp(c.texts[1], "<tool_response>\nerror: line 1: variable N is never SET; add SET N 0 at the top"
                             "\n</tool_response>") == 0);
    CHECK(strcmp(c.texts[2], "<tool_response>\nok\nscreen:\n7\n\n</tool_response>\n\nUser: bigger") == 0);
    CHECK(strstr(c.log, "[build] error: line 1: variable N is never SET") != 0);
    CHECK(strstr(c.log, "[build] running it (ESC returns)\n") != 0);

    /* the same program twice stops; an error in use goes back to the model */
    memset(&c, 0, sizeof c);
    c.replies[0] = "<tool_call>{\"program\": \"FD\"}</tool_call>";
    c.replies[1] = c.replies[0];
    c.lines[0] = "x";
    ops.user = &c;
    glyph_loop(&ops, &loop_vm);
    CHECK_EQ(c.n_chat, 2);
    CHECK(strstr(c.log, "the same program again") != 0);
    memset(&c, 0, sizeof c);
    c.replies[0] = "<tool_call>{\"program\": \"SET n 0 BUTTON b 0 0 \\\"x\\\" go ON go SET n 1 / 0\"}</tool_call>";
    c.replies[1] = "Sorry.";
    c.lines[0] = "x";
    c.fail_key = "GO";
    ops.user = &c;
    glyph_loop(&ops, &loop_vm);
    CHECK_EQ(c.n_chat, 2);
    CHECK(strncmp(c.texts[1], "<tool_response>\nerror while in use: line 1: ", 44) == 0);
    /* at most GLYPH_LOOP_MAX_CALLS runs per request */
    memset(&c, 0, sizeof c);
    c.replies[0] = "<tool_call>{\"program\": \"FD [\"}</tool_call>";
    c.replies[1] = "<tool_call>{\"program\": \"FD [ \"}</tool_call>";
    c.replies[2] = "<tool_call>{\"program\": \"FD [  \"}</tool_call>";
    c.replies[3] = "<tool_call>{\"program\": \"FD [   \"}</tool_call>";
    c.replies[4] = "<tool_call>{\"program\": \"FD [    \"}</tool_call>";
    c.lines[0] = "x";
    ops.user = &c;
    glyph_loop(&ops, &loop_vm);
    CHECK_EQ(c.n_chat, GLYPH_LOOP_MAX_CALLS + 1);
    CHECK(strstr(c.log, "stopped after 4 tries") != 0);
}

int main(void)
{
    printf("sizeof(glyph_vm) = %zu bytes\n", glyph_vm_size());
    glyph_init(&vm);
    RUN(lex_case_and_comments);
    RUN(lex_numbers);
    RUN(lex_strings_and_names);
    RUN(lex_bad_characters_and_positions);
    RUN(parse_structure_errors);
    RUN(parse_link_errors);
    RUN(parse_redefinitions);
    RUN(turtle_home_and_moves);
    RUN(turtle_headings);
    RUN(turtle_pen);
    RUN(turtle_diagonal_fixed_point);
    RUN(turtle_clearscreen_and_color);
    RUN(turtle_clamp);
    RUN(repeat_forms);
    RUN(procedures);
    RUN(procedure_depth);
    RUN(drawing_text_line);
    RUN(drawing_rect_box_clear);
    RUN(drawing_line_joins);
    RUN(turtle_dots);
    RUN(number_reporters);
    RUN(layout_components);
    RUN(layout_title_truncation_and_clipping);
    RUN(layout_errors);
    RUN(state_set_add);
    RUN(state_change_tracking);
    RUN(state_limits);
    RUN(focus_and_buttons);
    RUN(fields);
    RUN(field_hint_and_optional_action);
    RUN(field_holding_number);
    RUN(clicks_and_disable);
    RUN(focus_none);
    RUN(dispatch_semantics);
    RUN(dispatch_handler_error_keeps_session);
    RUN(dispatch_start_error_faults);
    RUN(dispatch_determinism);
    RUN(malformed_inputs);
    RUN(limit_source_tokens_code);
    RUN(limit_nesting);
    RUN(limit_tables);
    RUN(budget);
    RUN(budget_accounting);
    RUN(tc_minus_rule);
    RUN(tc_procedures_and_output);
    RUN(tc_recursion_values);
    RUN(tc_arrays);
    RUN(tc_budget_ceiling);
    RUN(runner_loop);
    RUN(transcript_script_errors);
    RUN(extract_model_output);
    RUN(draw_fill_templates);
    RUN(draw_loop);
    RUN(app_loop);
    RUN(build_loop);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
