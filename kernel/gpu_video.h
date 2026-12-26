// The video part (VCN 2.2) of AMD's Renoir and Lucienne chips, which decodes H.264, HEVC and VP9. It has no power until the chip's power processor gives it some; included after gpu_core.h, by
// kernel/drm.c and by tools/gpu/video.c. After Linux's vcn_v2_0.c, amdgpu_vcn.c and smu_v12_0.c, Copyright Advanced Micro Devices, Inc., MIT licence; its text is in kernel/display.c.
#pragma once
#define UVD(r) (0x7e00 + (r))
#define SMU(r) (0x16000 + (r))
enum { V_VID = 71 * MB, VS_STACK = V_VID, VS_CONTEXT = V_VID + 0x20000, VS_SHARED = V_VID + 0xa0000, VS_RING = V_VID + 0xa4000, VS_OTHER = V_VID + 0xa8000, VS_WHERE = V_VID + 0xb0000, VRINGORDER = 14, VWORDS = (1 << VRINGORDER) / 4, VNOTE = 64,      // VNOTE: where in G.note, in words, the number of the last finished job stands
    SMU_VERSION = 2, SMU_VIDEO_OFF = 0xb, SMU_VIDEO_ON = 0xc };
static struct { bool on, broken; u32 wp, sent; u64 fw; u32 size; } vid;      // fw: where the security processor has put the firmware; 0: not loaded
// The power processor also sets clocks and voltages. These three messages are all that is ever sent to it: which version it is, and power for the video part on and off.
static u32 smu(u32 what) {                                           // 1: done
    if (what != SMU_VERSION && what != SMU_VIDEO_OFF && what != SMU_VIDEO_ON) return 0; for (int k = 0; k < 2; k++) { int i = 0; while (!gr(SMU(0x29a)) && ++i < 2000) g_ms(1); u32 a = gr(SMU(0x29a)); if (!a) { g_say("gpu: the power processor is busy or does not listen\n"); return 0; } if (k) return a; gw(SMU(0x29a), 0); gw(SMU(0x292), 0); gw(SMU(0x282), what); } return 0; }
static bool v_wait(u32 r, u32 mask, u32 v, int ms) { for (int i = 0; i <= ms; i++) { if ((gr(r) & mask) == v) return true; g_ms(1); } return false; }
static void video_state(const char *why) { g_say("gpu: video, %s: status %x, power %x %x, memory %x, reset %x, ring %x of %x, done %u of %u\n", why, gr(UVD(0x26f)), gr(UVD(1)), gr(UVD(4)), gr(UVD(0x227)), gr(UVD(0x260)), gr(UVD(0x264)), vid.wp, ((volatile u32 *)G.note)[VNOTE], vid.sent); }
static bool vfinished(u64 n) { return (s32)(((volatile u32 *)G.note)[VNOTE] - (u32)n) >= 0; }
static void video_give_up(void) { ((volatile u32 *)G.note)[VNOTE] = vid.sent; }      // nobody waits for ever for what never comes
static void video_where(u32 lo, u32 hi, u32 size) { vid.fw = (u64)hi << 32 | lo; vid.size = size; for (u32 i = 0; i < 0xb0000 / 4; i++) gv[V_VID / 4 + i] = 0; gv[VS_WHERE / 4] = 0x56434e32;      // its memory is cleared only here: what it has written there it wants to find again
    gv[VS_WHERE / 4 + 1] = lo; gv[VS_WHERE / 4 + 2] = hi; gv[VS_WHERE / 4 + 3] = size; }
static void video_find(void) { u32 *w = (u32 *)gv + VS_WHERE / 4; vid.fw = 0; if (w[0] == 0x56434e32 && w[3] < MB && w[2] == (u32)(G.mc >> 32)) { vid.fw = (u64)w[2] << 32 | w[1]; vid.size = w[3]; } }      // loaded by the kernel before us
// The part switches its own pieces on for a picture and off after it. For that it gets a list of its settings, which the security processor puts where the part finds it each time it wakes; the registers
// themselves are partly locked. Numbers of registers in the list are the part's own.
static void video_off(void) {
    if (!vid.on) return; vid.on = false; if (!v_wait(UVD(4), 3, 1, 200)) video_state("not idle, switched off all the same"); gmask(UVD(4), 4, 0); gw(UVD(0), 0xaaaaa); if (!v_wait(UVD(1), 0xfffff, 0xaaaaa, 100)) video_state("keeps its power"); u32 a = smu(SMU_VIDEO_OFF); if (a != 1) g_say("gpu: the power processor answers %x to video off\n", a); video_give_up(); }
static bool video_on(void) {
    if (vid.on) return true; if (vid.broken || !vid.fw) return false; u32 a = smu(SMU_VIDEO_ON); if (a != 1) { g_say("gpu: the power processor answers %x to video on\n", a); vid.broken = true; return false; } vid.on = true;
    gmask(UVD(4), 3, 1); gw(UVD(0), 0xaaaaa); if (!v_wait(UVD(1), 0xfffff, 0xaaaaa, 100)) { video_state("its pieces do not go to rest"); goto bad; } gmask(UVD(4), 1u << 31, 1u << 31); gw(UVD(0x264), 0); gw(UVD(0x16), 0); gw(UVD(0x265), 0); gmask(UVD(4), 0x104, 0x104);      // kept asleep until it has its settings: an old difference between the pointers would wake it too early
   
    gv[VS_SHARED / 4] = 1 << 8; gv_done(); u32 m = 1 << 6 | 2 << 12 | 3 << 18 | 4 << 24; u64 c = G.mc + VS_CONTEXT, sh = G.mc + VS_SHARED;
    const u32 list[][2] = {{0x1ec, 1 | 1 << 2 | 4 << 6}, {0x1ea, 0}, {0x5a4, 1}, {0x5a6, 0}, {0x258, 0xff << 20 | 0x200 | 0x20000}, {0x200, 0}, {0x226, 0x100 | 0x200 | 0x4000 | 0x1000 | 0x2000 | 0x200000 | 8 | 0x100000}, {0x237, 2 << 3}, {0x239, m}, {0x23b, m}, {0x23d, 1 << 3 | 2 << 6},
        {0x61f, 0}, {0x61e, 0}, {0x242, 0}, {0x243, 0}, {0x5ac, 0}, {0x5ad, 0}, {0x244, 0}, {0x245, 0x20000}, {0x5b0, c}, {0x5b1, c >> 32}, {0x246, 0}, {0x247, 0x80000}, {0x623, sh}, {0x622, sh >> 32}, {0x254, 0}, {0x255, 0x1000}, {0x4a, (gr(GC(0x63e)) & ~0xf3e777ffu) | 0x22010042},      // where firmware and stack lie the security processor knows
        {0x26c, 0x10}, {0x26b, 3}, {0x260, 0}, {0x1fd, 0x1f << 17}, {0x200, 2}}; u32 l[NELEM(list) * 2]; for (u32 i = 0; i < NELEM(list); i++) { l[i * 2] = list[i][0] < 0x80 ? 0xc000 + list[i][0] : list[i][0] - 0x80; l[i * 2 + 1] = list[i][1]; }
    if (!psp_open()) goto bad; bool ok = psp_give("video settings", (u8 *)l, sizeof l, 49); psp_close(); if (!ok) goto bad;
    gw(UVD(0x269), VRINGORDER | 1 << 8 | 1 << 16 | 1 << 24 | 1 << 28); volatile u8 *q = (volatile u8 *)gv + VS_SHARED + 57; u64 ring = G.mc + VS_RING; q[0] = 1; gv_done(); gw(UVD(0x266), 0); gw(UVD(0x26a), (u32)(ring >> 32) >> 2);
    gw(UVD(0x629), ring); gw(UVD(0x628), ring >> 32); gw(UVD(0x264), 0); gw(UVD(0x16), 0); vid.wp = 0; gw(UVD(0x265), 0); q[0] = 0; gv_done(); gmask(UVD(4), 1u << 31, 0); return true;
bad: vid.broken = true; video_off(); return false; }
static void vput(u32 r, u32 v) { gv[VS_RING / 4 + vid.wp++ % VWORDS] = r; gv[VS_RING / 4 + vid.wp++ % VWORDS] = v; }      // the part's own numbers for its registers: 0x504 and 0x505 data, 0x503 command
static void vcmd(u32 what) { vput(0x503, 1u << 31 | what << 1); } static void vgo(void) { while (vid.wp & 15) vput(0x53f, 0); gv_done(); gw(UVD(0x16), vid.wp % VWORDS | 1u << 31); gw(UVD(0x265), vid.wp % VWORDS); }
static bool vroom(void) { return vid.sent - ((volatile u32 *)G.note)[VNOTE] < 16; }      // a job takes 176 words at most
static u32 vrun(const struct gspace *s, const struct gib *ib, int n) {      // the caller has made sure that there is room. Returns the job's number
    u32 L = MMHUB(0x680); if (s) { u64 root = (G.pa + V_PT + (u64)(s->root - 1) * 4096) | 1; gw(L + 0xab + s->id * 2, root); gw(L + 0xac + s->id * 2, root >> 32); forget(L, 1 << s->id); } vput(0x504, 0); vcmd(10);
    for (int i = 0; i < n; i++) { vput(0x1e1, s->id); vput(0x5a7, ib[i].va); vput(0x5a6, ib[i].va >> 32); vput(0x1e2, ib[i].words); } u64 f = WINDOW + ((u64)4096 << RINGORDER) + VNOTE * 4; u32 j = ++vid.sent;
    vput(0x1fd, j); vput(0x504, f); vput(0x505, f >> 32 & 255); vcmd(0); vput(0x504, 0); vput(0x505, 0); vcmd(1); vcmd(11); vgo(); return j; }
