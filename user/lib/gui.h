#pragma once
#include "gfx.h"
#include "look.h"
// Window protocol: fixed-size messages over /run/desk; pixels live in a memfd shared with the desktop.
enum { M_WIN = 1, M_DAMAGE, M_TITLE, M_WALLPAPER, M_POWER, M_PLAIN, M_RAISE, M_FULL, M_KEY = 10, M_MOUSE, M_RESIZE, M_CLOSE, M_FOCUS, M_DROP, M_MOVE, M_MIN, M_MAX, M_SHOT, M_SHAPE, M_LOOK, M_NOTE, M_SCROLL };      // M_SCROLL: two fingers on the touchpad at a, b: c to the right, d up, in 1/120 of a step of a wheel, e: 1 when they are lifted. M_WIN: a, b size, d: 1 draws its own title, 2 starts maximized, 4 covers the screen, 8 lets pages run on by itself after M_SCROLL, 16 its picture is a buffer of the graphics chip, e: smallest size. The picture is shown when the first M_DAMAGE follows. M_MOVE: the title was pulled, or the edges in a. M_SHOT: take a screenshot. M_SHAPE: the pointer over this window: 0 arrow, 1 to 10 edges, 15 move, 16 cross. M_LOOK: the look or the language changed. M_NOTE: s holds a title, 64 bytes on a text, 200 bytes on an icon
#define PANEL_H 48                                                  // the taskbar
typedef struct { u32 type; s32 a, b, c, d, e; char s[232]; } msg;           // M_MOUSE: s[0] = modifier keys, d = wheel, more than 0 is up
enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_SUPER = 8 };
enum { K_ESC = 1, K_BS = 14, K_TAB = 15, K_ENTER = 28, K_SPACE = 57, K_F1 = 59, K_F4 = 62, K_F5 = 63, K_KPENTER = 96, K_HOME = 102, K_UP, K_PGUP, K_LEFT, K_RIGHT, K_END, K_DOWN, K_PGDN, K_INS, K_DEL };
typedef struct {
    int fd; surf s; rect dirty; bool focused; int mods; void *map; u64 maplen; char title[64]; const char *icon;
    void (*key)(int code, int mods, int ch); void (*mouse)(int x, int y, int buttons, int changed, int wheel);      // wheel: points to move, 60 for a step of a wheel, more than 0 is up
    void (*resized)(void); void (*closed)(void); void (*draw)(void); void (*focus)(bool); void (*drop)(int x, int y, bool self); void (*looked)(void); int flags; bool desk;      // desk: the layer of icons on the wallpaper
} window;
extern window win;
bool win_open(const char *title, int w, int h); void win_title(const char *t); void win_plain(bool on); void win_damage(rect r); void win_redraw(void); bool hover(rect r); bool hover_moved(int x, int y);
void win_flush(void);                                               // draw if win_redraw was called, then push damage to the desktop
bool win_dispatch(void);                                            // handle pending messages; false when the desktop went away
_Noreturn void win_loop(void); int desk_connect(void); int desk_send(int fd, const msg *m, int passfd);
void clip_set(const char *s, u64 n); char *clip_get(void); void clip_png_set(const void *p, u64 n); char *clip_png(u64 *n); int launch(char *const *argv); void conf_get(const char *key, char *out, int cap); void conf_set(const char *key, const char *val);
// The menu of the right mouse button, and a question in the middle of the window. Feed them first; they answer with the chosen id, or -1 when they were not open.
typedef struct { const char *label, *key; int id; bool off, mark; } item;     // no label: a line between groups
void menu_show(int x, int y, const item *it, int n); int menu_mouse(int x, int y, int btn, int chg); int menu_key(int code, int ch); void menu_paint(void); bool menu_open(void);
void ask_show(const char *title, const char *text, const char *yes, bool danger); int ask_mouse(int x, int y, int btn, int chg); int ask_key(int code, int ch); void ask_paint(void);     // 1 yes, 2 no, 0 still open; yes = 0: only an OK button
void notify(const char *title, const char *text, const char *icon); bool wallpaper_set(const char *path); bool open_path(const char *path);                                   // open a file or folder with the right application
// Shared look
void icon_draw(surf *s, int x, int y, int size, const char *name);  // folder file image text term gear edit power globe drive desktop search
bool button(rect r, const char *label, bool primary, bool hover);
const char *file_icon(const char *name, u32 mode); void fmt_size(char *b, int n, u64 v);
void path_show(const char *path, char *out, int cap);               // /D/x -> D: > x
void disk_usage(u64 *total, u64 *avail);
// Search index
typedef struct { u32 name, fold, parent, mode, mtime; u64 size; } sent;   // offsets into the two string pools
extern sent *six; extern int nsix; extern char *snames, *sfold;
void index_refresh(void); int fold(const char *in, char *out, int cap); void index_path(int i, char *out, int cap); int match_score(const char *folded, char *const *words, int nw);
int win_steps(int wheel, int per);                                  // for lines and other whole steps: how many of them the wheel has moved, "per" points each
