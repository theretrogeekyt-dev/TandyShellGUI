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
#include <dos.h>
#include <fcntl.h>
#include <i86.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "icons.h"

#define VERSION "0.2.3"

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
#define DOCK_Y  174
#define DOCK_W  320
#define TITLE_H 13
#define TIP_Y   161             /* name shown above a dock icon */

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
static void system_draw(int x, int y), help_draw(int x, int y);
static void settings_draw(int x, int y), settings_click(int x, int y);
static void settings_key(unsigned key);

enum { W_FILES, W_SYSTEM, W_SETTINGS, W_HELP, NWINDOWS, W_NONE = -1 };
static Window windows[NWINDOWS] = {
    { 80, 22, 352, 131, "My Files", files_draw, files_click, files_key },
    { 144, 40, 320, 98, "System", system_draw, NULL, NULL },
    { 208, 28, 272, 108, "Settings", settings_draw, settings_click,
      settings_key },
    { 120, 24, 400, 124, "Help", help_draw, NULL, NULL },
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
    { "Help",       help_dock,     W_HELP },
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
    area(0, 0, SCR_W, BAR_H, GRAY);
    down = pressed == HIT_EXIT;
    area(exit_box.x0, 0, exit_box.x1, BAR_H, down ? WHITE : BLACK);
    text(16, 2, "EXIT", down ? BLACK : WHITE, down ? WHITE : BLACK);
    down = pressed == HIT_SET;
    area(set_box.x0, 0, set_box.x1, BAR_H, down ? WHITE : BLACK);
    text(600, 2, "SET", down ? BLACK : WHITE, down ? WHITE : BLACK);
    text(clock_box.x0, 2, clock_text, BLACK, GRAY);
}

static void draw_dock(void)
{
    int i, x = DOCK_X + 8;

    if (clip.y1 <= DOCK_Y) return;
    area(DOCK_X, DOCK_Y, DOCK_X + DOCK_W, SCR_H, GRAY);
    for (i = 0; i < NDOCK; i++, x += 64) {
        draw_icon(x, DOCK_Y + 3, dock[i].icon, pressed == HIT_DOCK + i);
        if (is_open(dock[i].window))
            area(x + 20, DOCK_Y + 24, x + 28, DOCK_Y + 25, BLACK);
    }
}

static void tip_rect(int i, Rect *r)
{
    set_rect(r, DOCK_X - 16 + i * 64, TIP_Y, 96, 11);
}

static void draw_tip(void)
{
    Rect r;

    if (tip < 0) return;
    tip_rect(tip, &r);
    area(r.x0, r.y0, r.x1, r.y1, BLACK);
    text(r.x0 + ((12 - strlen(dock[tip].name)) / 2) * 8, r.y0 + 2,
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
        area(x1 - 28, y + 2, x1 - 12, y + TITLE_H - 2, down ? BLACK : WHITE);
        text(x1 - 24, y + 3, "x", down ? WHITE : BLACK, down ? BLACK : WHITE);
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
            paint_area(DOCK_X + 24 + i * 64, DOCK_Y + 24, 16, 1);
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
        return x >= r.x1 - 28 && x < r.x1 - 12 ? HIT_CLOSE : HIT_TITLE;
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
#ifdef ICON_CREDIT1
    text(x, y + 60, "Icons: " ICON_CREDIT1, BLACK, WHITE);
    text(x, y + 70, ICON_CREDIT2, BLACK, WHITE);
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
        "F1             This help",
        "F10            Exit to DOS",
    };
    int i;

    if (!have_mouse) text(x + 16, y + 7, "No mouse found.", BLACK, WHITE);
    else text(x + 16, y + 7, "The mouse does all of this too.", BLACK, WHITE);
    for (i = 0; i < sizeof lines / sizeof lines[0]; i++)
        text(x + 16, y + 22 + i * 10, lines[i], BLACK, WHITE);
}

/* ---- My Files window ------------------------------------------------- */

#define MAX_ENTRIES 160
#define ROWS   8
#define LIST_Y 18
#define ROW_H  10
#define LIST_W 304
#define SCROLL_X 320

typedef struct {
    char name[13];
    char folder;
    unsigned long size;
    unsigned date;
} Entry;

static Entry entries[MAX_ENTRIES];
static int nentries, files_top, files_sel, files_more;
static char path[68] = "C:\\";

static int entry_after(const Entry *a, const Entry *b)
{
    if (a->folder != b->folder) return b->folder;
    return strcmp(a->name, b->name) > 0;
}

/* Read the folder in path. Folders come first, then files, both by name. */
static void files_read(void)
{
    struct find_t f;
    char pattern[72];
    Entry e;
    unsigned err;
    int i;

    nentries = files_top = files_sel = files_more = 0;
    strcpy(pattern, path);
    strcat(pattern, "*.*");
    for (err = _dos_findfirst(pattern, _A_SUBDIR | _A_RDONLY, &f); !err;
         err = _dos_findnext(&f)) {
        if (!strcmp(f.name, ".")) continue;
        if (nentries == MAX_ENTRIES) { files_more = 1; break; }
        strcpy(e.name, f.name);
        e.folder = (f.attrib & _A_SUBDIR) != 0;
        e.size = f.size;
        e.date = f.wr_date;
        for (i = nentries; i > 0 && entry_after(&entries[i - 1], &e); i--)
            entries[i] = entries[i - 1];
        entries[i] = e;
        nentries++;
    }
}

static void files_draw(int x, int y)
{
    char buf[44], size[12];
    const Entry *e;
    int i, row, fg, bg;

    if (strlen(path) <= 40) {
        text(x + 16, y + 5, path, BLACK, WHITE);
    } else {
        text(x + 16, y + 5, "...", BLACK, WHITE);
        text(x + 40, y + 5, path + strlen(path) - 37, BLACK, WHITE);
    }
    area(x + 8, y + 15, x + windows[W_FILES].w - 8, y + 16, BLACK);

    for (row = 0; row < ROWS && files_top + row < nentries; row++) {
        int ry = y + LIST_Y + row * ROW_H;
        if (ry >= clip.y1 || ry + ROW_H <= clip.y0) continue;
        i = files_top + row;
        e = &entries[i];
        fg = i == files_sel ? WHITE : BLACK;
        bg = i == files_sel ? BLACK : WHITE;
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

    if (nentries > ROWS) {              /* 1Eh and 1Fh are up and down */
        text(x + SCROLL_X, y + LIST_Y + 2, " \x1E ", WHITE, BLACK);
        text(x + SCROLL_X, y + LIST_Y + ROWS * ROW_H - 10, " \x1F ",
             WHITE, BLACK);
    }
    if (files_more)
        sprintf(buf, "First %d items", nentries);
    else if (nentries)
        sprintf(buf, "%d of %d", files_sel + 1, nentries);
    else
        strcpy(buf, "Nothing here");
    text(x + 16, y + LIST_Y + ROWS * ROW_H + 6, buf, BLACK, WHITE);
}

static void files_paint(int from, int to)
{
    const Window *w = &windows[W_FILES];

    paint_area(w->x, w->y + TITLE_H + LIST_Y + from * ROW_H, w->w,
               (to - from) * ROW_H);
}

static void files_select(int i)
{
    int old = files_sel, top = files_top;

    if (i >= nentries) i = nentries - 1;
    if (i < 0) i = 0;
    if (i == old) return;
    files_sel = i;
    if (i < top) files_top = i;
    if (i >= top + ROWS) files_top = i - ROWS + 1;
    if (files_top != top) {
        files_paint(0, ROWS);
    } else {
        files_paint(old - top, old - top + 1);
        files_paint(i - top, i - top + 1);
    }
    files_paint(ROWS, ROWS + 2);        /* the "3 of 20" line */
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
    const Entry *e = &entries[files_sel];

    if (!nentries || !e->folder) return;
    if (!strcmp(e->name, "..")) { files_up(); return; }
    if (strlen(path) + strlen(e->name) + 2 > sizeof path) return;
    strcat(path, e->name);
    strcat(path, "\\");
    files_read();
    paint_window(W_FILES);
}

static void files_click(int x, int y)
{
    int row = y - LIST_Y;

    if (row < 0) return;
    row /= ROW_H;
    if (row >= ROWS) return;
    if (x >= SCROLL_X && x < SCROLL_X + 24) {
        if (row <= 1) files_select(files_sel - ROWS);
        else if (row >= ROWS - 2) files_select(files_sel + ROWS);
    } else if (x >= 8 && x < 8 + LIST_W && files_top + row < nentries) {
        files_select(files_top + row);
        if (double_click(files_sel)) files_open();
    }
}

static void files_key(unsigned key)
{
    switch (key >> 8) {
    case 0x48: files_select(files_sel - 1); break;
    case 0x50: files_select(files_sel + 1); break;
    case 0x49: files_select(files_sel - ROWS); break;   /* Page Up */
    case 0x51: files_select(files_sel + ROWS); break;   /* Page Down */
    case 0x47: files_select(0); break;                  /* Home */
    case 0x4F: files_select(nentries - 1); break;       /* End */
    case 0x1C: files_open(); break;                     /* Enter */
    case 0x0E: files_up(); break;                       /* Backspace */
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
    char mark[4] = "( )";

    text(x + 16, y + 8, "Desktop color", BLACK, WHITE);
    for (i = 0; i < NSETTINGS; i++) {
        int ry = y + SET_Y + i * SET_H + (i == NCOLORS ? 4 : 0);
        on = i < NCOLORS ? i == config.color : config.clock24;
        mark[0] = i < NCOLORS ? '(' : '[';
        mark[1] = on ? (i < NCOLORS ? 7 : 'x') : ' ';   /* 7 is a dot */
        mark[2] = i < NCOLORS ? ')' : ']';
        text(x + 16, ry, i == settings_sel ? "\x10" : " ", BLACK, WHITE);
        text(x + 32, ry, mark, BLACK, WHITE);
        text(x + 64, ry, i < NCOLORS ? colors[i].name : "24-hour clock",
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
