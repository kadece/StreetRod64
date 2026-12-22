/* sound.c - PC speaker and AdLib (OPL2) output, plus the pcm.c channels.
 *
 * Port writes are stamped with virtual time and queued; sound_update()
 * renders audio up to "now", applying each write at its own sample, so the
 * timing of speaker toggles and OPL register writes is kept. The AdLib chip
 * is emulated by Nuked-OPL3 (LGPL 2.1+, third_party/nuked-opl3), which runs
 * in OPL2-compatible mode until a game enables OPL3 features. */
#include "hw_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef SR_WITH_OPL
#include "../../third_party/nuked-opl3/opl3.h"
#endif

#define PIT_HZ 1193182.0
#define QUEUE 16384

enum { EV_SPEAKER, EV_OPL };

struct event {
    double t;        /* virtual microseconds */
    uint8_t type;
    uint8_t val;
    uint16_t reg;    /* OPL register, or speaker divisor */
};

static struct {
    int rate;
    double gen_us;            /* audio rendered up to here */
    struct event q[QUEUE];
    unsigned qhead, qtail;

    /* speaker as the synthesiser sees it */
    uint8_t spk_bits;         /* port 61h bits 0-1 */
    uint16_t spk_div;
    double spk_phase;         /* 0..1 within a square wave period */
    double hp_x, hp_y;        /* DC blocker */

    /* AdLib */
    int adlib;
    uint8_t adlib_index;
    uint8_t timer_val[2];
    uint8_t timer_ctl;
    double timer_expire[2];   /* virtual us, 0 = stopped */
    double io_us;             /* time spent in status reads (see opl_now) */
    double opl_last_t;        /* time of the last queued OPL write */
#ifdef SR_WITH_OPL
    opl3_chip opl;
#endif
    int16_t out[2048 * 2];
} s;

static void push_event(uint8_t type, uint16_t reg, uint8_t val)
{
    if (s.qtail - s.qhead >= QUEUE) return; /* output stalled: drop */
    struct event *e = &s.q[s.qtail++ % QUEUE];
    e->t = (double)hw_now_us();
    /* A real AdLib needs about 23 us after each data write, and drivers
     * wait that long; recompiled code writes with no gap at all. Keep the
     * gap, or a key-off followed at once by a key-on lands in one OPL
     * sample and the note is never retriggered (it stays silent). */
    if (type == EV_OPL) {
        if (e->t < s.opl_last_t + 23.0) e->t = s.opl_last_t + 23.0;
        s.opl_last_t = e->t;
    }
    e->type = type;
    e->reg = reg;
    e->val = val;
}

void sound_init(void)
{
    memset(&s, 0, sizeof s);
    pcm_init();
    s.rate = g_cfg.audio_rate > 0 ? g_cfg.audio_rate : 48000;
    s.gen_us = (double)hw_now_us();
    s.adlib = g_cfg.sound == HW_SOUND_ADLIB;
#ifdef SR_WITH_OPL
    OPL3_Reset(&s.opl, (uint32_t)s.rate);
#else
    s.adlib = 0;
#endif
    if (g_host.audio_push && g_cfg.sound != HW_SOUND_NONE) {
        /* 40 ms of silence ahead, so the first events do not underrun. */
        int n = s.rate / 25;
        int16_t *z = calloc((size_t)n * 2, sizeof *z);
        if (z) { g_host.audio_push(z, n); free(z); }
    }
}

void sound_shutdown(void) {}

void sound_speaker_changed(void)
{
    uint8_t bits = kbd_port61_raw() & 3;
    push_event(EV_SPEAKER, timer_pit2_divisor(), bits);
}

/* --------------------------------------------------------------- AdLib */

/* A read of the OPL status port takes about a microsecond on an ISA bus,
 * and detection code times the OPL timers by counting reads ("read the
 * status 200 times, timer 1 must have run out by then"). Recompiled code
 * reads far faster, so every read moves the OPL's clock on by 1 us. */
static double opl_now(void) { return (double)hw_now_us() + s.io_us; }

void sound_adlib_out(uint16_t port, uint8_t v)
{
    if (!s.adlib) return;
    if (port == 0x388) { s.adlib_index = v; return; }
    uint8_t r = s.adlib_index;
    double now = opl_now();
    if (r == 0x02) s.timer_val[0] = v;
    else if (r == 0x03) s.timer_val[1] = v;
    else if (r == 0x04) {
        if (v & 0x80) { /* reset the IRQ flags */
            s.timer_expire[0] = s.timer_expire[1] = 0;
            return;
        }
        s.timer_ctl = v & 0x63; /* bits 5-6 mask the timers, 0-1 start them */
        /* Timer 1: 80 us steps, timer 2: 320 us steps. */
        s.timer_expire[0] = (v & 1) ? now + (256 - s.timer_val[0]) * 80.0 : 0;
        s.timer_expire[1] = (v & 2) ? now + (256 - s.timer_val[1]) * 320.0 : 0;
        return;
    }
    if (r >= 0xB0 && r <= 0xB8 && (v & 0x20)) hw_log(1, "adlib: first note played");
    {
        static FILE *tr; static int init;
        if (!init) { init = 1; const char *p = getenv("SR_OPLTRACE"); if (p) tr = fopen(p, "w"); }
        if (tr) fprintf(tr, "%.0f %02X %02X\n", now, r, v);
    }
    push_event(EV_OPL, r, v);
}

uint8_t sound_adlib_in(uint16_t port)
{
    if (!s.adlib) return 0xFF;
    if (port != 0x388) return 0xFF;
    s.io_us += 1.0;
    double now = opl_now();
    uint8_t st = 0;
    if (s.timer_expire[0] && now >= s.timer_expire[0] && !(s.timer_ctl & 0x40)) st |= 0x40;
    if (s.timer_expire[1] && now >= s.timer_expire[1] && !(s.timer_ctl & 0x20)) st |= 0x20;
    if (st) st |= 0x80;
    return st | 0x06; /* bits 1-2 read as set on a real OPL2 */
}

/* ------------------------------------------------------------ synthesis */

static void apply(const struct event *e)
{
    if (e->type == EV_SPEAKER) {
        s.spk_bits = e->val;
        s.spk_div = e->reg;
    }
#ifdef SR_WITH_OPL
    else if (e->type == EV_OPL) {
        OPL3_WriteReg(&s.opl, e->reg, e->val);
    }
#endif
}

/* Average speaker level over one output sample, 0..1. */
static double speaker_level(double dt_us)
{
    if (!(s.spk_bits & 2)) return 0.0;      /* speaker data low: cone at rest */
    if (!(s.spk_bits & 1)) return 1.0;      /* gate low: channel 2 output high */
    double div = s.spk_div ? s.spk_div : 65536;
    double freq = PIT_HZ / div;
    if (freq > 20000.0) return 0.5;         /* above hearing: average level */
    /* Integrate the square wave over the sample (8 sub-steps). */
    double step = freq * dt_us / 1e6 / 8.0, acc = 0;
    for (int i = 0; i < 8; i++) {
        acc += s.spk_phase < 0.5 ? 1.0 : 0.0;
        s.spk_phase += step;
        s.spk_phase -= floor(s.spk_phase);
    }
    return acc / 8.0;
}

static void render(int frames, double t0, double dt)
{
    double vol = (g_cfg.volume < 0 ? 0 : g_cfg.volume > 100 ? 100 : g_cfg.volume) / 100.0;
    for (int i = 0; i < frames; i++) {
        double t = t0 + i * dt;
        while (s.qhead != s.qtail && s.q[s.qhead % QUEUE].t <= t) apply(&s.q[s.qhead++ % QUEUE]);

        double x = g_cfg.sound != HW_SOUND_NONE ? speaker_level(dt) : 0.0;
        /* DC blocker: a real speaker does not hold a constant offset. */
        double y = x - s.hp_x + 0.999 * s.hp_y;
        s.hp_x = x;
        s.hp_y = y;
        double spk = y * 9000.0 * vol;

        double pl, pr;
        pcm_render(t, dt, &pl, &pr);
        double l = spk + pl * vol, r = spk + pr * vol;
#ifdef SR_WITH_OPL
        if (s.adlib) {
            int16_t buf[2];
            OPL3_GenerateResampled(&s.opl, buf);
            l += buf[0] * 1.5 * vol;
            r += buf[1] * 1.5 * vol;
        }
#endif
        if (l > 32767) l = 32767;
        if (l < -32768) l = -32768;
        if (r > 32767) r = 32767;
        if (r < -32768) r = -32768;
        s.out[i * 2] = (int16_t)l;
        s.out[i * 2 + 1] = (int16_t)r;
    }
}

void sound_update(uint64_t now_u)
{
    double now = (double)now_u;
    double dt = 1e6 / s.rate;
    if (now - s.gen_us < dt) return;

    int queued = g_host.audio_queued ? g_host.audio_queued() : 0;
    if (g_cfg.sound == HW_SOUND_NONE || !g_host.audio_push || queued > s.rate / 4) {
        /* No output, or the device is far behind: skip ahead. */
        while (s.qhead != s.qtail && s.q[s.qhead % QUEUE].t <= now) apply(&s.q[s.qhead++ % QUEUE]);
        s.gen_us = now;
        return;
    }
    if (queued < s.rate / 100) {
        /* Underrun (the game stopped polling for a while): pad. */
        int n = s.rate / 40;
        memset(s.out, 0, sizeof s.out);
        while (n > 0) {
            int c = n > 2048 ? 2048 : n;
            g_host.audio_push(s.out, c);
            n -= c;
        }
    }
    while (now - s.gen_us >= dt) {
        int frames = (int)((now - s.gen_us) / dt);
        if (frames > 2048) frames = 2048;
        render(frames, s.gen_us, dt);
        g_host.audio_push(s.out, frames);
        s.gen_us += frames * dt;
    }
}

/* For tests: render n frames from the queue without a host. */
int sound_render_for_test(int16_t *dst, int frames);
int sound_render_for_test(int16_t *dst, int frames)
{
    double dt = 1e6 / s.rate;
    int done = 0;
    while (done < frames) {
        int c = frames - done > 2048 ? 2048 : frames - done;
        render(c, s.gen_us, dt);
        memcpy(dst + done * 2, s.out, (size_t)c * 2 * sizeof(int16_t));
        s.gen_us += c * dt;
        done += c;
    }
    return done;
}
