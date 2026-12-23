/* desk.c - TandyShellGUI prototype: a desktop with a top bar, a dock
 * and windows.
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
#include <direct.h>
#include <dos.h>
#include <fcntl.h>
#include <i86.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "icons.h"

#define VERSION "0.3"

/* ---- screen ---------------------------------------------------------- */

#define SCR_W 640
#define SCR_H 200
#define MODE_TANDY4 0x0A

/* DESK is the desktop color, which the user can change. */
enum { BLACK, DESK, GRAY, WHITE };
static const unsigned char palette[4] = { 0, 3, 7, 15 };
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

/* Small drawn marks, 16 x 8: the left half's rows, then the right half's. */
static const unsigned char mark_close[16] = {
    0x00, 0x18, 0x06, 0x01, 0x06, 0x18, 0x00, 0x00,
    0x00, 0x18, 0x60, 0x80, 0x60, 0x18, 0x00, 0x00
};
static const unsigned char mark_radio[2][16] = {
    { 0x0F, 0x30, 0x60, 0x60, 0x30, 0x0F, 0x00, 0x00,
      0xC0, 0x30, 0x18, 0x18, 0x30, 0xC0, 0x00, 0x00 },
    { 0x0F, 0x30, 0x67, 0x67, 0x30, 0x0F, 0x00, 0x00,
      0xC0, 0x30, 0x98, 0x98, 0x30, 0xC0, 0x00, 0x00 }
};
static const unsigned char mark_check[2][16] = {
    { 0x7F, 0x60, 0x60, 0x60, 0x60, 0x60, 0x7F, 0x00,
      0xFE, 0x06, 0x06, 0x06, 0x06, 0x06, 0xFE, 0x00 },
    { 0x7F, 0x60, 0x60, 0x6C, 0x63, 0x60, 0x7F, 0x00,
      0xFE, 0x06, 0x36, 0xC6, 0x06, 0x06, 0xFE, 0x00 }
};

/* Like text, x must be a multiple of 8. */
static void draw_mark(int x, int y, const unsigned char *mark, int fg, int bg)
{
    const unsigned char __far *p = mark;
    int i, y0 = y < clip.y0 ? clip.y0 : y;
    int rows = (clip.y1 < y + 8 ? clip.y1 : y + 8) - y0;

    if (rows <= 0) return;
    for (i = 0; i < 2; i++, x += 8, p += 8)
        if (x >= clip.x0 && x < clip.x1)
            v_glyph(line_ofs[y0] + ((x >> 3) << 1), FP_OFF(p) + y0 - y,
                    FP_SEG(p), rows, pattern[bg], pattern[fg] ^ pattern[bg]);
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

static void set_palette(int color, unsigned char value)
{
    union REGS r;
    r.x.ax = 0x1000;
    r.h.bl = color;
    r.h.bh = value;
    int86(0x10, &r, &r);
}

static void init_screen(void)
{
    int i;

    for (i = 0; i < SCR_H; i++)
        line_ofs[i] = ((i & 3) << 13) + (i >> 2) * 160;
    for (i = 0; i < 4; i++) set_palette(i, palette[i]);
}

/* ---- pointer --------------------------------------------------------- */

/* The Windows arrow, 12 x 19 there. Lines here are twice as tall as pixels
 * are wide, so it takes half as many. */
#define PTR_H 10

static const char *const ptr_art[PTR_H] = {
    "##",
    "#.##",
    "#...##",
    "#.....##",
    "#.......##",
    "#......#####",
    "#..##..#",
    "##   #..#",
    "      #..#",
    "       ##",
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

#define BAR_H   12              /* top bar */
#define DOCK_X  160
#define DOCK_Y  173
#define DOCK_W  320
#define TITLE_H 13
#define TIP_Y   160             /* name shown above a dock icon */

/* A window's draw, click and key routines get positions inside the window,
 * counted from its left edge and from the bottom of its title. */
typedef struct {
    int x, y, w, h;
    const char *title;
    void (*draw)(int x, int y);
    void (*click)(int x, int y);
    void (*key)(unsigned key);
} Window;

static void files_draw(int x, int y), files_click(int x, int y);
static void files_key(unsigned key), files_read(void);
static void bin_draw(int x, int y), bin_click(int x, int y);
static void bin_key(unsigned key), bin_read(void);
static void system_draw(int x, int y), help_draw(int x, int y);
static void settings_draw(int x, int y), settings_click(int x, int y);
static void settings_key(unsigned key);

enum { W_FILES, W_SYSTEM, W_SETTINGS, W_BIN, W_HELP, NWINDOWS, W_NONE = -1 };
static Window windows[NWINDOWS] = {
    { 80, 22, 352, 131, "My Files", files_draw, files_click, files_key },
    { 144, 40, 320, 113, "System", system_draw, NULL, NULL },
    { 208, 28, 272, 108, "Settings", settings_draw, settings_click,
      settings_key },
    { 200, 34, 352, 131, "Recycle Bin", bin_draw, bin_click, bin_key },
    { 120, 24, 400, 134, "Help", help_draw, NULL, NULL },
};
static int order[NWINDOWS], nopen;      /* open windows, front one last */

#define NDOCK 5
#define DOCK_DOS 1
static const struct { const char *name; const unsigned *icon; int window; }
dock[NDOCK] = {
    { "My Files",   files_dock,    W_FILES },
    { "DOS prompt", dos_dock,      W_NONE },
    { "System",     system_dock,   W_SYSTEM },
    { "Settings",   settings_dock, W_SETTINGS },
    { "Recycle Bin", bin_dock,     W_BIN },
};

/* What the pointer can be on. HIT_DOCK + n is dock icon n. */
enum { HIT_NONE, HIT_TITLE, HIT_CLOSE, HIT_BODY, HIT_EXIT, HIT_SET, HIT_ICON,
       HIT_DOCK };

static const Rect exit_box  = { 0, 0, 64, BAR_H };
static const Rect set_box   = { 576, 0, 640, BAR_H };
static const Rect clock_box = { 288, 0, 352, BAR_H };
static const Rect icon_box  = { 8, 18, 72, 50 };

static int pressed = HIT_NONE;          /* button currently drawn pushed in */
static int tip = -1;                    /* dock icon whose name is showing */
static int icon_selected;
#define ICON_ITEM 1000                  /* its number for double_click */
static unsigned mem_total, mem_used, mem_free;
static char clock_text[12];
static unsigned clock_minute = 0xFFFF;  /* minute in clock_text */

/* Settings, as saved in CONFIG_FILE */
#define CONFIG_FILE "C:\\DESK\\DESK.CFG"
#define NCOLORS 5
static struct { unsigned char color, clock24; } config;
static const struct { const char *name; unsigned char color; }
colors[NCOLORS] = {
    { "Teal", 3 }, { "Blue", 1 }, { "Green", 2 }, { "Purple", 5 },
    { "Dark gray", 8 }
};

static int inside(const Rect *r, int x, int y)
{
    return x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1;
}

/* Reads the BIOS tick count, so the main loop makes no DOS calls. */
static unsigned long ticks(void)
{
    volatile unsigned long __far *t = MK_FP(0x40, 0x6C);
    unsigned long a, b;

    do { a = *t; b = *t; } while (a != b);
    return a;
}

/* Call on every click with a number for the item. Returns 1 on the second
 * click on the same item within about half a second. */
static int double_click(int item)
{
    static int last_item = -1;
    static unsigned long last_time;
    unsigned long now = ticks();
    int twice = item == last_item && now - last_time <= 10;

    last_item = twice ? -1 : item;
    last_time = now;
    return twice;
}

static void set_rect(Rect *r, int x, int y, int w, int h)
{
    r->x0 = x;
    r->y0 = y;
    r->x1 = x + w;
    r->y1 = y + h;
}

static void window_rect(int w, Rect *r)
{
    set_rect(r, windows[w].x, windows[w].y, windows[w].w, windows[w].h);
}

static int front(void)
{
    return nopen ? order[nopen - 1] : W_NONE;
}

static int is_open(int w)
{
    int i;

    for (i = 0; i < nopen; i++)
        if (order[i] == w) return 1;
    return 0;
}

static void draw_icon(int x, int y, const unsigned *bits, int down)
{
    int y0 = y, y1 = y + ICON_H, x0 = x, x1 = x + ICON_W;

    if (y0 < clip.y0) y0 = clip.y0;
    if (y1 > clip.y1) y1 = clip.y1;
    if (x0 < clip.x0) x0 = clip.x0;
    if (x1 > clip.x1) x1 = clip.x1;
    if (x0 >= x1 || y0 >= y1) return;
    v_blit(line_ofs[y0] + ((x0 >> 3) << 1),
           bits + (y0 - y) * (ICON_W / 8) + ((x0 - x) >> 3),
           (x1 - x0) >> 3, y1 - y0, ((ICON_W - (x1 - x0)) >> 3) << 1);
    if (down) area(x + 4, y + 1, x + ICON_W - 4, y + ICON_H - 1, -1);
}

static void draw_top_bar(void)
{
    int down;

    if (clip.y0 >= BAR_H) return;
    area(0, 0, SCR_W, BAR_H - 1, GRAY);
    area(0, BAR_H - 1, SCR_W, BAR_H, BLACK);
    down = pressed == HIT_EXIT;
    area(exit_box.x0, 0, exit_box.x1, BAR_H - 1, down ? WHITE : BLACK);
    text(16, 2, "EXIT", down ? BLACK : WHITE, down ? WHITE : BLACK);
    down = pressed == HIT_SET;
    area(set_box.x0, 0, set_box.x1, BAR_H - 1, down ? WHITE : BLACK);
    text(600, 2, "SET", down ? BLACK : WHITE, down ? WHITE : BLACK);
    text(clock_box.x0, 2, clock_text, BLACK, GRAY);
}

static void draw_dock(void)
{
    int i, x = DOCK_X + 8;

    if (clip.y1 <= DOCK_Y) return;
    area(DOCK_X, DOCK_Y, DOCK_X + DOCK_W, SCR_H, BLACK);
    area(DOCK_X + 2, DOCK_Y + 1, DOCK_X + DOCK_W - 2, SCR_H, GRAY);
    for (i = 0; i < NDOCK; i++, x += 64) {
        draw_icon(x, DOCK_Y + 4, dock[i].icon, pressed == HIT_DOCK + i);
        if (is_open(dock[i].window))
            area(x + 20, DOCK_Y + 25, x + 28, DOCK_Y + 26, BLACK);
    }
}

static void tip_rect(int i, Rect *r)
{
    set_rect(r, DOCK_X - 24 + i * 64, TIP_Y, 112, 11);
}

static void draw_tip(void)
{
    Rect r;

    if (tip < 0) return;
    tip_rect(tip, &r);
    area(r.x0, r.y0, r.x1, r.y1, BLACK);
    text(r.x0 + ((14 - strlen(dock[tip].name)) / 2) * 8, r.y0 + 2,
         dock[tip].name, WHITE, BLACK);
}

static void draw_window(int n)
{
    const Window *w = &windows[n];
    int x = w->x, y = w->y, x1 = x + w->w, y1 = y + w->h;
    int active = n == front();
    int bg = active ? BLACK : GRAY, fg = active ? WHITE : BLACK;
    int down = active && pressed == HIT_CLOSE;

    if (x >= clip.x1 || x1 <= clip.x0 || y >= clip.y1 || y1 <= clip.y0)
        return;
    if (clip.y0 < y + TITLE_H) {
        area(x, y, x1, y + TITLE_H, bg);
        text(x + 8, y + 3, w->title, fg, bg);
        area(x1 - 24, y + 2, x1 - 8, y + TITLE_H - 2, down ? BLACK : WHITE);
        draw_mark(x1 - 24, y + 3, mark_close, down ? WHITE : BLACK,
                  down ? BLACK : WHITE);
    }
    if (clip.y1 > y + TITLE_H)
        area(x + 1, y + TITLE_H, x1 - 1, y1 - 1, WHITE);
    frame(x, y, x1, y1, BLACK);
    if (clip.y1 > y + TITLE_H) w->draw(x, y + TITLE_H);
}

/* Repaint everything inside r, from back to front. */
static void paint(const Rect *r)
{
    Rect w;
    int i;

    hide_pointer();
    set_clip(r);

    /* Nothing behind a window that covers the whole area needs painting. */
    for (i = nopen - 1; i >= 0; i--) {
        window_rect(order[i], &w);
        if (clip.x0 >= w.x0 && clip.x1 <= w.x1 &&
            clip.y0 >= w.y0 && clip.y1 <= w.y1) break;
    }
    if (i < 0) {
        area(0, BAR_H, SCR_W, SCR_H, DESK);
        draw_icon(16, 18, files_desk, 0);
        text(8, 41, "My Files", icon_selected ? BLACK : WHITE,
             icon_selected ? WHITE : DESK);
        draw_top_bar();
        draw_dock();
        i = 0;
    }
    for (; i < nopen; i++) draw_window(order[i]);
    draw_tip();
    set_clip(&whole);
}

static void paint_area(int x, int y, int w, int h)
{
    Rect r;

    set_rect(&r, x, y, w, h);
    paint(&r);
}

static void paint_window(int w)
{
    Rect r;

    window_rect(w, &r);
    paint(&r);
}

static void paint_title(int w)
{
    if (w != W_NONE)
        paint_area(windows[w].x, windows[w].y, windows[w].w, TITLE_H);
}

static void paint_dock_icon(int i)
{
    paint_area(DOCK_X + 8 + i * 64, DOCK_Y, ICON_W, SCR_H - DOCK_Y);
}

static void paint_dot(int w)
{
    int i;

    for (i = 0; i < NDOCK; i++)
        if (dock[i].window == w)
            paint_area(DOCK_X + 24 + i * 64, DOCK_Y + 25, 16, 1);
}

static void paint_hit(int hit)
{
    int w = front();

    if (hit >= HIT_DOCK) paint_dock_icon(hit - HIT_DOCK);
    else if (hit == HIT_EXIT) paint(&exit_box);
    else if (hit == HIT_SET) paint(&set_box);
    else if (hit == HIT_CLOSE && w != W_NONE)
        paint_area(windows[w].x + windows[w].w - 32, windows[w].y, 32, TITLE_H);
}

static void set_pressed(int hit)
{
    int old = pressed;

    if (hit == old) return;
    pressed = hit;
    paint_hit(old);
    paint_hit(hit);
}

static void set_tip(int i)
{
    Rect r;
    int old = tip;

    if (i == old) return;
    tip = i;
    if (old >= 0) { tip_rect(old, &r); paint(&r); }
    if (i >= 0) { tip_rect(i, &r); paint(&r); }
}

static void select_icon(int on)
{
    if (icon_selected == on) return;
    icon_selected = on;
    paint(&icon_box);
}

/* Open a window, or bring it to the front if it is open. */
static void open_window(int w)
{
    int i, n, old = front(), was_open = is_open(w);

    if (old == w) return;
    for (i = n = 0; i < nopen; i++)
        if (order[i] != w) order[n++] = order[i];
    order[n++] = w;
    nopen = n;
    if (w == W_FILES && !was_open) files_read();
    if (w == W_BIN && !was_open) bin_read();
    paint_title(old);
    paint_window(w);
    if (!was_open) paint_dot(w);
}

static void close_front(void)
{
    int w = front();

    if (w == W_NONE) return;
    nopen--;
    paint_window(w);
    paint_title(front());
    paint_dot(w);
}

/* Keep the window between the top bar and the dock. x stays on a multiple of
 * 8, so text and fills never need shifting. */
static void clamp_window(int w, int *x, int *y)
{
    int xmax = SCR_W - windows[w].w, ymax = DOCK_Y - windows[w].h;

    *x = (*x + 4) & ~7;
    if (*x < 0) *x = 0;
    if (*x > xmax) *x = xmax;
    if (*y > ymax) *y = ymax;
    if (*y < BAR_H) *y = BAR_H;
}

static void move_window(int w, int x, int y)
{
    Rect old, new, r;

    if (w == W_NONE) return;
    clamp_window(w, &x, &y);
    if (x == windows[w].x && y == windows[w].y) return;
    window_rect(w, &old);
    windows[w].x = x;
    windows[w].y = y;
    window_rect(w, &new);

    if (x >= old.x1 || new.x1 <= old.x0 || y >= old.y1 || new.y1 <= old.y0) {
        paint(&old);
    } else {
        /* Only the strips that the window no longer covers. */
        r = old;
        if (y > old.y0) { r.y1 = y; paint(&r); }
        else if (y < old.y0) { r.y0 = new.y1; paint(&r); }
        r = old;
        if (x > old.x0) { r.x1 = x; paint(&r); }
        else if (x < old.x0) { r.x0 = new.x1; paint(&r); }
    }
    paint(&new);
}

/* Sets *w to the window under the pointer, or W_NONE. */
static int hit_test(int x, int y, int *w)
{
    Rect r;
    int i;

    *w = W_NONE;
    for (i = nopen - 1; i >= 0; i--) {
        window_rect(order[i], &r);
        if (!inside(&r, x, y)) continue;
        *w = order[i];
        if (y >= r.y0 + TITLE_H) return HIT_BODY;
        return x >= r.x1 - 24 && x < r.x1 - 8 ? HIT_CLOSE : HIT_TITLE;
    }
    if (inside(&exit_box, x, y)) return HIT_EXIT;
    if (inside(&set_box, x, y)) return HIT_SET;
    if (inside(&icon_box, x, y)) return HIT_ICON;
    if (y >= DOCK_Y && x >= DOCK_X && x < DOCK_X + DOCK_W)
        return HIT_DOCK + ((x - DOCK_X) >> 6);
    return HIT_NONE;
}

/* ---- System and Help windows ----------------------------------------- */

static void system_draw(int x, int y)
{
    char buf[40];

    x += 16;
    text(x, y + 8, "TandyShellGUI " VERSION " prototype", BLACK, WHITE);
    sprintf(buf, "Memory in this machine  %4u KB", mem_total);
    text(x, y + 24, buf, BLACK, WHITE);
    sprintf(buf, "Used by the desktop     %4u KB", mem_used);
    text(x, y + 34, buf, BLACK, WHITE);
    sprintf(buf, "Free for programs       %4u KB", mem_free);
    text(x, y + 44, buf, BLACK, WHITE);
    text(x, y + 60, "Press F1 for a list of keys.", BLACK, WHITE);
#ifdef ICON_CREDIT1
    text(x, y + 76, "Icons: " ICON_CREDIT1, BLACK, WHITE);
    text(x, y + 86, ICON_CREDIT2, BLACK, WHITE);
#endif
}

static void help_draw(int x, int y)
{
    static const char *const lines[] = {
        "1 to 5         Open a dock icon",
        "Tab            Go to the next window",
        "Esc            Close the front window",
        "Shift+arrows   Move the front window",
        "Arrows, Enter  Choose and open in a window",
        "Backspace      Go up a folder in My Files",
        "Delete         Move a file to the Recycle Bin",
        "R, E           Restore or empty, in the bin",
        "F1             This help",
        "F10            Exit to DOS",
    };
    int i;

    if (!have_mouse) text(x + 16, y + 7, "No mouse found.", BLACK, WHITE);
    else text(x + 16, y + 7, "The mouse does all of this too.", BLACK, WHITE);
    for (i = 0; i < sizeof lines / sizeof lines[0]; i++)
        text(x + 16, y + 20 + i * 10, lines[i], BLACK, WHITE);
}

/* ---- lists of files, used by My Files and the Recycle Bin ------------ */

#define ROWS   8
#define LIST_Y 18
#define ROW_H  10
#define LIST_W 304
#define SCROLL_X 320
#define FOOT_Y (LIST_Y + ROWS * ROW_H + 2)      /* message and buttons */

typedef struct {
    char name[13];
    char folder;
    unsigned char slot;                 /* place in the Recycle Bin */
    unsigned long size;
    unsigned date;
} Entry;

typedef struct {
    int window;
    Entry *entries;
    int max, count, top, sel, more;
    const char *message;                /* shown instead of "1 of 5" */
} List;

static int entry_after(const Entry *a, const Entry *b)
{
    if (a->folder != b->folder) return b->folder;
    return strcmp(a->name, b->name) > 0;
}

static void list_clear(List *l)
{
    l->count = l->top = l->sel = l->more = 0;
    l->message = NULL;
}

/* Add an entry in order: folders first, then files, both by name. */
static int list_add(List *l, const char *name, int slot, const struct find_t *f)
{
    Entry e;
    int i;

    if (l->count == l->max) { l->more = 1; return 0; }
    strcpy(e.name, name);
    e.folder = (f->attrib & _A_SUBDIR) != 0;
    e.slot = slot;
    e.size = f->size;
    e.date = f->wr_date;
    for (i = l->count; i > 0 && entry_after(&l->entries[i - 1], &e); i--)
        l->entries[i] = l->entries[i - 1];
    l->entries[i] = e;
    l->count++;
    return 1;
}

static void draw_button(int x, int y, int w, const char *label)
{
    frame(x, y, x + w, y + 12, BLACK);
    text(x + 8, y + 2, label, BLACK, WHITE);
}

static void list_draw(const List *l, int x, int y)
{
    char buf[44], size[12];
    const Entry *e;
    int i, row, fg, bg;

    area(x + 8, y + 15, x + windows[l->window].w - 8, y + 16, BLACK);
    for (row = 0; row < ROWS && l->top + row < l->count; row++) {
        int ry = y + LIST_Y + row * ROW_H;
        if (ry >= clip.y1 || ry + ROW_H <= clip.y0) continue;
        i = l->top + row;
        e = &l->entries[i];
        fg = i == l->sel ? WHITE : BLACK;
        bg = i == l->sel ? BLACK : WHITE;
        if (e->folder) strcpy(size, "Folder");
        else sprintf(size, "%lu", e->size);
        if (!strcmp(e->name, ".."))
            sprintf(buf, "%-34s", "..  Up one folder");
        else
            sprintf(buf, "%-12s %10s %02u/%02u/%04u", e->name, size,
                    e->date >> 5 & 15, e->date & 31, (e->date >> 9) + 1980);
        area(x + 8, ry, x + 8 + LIST_W, ry + ROW_H, bg);
        text(x + 16, ry + 1, buf, fg, bg);
    }

    if (l->count > ROWS) {              /* 1Eh and 1Fh are up and down */
        text(x + SCROLL_X, y + LIST_Y + 1, " \x1E ", WHITE, BLACK);
        text(x + SCROLL_X, y + LIST_Y + ROWS * ROW_H - 9, " \x1F ",
             WHITE, BLACK);
    }
    if (l->message)
        strcpy(buf, l->message);
    else if (l->more)
        sprintf(buf, "First %d items", l->count);
    else if (l->count)
        sprintf(buf, "%d of %d", l->sel + 1, l->count);
    else
        strcpy(buf, "Nothing here");
    text(x + 16, y + FOOT_Y + 2, buf, BLACK, WHITE);
}

static void list_paint(const List *l, int from, int to)
{
    const Window *w = &windows[l->window];

    paint_area(w->x, w->y + TITLE_H + LIST_Y + from * ROW_H, w->w,
               (to - from) * ROW_H);
}

static void list_paint_foot(const List *l)
{
    const Window *w = &windows[l->window];

    paint_area(w->x, w->y + TITLE_H + FOOT_Y, w->w, 12);
}

static void list_say(List *l, const char *message)
{
    l->message = message;
    list_paint_foot(l);
}

static void list_select(List *l, int i)
{
    int old = l->sel, top = l->top;

    if (i >= l->count) i = l->count - 1;
    if (i < 0) i = 0;
    if (i == old) return;
    l->sel = i;
    if (i < top) l->top = i;
    if (i >= top + ROWS) l->top = i - ROWS + 1;
    if (l->top != top) {
        list_paint(l, 0, ROWS);
    } else {
        list_paint(l, old - top, old - top + 1);
        list_paint(l, i - top, i - top + 1);
    }
    list_say(l, NULL);
}

/* After entries were read again, put the choice back where it was. */
static void list_keep(List *l, int sel, int top)
{
    if (sel >= l->count) sel = l->count ? l->count - 1 : 0;
    if (top > sel) top = sel;
    if (top > l->count - ROWS) top = l->count > ROWS ? l->count - ROWS : 0;
    l->sel = sel;
    l->top = top;
}

/* Returns 1 when an entry was double-clicked. */
static int list_click(List *l, int x, int y)
{
    int row = y - LIST_Y;

    if (row < 0) return 0;
    row /= ROW_H;
    if (row >= ROWS) return 0;
    if (x >= SCROLL_X && x < SCROLL_X + 24 && l->count > ROWS) {
        if (row <= 1) list_select(l, l->sel - ROWS);
        else if (row >= ROWS - 2) list_select(l, l->sel + ROWS);
    } else if (x >= 8 && x < 8 + LIST_W && l->top + row < l->count) {
        list_select(l, l->top + row);
        return double_click(l->window * 200 + l->sel);
    }
    return 0;
}

static void list_key(List *l, unsigned key)
{
    switch (key >> 8) {
    case 0x48: list_select(l, l->sel - 1); break;
    case 0x50: list_select(l, l->sel + 1); break;
    case 0x49: list_select(l, l->sel - ROWS); break;    /* Page Up */
    case 0x51: list_select(l, l->sel + ROWS); break;    /* Page Down */
    case 0x47: list_select(l, 0); break;                /* Home */
    case 0x4F: list_select(l, l->count - 1); break;     /* End */
    }
}

/* ---- Recycle Bin ----------------------------------------------------- */

/* A deleted file moves to BIN_DIR as D00, D01 and so on. BIN_INDEX holds one
 * path of BIN_PATH bytes per number: where that file came from, or an empty
 * path if the number is free. The path is written before the file moves, so a
 * crash cannot leave a file in the bin with no record of where it belongs. */
#define BIN_DIR   "C:\\RECYCLED"
#define BIN_INDEX BIN_DIR "\\INDEX.DAT"
#define BIN_SLOTS 64
#define BIN_PATH  80

static Entry bin_entries[BIN_SLOTS];
static List bin = { W_BIN, bin_entries, BIN_SLOTS };
static int bin_sure;            /* Empty was pressed once */

static void bin_name(char *buf, int slot)
{
    sprintf(buf, BIN_DIR "\\D%02d", slot);
}

/* Opens the index. With create set, makes the folder and a blank index if
 * they are missing. */
static int bin_open(int *f, int create)
{
    static const char blank[BIN_PATH];
    unsigned done;
    int i;

    if (!_dos_open(BIN_INDEX, O_RDWR, f)) return 1;
    if (!create) return 0;
    mkdir(BIN_DIR);
    if (_dos_creat(BIN_INDEX, _A_NORMAL, f)) return 0;
    for (i = 0; i < BIN_SLOTS; i++)
        if (_dos_write(*f, blank, BIN_PATH, &done) || done != BIN_PATH) {
            _dos_close(*f);
            remove(BIN_INDEX);
            return 0;
        }
    return 1;
}

static int bin_get(int f, int slot, char *from)
{
    unsigned done;

    lseek(f, (long)slot * BIN_PATH, SEEK_SET);
    if (_dos_read(f, from, BIN_PATH, &done) || done != BIN_PATH) return 0;
    from[BIN_PATH - 1] = 0;
    return 1;
}

static int bin_set(int f, int slot, const char *from)
{
    char rec[BIN_PATH];
    unsigned done;

    memset(rec, 0, sizeof rec);
    strcpy(rec, from);
    lseek(f, (long)slot * BIN_PATH, SEEK_SET);
    return !_dos_write(f, rec, BIN_PATH, &done) && done == BIN_PATH;
}

static void bin_read(void)
{
    struct find_t found;
    char from[BIN_PATH], name[20];
    int f, i;

    list_clear(&bin);
    bin_sure = 0;
    if (!bin_open(&f, 0)) return;
    for (i = 0; i < BIN_SLOTS && bin_get(f, i, from); i++) {
        if (!from[0]) continue;
        bin_name(name, i);
        if (_dos_findfirst(name, _A_RDONLY | _A_HIDDEN | _A_SYSTEM, &found))
            continue;
        list_add(&bin, strrchr(from, '\\') + 1, i, &found);
    }
    _dos_close(f);
}

/* Move a file to the bin. Returns NULL, or what went wrong. */
static const char *bin_put(const char *from)
{
    struct find_t found;
    char old[BIN_PATH], name[20];
    const char *error = "The bin is full";
    int f, i;

    if (!bin_open(&f, 1)) return "Cannot use the bin";
    for (i = 0; i < BIN_SLOTS && bin_get(f, i, old); i++) {
        bin_name(name, i);
        /* A number is free only if no file has it either. */
        if (!_dos_findfirst(name, _A_RDONLY | _A_HIDDEN | _A_SYSTEM, &found))
            continue;
        error = "Cannot delete this file";
        if (bin_set(f, i, from)) {
            if (!rename(from, name)) error = NULL;
            else bin_set(f, i, "");
        }
        break;
    }
    _dos_close(f);
    return error;
}

/* Put a file back where it came from. Returns NULL, or what went wrong. */
static const char *bin_restore(int slot)
{
    struct find_t found;
    char from[BIN_PATH], name[20];
    const char *error = NULL;
    int f;

    if (!bin_open(&f, 0)) return "Cannot use the bin";
    bin_name(name, slot);
    if (!bin_get(f, slot, from) || !from[0])
        error = "Cannot use the bin";
    else if (!_dos_findfirst(from, _A_SUBDIR | _A_RDONLY | _A_HIDDEN |
                             _A_SYSTEM, &found))
        error = "Name is in use";
    else if (rename(name, from))
        error = "Its folder is gone";
    else
        bin_set(f, slot, "");
    _dos_close(f);
    return error;
}

/* Erase every file in the list for good. */
static const char *bin_empty(void)
{
    char name[20];
    const char *error = NULL;
    int f, i;

    if (!bin_open(&f, 0)) return "Cannot use the bin";
    for (i = 0; i < bin.count; i++) {
        bin_name(name, bin.entries[i].slot);
        _dos_setfileattr(name, _A_NORMAL);
        if (remove(name)) error = "Some files are left";
        else bin_set(f, bin.entries[i].slot, "");
    }
    _dos_close(f);
    return error;
}

/* ---- My Files window ------------------------------------------------- */

#define MAX_ENTRIES 160
#define BUTTON_X 200                    /* the right-hand button is at +72 */

static Entry file_entries[MAX_ENTRIES];
static List files = { W_FILES, file_entries, MAX_ENTRIES };
static char path[68] = "C:\\";

static void files_read(void)
{
    struct find_t f;
    char pattern[72];
    unsigned err;

    list_clear(&files);
    strcpy(pattern, path);
    strcat(pattern, "*.*");
    for (err = _dos_findfirst(pattern, _A_SUBDIR | _A_RDONLY, &f); !err;
         err = _dos_findnext(&f)) {
        if (!strcmp(f.name, ".")) continue;
        if (!path[3] && !strcmp(f.name, "RECYCLED")) continue;
        if (!list_add(&files, f.name, 0, &f)) break;
    }
}

static void files_draw(int x, int y)
{
    if (strlen(path) <= 40) {
        text(x + 16, y + 5, path, BLACK, WHITE);
    } else {
        text(x + 16, y + 5, "...", BLACK, WHITE);
        text(x + 40, y + 5, path + strlen(path) - 37, BLACK, WHITE);
    }
    list_draw(&files, x, y);
    draw_button(x + BUTTON_X + 72, y + FOOT_Y, 64, "Delete");
}

static void files_up(void)
{
    char *p = path + strlen(path) - 1;  /* the closing backslash */

    if (p - path <= 2) return;          /* already at C:\ */
    while (p[-1] != '\\') p--;
    *p = 0;
    files_read();
    paint_window(W_FILES);
}

static void files_open(void)
{
    const Entry *e = &files.entries[files.sel];

    if (!files.count || !e->folder) return;
    if (!strcmp(e->name, "..")) { files_up(); return; }
    if (strlen(path) + strlen(e->name) + 2 > sizeof path) return;
    strcat(path, e->name);
    strcat(path, "\\");
    files_read();
    paint_window(W_FILES);
}

/* The machine cannot start without these, and the bin is out of reach then. */
static int needed_to_start(const char *name)
{
    if (!strcmp(path, "C:\\DESK\\") || !strcmp(path, "C:\\DOS\\")) return 1;
    return !path[3] && (!strcmp(name, "KERNEL.SYS") ||
                        !strcmp(name, "COMMAND.COM") ||
                        !strcmp(name, "CONFIG.SYS"));
}

/* Read the folder and the bin again after a file moved between them. */
static void files_moved(void)
{
    int sel = files.sel, top = files.top, bsel = bin.sel, btop = bin.top;

    if (is_open(W_FILES)) {
        files_read();
        list_keep(&files, sel, top);
        paint_window(W_FILES);
    }
    if (is_open(W_BIN)) {
        bin_read();
        list_keep(&bin, bsel, btop);
        paint_window(W_BIN);
    }
}

static void files_delete(void)
{
    const Entry *e = &files.entries[files.sel];
    const char *error;
    char from[BIN_PATH + 4];

    if (!files.count) return;
    if (e->folder) { list_say(&files, "Files only, for now"); return; }
    if (needed_to_start(e->name)) {
        list_say(&files, "Needed to start up");
        return;
    }
    strcpy(from, path);
    strcat(from, e->name);
    error = strlen(from) < BIN_PATH ? bin_put(from) : "Cannot delete this file";
    if (error) {
        list_say(&files, error);
    } else {
        files_moved();
        list_say(&files, "Moved to the bin");
    }
}

static void files_click(int x, int y)
{
    if (y >= FOOT_Y && y < FOOT_Y + 12) {
        if (x >= BUTTON_X + 72 && x < BUTTON_X + 136) files_delete();
    } else if (list_click(&files, x, y)) {
        files_open();
    }
}

static void files_key(unsigned key)
{
    switch (key >> 8) {
    case 0x1C: files_open(); break;                     /* Enter */
    case 0x0E: files_up(); break;                       /* Backspace */
    case 0x53: files_delete(); break;                   /* Delete */
    default:   list_key(&files, key);
    }
}

/* ---- Recycle Bin window ---------------------------------------------- */

static void bin_draw(int x, int y)
{
    text(x + 16, y + 5, "Deleted files", BLACK, WHITE);
    list_draw(&bin, x, y);
    draw_button(x + BUTTON_X - 8, y + FOOT_Y, 72, "Restore");
    draw_button(x + BUTTON_X + 72, y + FOOT_Y, 56,
                bin_sure ? "Sure?" : "Empty");
}

static void bin_unsure(void)
{
    if (!bin_sure) return;
    bin_sure = 0;
    list_say(&bin, NULL);
}

static void bin_do_restore(void)
{
    const char *error;

    bin_unsure();
    if (!bin.count) return;
    error = bin_restore(bin.entries[bin.sel].slot);
    if (!error) files_moved();
    list_say(&bin, error ? error : "File restored");
}

/* Emptying cannot be undone, so it takes a second press. */
static void bin_do_empty(void)
{
    const char *error;

    if (!bin.count) return;
    if (!bin_sure) {
        bin_sure = 1;
        list_say(&bin, "Erase all for good?");
        return;
    }
    error = bin_empty();
    bin_read();
    paint_window(W_BIN);
    if (error) list_say(&bin, error);
}

static void bin_click(int x, int y)
{
    if (y >= FOOT_Y && y < FOOT_Y + 12) {
        if (x >= BUTTON_X + 72 && x < BUTTON_X + 128) { bin_do_empty(); return; }
        if (x >= BUTTON_X - 8 && x < BUTTON_X + 64) bin_do_restore();
    } else {
        list_click(&bin, x, y);
    }
    bin_unsure();
}

static void bin_key(unsigned key)
{
    switch (key >> 8) {
    case 0x13: bin_do_restore(); break;                 /* R */
    case 0x12: bin_do_empty(); break;                   /* E */
    default:   bin_unsure(); list_key(&bin, key);
    }
}

/* ---- Settings window ------------------------------------------------- */

#define SET_Y 22
#define SET_H 11
#define NSETTINGS (NCOLORS + 1)
static int settings_sel;

static void load_config(void)
{
    int f;
    unsigned got = 0;

    if (_dos_open(CONFIG_FILE, O_RDONLY, &f)) return;
    _dos_read(f, &config, sizeof config, &got);
    _dos_close(f);
    if (got != sizeof config || config.color >= NCOLORS || config.clock24 > 1)
        config.color = config.clock24 = 0;
}

static void save_config(void)
{
    int f;
    unsigned done;

    if (_dos_creat(CONFIG_FILE, _A_NORMAL, &f)) return;
    _dos_write(f, &config, sizeof config, &done);
    _dos_close(f);
}

static void settings_draw(int x, int y)
{
    int i, on;

    text(x + 16, y + 8, "Desktop color", BLACK, WHITE);
    for (i = 0; i < NSETTINGS; i++) {
        int ry = y + SET_Y + i * SET_H + (i == NCOLORS ? 4 : 0);
        on = i < NCOLORS ? i == config.color : config.clock24;
        text(x + 16, ry, i == settings_sel ? "\x10" : " ", BLACK, WHITE);
        draw_mark(x + 32, ry + (i < NCOLORS),
                  i < NCOLORS ? mark_radio[on] : mark_check[on], BLACK, WHITE);
        text(x + 56, ry, i < NCOLORS ? colors[i].name : "24-hour clock",
             BLACK, WHITE);
    }
}

static void settings_apply(int i)
{
    settings_sel = i;
    if (i < NCOLORS) {
        config.color = i;
        set_palette(DESK, colors[i].color);
    } else {
        config.clock24 ^= 1;
        clock_minute = 0xFFFF;          /* redraw it now */
    }
    paint_window(W_SETTINGS);
    save_config();
}

static void settings_click(int x, int y)
{
    int i = y - SET_Y;

    (void)x;
    if (i >= NCOLORS * SET_H) i -= 4;
    if (i < 0) return;
    i /= SET_H;
    if (i < NSETTINGS) settings_apply(i);
}

static void settings_key(unsigned key)
{
    int i = settings_sel;

    switch (key >> 8) {
    case 0x48: if (i > 0) i--; break;
    case 0x50: if (i < NSETTINGS - 1) i++; break;
    case 0x1C: case 0x39: settings_apply(i); return;    /* Enter, Space */
    }
    if (i == settings_sel) return;
    settings_sel = i;
    paint_area(windows[W_SETTINGS].x + 16,
               windows[W_SETTINGS].y + TITLE_H + SET_Y, 8, NSETTINGS * SET_H + 4);
}

/* ---- main loop ------------------------------------------------------- */

static void update_clock(void)
{
    unsigned now = (unsigned)(ticks() * 5 / 5461);      /* minutes */
    unsigned h = now / 60 % 24;

    if (now == clock_minute) return;
    clock_minute = now;
    if (config.clock24)
        sprintf(clock_text, " %2u:%02u  ", h, now % 60);
    else
        sprintf(clock_text, "%2u:%02u %s", h % 12 ? h % 12 : 12, now % 60,
                h < 12 ? "AM" : "PM");
    paint(&clock_box);
}

enum { RUN_ON, RUN_EXIT, RUN_DOS };

static int open_dock(int i)
{
    if (i == DOCK_DOS) return RUN_DOS;
    open_window(dock[i].window);
    return RUN_ON;
}

static int shift_down(void)
{
    return *(unsigned char __far *)MK_FP(0x40, 0x17) & 3;
}

static int handle_key(unsigned key)
{
    int w = front(), scan = key >> 8, c = key & 0xFF;

    if (c >= '1' && c < '1' + NDOCK && !shift_down())
        return open_dock(c - '1');
    if (w != W_NONE && shift_down()) {
        int x = windows[w].x, y = windows[w].y;
        switch (scan) {
        case 0x48: move_window(w, x, y - 4); return RUN_ON;
        case 0x50: move_window(w, x, y + 4); return RUN_ON;
        case 0x4B: move_window(w, x - 8, y); return RUN_ON;
        case 0x4D: move_window(w, x + 8, y); return RUN_ON;
        }
    }
    switch (scan) {
    case 0x01: close_front(); break;                    /* Esc */
    case 0x0F: if (nopen > 1) open_window(order[0]); break;     /* Tab */
    case 0x3B: open_window(W_HELP); break;              /* F1 */
    case 0x44: return RUN_EXIT;                         /* F10 */
    default:
        if (w != W_NONE) {
            if (windows[w].key) windows[w].key(key);
        } else if (scan == 0x1C) {
            open_window(W_FILES);
        }
    }
    return RUN_ON;
}

/* Runs the desktop until the user leaves it. Returns RUN_EXIT or RUN_DOS. */
static int run(void)
{
    int result = RUN_ON, down = 0, was_down, target = HIT_NONE;
    int nx, ny, dx = 0, dy = 0, ox = 0, oy = 0, x, y, w, hit;

    while (result == RUN_ON) {
        update_clock();

        if (have_mouse) {
            nx = ptr_x;
            ny = ptr_y;
            was_down = down;
            down = read_mouse(&nx, &ny);

            if (nx != ptr_x || ny != ptr_y) {
                v_retrace();
                hide_pointer();
                ptr_x = nx;
                ptr_y = ny;
                if (target == HIT_TITLE) {
                    w = front();
                    x = nx - dx;
                    y = ny - dy;
                    clamp_window(w, &x, &y);
                    if (x != ox || y != oy) {
                        frame(ox, oy, ox + windows[w].w, oy + windows[w].h, -1);
                        frame(x, y, x + windows[w].w, y + windows[w].h, -1);
                        ox = x;
                        oy = y;
                    }
                } else {
                    show_pointer();
                    hit = hit_test(nx, ny, &w);
                    if (target != HIT_NONE)
                        set_pressed(hit == target ? target : HIT_NONE);
                    set_tip(hit >= HIT_DOCK ? hit - HIT_DOCK : -1);
                }
            }

            if (down && !was_down) {
                target = hit_test(ptr_x, ptr_y, &w);
                if (target != HIT_ICON) select_icon(0);
                if (w != W_NONE) open_window(w);        /* to the front */
                if (target == HIT_TITLE) {
                    dx = ptr_x - windows[w].x;
                    dy = ptr_y - windows[w].y;
                    ox = windows[w].x;
                    oy = windows[w].y;
                    hide_pointer();
                    frame(ox, oy, ox + windows[w].w, oy + windows[w].h, -1);
                } else if (target == HIT_BODY) {
                    if (windows[w].click)
                        windows[w].click(ptr_x - windows[w].x,
                                         ptr_y - windows[w].y - TITLE_H);
                    target = HIT_NONE;
                } else if (target == HIT_ICON) {
                    select_icon(1);
                    if (double_click(ICON_ITEM)) {
                        select_icon(0);
                        open_window(W_FILES);
                    }
                    target = HIT_NONE;
                } else {
                    set_pressed(target);
                }
            } else if (!down && was_down) {
                hit = target;
                target = HIT_NONE;
                if (hit == HIT_TITLE) {
                    w = front();
                    hide_pointer();
                    frame(ox, oy, ox + windows[w].w, oy + windows[w].h, -1);
                    move_window(w, ox, oy);
                } else if (hit != HIT_NONE && pressed == hit) {
                    set_pressed(HIT_NONE);
                    if (hit == HIT_CLOSE) close_front();
                    else if (hit == HIT_SET) open_window(W_SETTINGS);
                    else if (hit == HIT_EXIT) result = RUN_EXIT;
                    else result = open_dock(hit - HIT_DOCK);
                }
            }
            show_pointer();
        }

        if (!_bios_keybrd(_KEYBRD_READY)) continue;
        w = _bios_keybrd(_KEYBRD_READ);
        if (target == HIT_NONE)                 /* no button is held down */
            result = handle_key(w);
    }
    hide_pointer();
    tip = -1;
    return result;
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
        case 1: paint_window(W_FILES); break;
        case 2: move_window(W_FILES, windows[W_FILES].x + (i & 1 ? -8 : 8),
                            windows[W_FILES].y);
                break;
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

    if (shift_down()) {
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
    load_config();
    set_palette(DESK, colors[config.color].color);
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

    open_window(W_FILES);
    for (i = 0; i < 4; i++) t[i] = bench_time(i, i == 3 ? 500 : 20);
    set_mode(3);
    for (i = 0; i < 4; i++)
        printf("%-22s %5lu.%lu ms\n", name[i], t[i] / 10, t[i] % 10);
    printf("%-22s %5u KB\n", "Memory used", mem_used);
}

/* Run a command prompt. EXIT comes back here. */
static void dos_prompt(void)
{
    const char *com = getenv("COMSPEC");

    if (!com) com = "C:\\COMMAND.COM";
    puts("Type EXIT to go to the desktop.");
    if (spawnl(P_WAIT, com, com, NULL) == -1) {
        printf("Cannot start %s. Press a key to try again.\n", com);
        _bios_keybrd(_KEYBRD_READ);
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
    if (shell) {
        /* DOS started the desktop in place of COMMAND.COM, so there is no
         * environment, and nothing to return to. */
        putenv("COMSPEC=C:\\COMMAND.COM");
        putenv("PATH=C:\\;C:\\DOS;C:\\DESK");
        putenv("PROMPT=$P$G");
    }

    for (;;) {
        i = start_desktop(force);
        if (i == START_OK) {
            if (timing) {
                bench();
                return 0;
            }
            i = run();
            set_mode(3);
            if (i == RUN_EXIT && !shell) return 0;
        } else if (!shell) {
            return i == START_FAILED;
        }
        dos_prompt();
    }
}
