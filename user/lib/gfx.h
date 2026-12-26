#pragma once
#include "u.h"
// 32-bit 0xAARRGGBB drawing into plain memory. All drawing is clipped to the surface's clip rectangle.
typedef struct { int x, y, w, h; } rect;
typedef struct { u32 *px; int w, h, stride; rect clip; } surf;
rect rect_and(rect a, rect b); rect rect_or(rect a, rect b); static inline bool rect_has(rect r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
surf surf_new(int w, int h); surf surf_wrap(u32 *px, int w, int h, int stride); surf surf_clip(surf s, rect r);
void fill(surf *s, rect r, u32 c); void round_rect(surf *s, rect r, int rad, u32 c); void round_frame(surf *s, rect r, int rad, u32 c);
void blit(surf *d, int x, int y, const surf *s, rect from); void blit_alpha(surf *d, int x, int y, const surf *s, rect from);
void shadow(surf *s, rect r, int size, int alpha); void line(surf *s, float x0, float y0, float x1, float y1, float w, u32 c);
void halo(surf *s, rect r, int rad, float gap, float w, int glow, u32 c); void surf_blur(surf *d, const surf *s, int radius); void round_corners(surf *s, rect r, int rad, u32 *save, bool restore);
void surf_scale(surf *d, const surf *s);                            // cover-fit, bilinear with box prefilter
typedef struct font font;
font *font_open(const char *path); extern font *f_sans, *f_bold, *f_mono; void fonts_init(void);
int text(surf *s, font *f, int size, int x, int base, u32 c, const char *str);         // returns the new x
int text_n(surf *s, font *f, int size, int x, int base, u32 c, const char *str, int bytes);
int text_w(font *f, int size, const char *str, int bytes);          // bytes < 0: whole string
void glyph_draw(surf *s, font *f, int size, int x, int base, u32 c, u32 code); int glyph_w(font *f, int size, u32 code);
int font_ascent(font *f, int size); int font_height(font *f, int size);
bool image_load(const char *path, surf *out);                       // PNG, JPEG, BMP
u8 *png_make(const surf *s, u64 *len); u64 deflate(const u8 *in, u64 n, u8 *out);
// Glass and light, see glass.c
extern const surf *glass_alone; void frost(surf *s, rect r); void streaks(surf *s, rect r); void glassy(surf *s, rect r, int rad, u32 tint); u32 pale(u32 c); void gleam(surf *s, rect r, int rad, int cx, int cy, int far, u32 c, int a);
void plate(surf *s, rect r, int rad, int a, int x, int y); void row_back(surf *s, rect r, int rad, bool on, bool hot);
