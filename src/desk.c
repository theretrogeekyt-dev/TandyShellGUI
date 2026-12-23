/* desk.c - TandyShellGUI prototype: a desktop, a pointer and one window.
 *
 * Runs on any Tandy 1000 with Tandy graphics, in 640x200 with 4 colors.
 * Build for the 8086 (wcc -0), small model.
 *
 * DESK      start the desktop (hold Shift while it loads to skip it)
 * DESK /S   the same, for the SHELL= line of CONFIG.SYS
 * DESK /B   time the drawing code and print the results
 * DESK /F   start even if the machine does not identify as a Tandy 1000
 */
#include <bios.h>
#include <dos.h>
#include <i86.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION "0.1"

/* ---- screen ---------------------------------------------------------- */

#define SCR_W 640
#define SCR_H 200
#define MODE_TANDY4 0x0A

enum { BLACK, BLUE, CYAN, WHITE };
static const unsigned char palette[4] = { 0, 1, 3, 15 };
static const unsigned pattern[4] = { 0x0000, 0x00FF, 0xFF00, 0xFFFF };

extern void __cdecl v_fill(unsigned ofs, unsigned lmask, unsigned mid,
                           unsigned rmask, unsigned rows, unsigned pat);
extern void __cdecl v_xor(unsigned ofs, unsigned lmask, unsigned mid,
                          unsigned rmask, unsigned rows);
extern void __cdecl v_glyph(unsigned ofs, unsigned fontofs, unsigned fontseg,
                            unsigned rows, unsigned bg, unsigned fgxorbg);
extern void __cdecl v_blit(unsigned ofs, const unsigned *src, unsigned words,
                           unsigned rows, unsigned srcskip);
extern void __cdecl v_ptr_draw(unsigned ofs, unsigned cols, unsigned rows,
                               const unsigned char *shape, unsigned *save);
extern void __cdecl v_ptr_restore(unsigned ofs, unsigned cols, unsigned rows,
                                  const unsigned *save);
extern void __cdecl v_retrace(void);

/* x1 and y1 are one past the last pixel */
typedef struct { int x0, y0, x1, y1; } Rect;

/* All painting is limited to this area. Its x values are multiples of 8. */
static const Rect whole = { 0, 0, SCR_W, SCR_H };
static Rect clip = { 0, 0, SCR_W, SCR_H };
static unsigned line_ofs[SCR_H];

static void set_clip(const Rect *r)
{
    clip.x0 = r->x0 & ~7;
    clip.x1 = (r->x1 + 7) & ~7;
    clip.y0 = r->y0;
    clip.y1 = r->y1;
    if (clip.x0 < 0) clip.x0 = 0;
    if (clip.y0 < 0) clip.y0 = 0;
    if (clip.x1 > SCR_W) clip.x1 = SCR_W;
    if (clip.y1 > SCR_H) clip.y1 = SCR_H;
}

/* color < 0 inverts the area instead of filling it */
static void area(int x0, int y0, int x1, int y1, int color)
{
    unsigned l, r, mid, ofs;
    int w0, w1;

    if (x0 < clip.x0) x0 = clip.x0;
    if (y0 < clip.y0) y0 = clip.y0;
    if (x1 > clip.x1) x1 = clip.x1;
    if (y1 > clip.y1) y1 = clip.y1;
    if (x0 >= x1 || y0 >= y1) return;

    w0 = x0 >> 3;
    w1 = x1 >> 3;
    l = (x0 & 7) ? 0xFF >> (x0 & 7) : 0;
    r = (x1 & 7) ? (0xFF00 >> (x1 & 7)) & 0xFF : 0;
    if (w0 == w1) {                     /* starts and ends in one word */
        l = l ? l & r : r;
        r = 0;
        mid = 0;
    } else {
        mid = w1 - w0 - (l ? 1 : 0);
    }
    l |= l << 8;
    r |= r << 8;
    ofs = line_ofs[y0] + (w0 << 1);
    if (color < 0)
        v_xor(ofs, l, mid, r, y1 - y0);
    else
        v_fill(ofs, l, mid, r, y1 - y0, pattern[color]);
}

static void frame(int x0, int y0, int x1, int y1, int color)
{
    area(x0, y0, x1, y0 + 1, color);
    area(x0, y1 - 1, x1, y1, color);
    area(x0, y0 + 1, x0 + 1, y1 - 1, color);
    area(x1 - 1, y0 + 1, x1, y1 - 1, color);
}

/* x must be a multiple of 8. Uses the 8x8 font in the machine's ROM. */
static void text(int x, int y, const char *s, int fg, int bg)
{
    int skip = clip.y0 - y, rows;
    unsigned ofs, bgp = pattern[bg], fx = pattern[fg] ^ pattern[bg];

    if (skip < 0) skip = 0;
    rows = (clip.y1 < y + 8 ? clip.y1 : y + 8) - y - skip;
    if (rows <= 0) return;
    ofs = line_ofs[y + skip] + ((x >> 3) << 1);
    for (; *s; s++, x += 8, ofs += 2)
        if (x >= clip.x0 && x < clip.x1)
            v_glyph(ofs, 0xFA6E + ((*s & 0x7F) << 3) + skip, 0xF000, rows,
                    bgp, fx);
}

static unsigned char video_mode(void)
{
    union REGS r;
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    return r.h.al & 0x7F;
}

static void set_mode(unsigned char mode)
{
    union REGS r;
    r.h.ah = 0;
    r.h.al = mode;
    int86(0x10, &r, &r);
}

static void init_screen(void)
{
    union REGS r;
    int i;

    for (i = 0; i < SCR_H; i++)
        line_ofs[i] = ((i & 3) << 13) + (i >> 2) * 160;
    for (i = 0; i < 4; i++) {
        r.x.ax = 0x1000;
        r.h.bl = i;
        r.h.bh = palette[i];
        int86(0x10, &r, &r);
    }
}

/* ---- pointer --------------------------------------------------------- */

#define PTR_H 14

static const char *const ptr_art[PTR_H] = {
    "#",
    "##",
    "#.#",
    "#..#",
    "#...#",
    "#....#",
    "#.....#",
    "#......#",
    "#.......#",
    "#....#####",
    "#..#..#",
    "#.# #..#",
    "##  #..#",
    "     ##",
};

static unsigned char ptr_shape[8][PTR_H][6];
static unsigned ptr_save[PTR_H * 3];
static unsigned ptr_ofs, ptr_cols, ptr_rows;
static int ptr_x = SCR_W / 2, ptr_y = 150, ptr_shown;

static void init_pointer(void)
{
    int s, y, x, bit;
    const char *p;

    for (s = 0; s < 8; s++)
        for (y = 0; y < PTR_H; y++) {
            for (x = 0; x < 6; x += 2) ptr_shape[s][y][x] = 0xFF;
            for (p = ptr_art[y], x = s; *p; p++, x++) {
                if (*p == ' ') continue;
                bit = 0x80 >> (x & 7);
                ptr_shape[s][y][(x >> 3) * 2] &= ~bit;
                if (*p == '.') ptr_shape[s][y][(x >> 3) * 2 + 1] |= bit;
            }
        }
}

static void show_pointer(void)
{
    int col = ptr_x >> 3;

    if (ptr_shown) return;
    ptr_ofs = line_ofs[ptr_y] + (col << 1);
    ptr_cols = 80 - col < 3 ? 80 - col : 3;
    ptr_rows = SCR_H - ptr_y < PTR_H ? SCR_H - ptr_y : PTR_H;
    v_ptr_draw(ptr_ofs, ptr_cols, ptr_rows, ptr_shape[ptr_x & 7][0], ptr_save);
    ptr_shown = 1;
}

static void hide_pointer(void)
{
    if (!ptr_shown) return;
    v_ptr_restore(ptr_ofs, ptr_cols, ptr_rows, ptr_save);
    ptr_shown = 0;
}

/* ---- mouse ----------------------------------------------------------- */

static int have_mouse;

static void init_mouse(void)
{
    union REGS r;
    unsigned char __far *handler = (unsigned char __far *)_dos_getvect(0x33);

    if (!handler || *handler == 0xCF) return;       /* no driver, or IRET */
    r.x.ax = 0;
    int86(0x33, &r, &r);
    have_mouse = r.x.ax == 0xFFFF;
}

/* The driver only reports movement. The position is kept here because mouse
 * drivers do not know the size of the Tandy 4-color screen. */
static int read_mouse(int *x, int *y)
{
    static int rest;
    union REGS r;
    int dy, down;

    r.x.ax = 0x0B;
    int86(0x33, &r, &r);
    *x += (int)r.x.cx;
    dy = (int)r.x.dx + rest;            /* pixels are about twice as tall */
    *y += dy / 2;
    rest = dy % 2;

    if (*x < 0) *x = 0;
    if (*x > SCR_W - 1) *x = SCR_W - 1;
    if (*y < 0) *y = 0;
    if (*y > SCR_H - 1) *y = SCR_H - 1;

    r.x.ax = 3;
    int86(0x33, &r, &r);
    down = r.x.bx & 1;
    r.x.ax = 5;                         /* clicks since the last call, so a */
    r.x.bx = 0;                         /* quick one is not missed */
    int86(0x33, &r, &r);
    return down || r.x.bx;
}

/* ---- desktop --------------------------------------------------------- */

#define BAR_Y   184
#define TITLE_H 13
#define WIN_W   352
#define WIN_H   112
#define ICON_X  24
#define ICON_Y  12
#define ICON_W  32
#define ICON_H  18

static const char *const icon_art[ICON_H] = {
    "  ############################  ",
    "  #..........................#  ",
    "  #.########################.#  ",
    "  #.#bbbbbbbbbbbbbbbbbbbbbb#.#  ",
    "  #.#b....bbbbbbbbbbbbbbbbb#.#  ",
    "  #.#bbbbbbbbbbbbbbbbbbbbbb#.#  ",
    "  #.#b.........bbbbbbbbbbbb#.#  ",
    "  #.#bbbbbbbbbbbbbbbbbbbbbb#.#  ",
    "  #.#b......bbbbbbbbbbbbbbb#.#  ",
    "  #.#bbbbbbbbbbbbbbbbbbbbbb#.#  ",
    "  #.########################.#  ",
    "  #..........................#  ",
    "  ############################  ",
    "################################",
    "#..............................#",
    "#.bb.............##########....#",
    "#..............................#",
    "################################",
};
static unsigned icon_bits[ICON_H][ICON_W / 8];

static const Rect icon_box  = { 16, 8, 80, 44 };
static const Rect exit_box  = { 8, 186, 112, 199 };
static const Rect clock_box = { 576, 188, 632, 196 };

enum { HIT_NONE, HIT_TITLE, HIT_CLOSE, HIT_ICON, HIT_EXIT };

static Rect win = { 144, 32, 144 + WIN_W, 32 + WIN_H };
static int win_open = 1;
static int pressed = HIT_NONE;      /* button currently drawn pushed in */
static unsigned mem_total, mem_used, mem_free;
static char clock_text[8];

static int inside(const Rect *r, int x, int y)
{
    return x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1;
}

static void init_icon(void)
{
    int x, y;
    unsigned bit, w;

    for (y = 0; y < ICON_H; y++)
        for (x = 0; x < ICON_W; x++) {
            bit = 0x80 >> (x & 7);
            switch (icon_art[y][x]) {
            case '#': w = 0; break;
            case 'b': w = bit; break;
            case '.': w = bit | bit << 8; break;
            default:  w = bit << 8; break;          /* desktop color */
            }
            icon_bits[y][x >> 3] |= w;
        }
}

static void draw_icon(void)
{
    int y0 = ICON_Y, y1 = ICON_Y + ICON_H, x0 = ICON_X, x1 = ICON_X + ICON_W;

    if (y0 < clip.y0) y0 = clip.y0;
    if (y1 > clip.y1) y1 = clip.y1;
    if (x0 < clip.x0) x0 = clip.x0;
    if (x1 > clip.x1) x1 = clip.x1;
    if (x0 < x1 && y0 < y1)
        v_blit(line_ofs[y0] + ((x0 >> 3) << 1),
               &icon_bits[y0 - ICON_Y][(x0 - ICON_X) >> 3],
               (x1 - x0) >> 3, y1 - y0,
               ((ICON_W - (x1 - x0)) >> 3) << 1);
    text(16, 34, " System ", pressed == HIT_ICON ? WHITE : BLACK,
         pressed == HIT_ICON ? BLUE : CYAN);
}

static void draw_bar(void)
{
    int down = pressed == HIT_EXIT;

    if (clip.y1 <= BAR_Y) return;
    area(0, BAR_Y, SCR_W, BAR_Y + 1, BLACK);
    area(0, BAR_Y + 1, SCR_W, SCR_H, WHITE);
    frame(exit_box.x0, exit_box.y0, exit_box.x1, exit_box.y1, BLACK);
    if (down)
        area(exit_box.x0 + 1, exit_box.y0 + 1, exit_box.x1 - 1,
             exit_box.y1 - 1, BLUE);
    text(16, 189, "Exit to DOS", down ? WHITE : BLACK, down ? BLUE : WHITE);
    text(clock_box.x0, clock_box.y0, clock_text, BLACK, WHITE);
}

static void draw_window(void)
{
    char buf[44];
    int x = win.x0 + 16, y = win.y0 + TITLE_H + 8;
    int cx = win.x1 - 24, down = pressed == HIT_CLOSE;

    if (!win_open) return;
    if (win.x0 >= clip.x1 || win.x1 <= clip.x0 ||
        win.y0 >= clip.y1 || win.y1 <= clip.y0) return;

    frame(win.x0, win.y0, win.x1, win.y1, BLACK);
    area(win.x0 + 1, win.y0 + 1, win.x1 - 1, win.y0 + TITLE_H, BLUE);
    area(win.x0 + 1, win.y0 + TITLE_H, win.x1 - 1, win.y0 + TITLE_H + 1, BLACK);
    area(win.x0 + 1, win.y0 + TITLE_H + 1, win.x1 - 1, win.y1 - 1, WHITE);
    text(win.x0 + 8, win.y0 + 3, "System", WHITE, BLUE);
    area(cx - 4, win.y0 + 2, cx + 12, win.y0 + TITLE_H - 1,
         down ? BLACK : WHITE);
    text(cx, win.y0 + 3, "x", down ? WHITE : BLACK, down ? BLACK : WHITE);

    text(x, y, "TandyShellGUI " VERSION " prototype", BLUE, WHITE);
    sprintf(buf, "Memory in this machine  %4u KB", mem_total);
    text(x, y += 14, buf, BLACK, WHITE);
    sprintf(buf, "Used by the desktop     %4u KB", mem_used);
    text(x, y += 10, buf, BLACK, WHITE);
    sprintf(buf, "Free for programs       %4u KB", mem_free);
    text(x, y += 10, buf, BLACK, WHITE);
    text(x, y += 14, have_mouse ? "Drag the title bar to move the window."
                                : "No mouse found. Use the keys below.",
         BLACK, WHITE);
    text(x, y += 10, "Arrows move   Esc closes   Enter opens", BLACK, WHITE);
    text(x, y += 10, "F10 exits to DOS", BLACK, WHITE);
}

/* Repaint everything inside r, from back to front. */
static void paint(const Rect *r)
{
    hide_pointer();
    set_clip(r);
    area(0, 0, SCR_W, BAR_Y, CYAN);
    draw_icon();
    draw_bar();
    draw_window();
    set_clip(&whole);
}

static void set_pressed(int hit)
{
    Rect r;
    int old = pressed, i;

    if (hit == old) return;
    pressed = hit;
    for (i = 0; i < 2; i++, old = hit) {
        if (old == HIT_ICON) paint(&icon_box);
        else if (old == HIT_EXIT) paint(&exit_box);
        else if (old == HIT_CLOSE && win_open) {
            r.x0 = win.x1 - 32;
            r.x1 = win.x1;
            r.y0 = win.y0;
            r.y1 = win.y0 + TITLE_H;
            paint(&r);
        }
    }
}

static void open_window(int open)
{
    if (win_open == open) return;
    win_open = open;
    paint(&win);
}

/* Keep the window on the desktop. x stays on a multiple of 8, so text and
 * fills never need shifting. */
static void clamp_window(int *x, int *y)
{
    *x = (*x + 4) & ~7;
    if (*x < 0) *x = 0;
    if (*x > SCR_W - WIN_W) *x = SCR_W - WIN_W;
    if (*y < 0) *y = 0;
    if (*y > BAR_Y - WIN_H) *y = BAR_Y - WIN_H;
}

static void move_window(int x, int y)
{
    Rect old = win, r;

    clamp_window(&x, &y);
    if (!win_open || (x == win.x0 && y == win.y0)) return;
    win.x0 = x;
    win.y0 = y;
    win.x1 = x + WIN_W;
    win.y1 = y + WIN_H;

    if (x >= old.x1 || win.x1 <= old.x0 || y >= old.y1 || win.y1 <= old.y0) {
        paint(&old);
    } else {
        /* Only the strips that the window no longer covers. */
        r = old;
        if (y > old.y0) { r.y1 = y; paint(&r); }
        else if (y < old.y0) { r.y0 = win.y1; paint(&r); }
        r = old;
        if (x > old.x0) { r.x1 = x; paint(&r); }
        else if (x < old.x0) { r.x0 = win.x1; paint(&r); }
    }
    paint(&win);
}

static int hit_test(int x, int y)
{
    if (win_open && inside(&win, x, y)) {
        if (y >= win.y0 + TITLE_H) return HIT_NONE;
        return x >= win.x1 - 28 && x < win.x1 - 12 ? HIT_CLOSE : HIT_TITLE;
    }
    if (inside(&icon_box, x, y)) return HIT_ICON;
    if (inside(&exit_box, x, y)) return HIT_EXIT;
    return HIT_NONE;
}

/* Reads the BIOS tick count, so the main loop makes no DOS calls. */
static unsigned long ticks(void)
{
    volatile unsigned long __far *t = MK_FP(0x40, 0x6C);
    unsigned long a, b;

    do { a = *t; b = *t; } while (a != b);
    return a;
}

static void update_clock(void)
{
    static unsigned last = 0xFFFF;
    unsigned now = (unsigned)(ticks() * 5 / 5461);      /* minutes */

    if (now == last) return;
    last = now;
    sprintf(clock_text, "%2u:%02u", now / 60 % 24, now % 60);
    paint(&clock_box);
}

static void run(void)
{
    int quit = 0, down = 0, was_down, target = HIT_NONE;
    int nx, ny, dx = 0, dy = 0, ox = 0, oy = 0, x, y;
    unsigned key;

    while (!quit) {
        update_clock();

        if (have_mouse) {
            nx = ptr_x;
            ny = ptr_y;
            was_down = down;
            down = read_mouse(&nx, &ny);

            if (nx != ptr_x || ny != ptr_y) {
                x = nx - dx;
                y = ny - dy;
                clamp_window(&x, &y);
                v_retrace();
                hide_pointer();
                if (target == HIT_TITLE && (x != ox || y != oy)) {
                    frame(ox, oy, ox + WIN_W, oy + WIN_H, -1);
                    frame(x, y, x + WIN_W, y + WIN_H, -1);
                    ox = x;
                    oy = y;
                }
                ptr_x = nx;
                ptr_y = ny;
                if (target > HIT_TITLE)
                    set_pressed(hit_test(nx, ny) == target ? target : HIT_NONE);
            }

            if (down && !was_down) {
                target = hit_test(ptr_x, ptr_y);
                if (target == HIT_TITLE) {
                    dx = ptr_x - win.x0;
                    dy = ptr_y - win.y0;
                    ox = win.x0;
                    oy = win.y0;
                    hide_pointer();
                    frame(ox, oy, ox + WIN_W, oy + WIN_H, -1);
                } else {
                    set_pressed(target);
                }
            } else if (!down && was_down) {
                int hit = target;
                target = HIT_NONE;
                if (hit == HIT_TITLE) {
                    hide_pointer();
                    frame(ox, oy, ox + WIN_W, oy + WIN_H, -1);
                    move_window(ox, oy);
                } else if (hit != HIT_NONE && pressed == hit) {
                    set_pressed(HIT_NONE);
                    if (hit == HIT_CLOSE) open_window(0);
                    else if (hit == HIT_ICON) open_window(1);
                    else quit = 1;
                }
            }
            show_pointer();
        }

        if (!_bios_keybrd(_KEYBRD_READY)) continue;
        key = _bios_keybrd(_KEYBRD_READ);
        if (target != HIT_NONE) continue;       /* a button is held down */
        switch (key >> 8) {
        case 0x48: move_window(win.x0, win.y0 - 4); break;
        case 0x50: move_window(win.x0, win.y0 + 4); break;
        case 0x4B: move_window(win.x0 - 8, win.y0); break;
        case 0x4D: move_window(win.x0 + 8, win.y0); break;
        case 0x01: open_window(0); break;               /* Esc */
        case 0x1C: open_window(1); break;               /* Enter */
        case 0x44: quit = 1; break;                     /* F10 */
        }
    }
    hide_pointer();
}

/* ---- startup --------------------------------------------------------- */

static int is_tandy(void)
{
    /* The check Tandy documents: PC model byte FFh, and 21h at FC00:0. */
    return *(unsigned char __far *)MK_FP(0xF000, 0xFFFE) == 0xFF &&
           *(unsigned char __far *)MK_FP(0xF000, 0xC000) == 0x21;
}

static void measure_memory(void)
{
    union REGS r;

    int86(0x12, &r, &r);
    mem_total = (r.x.ax + 127) / 128 * 128;     /* the BIOS hides 16 KB */
    mem_used = (*(unsigned __far *)MK_FP(_psp - 1, 3) + 63) >> 6;
}

/* The mode shows the top 32 KB of memory, but the BIOS sets aside only 16 KB.
 * Check that DOS has nothing in the rest. The desktop loads nothing while it
 * is on screen, so the memory does not have to stay allocated.
 * Returns 0 if something is there. */
static int screen_memory_free(void)
{
    union REGS r;
    struct SREGS sr;
    unsigned start, size, end;

    int86(0x12, &r, &r);
    end = r.x.ax << 6;
    r.h.ah = 0x48;
    r.x.bx = 0xFFFF;                    /* fails, and returns the most free */
    intdos(&r, &r);
    size = r.x.bx;
    mem_free = size >> 6;
    if (mem_total * 64UL - end >= 0x800) return 1;

    r.h.ah = 0x48;
    r.x.bx = size;
    intdos(&r, &r);
    if (r.x.cflag) return 0;
    start = r.x.ax;
    segread(&sr);
    sr.es = start;
    r.h.ah = 0x49;
    intdosx(&r, &r, &sr);
    return start <= (unsigned)(mem_total * 64UL - 0x800) &&
           start + size + 1 >= end;
}

static unsigned long bench_time(int what, int count)
{
    unsigned long t = ticks(), start;
    int i;

    while ((start = ticks()) == t) ;
    for (i = 0; i < count; i++)
        switch (what) {
        case 0: paint(&whole); break;
        case 1: paint(&win); break;
        case 2: move_window(win.x0 + (i & 1 ? -8 : 8), win.y0); break;
        case 3: hide_pointer();
                ptr_x = 100 + i % 300;
                show_pointer();
                break;
        }
    return (ticks() - start) * 550 / count;     /* tenths of a millisecond */
}

enum { START_OK, START_SKIPPED, START_FAILED };

/* Check the machine and put the desktop on the screen. */
static int start_desktop(int force)
{
    unsigned char old_mode;

    if (*(unsigned char __far *)MK_FP(0x40, 0x17) & 3) {
        puts("Shift is held down, so the desktop was skipped.");
        return START_SKIPPED;
    }
    if (!force && !is_tandy()) {
        puts("The desktop needs a Tandy 1000 with Tandy graphics.\n"
             "In DOSBox, set machine=tandy.");
        return START_FAILED;
    }
    measure_memory();
    if (!screen_memory_free()) {
        puts("Another program is using the memory that the Tandy 640x200\n"
             "screen needs.");
        return START_FAILED;
    }
    init_mouse();

    old_mode = video_mode();
    set_mode(MODE_TANDY4);
    if (video_mode() != MODE_TANDY4) {
        set_mode(old_mode);
        puts("This machine cannot show the Tandy 640x200 4-color screen.");
        return START_FAILED;
    }
    init_screen();
    init_pointer();
    init_icon();
    paint(&whole);
    return START_OK;
}

static void bench(void)
{
    static const char *const name[4] = {
        "Whole screen", "Window", "Move window 8 pixels", "Pointer step"
    };
    unsigned long t[4];
    int i;

    for (i = 0; i < 4; i++) t[i] = bench_time(i, i == 3 ? 500 : 20);
    set_mode(3);
    for (i = 0; i < 4; i++)
        printf("%-22s %5lu.%lu ms\n", name[i], t[i] / 10, t[i] % 10);
    printf("%-22s %5u KB\n", "Memory used", mem_used);
}

/* DOS started the desktop in place of COMMAND.COM, so there is nothing to
 * return to. "Exit to DOS" runs COMMAND.COM, and EXIT comes back here. */
static void shell_loop(int force)
{
    putenv("COMSPEC=C:\\COMMAND.COM");
    putenv("PATH=C:\\;C:\\DOS;C:\\DESK");
    putenv("PROMPT=$P$G");
    for (;;) {
        if (start_desktop(force) == START_OK) {
            run();
            set_mode(3);
        }
        puts("Type EXIT to go to the desktop.");
        if (spawnl(P_WAIT, "C:\\COMMAND.COM", "C:\\COMMAND.COM", NULL) == -1) {
            puts("Cannot start C:\\COMMAND.COM. Press a key to try again.");
            _bios_keybrd(_KEYBRD_READ);
        }
    }
}

int main(int argc, char **argv)
{
    int i, timing = 0, force = 0, shell = 0;

    for (i = 1; i < argc; i++) {
        if (!stricmp(argv[i], "/B")) timing = 1;
        else if (!stricmp(argv[i], "/F")) force = 1;
        else if (!stricmp(argv[i], "/S")) shell = 1;
    }
    if (shell) shell_loop(force);

    i = start_desktop(force);
    if (i != START_OK) return i == START_FAILED;
    if (timing) {
        bench();
    } else {
        run();
        set_mode(3);
    }
    return 0;
}
