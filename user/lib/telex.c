// Vietnamese Telex. The keys of the current word are kept; each key renders the word again and the caller writes the difference.
// A word that cannot be Vietnamese is left as it was typed, at once: "window", "text" and "facebook" need no care. The same mark twice takes it back: "ww" is w, "ass" is as.
#include "telex.h"
static const char *const V[12] = {"aàảãáạ", "ăằẳẵắặ", "âầẩẫấậ", "eèẻẽéẹ", "êềểễếệ", "iìỉĩíị", "oòỏõóọ", "ôồổỗốộ", "ơờởỡớợ", "uùủũúụ", "ưừửữứự", "yỳỷỹýỵ"};
static int vrow(char b, int mark) { switch (b) { case 'a': return mark; case 'e': return mark == 2 ? 4 : 3; case 'i': return 5; case 'o': return mark == 2 ? 7 : mark == 1 ? 8 : 6; case 'u': return mark ? 10 : 9; case 'y': return 11; } return -1; }
static u32 upper(u32 c) { return c >= 'a' && c <= 'z' ? c - 32 : c >= 0xe0 && c <= 0xfe && c != 0xf7 ? c - 32 : c == 0x1b0 ? 0x1af : (c >= 0x100 && c < 0x130) || (c >= 0x1ea0 && c < 0x1f00) || c == 0x169 ? c & ~1u : c == 0x1a1 ? 0x1a0 : c; }
// Syllables. In the ends below A is ă, Z â, E ê, O ô, W ơ and U ư.
static const char starts[] = " b c ch d g gh gi h k kh l m n ng ngh nh p ph qu r s t th tr v x ";
static const char ends[] = " a ac ach ai ak am an ang anh ao ap at au ay Ac Ak Am An Ang Ap At Zc Zm Zn Zng Zp Zt Zu Zy ec em en eng eo ep et Ech Em En Enh Ep Et Eu ia ich im in inh ip it iu iEc iEm iEn iEng iEp iEt iEu "
    "oc oi om on ong op ot oac oach oai oam oan oang oanh oao oap oat oay oAc oAm oAn oAng oAt oen oeo oet Oc Oi Om On Ong Op Ot Wi Wm Wn Wp Wt ua uc ui um un ung up ut uZn uZng uZt uZy uEch uEnh uOc uOi uOm uOn uOng uOt "
    "uy uya uych uyn uynh uyp uyt uyu uyEn uyEt Ua Uc Ui Um Un Ung Up Ut Uu UWc UWi UWm UWn UWng UWp UWt UWu y ", yends[] = " yEm yEn yEng yEt yEu ", quends[] = " yEn yEt ynh yt yn ych yp yu ya ";
struct let { char b; u8 up, mark; bool solo; };                      // mark: 1 horn or bowl, 2 roof; solo: this ư came from the key w alone
struct word { struct let w[64]; int k, tone; bool dd; };
static bool VOW(char c) { return c && strchr("aeiouy", c); }
static bool fits(const char *list, const struct let *w, int n) {      // is this the beginning of an end in the list? A mark may still be missing, but not a wrong one be there
    for (const char *p = list; *++p;) { int i = 0; for (; i < n && *p != ' '; i++, p++) { char b = *p == 'A' || *p == 'Z' ? 'a' : *p == 'W' || *p == 'O' ? 'o' : *p == 'E' ? 'e' : *p == 'U' ? 'u' : *p; int m = *p == 'A' || *p == 'W' || *p == 'U' ? 1 : *p == 'Z' || *p == 'O' || *p == 'E' ? 2 : 0; if (b != w[i].b || (w[i].mark && w[i].mark != m)) break; } if (i == n) return true; while (*p != ' ') p++; }
    return false;
}
static int start_of(const struct word *x) { int s = 0; while (s < x->k && !VOW(x->w[s].b)) s++; if (s == 1 && x->w[0].b == 'q' && x->k > 1 && x->w[1].b == 'u') s = 2; return s; }      // where the vowels begin
static bool possible(const struct word *x) {
    int s = start_of(x), k = x->k; char a[8] = " "; if (s > 3) return false; for (int i = 0; i < s; i++) a[i + 1] = x->w[i].b; const struct let *r = x->w + s; int n = k - s;
    if (!n) return strstr(starts, a) != 0; a[s + 1] = ' '; a[s + 2] = 0; if (s && !strstr(starts, a)) return false;
    char f = r[0].b, o = x->w[0].b; if (s == 1 && o == 'c' && strchr("eiy", f)) return false; if (x->w[s - 1 < 0 ? 0 : s - 1].b == 'h' && s > 1 && x->w[s - 2].b == 'g' && strchr("aouy", f)) return false;
    char l = r[n - 1].b, l2 = n > 1 ? r[n - 2].b : 0; if (x->tone && x->tone < 4 && (strchr("cptk", l) || (l == 'h' && l2 == 'c'))) return false;       // only the sharp and the heavy tone before c, ch, p, t
    if (fits(ends, r, n)) return true; if (f == 'y' && !s && fits(yends, r, n)) return true; if (f == 'y' && o == 'q' && fits(quends, r, n)) return true;
    return s == 1 && o == 'g' && f == 'i' && n > 1 && (VOW(r[1].b) ? fits(ends, r + 1, n - 1) : false);
}
static int render(const struct word *x, u32 *out) {
    int k = x->k, s = start_of(x); const struct let *w = x->w; if (s == 1 && w[0].b == 'g' && k > 2 && w[1].b == 'i' && VOW(w[2].b)) s++;
    int e = s; while (e < k && VOW(w[e].b)) e++; int at = -1; for (int j = s; j < e; j++) if (w[j].mark) at = j;
    if (at < 0 && e > s) at = e - s == 1 ? s : e < k ? e - 1 : e - s == 2 ? s : s + 1;
    bool huo = e == k && e - s == 2 && w[s].b == 'u' && w[s].mark && w[s + 1].b == 'o' && s && w[s - 1].b == 'h' && (s == 1 || w[0].b == 't' || w[0].b == 'k');       // thuở, huơ: no horn on the u until something follows
    for (int j = 0; j < k; j++) { u32 c = w[j].b; int r = VOW(w[j].b) ? vrow(w[j].b, huo && j == s ? 0 : w[j].mark) : -1; if (r >= 0) { const char *p = V[r]; for (int q = 0; q <= (j == at ? x->tone : 0); q++) c = utf8_get(&p); } else if (!j && x->dd) c = 0x111; out[j] = w[j].up ? c == 0x111 ? 0x110 : upper(c) : c; }
    return k;
}
static int as_typed(const char *raw, int n, u32 *out) {               // đ stays in short forms without a vowel: đc, HĐQT
    int k = 0; bool vow = false, dd = false; for (int i = 0; i < n; i++) { vow |= VOW(raw[i] | 32); if (!vow && !dd && (raw[i] | 32) == 'd' && i + 1 < n && (raw[i + 1] | 32) == 'd') { dd = true; if (i + 2 < n && (raw[i + 2] | 32) == 'd') { out[k++] = raw[i]; i++; } else out[k++] = raw[i++] & 32 ? 0x111 : 0x110; continue; } out[k++] = raw[i]; }
    return k; }
int telex_word(const char *raw, int n, u32 *out) {
    struct word x = {0}, y; bool lit = false;                        // lit: a mark was taken back, the rest is plain text
    for (int i = 0; i < n && x.k < 62; i++) {
        char c = raw[i], l = c | 32; struct let me = {l, !(c & 32), 0, false}; if (lit) { x.w[x.k++] = me; continue; }
        int s = start_of(&x), e = s, t = l == 'f' ? 1 : l == 'r' ? 2 : l == 'x' ? 3 : l == 's' ? 4 : l == 'j' ? 5 : 0; while (e < x.k && VOW(x.w[e].b)) e++; bool vow = e > s, used = false; y = x; struct let *w = y.w;
        if (t && vow) { if (x.tone == t) { x.tone = 0; x.w[x.k++] = me; lit = true; continue; } y.tone = t; used = true; }
        else if (l == 'z' && x.tone) { y.tone = 0; used = true; }
        else if (l == 'd' && x.k && w[0].b == 'd') { if (x.dd) { x.dd = false; x.w[x.k++] = me; lit = true; continue; } y.dd = used = true; }
        else if (l == 'a' || l == 'e' || l == 'o') { int j = e - 1; while (j >= s && w[j].b != l && strchr("iuy", w[j].b)) j--; if (j >= s && w[j].b == l) { if (w[j].mark == 2) { x.w[j].mark = 0; x.w[x.k++] = me; lit = true; continue; } w[j].mark = 2; if (l != 'e' && j > s && w[j - 1].b == 'u') w[j - 1].mark = 0; used = true; } }
        else if (l == 'w') {
            int j = e - 1, two = 0; while (j >= s && !strchr("aou", w[j].b)) j--;
            for (int q = s; q + 1 < e; q++) if (w[q].b == 'u') { if (w[q + 1].b == 'o') { j = q; two = 1; break; } if (w[q + 1].b == 'a' || w[q + 1].b == 'u') { j = q; break; } }       // ươ, ưa, ưu
            if (j >= s) {
                if (w[j].mark == 1 && (!two || w[j + 1].mark == 1)) { if (w[j].solo) { if (x.k > j + 1) return as_typed(raw, n, out); x.w[j].b = 'w'; x.w[j].mark = 0; } else { x.w[j].mark = 0; if (two) x.w[j + 1].mark = 0; x.w[x.k++] = me; } lit = true; continue; }
                w[j].mark = 1; if (two) w[j + 1].mark = 1; used = true;
            } else if (!vow) { w[y.k++] = (struct let){'u', me.up, 1, true}; used = true; }
        }
        if (!used || !possible(&y)) { y = x; w = y.w; w[y.k++] = me; }
        for (int q = s; q + 2 < y.k; q++) if (w[q].b == 'u' && w[q + 1].b == 'o' && w[q].mark + w[q + 1].mark == 1) w[q].mark = w[q + 1].mark = 1;       // ưon: the o gets its horn as soon as something follows
        x = y; if (!possible(&x)) return as_typed(raw, n, out);
    }
    return render(&x, out);
}
// --- the word at the cursor, and the one before it, so that Backspace can go back into it
static struct state { char raw[64]; u32 shown[64]; int nraw, nshown; bool dull; } cur, prev; static int gap;      // dull: letters are only passed on until the word ends; gap: characters between the two words
int telex_key(int c, int *del, u32 *out) {
    *del = 0; out[0] = c; if (!cur.dull && cur.nraw > 60) cur.dull = true; if (cur.dull) { if (cur.nshown < 64) cur.shown[cur.nshown] = c; cur.nshown++; return 1; }
    cur.raw[cur.nraw++] = c; u32 o[64]; int n = telex_word(cur.raw, cur.nraw, o), same = 0; while (same < n && same < cur.nshown && o[same] == cur.shown[same]) same++;
    *del = cur.nshown - same; memcpy(out, o + same, (n - same) * 4); memcpy(cur.shown, o, n * 4); cur.nshown = n; return n - same;
}
static bool stands(const char *raw, int n) { u32 o[64]; return telex_word(raw, n, o) == cur.nshown && !memcmp(o, cur.shown, cur.nshown * 4); }
void telex_back(void) {
    if (!cur.nshown) { if (gap && !--gap) cur = prev; return; }
    if (!--cur.nshown) { memset(&cur, 0, sizeof cur); return; } if (cur.dull) return;
    for (int p = cur.nraw - 1; p > 0; p--) if (stands(cur.raw, p)) { cur.nraw = p; return; }
    char r[64]; int n = 0, tone = 0; for (int i = 0; i < cur.nshown && n < 58; i++) {      // other keys that lead to the same word
        u32 c = cur.shown[i]; bool up = false, hit = false; if (c < 128) { r[n++] = c; continue; } if (c == 0x111 || c == 0x110) { r[n++] = c & 1 ? 'd' : 'D'; r[n++] = 'd'; continue; }
        for (int u = 0; u < 2 && !hit; u++) for (int v = 0; v < 12 && !hit; v++) { const char *p = V[v]; for (int t = 0; t < 6; t++) { u32 k = utf8_get(&p); if ((u ? upper(k) : k) == c) { hit = true; up = u; if (t) tone = t; char b = "aaaeeiooouuy"[v]; r[n++] = up ? b - 32 : b; if (v == 1 || v == 8 || v == 10) r[n++] = 'w'; if (v == 2 || v == 4 || v == 7) r[n++] = b; break; } } } }
    if (tone) r[n++] = "\0frxsj"[tone]; if (stands(r, n)) { memcpy(cur.raw, r, n); cur.nraw = n; } else cur.dull = true;
}
void telex_break(bool visible) { if (!visible) gap = 0; else if (cur.nshown) { prev = cur; gap = 1; } else if (gap) gap++; memset(&cur, 0, sizeof cur); }
