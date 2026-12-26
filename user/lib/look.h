#pragma once
#include "u.h"
// How everything looks and which language it speaks. Settings writes the choice to /root/.config/desk, the desktop tells every window (M_LOOK).
struct look {
    const char *name, *like;                                          // like: what it resembles, for Settings
    bool light; u32 bg, panel, card, hover, line, text, dim, acc, red, field;       // the inside of windows; field: where text is typed
    u8 rad, buttons, bar; bool middle, genie;                         // corners; buttons: 0 flat, 1 glossy, 2 dots on the left, 3 dots on the right; bar: 0 names, 1 pictures in the middle, 2 a dock, 3 big pictures on the left; edge: width of the glass around a window; shine: streaks of light on the glass; middle: centred titles; genie: windows are sucked into the bar
    u32 title, title2, ttext, ttext2, tray, btext, bdim, pop; u8 edge; bool shine;      // titles of the active window and the others, the taskbar, menus. Not solid: the wallpaper shines through
};
extern struct look look; extern const struct look looks[]; extern const int nlooks; extern int lang; extern bool moves, sheer;      // moves: windows and menus are animated, sheer: see-through surfaces
void look_load(void); void look_dark(void);                          // look_dark: the colors of the first look whatever was chosen, for programs that draw over the screen
const char *T(const char *english);                                  // the same in the chosen language
extern const char *const langs[][2]; extern const int nlangs;        // short name, own name
#define SEE(c, a) (((c) & 0xffffff) | (u32)(a) << 24)
#define C_BG look.bg
#define C_PANEL look.panel
#define C_CARD look.card
#define C_HOVER look.hover
#define C_LINE look.line
#define C_TEXT look.text
#define C_DIM look.dim
#define C_ACC look.acc
#define C_RED look.red
#define C_FIELD look.field
#define C_SEL SEE(look.acc, 0x60)
#define POP(a) SEE(look.pop, sheer ? look.light ? 0xa8 : 0x9c : 255)      // the tint of menus
#define HI(a) SEE(look.light ? 0 : 0xffffff, a)                      // a veil that sets something apart from what is below
