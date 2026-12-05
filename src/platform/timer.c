/* timer.c - 8253/8254 PIT and the BIOS timer interrupt.
 *
 * Channel 0 raises INT 8 at 1193182 / divisor Hz of virtual time. Channel 2
 * drives the PC speaker (sound.c reads its divisor). Counters can be read
 * back (latch command), computed from virtual time. */
#include "hw_internal.h"

#include <string.h>

#define PIT_HZ 1193182.0

struct pit_channel {
    uint16_t reload;     /* 0 means 65536 */
    uint8_t mode;
    uint8_t access;      /* 1 lo, 2 hi, 3 lo then hi */
    int write_hi;        /* next write is the high byte */
    int read_hi;
    uint16_t latched;
    int latch_valid;
    uint64_t start_us;   /* when the count was (re)loaded */
};

static struct {
    struct pit_channel ch[3];
    double period_us;    /* channel 0 */
    double next_irq_us;
    uint32_t bios_ticks;
} t;

static double reload_period_us(uint16_t r) { return (r ? r : 65536) * 1e6 / PIT_HZ; }

void timer_init(void)
{
    memset(&t, 0, sizeof t);
    for (int i = 0; i < 3; i++) {
        t.ch[i].access = 3;
        t.ch[i].mode = 3;
    }
    t.period_us = reload_period_us(0);
    t.next_irq_us = (double)hw_now_us() + t.period_us;
}

static void channel_loaded(int i)
{
    struct pit_channel *c = &t.ch[i];
    c->start_us = hw_now_us();
    if (i == 0) {
        t.period_us = reload_period_us(c->reload);
        t.next_irq_us = (double)c->start_us + t.period_us;
    } else if (i == 2) {
        sound_speaker_changed();
    }
}

void timer_out8(uint16_t port, uint8_t v)
{
    if (port == 0x43) {
        int sel = v >> 6;
        if (sel == 3) return; /* read-back (8254), not used by DOS games */
        struct pit_channel *c = &t.ch[sel];
        int access = (v >> 4) & 3;
        if (access == 0) { /* counter latch */
            uint64_t el = hw_now_us() - c->start_us;
            uint32_t n = c->reload ? c->reload : 65536;
            uint64_t ticks = (uint64_t)((double)el * PIT_HZ / 1e6);
            uint32_t cnt = n - (uint32_t)(ticks % n);
            if (c->mode == 3) cnt = (cnt * 2) % n; /* square wave counts down by 2 */
            c->latched = (uint16_t)cnt;
            c->latch_valid = 1;
            c->read_hi = 0;
            return;
        }
        c->access = (uint8_t)access;
        c->mode = (v >> 1) & 7;
        c->write_hi = 0;
        if (sel == 2) sound_speaker_changed();
        return;
    }
    int i = port - 0x40;
    struct pit_channel *c = &t.ch[i];
    switch (c->access) {
    case 1: c->reload = (uint16_t)((c->reload & 0xFF00) | v); channel_loaded(i); break;
    case 2: c->reload = (uint16_t)((c->reload & 0x00FF) | v << 8); channel_loaded(i); break;
    default:
        if (!c->write_hi) {
            c->reload = (uint16_t)((c->reload & 0xFF00) | v);
            c->write_hi = 1;
        } else {
            c->reload = (uint16_t)((c->reload & 0x00FF) | v << 8);
            c->write_hi = 0;
            channel_loaded(i);
        }
    }
}

uint8_t timer_in8(uint16_t port)
{
    struct pit_channel *c = &t.ch[port - 0x40];
    if (!c->latch_valid) { /* unlatched read: current count */
        timer_out8(0x43, (uint8_t)((port - 0x40) << 6));
    }
    uint8_t r;
    if (c->access == 2) r = (uint8_t)(c->latched >> 8);
    else if (c->access == 1) r = (uint8_t)c->latched;
    else r = c->read_hi ? (uint8_t)(c->latched >> 8) : (uint8_t)c->latched;
    if (c->access != 3 || c->read_hi) c->latch_valid = 0;
    if (c->access == 3) c->read_hi ^= 1;
    return r;
}

uint16_t timer_pit2_divisor(void) { return t.ch[2].reload; }

void timer_deliver(uint64_t now)
{
    double tn = (double)now;
    if (tn < t.next_irq_us) return;
    /* Catch up at most a quarter second; beyond that (debugger, window
     * dragged) drop the backlog instead of running the game fast. */
    if (tn - t.next_irq_us > 250000) t.next_irq_us = tn;
    int n = 0;
    while (tn >= t.next_irq_us && n < 64) {
        t.next_irq_us += t.period_us;
        hw_call_vector(0x08);
        n++;
    }
}

/* The BIOS INT 8 handler: tick count, then INT 1Ch. */
void bios_int8(void)
{
    t.bios_ticks++;
    if (t.bios_ticks >= 0x1800B0) t.bios_ticks = 0; /* midnight */
    hw_call_vector(0x1C);
}

uint32_t bios_ticks_get(void) { return t.bios_ticks; }
uint32_t hw_bios_ticks(void) { hw_poll(); return t.bios_ticks; }
