/* PICA200 command-list processor.
 * A list is a sequence of {u32 param, u32 header} pairs. header: bits 0-15 register id, 16-19 byte-enable mask,
 * 20-27 number of extra params that follow, bit 31 = extra params go to consecutive registers (else same register).
 * The list is padded so every command starts 8-byte aligned. Draws are triggered by writes to 0x22E (DrawArrays)
 * and 0x22F (DrawElements). Upload ports and draws are handed to the software pipeline in pica_sw.c. */
#include "pica_int.h"
#include "frame_interp.h"
#include "state.h"
#include "lm/lm.h"
#include <math.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

#define PICA_REG_COUNT 0x300
uint32_t pica_regs[PICA_REG_COUNT];

#define regs pica_regs
void pica_sw_write(uint32_t id, uint32_t v);
void pica_sw_draw(int indexed);
void pica_sw_imm_flush(void);
void pica_sw_uniforms(const void *words, uint32_t n);
static uint32_t n_lists, n_draws;
static pthread_mutex_t P = PTHREAD_MUTEX_INITIALIZER;

static FILE *dump_f; static long dump_list = -1;

/* Which eye a picture of the top screen is. Luigi's Mansion draws the left eye alone while the 3D slider is down, and both
   with it up; its transfers to the top screen's framebuffers tell which (gsp.c gsp_eye_of). A frame ends with the touch
   screen's. Without stereoscopic 3D shown, a right eye's draws would be left out (its register writes go on). */
static int right_eye_skip;
int g_pica_top_eye = -1;        /* the transfer being run: 0 the left eye's, 1 the right one's, -1 not the top screen's */
static int top_eye_last = 1;    /* the last top picture's eye (1 at the touch screen's: a left one comes next) */
static int one_eye;             /* the game draws only the left eye (a picture of it with no right one after it) */
static int left_eye_next = 1;   /* the draws now are a left eye's */
void pica_top_eye(uint32_t out, uint32_t out_dim) {   /* gsp.c: before each display transfer the game sends */
    const uint32_t w = out_dim & 0xffff, h = out_dim >> 16;
    extern int gsp_eye_of(uint32_t addr);
    g_pica_top_eye = -1;
    if (w != 240) return;
    if (h == 320) { if (!top_eye_last) one_eye = 1; top_eye_last = 1; return; }
    if (h != 400) return;
    int eye = gsp_eye_of(out);
    if (eye < 0) eye = left_eye_next ? 0 : !top_eye_last;
    if (eye) one_eye = 0; else if (!top_eye_last) one_eye = 1;
    top_eye_last = g_pica_top_eye = eye;
}
static int g_pica_eye_log;      /* PWR_EYE_LOG=1 (a test) */
static unsigned eye_count[2];   /* this frame's top-screen draws: drawn (the left eye), left out (the right eye's) */
unsigned long long g_right_eye_draws_skipped;
static int pica_right_eye_skip(void) {
    if (!right_eye_skip || g_fi_replaying) return 0;
    if (f24(regs[0x043]) != 200.f) { right_eye_skip = 0; return 0; }
    if (!g_right_eye_draws_skipped++) fprintf(stderr, "pica: the right eye's draws are left out (the game draws both eyes every frame; no stereoscopic 3D shown)\n");
    return 1;
}
/* gsp.c: at each display transfer the game sends (out: height << 16 | width) */
void pica_eye_transfer(uint32_t out_dim) {
    extern int video_stereo(void);
    static int both = -1; if (both < 0) both = getenv("PWR_BOTH_EYES") != NULL;
    const uint32_t h = out_dim >> 16;
    right_eye_skip = g_pica_top_eye == 0 && !one_eye && !both && !video_stereo();
    if (h == 320) {   /* PWR_EYE_LOG=1 (a test): frames whose eyes' draw counts differ (a left eye's draw left out?) */
        static int el = -1, told; if (el < 0) g_pica_eye_log = el = getenv("PWR_EYE_LOG") != NULL;
        if (el && eye_count[1] && eye_count[0] != eye_count[1] && told++ < 200)
            fprintf(stderr, "eyes: frame with %u top draws drawn, %u left out as the right eye's\n", eye_count[0], eye_count[1]);
        eye_count[0] = eye_count[1] = 0;
    }
}
uint32_t g_pica_list_va;   /* (a test, PWR_DRAWSTAT) the command buffer being read */
static struct { uint32_t va, dim, fmt, key; } tex_keys[64]; static int tex_keys_n;   /* tex_key: this list's */
static int jump_req = -1;   /* write_reg: the list jumps to command buffer 0 or 1 (0x23C, 0x23D) */
/* PWR_LM_SEQLOG=<s>: from that run time, the next 300 changes of color buffer (0x11D, its size 0x11E), each run of
   draws into one, and each DisplayTransfer (pica_seq_transfer), in order: how the game lays out its frame (a test) */
static int seq_left = -1, seq_draws; static double seq_from, seq_t0;
static int seq_on(void) {
    if (seq_left < 0) { const char *e = getenv("PWR_LM_SEQLOG"); seq_left = e ? 300 : 0; seq_from = e ? atof(e) : 0;
                        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); seq_t0 = (double)ts.tv_sec + ts.tv_nsec * 1e-9; }
    if (!seq_left || g_fi_replaying) return 0;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec * 1e-9 - seq_t0 >= seq_from;
}
static void seq_flush(void) { if (seq_draws) { fprintf(stderr, "seq:   %d draws\n", seq_draws); seq_draws = 0; } }
void pica_seq_transfer(uint32_t in, uint32_t out, uint32_t in_dim, uint32_t out_dim) {
    if (!seq_on()) return;
    seq_flush(); seq_left--;
    fprintf(stderr, "seq: transfer %08x (%ux%u) -> %08x (%ux%u)\n", in, in_dim & 0xffff, in_dim >> 16, out, out_dim & 0xffff, out_dim >> 16);
}
/* PWR_PICA_REGLOG=<hex reg>[,<hex reg>...]: log every write to those registers with the list number */
static long reglog[8]; static int reglog_n = -1;   /* -1: not looked yet */
extern uint32_t pica_imm_n;   /* pica_sw.c: immediate-mode vertices waiting for their draw */
static __attribute__((noinline)) void write_reg_tests(uint32_t id, uint32_t value, uint32_t mask) {
    if (reglog_n < 0) { const char *e = getenv("PWR_PICA_REGLOG"); reglog_n = 0; while (e && *e && reglog_n < 8) { char *x; reglog[reglog_n++] = strtol(e, &x, 16); e = *x ? x + 1 : x; } }
    if (dump_f) fprintf(dump_f, "%03x %08x %x\n", id, value, mask);
    for (int i = 0; i < reglog_n; i++)
        if (reglog[i] == (long)id) fprintf(stderr, "pica: list %u reg %03x = %08x mask %x (fb %08x)\n", n_lists, id, value, mask, regs[0x11D]);
}
#define RARE(x) __builtin_expect(!!(x), 0)
/* the color and depth buffers' registers and the draws: a test's log, and the top screen's frame beginning */
static __attribute__((noinline)) void write_reg_marks(uint32_t id, uint32_t value) {
    if ((id == 0x11D || id == 0x11C) && seq_on()) { seq_flush(); seq_left--; fprintf(stderr, "seq: %s = %08x (va %08x), 0x11E %08x\n", id == 0x11D ? "color" : "depth", value, pa_to_va((value & 0x0fffffffu) << 3), regs[0x11E]); }
    if ((id == 0x22E || id == 0x22F) && seq_on()) seq_draws++;
}
static const uint32_t byte_mask[16] = {   /* a header's byte enables as bits */
    0x00000000, 0x000000ff, 0x0000ff00, 0x0000ffff, 0x00ff0000, 0x00ff00ff, 0x00ffff00, 0x00ffffff,
    0xff000000, 0xff0000ff, 0xff00ff00, 0xff00ffff, 0xffff0000, 0xffff00ff, 0xffffff00, 0xffffffff };
static __attribute__((noinline)) void write_reg_proctex(uint32_t id, uint32_t value) {
    static int seen; if (!seen) { seen = 1; fprintf(stderr, "pica: first procedural texture register write %03x = %08x, list %u\n", id, value, n_lists); }
}
/* a draw (0x22E, 0x22F): out of line, so the writes around it save no registers for it */
static __attribute__((noinline)) void write_reg_draw(uint32_t id) {
    {   /* first real use of fog / gas / stencil (none seen in the title, menus, trial flight or the first mission): say where */
        static int seen[3]; int fm = regs[0x0E0] & 7, k = fm == 5 ? 0 : fm == 7 ? 1 : (regs[0x105] & 1) && (regs[0x116] & 3) == 3 ? 2 : -1;
        if (k >= 0 && !seen[k]) { seen[k] = 1; static const char *nm[3] = { "fog", "gas (not implemented)", "stencil" };
            fprintf(stderr, "pica: first draw with %s, list %u, color buffer %08x, 0x0E0=%08x 0x105=%08x 0x106=%08x\n", nm[k], n_lists, regs[0x11D] << 3, regs[0x0E0], regs[0x105], regs[0x106]); }
        static int seen_pt;   /* texture unit 3 = procedural texture (not implemented; the game never looks up its uniforms) */
        if ((regs[0x080] & 0x400) && !seen_pt) { seen_pt = 1;
            fprintf(stderr, "pica: first draw with a procedural texture (not implemented), list %u, color buffer %08x, 0x080=%08x 0x0A8=%08x\n", n_lists, regs[0x11D] << 3, regs[0x080], regs[0x0A8]); }
    }
    /* renderer checks without a scene that uses these: PWR_TEST_FOG=1 forces fog on 3D draws (red, full at the far plane), PWR_TEST_STENCIL=1
       lets only the first fragment drawn at each pixel through (stencil == 0, increment on pass) on D24S8 targets */
    static int tfog = -1, tst; if (tfog < 0) { tfog = getenv("PWR_TEST_FOG") != NULL; tst = getenv("PWR_TEST_STENCIL") != NULL;
        /* z-buffer depth sits at 0.99+ for most of a scene: no fog up to entry 127, which ramps to full fog over depth 0.992-1 */
        if (tfog) for (int i = 0; i < 128; i++) { extern uint32_t fog_lut[128]; fog_lut[i] = 2047u << 13 | (i == 127 ? (uint32_t)-2047 & 0x1fff : 0); } }
    uint32_t s0e0 = regs[0x0E0], s0e1 = regs[0x0E1], s105 = regs[0x105], s106 = regs[0x106];
    if (tfog && (regs[0x107] & 1)) { regs[0x0E0] = (regs[0x0E0] & ~7u) | 5; regs[0x0E1] = 0x0000ff; }   /* depth-tested (3D) draws only */
    if (tst) { regs[0x105] = 1 | 2 << 4 | 0xffu << 8 | 0u << 16 | 0xffu << 24; regs[0x106] = 3u << 8; }
    if (pica_right_eye_skip()) { eye_count[1]++; goto skipped; }   /* the right eye, which only stereoscopic 3D shows */
    if (f24(regs[0x043]) == 200.f && !g_fi_replaying) eye_count[0]++;
    fi_draw_pre(id == 0x22F);   /* frame interpolation: the draw's uniforms kept, or moved toward the frame before's */
    n_draws++; pica_sw_draw(id == 0x22F);
    fi_draw_post();
skipped:;
    if (tfog || tst) { regs[0x0E0] = s0e0; regs[0x0E1] = s0e1; regs[0x105] = s105; regs[0x106] = s106; }
}
/* Thousands of these run a frame (a third of the GX thread's time on a Cortex-A57), so what is seldom on costs one look */
static void write_reg(uint32_t id, uint32_t value, uint32_t mask) {
    if (RARE(g_fi_replaying)) value = fi_remap_reg(id, value);   /* frame interpolation: the shadow VRAM */
    if (RARE((id & ~1u) == 0x11C || (id & ~1u) == 0x22E)) write_reg_marks(id, value);
    if (RARE(dump_f || reglog_n)) write_reg_tests(id, value, mask);
    if (id >= PICA_REG_COUNT) return;
    if (RARE(id - 0x0A8u < 0x10 && value)) write_reg_proctex(id, value);   /* procedural texture registers: say so the first time */
    /* immediate-mode vertices are drawn with the state they were sent under */
    if (RARE(pica_imm_n) && (id < 0x232 || id > 0x235)) pica_sw_imm_flush();
    const uint32_t m = byte_mask[mask & 15];
    regs[id] = (regs[id] & ~m) | (value & m);
    if (id >= 0x232 || (id >= 0x1C5 && id <= 0x1CF) || id == 0x0E6 || (id >= 0x0E8 && id <= 0x0EF)) pica_sw_write(id, regs[id]);
    /* any write starts the draw, whatever its value (as on the PICA and in Azahar): the game's effect library writes 0, and
       its particles (the world map's sparkle and rings as Mario jumps into a course, 2026-12-05) were never drawn */
    if (id == 0x22E || id == 0x22F) { write_reg_draw(id); return; }
    if (id == 0x23C || id == 0x23D) jump_req = (int)(id - 0x23C);   /* a jump to command buffer 0 or 1 (pica_run_buf) */
}

/* buf holds the list's bytes: guest memory, or the copy gsp.c took when the game queued the list */
void pica_run_buf(const uint8_t *buf, uint32_t va, uint32_t size) {
    #define LW(a) ({ uint32_t w_; memcpy(&w_, buf + ((a) - va), 4); w_; })
    pthread_mutex_lock(&P);
    n_lists++; tex_keys_n = 0;
    { static int ll = -1; if (ll < 0) ll = getenv("PWR_PICA_LISTLOG") != NULL;   /* PWR_PICA_LISTLOG=1: address/size of every list */
      if (ll) fprintf(stderr, "pica: run list %u va %08x size %x\n", n_lists, va, size); }
    if (dump_list < 0) { const char *e = getenv("PWR_PICA_DUMP"); dump_list = e ? atol(e) : 0; }   /* dump list #N's writes */
    if (dump_list > 0 && (long)n_lists == dump_list) dump_f = fopen("pica_dump.txt", "w");
    {   /* PWR_PICA_DUMP_AT=<seconds>: dump the first list after that much run time */
        static double at = -1, t0; struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); double now = ts.tv_sec + ts.tv_nsec * 1e-9;
        if (at < 0) { const char *e = getenv("PWR_PICA_DUMP_AT"); at = e ? atof(e) : 0; t0 = now; }
        if (at > 0 && now - t0 >= at) { at = 0; dump_f = fopen("pica_dump.txt", "w"); fprintf(stderr, "pica: dumping list %u\n", n_lists); }
    }
    {   /* PWR_PICA_DUMP_FB=<lo va>-<hi va>: dump every list that sets a color buffer in that range (at most 16) */
        static long lo = -2, hi; static int nd;
        if (lo == -2) { const char *e = getenv("PWR_PICA_DUMP_FB"); lo = -1; if (e) { lo = strtol(e, NULL, 16); const char *d = strchr(e, '-'); hi = d ? strtol(d + 1, NULL, 16) : lo + 1; } }
        for (uint32_t q = va; lo >= 0 && !dump_f && nd < 16 && q + 8 <= va + size; ) {
            uint32_t h = LW(q + 4), x = (h >> 20) & 0xff, cs = h >> 31, id = h & 0xffff;
            for (uint32_t i = 0; i <= x; i++) {
                uint32_t r = cs ? id + i : id, v = i ? LW(q + 4 + 4 * i) : LW(q);
                long cb = r == 0x11D ? (long)pa_to_va((v & 0x0fffffff) << 3) : -1;
                if (cb >= lo && cb < hi) { char fn[64]; snprintf(fn, sizeof fn, "pica_dump_fb_%u.txt", n_lists); dump_f = fopen(fn, "w"); nd++;
                    fprintf(dump_f, "# at start: 2ba %08x 11e %08x 11d %08x 1c5..: lists before %u\n", regs[0x2BA], regs[0x11E], regs[0x11D], n_lists);
                    fprintf(stderr, "pica: dumping list %u (color buffer %08lx)\n", n_lists, (unsigned long)cb); break; }
            }
            q += 8 + 4 * x + ((x & 1) ? 4 : 0);
        }
    }
    uint32_t p = va, end = va + size, jumps = 0; g_pica_list_va = va;
    jump_req = -1;
    while (p + 8 <= end) {
        uint32_t param = LW(p), hdr = LW(p + 4);
        uint32_t id = hdr & 0xffff, mask = (hdr >> 16) & 15, extra = (hdr >> 20) & 0xff, consec = hdr >> 31;
        if (extra && !consec && id - 0x2C1u < 8 && mask == 15 && !g_fi_replaying && !dump_f && !reglog_n && !pica_imm_n) {
            /* a run of float uniform words to one port: what write_reg does with each, without asking again every time */
            const uint8_t *more = buf + (p + 8 - va);
            pica_sw_uniforms(&param, 1); pica_sw_uniforms(more, extra);
            memcpy(&regs[id], more + 4 * (extra - 1), 4);
            p += 8 + 4 * extra + (extra & 1 ? 4 : 0);
            continue;
        }
        write_reg(id, param, mask);
        p += 8;
        for (uint32_t i = 0; i < extra && jump_req < 0; i++, p += 4) write_reg(consec ? id + 1 + i : id, LW(p), mask);
        if (extra & 1) p += 4;   /* keep 8-byte alignment */
        if (jump_req >= 0) {   /* the list goes on in command buffer 0 or 1 (its address and size in 8-byte units: 0x23A/0x23B,
                                  0x238/0x239); the rest of this one is left, as on the PICA. Read from guest memory as it is now
                                  (from recomp-force: Federation Force chains its lists so, and Super Mario 3D Land its 3D scenes). */
            const int b = jump_req; jump_req = -1;
            const uint32_t to = pa_to_va((regs[0x23A + b] & 0x1fffffffu) << 3), n = (regs[0x238 + b] & 0x1fffffu) << 3;
            if (!to || !n || ++jumps > 4096) {
                static int told; if (told++ < 5) fprintf(stderr, "pica: list %u: a jump to %08x (%u bytes) not taken\n", n_lists, to, n);
                break;
            }
            { static int jl = -1; if (jl < 0) jl = getenv("PWR_PICA_LISTLOG") != NULL; if (jl) fprintf(stderr, "pica: list %u jumps to %08x size %x\n", n_lists, to, n); }   /* (a test) */
            {   /* (a test) PWR_PICA_DUMP_JUMP=<hex lo>-<hex hi>,<seconds>[,<lists>]: from then on, each jump into that range
                   and the rest of its list written to pica_dump_jump_<list>.txt (default 4 lists) */
                static long jlo = -2, jhi; static double jat, jt0; static int jleft = 4;
                if (jlo == -2) { const char *e = getenv("PWR_PICA_DUMP_JUMP"); jlo = -1;
                    if (e) { char *x; jlo = strtol(e, &x, 16); jhi = *x == '-' ? strtol(x + 1, &x, 16) : jlo + 1; if (*x == ',') jat = strtod(x + 1, &x); if (*x == ',') jleft = atoi(x + 1);
                             struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); jt0 = ts.tv_sec + ts.tv_nsec * 1e-9; } }
                if (jlo >= 0 && jleft > 0 && (long)to >= jlo && (long)to < jhi) {
                    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
                    if (ts.tv_sec + ts.tv_nsec * 1e-9 - jt0 >= jat) {
                        if (!dump_f) { char fn[64]; snprintf(fn, sizeof fn, "pica_dump_jump_%u.txt", n_lists); dump_f = fopen(fn, "w"); jleft--; }
                    }
                }
                if (dump_f) fprintf(dump_f, "# jump to %08x size %x\n", to, n);
            }
            {   /* (frame interpolation: a frame's jumps kept as it is recorded, its runs again jump to those copies) */
                extern const uint8_t *fi_jump_bytes(uint32_t va, uint32_t n); extern void fi_note_jump(uint32_t va, uint32_t n);
                const uint8_t *kept = g_fi_replaying ? fi_jump_bytes(to, n) : NULL;
                if (!g_fi_replaying) fi_note_jump(to, n);
                buf = kept ? kept : g_mem + to;
            }
            va = to; p = to; end = to + n; g_pica_list_va = to;
        }
    }
    pica_sw_imm_flush();
    if (pica_vk_enabled()) pica_vk_flush();
    if (dump_f) { fclose(dump_f); dump_f = NULL; }
    pthread_mutex_unlock(&P);
    #undef LW
}

void pica_run(uint32_t va, uint32_t size) { pica_run_buf(g_mem + va, va, size); }
void pica_run_buf_timed(const uint8_t *buf, uint32_t va, uint32_t size) {
    extern unsigned long long g_prof_list_ns; extern uint64_t prof_ns(void);
    uint64_t t0 = prof_ns(); pica_run_buf(buf, va, size); g_prof_list_ns += prof_ns() - t0;
}

void pica_stats(uint32_t *lists, uint32_t *draws) { *lists = n_lists; *draws = n_draws; }

/* pica_int.h pica_logic_cmask: a logic op the renderers draw as Copy (once each) */
void pica_logic_op_unsupported(uint32_t op) {
    static uint32_t told;
    if (op < 16 && !(told >> op & 1)) { told |= 1u << op; fprintf(stderr, "pica: logic op %u drawn as Copy\n", op); }
}

/* a draw's texture 0 (its first level's bytes, size and format) as a key (FNV-1a), for the tests */
static uint32_t tex_key(void) {
    if (!(regs[0x080] & 1)) return 0;
    static const uint8_t bits[16] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8, 0, 0 };
    const uint32_t dim = regs[0x082], w = dim >> 16 & 0x7ff, h = dim & 0x7ff, fmt = regs[0x08E] & 15;
    uint32_t size = w * h * bits[fmt] / 8;
    if (!size) return 0;
    if (size > 0x10000u) size = 0x10000u;
    const uint32_t va = pa_to_va((regs[0x085] & 0x0fffffffu) << 3);
    if (!va || va < 0x00100000u) return 0;
    /* (once for each texture in a command list, not for each draw with it: the GPU reads it during the list, so the game
       leaves it alone; pica_run_buf and pica_frame_transfer forget them) */
    for (int i = 0; i < tex_keys_n; i++) if (tex_keys[i].va == va && tex_keys[i].dim == dim && tex_keys[i].fmt == fmt) return tex_keys[i].key;
    uint32_t hsh = 2166136261u ^ (w << 20 | h << 8 | fmt);
    const uint8_t *p = g_mem + va;
    for (uint32_t i = 0; i < size; i += 4) { uint32_t v; memcpy(&v, p + i, 4); hsh = (hsh ^ v) * 16777619u; }
    if (!hsh) hsh = 1;
    if (tex_keys_n < (int)(sizeof tex_keys / sizeof *tex_keys)) { tex_keys[tex_keys_n].va = va; tex_keys[tex_keys_n].dim = dim; tex_keys[tex_keys_n].fmt = fmt; tex_keys[tex_keys_n++].key = hsh; }
    return hsh;
}
uint32_t pica_tex_key(void) { return tex_key(); }   /* (pica_sw.c: the top screen's draws left out by their texture) */
/* gsp.c: a DisplayTransfer (out_dim: height << 16 | width as it lands), before it runs: an eye of the top screen, or the touch
   screen's, which ends the frame */
void pica_frame_transfer(uint32_t out_dim) {
    if (g_fi_replaying) return;
    const uint32_t h = out_dim >> 16;
    pthread_mutex_lock(&P);
    tex_keys_n = 0;
    if (h == 400) left_eye_next = 0;
    else if (h == 320) left_eye_next = 1;
    pthread_mutex_unlock(&P);
}
int pica_touch_viewport(void) { return f24(regs[0x043]) == 160.f; }   /* the draws now are the touch screen's (frame_interp.c) */
