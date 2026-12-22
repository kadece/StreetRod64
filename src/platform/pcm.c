/* pcm.c - four sampled-sound channels, for games that bring replacement
 * sounds the PC never had (see hw_pcm_* in hw.h).
 *
 * The model is the Amiga's: 8-bit signed samples, a playback rate and a
 * volume of 0-64 per channel, channels 0 and 3 on the left, 1 and 2 on the
 * right. Output holds each sample until the next one and then goes through
 * a gentle low-pass filter. sound.c mixes the result with the
 * speaker and the AdLib. Everything runs on the game's thread. */
#include "hw_internal.h"

#include <math.h>
#include <string.h>

#define SEPARATION 0.75  /* 1 = hard left/right; less is easier on headphones */
#define FILTER_HZ 5000.0
#define GAIN 2.4         /* about as loud as the speaker; only extreme mixes clip */

struct voice {
    const int8_t *data;   /* NULL = idle */
    uint32_t len;
    double pos, hz;
    int vol;
    int loops;            /* passes left, 0 = for ever */
};

static struct {
    struct voice v[HW_PCM_CHANNELS];
    hw_pcm_tick_fn tick;
    double tick_at;       /* virtual us of the next tick */
    int in_tick;
    double lp[2];
} p;

void pcm_init(void) { memset(&p, 0, sizeof p); }

/* A change made by the game applies from now on, so render what came before.
 * Changes made in the tick callback are already in the right place. */
static void catch_up(void)
{
    if (!p.in_tick) sound_update(hw_now_us());
}

void hw_pcm_play(int ch, const int8_t *data, uint32_t len, double hz, int volume, int loops)
{
    if (ch < 0 || ch >= HW_PCM_CHANNELS) return;
    catch_up();
    struct voice *v = &p.v[ch];
    memset(v, 0, sizeof *v);
    if (!data || !len || !(hz > 0)) return;
    v->data = data;
    v->len = len;
    v->hz = hz;
    v->vol = volume < 0 ? 0 : volume > 64 ? 64 : volume;
    v->loops = loops;
}

void hw_pcm_set(int ch, double hz, int volume)
{
    if (ch < 0 || ch >= HW_PCM_CHANNELS || !p.v[ch].data) return;
    catch_up();
    if (hz > 0) p.v[ch].hz = hz;
    p.v[ch].vol = volume < 0 ? 0 : volume > 64 ? 64 : volume;
}

void hw_pcm_stop(int ch)
{
    if (ch < 0 || ch >= HW_PCM_CHANNELS || !p.v[ch].data) return;
    catch_up();
    p.v[ch].data = NULL;
}

int hw_pcm_busy(int ch) { return ch >= 0 && ch < HW_PCM_CHANNELS && p.v[ch].data != NULL; }

void hw_pcm_set_tick(hw_pcm_tick_fn fn)
{
    catch_up();
    p.tick = fn;
    p.tick_at = 0;
}

/* Average level of one voice over an output sample of dt seconds. */
static double voice_step(struct voice *v, double dt)
{
    double left = v->hz * dt, total = left, acc = 0;
    while (left > 0) {
        uint32_t i = (uint32_t)v->pos;
        double room = i + 1 - v->pos, n = left < room ? left : room;
        acc += v->data[i] * n;
        left -= n;
        v->pos += n;
        if (v->pos >= v->len) {
            v->pos = 0;
            if (v->loops && --v->loops == 0) { v->data = NULL; break; }
        }
    }
    return acc / total * v->vol;
}

void pcm_render(double t_us, double dt_us, double *l, double *r)
{
    if (p.tick && t_us >= p.tick_at) {
        p.in_tick = 1;
        uint32_t next = p.tick();
        p.in_tick = 0;
        if (next < 100) next = 100;
        /* Stay on the grid, unless the clock jumped ahead. */
        p.tick_at = p.tick_at + next > t_us ? p.tick_at + next : t_us + next;
    }
    double side[2] = {0, 0};
    for (int c = 0; c < HW_PCM_CHANNELS; c++)
        if (p.v[c].data) side[c == 1 || c == 2] += voice_step(&p.v[c], dt_us / 1e6);
    double k = 1.0 - exp(-2.0 * 3.14159265358979 * FILTER_HZ * dt_us / 1e6);
    for (int i = 0; i < 2; i++) p.lp[i] += (side[i] - p.lp[i]) * k;
    double mid = (p.lp[0] + p.lp[1]) * 0.5, diff = (p.lp[0] - p.lp[1]) * 0.5 * SEPARATION;
    *l = (mid + diff) * GAIN;
    *r = (mid - diff) * GAIN;
}
