// The looks to choose from, and the words in other languages.
#include "gui.h"
const struct look looks[] = {
    {"CongOS", "Dark and calm", false, 0xff1b1e25, 0xff23272f, 0xff2b303a, 0xff363c48, 0xff3b4250, 0xffe6e9ef, 0xff98a1b2, 0xff4c8dff, 0xffe5534b, 0xff14171d, 10, 0, 0, false, false, 0x9c262b35, 0x941f232b, 0xffe6e9ef, 0xffaab2c2, 0x8c161a21, 0xffe6e9ef, 0xff98a1b2, 0xff1b1f27},
    {"Aero", "Like Windows 7", true, 0xfffbfcfe, 0xffeef3fa, 0xffe2ebf6, 0xffcfe0f5, 0xffc3cfde, 0xff1a2230, 0xff5d6b80, 0xff2f86d6, 0xffd0402f, 0xffffffff, 8, 1, 0, false, false, 0x5ca9cdf2, 0x7cd3e0ee, 0xff0d1a2b, 0xff44525f, 0x7812304f, 0xffffffff, 0xffc3d3e6, 0xfff1f6fc},
    {"Aqua", "Like macOS", true, 0xffffffff, 0xfff3f3f6, 0xffe9e9ee, 0xffdcdce3, 0xffd2d2d9, 0xff1d1d1f, 0xff6e6e76, 0xff0a7aff, 0xffff5f57, 0xffffffff, 12, 2, 2, true, true, 0xacececef, 0xb8f6f6f8, 0xff2c2c30, 0xff85858e, 0x60f4f4f8, 0xff1d1d1f, 0xff4a4a52, 0xfff6f6f9},
    {"Fluent", "Like Windows 11", true, 0xfffafafa, 0xfff1f3f6, 0xffe8ebf0, 0xffdbe1e9, 0xffd3d8e0, 0xff1b1b1f, 0xff62666e, 0xff0067c0, 0xffc42b1c, 0xffffffff, 9, 0, 1, false, false, 0x98eef2f8, 0xb0f3f5f8, 0xff1b1b1f, 0xff6c717a, 0x8ceaf0f7, 0xff1b1b1f, 0xff50555e, 0xfff5f7fa},
    {"Ember", "Like Ubuntu", false, 0xff2a2a2a, 0xff323232, 0xff3b3b3b, 0xff494949, 0xff4d4d4d, 0xfff4f2f0, 0xffb0aaa6, 0xffe95420, 0xffc7162b, 0xff1f1f1f, 12, 3, 1, true, false, 0xc4303030, 0xc0272727, 0xfff7f5f3, 0xffaaa49f, 0x84221018, 0xfff7f5f3, 0xffc4bab6, 0xff2b2628},
    {"Midnight", "Black, with violet", false, 0xff0b0b10, 0xff121219, 0xff1b1b26, 0xff282838, 0xff2b2b3b, 0xffecebf5, 0xff8f8da6, 0xff8b6cff, 0xffff5470, 0xff060609, 12, 0, 1, true, true, 0x880e0e18, 0x9c0a0a10, 0xffecebf5, 0xff8d8ba2, 0x70080810, 0xffecebf5, 0xffa3a1ba, 0xff101018},
    {"Seven", "Windows 7, clear glass", true, 0xffffffff, 0xfff0f5fb, 0xffe4edf8, 0xffcde4fb, 0xffc6d3e2, 0xff14202e, 0xff56677c, 0xff2a8dd4, 0xffd23a26, 0xffffffff, 8, 1, 3, false, false, 0x3c8fc0ee, 0x5ccbdbea, 0xff081420, 0xff3a4857, 0x54163656, 0xffffffff, 0xffd4e2f0, 0xffeff5fc, 7, true},
};
const int nlooks = NELEM(looks); struct look look = {0}; int lang; bool moves = true, sheer = true; const char *const langs[][2] = {{"en", "English"}, {"vi", "Tiếng Việt"}}; const int nlangs = NELEM(langs);
void look_dark(void) { look = looks[0]; }
void look_load(void) {
    char b[8]; conf_get("theme", b, 8); int k = strtol(b, 0, 10); look = looks[k > 0 && k < nlooks ? k : 0]; conf_get("moves", b, 8); moves = *b != '0'; conf_get("sheer", b, 8); sheer = *b != '0';
    conf_get("lang", b, 8); lang = 0; for (int i = 0; i < nlangs; i++) if (!strcmp(b, langs[i][0])) lang = i; if (!sheer) { look.title |= 0xff000000; look.title2 |= 0xff000000; look.tray |= 0xff000000; }
}
static const char *const vi_[][2] = {
#include "vi.h"
};
const char *T(const char *en) {
    if (!lang || !en) return en; enum { N = 1024 }; static u16 at[N]; static bool made; if (!made) { made = true; for (int i = 0; i < NELEM(vi_); i++) { u32 h = 5381; for (const char *p = vi_[i][0]; *p; p++) h = h * 33 + (u8)*p; while (at[h % N]) h++; at[h % N] = i + 1; } }
    u32 h = 5381; for (const char *p = en; *p; p++) h = h * 33 + (u8)*p; for (; at[h % N]; h++) if (!strcmp(vi_[at[h % N] - 1][0], en)) return vi_[at[h % N] - 1][1]; return en;
}
