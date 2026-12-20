/* hid:USER's motion sensors: the accelerometer and the gyroscope in the HID shared memory, which Luigi's Mansion turns on
 * as it boots (it waits for the gyroscope's first reading before anything else) and aims the Poltergust with.
 *
 * Shared memory (as Azahar's hid.h has it): the accelerometer at +0x108 {s64 tick of the last index reset, s64 the one
 * before, u32 latest index, -, raw x y z (s16), 8 entries of x y z (s16) from +0x20}, the gyroscope at +0x158, the same with
 * 32 entries. The 3DS samples them 104 and 101 times a second; here each VBlank writes the samples since the last one
 * and signals each sensor's event once a sample.
 * Units: 512 a g (at rest, the console flat on a table: y -512), 14.375 a degree per second; both as Azahar measured them.
 *
 * The source is the controller's own sensors (video.c: motion_pad_gyro, motion_pad_accel), where it has them; without
 * any, the console lies still. */
#include "motion.h"
#include "input.h"
#include "lm/lm.h"
#include <SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ACCEL 0x108u
#define GYRO 0x158u
#define ACCEL_HZ 104.0
#define GYRO_HZ 101.0
#define ACCEL_UNIT 512.f
#define GYRO_UNIT 14.375f

static pthread_mutex_t M = PTHREAD_MUTEX_INITIALIZER;
static KObject *mem, *ev_accel, *ev_gyro;
static int accel_on, gyro_on;                  /* how many times the game turned each on */
static double accel_due, gyro_due;             /* samples owed */
static float rate[3], lean[3] = { 0.f, -1.f, 0.f };   /* degrees a second; g */
static double rate_at;                         /* when the controller last reported (a silent one stands still) */

static double secs(void) { return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }

void motion_bind(KObject *shared, KObject *accel, KObject *gyro) {
    pthread_mutex_lock(&M); mem = shared; ev_accel = accel; ev_gyro = gyro; pthread_mutex_unlock(&M);
}
/* from SDL's axes (x right, y up, z toward the player; radians a second, meters a second squared) to the 3DS's */
void motion_pad_gyro(const float v[3]) {
    const float deg = 57.2957795f * lm_gyro_scale();
    pthread_mutex_lock(&M); 
    /* the game aims by the console's pitch (x) and roll (z), never its yaw: a controller is turned, not rolled, so its yaw goes
       with the roll */
    rate[0] = -v[0] * deg; rate[1] = v[1] * deg; rate[2] = (-v[2] - v[1]) * deg; rate_at = secs(); pthread_mutex_unlock(&M);
}
void motion_pad_accel(const float v[3]) {
    const float g = 1.f / 9.80665f;
    pthread_mutex_lock(&M); lean[0] = v[0] * g; lean[1] = -v[1] * g; lean[2] = v[2] * g; pthread_mutex_unlock(&M);
}
void motion_pad_gone(void) {
    pthread_mutex_lock(&M); memset(rate, 0, sizeof rate); lean[0] = lean[2] = 0.f; lean[1] = -1.f; pthread_mutex_unlock(&M);
}

static int16_t unit(float v) { v = v < -32767.f ? -32767.f : v > 32767.f ? 32767.f : v; return (int16_t)lrintf(v); }

/* one sample into a ring of n entries at base */
static void put(uint32_t base, int n, const int16_t v[3], const int16_t raw[3]) {
    const uint32_t i = (rd32(base + 0x10) + 1) % (uint32_t)n;
    if (!i) {
        const uint64_t now = k_ticks();
        wr32(base + 8, rd32(base)); wr32(base + 12, rd32(base + 4));
        wr32(base, (uint32_t)now); wr32(base + 4, (uint32_t)(now >> 32));
    }
    for (int k = 0; k < 3; k++) {
        wr16(base + 0x20 + i * 6 + 2 * (uint32_t)k, (uint16_t)v[k]);
        wr16(base + 0x18 + 2 * (uint32_t)k, (uint16_t)raw[k]);
    }
    wr32(base + 0x10, i);
}

/* hid:USER's commands 0x11 to 0x16: 1 when it was one of them */
int motion_command(uint32_t *cmd) {
    const uint32_t id = cmd[0] >> 16;
    pthread_mutex_lock(&M);
    int mine = 1;
    switch (id) {
    case 0x11: if (!accel_on++) accel_due = 1; cmd[0] = id << 16 | 1 << 6; cmd[1] = 0; break;   /* EnableAccelerometer */
    case 0x12: if (accel_on) accel_on--; cmd[0] = id << 16 | 1 << 6; cmd[1] = 0; break;         /* DisableAccelerometer */
    case 0x13: if (!gyro_on++) gyro_due = 1; cmd[0] = id << 16 | 1 << 6; cmd[1] = 0; break;     /* EnableGyroscopeLow */
    case 0x14: if (gyro_on) gyro_on--; cmd[0] = id << 16 | 1 << 6; cmd[1] = 0; break;           /* DisableGyroscopeLow */
    case 0x15: {   /* GetGyroscopeLowRawToDpsCoefficient */
        const float c = GYRO_UNIT;
        cmd[0] = id << 16 | 2 << 6; cmd[1] = 0; memcpy(&cmd[2], &c, 4); break;
    }
    case 0x16: {   /* GetGyroscopeLowCalibrateParam: zero, +, - points of each axis (what Azahar has from a console) */
        int16_t p[10] = { 0, 6700, -6700, 0, 6700, -6700, 0, 6700, -6700, 0 };
        cmd[0] = id << 16 | 6 << 6; cmd[1] = 0; memcpy(&cmd[2], p, sizeof p); break;
    }
    default: mine = 0;
    }
    pthread_mutex_unlock(&M);
    return mine;
}

/* PWR_TEST_GYRO=<s>:<x>:<y>:<z>,...: the console turned at those degrees a second from that run time on (a test without a
   controller) */
static void test_rate(void) {
    static int on = -1; static const char *script; static double t0;
    if (on < 0) { script = getenv("PWR_TEST_GYRO"); on = script != NULL; t0 = secs(); }
    if (!on) return;
    const double t = lm_test_clock(t0);
    float v[3] = { 0, 0, 0 };
    for (const char *p = script; p && *p; ) {
        double at; float x, y, z; int n = 0;
        if (sscanf(p, "%lf:%f:%f:%f%n", &at, &x, &y, &z, &n) != 4 || at > t) break;
        v[0] = x; v[1] = y; v[2] = z; p += n; if (*p == ',') p++;
    }
    memcpy(rate, v, sizeof rate); rate_at = secs();
}

/* each VBlank the game gets: period the time since the last one */
void motion_update(double period) {
    pthread_mutex_lock(&M);
    const uint32_t base = mem ? mem->addr : 0;
    KObject *const ea = ev_accel, *const eg = ev_gyro;
    int na = 0, ng = 0;
    if (base >= 0x1000) {
        test_rate();
        if (rate_at > 0 && secs() - rate_at > .25) memset(rate, 0, sizeof rate);   /* (a controller that stopped reporting) */
        if (accel_on) {
            const int16_t v[3] = { unit(lean[0] * ACCEL_UNIT), unit(lean[1] * ACCEL_UNIT), unit(lean[2] * ACCEL_UNIT) };
            const int16_t raw[3] = { v[0], (int16_t)-v[2], v[1] };
            for (accel_due += period * ACCEL_HZ; accel_due >= 1 && na < 8; accel_due -= 1, na++) put(base + ACCEL, 8, v, raw);
            if (accel_due > 1) accel_due = 0;
        }
        if (gyro_on) {
            const int16_t v[3] = { unit(rate[0] * GYRO_UNIT), unit(rate[1] * GYRO_UNIT), unit(rate[2] * GYRO_UNIT) };
            const int16_t raw[3] = { v[0], v[2], (int16_t)-v[1] };
            for (gyro_due += period * GYRO_HZ; gyro_due >= 1 && ng < 32; gyro_due -= 1, ng++) put(base + GYRO, 32, v, raw);
            if (gyro_due > 1) gyro_due = 0;
        }
    }
    pthread_mutex_unlock(&M);
    if (na && ea) k_signal(ea);
    if (ng && eg) k_signal(eg);
}

void motion_state_save(SBuf *b) {
    pthread_mutex_lock(&M); const int32_t w[2] = { accel_on, gyro_on }; pthread_mutex_unlock(&M);
    sb_put(b, w, sizeof w);
}
void motion_state_load(SRd *r) {
    int32_t w[2] = { 0, 0 };
    if (r && r->n >= sizeof w) sr_get(r, w, sizeof w);
    pthread_mutex_lock(&M); accel_on = w[0]; gyro_on = w[1]; accel_due = gyro_due = 0; pthread_mutex_unlock(&M);
}
