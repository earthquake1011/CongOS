// Vietnamese Telex. The raw keystrokes of the current word are kept; each key re-renders the word and the caller sends the difference.
#include "u.h"
static const char *const V[12] = {"aàảãáạ", "ăằẳẵắặ", "âầẩẫấậ", "eèẻẽéẹ", "êềểễếệ", "iìỉĩíị", "oòỏõóọ", "ôồổỗốộ", "ơờởỡớợ", "uùủũúụ", "ưừửữứự", "yỳỷỹýỵ"};
static int vrow(char b, int mark) { switch (b) { case 'a': return mark; case 'e': return mark == 2 ? 4 : 3; case 'i': return 5; case 'o': return mark == 2 ? 7 : mark == 1 ? 8 : 6; case 'u': return mark ? 10 : 9; case 'y': return 11; } return -1; }
static u32 upper(u32 c) { return c >= 'a' && c <= 'z' ? c - 32 : c >= 0xe0 && c <= 0xfe && c != 0xf7 ? c - 32 : c == 0x1b0 ? 0x1af : (c >= 0x100 && c < 0x130) || (c >= 0x1ea0 && c < 0x1f00) || c == 0x169 ? c & ~1u : c == 0x1a1 ? 0x1a0 : c; }
int telex_word(const char *raw, int n, u32 *out) {
    struct { char b; u8 up, mark; } w[40]; int k = 0, tone = 0; bool dd = false, lit = false;
#define VOW(c) (strchr("aeiouy", c) && (c))
    for (int i = 0; i < n && k < 38; i++) {
        char c = raw[i], l = c | 32; bool up = !(c & 32), used = false; int t = l == 'f' ? 1 : l == 'r' ? 2 : l == 'x' ? 3 : l == 's' ? 4 : l == 'j' ? 5 : 0; bool vow = false; for (int j = 0; j < k; j++) vow |= VOW(w[j].b);
        if (lit) goto add;
        if (t && vow) { if (tone == t) { tone = 0; lit = true; } else { tone = t; used = true; } }
        else if (l == 'z' && tone) { tone = 0; used = true; }
        else if (l == 'd' && k && w[0].b == 'd') { if (dd) { dd = false; lit = true; } else { dd = true; used = true; } }
        else if (l == 'a' || l == 'e' || l == 'o') { for (int j = k - 1; j >= 0; j--) if (w[j].b == l) { bool ok = true; for (int q = j + 1; q < k; q++) if (VOW(w[q].b) && w[q].b != 'i' && w[q].b != 'u' && w[q].b != 'y') ok = false; if (!ok) break; if (w[j].mark == 2) { w[j].mark = 0; lit = true; } else { w[j].mark = 2; used = true; } break; } }
        else if (l == 'w') {
            for (int j = k - 1; j >= 0 && !used && !lit; j--) if (strchr("aou", w[j].b)) {
                if (w[j].mark == 1) { w[j].mark = 0; if (j && w[j - 1].b == 'u') w[j - 1].mark = 0; lit = true; break; }
                if (w[j].b == 'a' && j && w[j - 1].b == 'u' && !(j > 1 && w[j - 2].b == 'q')) j--;      // ưa
                w[j].mark = 1; if (w[j].b == 'o' && j && w[j - 1].b == 'u' && !(j > 1 && w[j - 2].b == 'q')) w[j - 1].mark = 1; used = true;
            }
            if (!used && !lit && !vow) { w[k].b = 'u'; w[k].up = up; w[k++].mark = 1; used = true; }
        }
    add:
        if (!used) { w[k].b = l; w[k].up = up; w[k].mark = 0; if (l == 'o' && 0) w[k].mark = 0; k++; }
    }
    int s = 0; while (s < k && !VOW(w[s].b)) s++;
    if (s && s + 1 < k && ((w[s - 1].b == 'q' && w[s].b == 'u') || (w[s - 1].b == 'g' && w[s].b == 'i' && VOW(w[s + 1].b)))) s++;
    int e = s; while (e < k && VOW(w[e].b)) e++;
    int at = -1; for (int j = s; j < e; j++) if (w[j].mark) at = j;
    if (at < 0 && e > s) at = e - s == 1 ? s : e < k ? e - 1 : e - s == 2 ? s : s + 1;
    for (int j = 0; j < k; j++) { u32 c = w[j].b; int r = VOW(w[j].b) ? vrow(w[j].b, w[j].mark) : -1; if (r >= 0) { const char *p = V[r]; for (int q = 0; q <= (j == at ? tone : 0); q++) c = utf8_get(&p); } else if (!j && dd) c = 0x111; out[j] = w[j].up ? c == 0x111 ? 0x110 : upper(c) : c; }
    return k;
}
