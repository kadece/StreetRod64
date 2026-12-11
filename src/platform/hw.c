/* hw.c - core of the virtual PC: time, port dispatch, interrupt delivery. */
#include "hw_internal.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

struct hw_config g_cfg;
struct hw_host g_host;

static struct {
    int initialised;
    uint64_t host_start;   /* host time at hw_init */
    hw_isr vectors[256];
    int cli_depth;
    int in_irq;
    int in_poll;
    uint64_t next_frame_us;
    uint64_t last_pump_us;
} hw;

void hw_config_defaults(struct hw_config *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->adapter = HW_ADAPTER_NONE;
    cfg->sound = HW_SOUND_ADLIB;
    cfg->speed = 1.0;
    cfg->mouse = 1; /* SR1 is mouse-driven; it has its own "nomouse" option */
    cfg->joystick = 1;
    cfg->audio_rate = 48000;
    cfg->volume = 80;
    cfg->mono_color = 0xE8E8E8;
    strcpy(cfg->game_dir, ".");
    strcpy(cfg->save_dir, ".");
}

const struct hw_config *hw_get_config(void) { return &g_cfg; }

int hw_option(const char *key, const char *set, char *cur, size_t cur_len)
{
    if (!key) return -1;
    if (set && !strcmp(key, "mouse")) g_cfg.mouse = set[0] == '1' || set[0] == 'o' || set[0] == 'y';
    if (g_host.option) return g_host.option(key, set, cur, (int)cur_len);
    if (!strcmp(key, "mouse")) {
        if (cur && cur_len > 1) { cur[0] = g_cfg.mouse ? '1' : '0'; cur[1] = 0; }
        return 0;
    }
    return -1;
}
enum hw_adapter hw_config_adapter(void) { return g_cfg.adapter; }

int hw_init(const struct hw_config *cfg, const struct hw_host *host)
{
    memset(&hw, 0, sizeof hw);
    g_cfg = *cfg;
    if (g_cfg.speed <= 0) g_cfg.speed = 1.0;
    g_host = *host;
    hw.host_start = g_host.time_us();
    hw.initialised = 1;
    hw.vectors[0x08] = bios_int8;
    hw.vectors[0x09] = bios_int9;
    video_init();
    timer_init();
    kbd_init();
    mouse_init();
    files_init();
    sound_init();
    return 0;
}

void hw_shutdown(void)
{
    if (!hw.initialised) return;
    sound_shutdown();
    hw.initialised = 0;
}

uint64_t hw_now_us(void)
{
    uint64_t t = g_host.time_us() - hw.host_start;
    if (g_cfg.speed != 1.0) t = (uint64_t)((double)t * g_cfg.speed);
    return t;
}

uint64_t hw_time_us(void) { return hw_now_us(); }

void hw_exit(int code)
{
    hw_shutdown();
    if (g_host.exit) g_host.exit(code);
    exit(code);
}

void hw_log(int once, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (once) {
        /* Remember the messages already logged by their hash. */
        static uint32_t seen[512];
        static int nseen;
        uint32_t h = 2166136261u;
        for (const char *c = buf; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
        for (int i = 0; i < nseen; i++)
            if (seen[i] == h) return;
        if (nseen < 512) seen[nseen++] = h;
    }
    if (g_host.log) g_host.log(buf);
    else fprintf(stderr, "%s\n", buf);
}

void hw_fatal(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    hw_log(0, "fatal: %s", buf);
    if (g_host.fatal) g_host.fatal(buf);
    hw_exit(3);
}

/* ------------------------------------------------------------ vectors */

hw_isr hw_setvect(uint8_t vector, hw_isr handler)
{
    hw_isr old = hw.vectors[vector];
    if (!handler) {
        if (vector == 0x08) handler = bios_int8;
        else if (vector == 0x09) handler = bios_int9;
    }
    hw.vectors[vector] = handler;
    return old;
}

hw_isr hw_getvect(uint8_t vector) { return hw.vectors[vector]; }
hw_isr hw_set_timer_handler(hw_isr fn) { return hw_setvect(0x08, fn); }
hw_isr hw_set_keyboard_handler(hw_isr fn) { return hw_setvect(0x09, fn); }

void hw_call_vector(uint8_t vector)
{
    hw_isr fn = hw.vectors[vector];
    if (!fn) return;
    hw.in_irq++;
    fn();
    hw.in_irq--;
}

void hw_cli(void) { hw.cli_depth = 1; }

void hw_sti(void)
{
    hw.cli_depth = 0;
    hw_poll();
}

/* ------------------------------------------------------------ polling */

void hw_poll(void)
{
    if (!hw.initialised || hw.in_poll) return;
    hw.in_poll = 1;
    uint64_t now = hw_now_us();

    /* Host events at most every 2 ms: SDL_PumpEvents is not free. */
    if (now - hw.last_pump_us >= 2000 || now < hw.last_pump_us) {
        hw.last_pump_us = now;
        if (g_host.pump_events) g_host.pump_events();
    }

    /* Interrupts are not nested: a handler that polls does not get
     * re-entered, as with IF=0 on a real CPU. */
    if (!hw.in_irq && !hw.cli_depth) {
        timer_deliver(now);
        kbd_deliver();
    }

    sound_update(now);

    if (now >= hw.next_frame_us) {
        double period = 1e6 / video_frame_hz();
        hw.next_frame_us += (uint64_t)period;
        if (hw.next_frame_us <= now) hw.next_frame_us = now + (uint64_t)period;
        if (g_host.present) g_host.present();
    }
    hw.in_poll = 0;
}

void hw_idle(void)
{
    hw_poll();
    if (g_host.sleep_us) g_host.sleep_us(1000);
}

void hw_delay_us(uint32_t us)
{
    uint64_t end = hw_now_us() + us;
    while (hw_now_us() < end) {
        hw_poll();
        uint64_t now = hw_now_us();
        if (now + 1500 < end && g_host.sleep_us) g_host.sleep_us(1000);
    }
}

/* -------------------------------------------------------------- ports */

void hw_out8(uint16_t port, uint8_t v)
{
    if (video_handles_port(port)) { video_out8(port, v); return; }
    switch (port) {
    case 0x20: case 0x21: case 0xA0: case 0xA1: return; /* PIC: EOI, masks */
    case 0x40: case 0x41: case 0x42: case 0x43: timer_out8(port, v); return;
    case 0x61: kbd_out61(v); return;
    case 0x201: joy_out(); return;
    case 0x388: case 0x389: sound_adlib_out(port, v); return;
    default:
        hw_log(1, "hw: unhandled out to port %03Xh", port);
    }
}

void hw_out16(uint16_t port, uint16_t v)
{
    hw_out8(port, (uint8_t)v);
    hw_out8((uint16_t)(port + 1), (uint8_t)(v >> 8));
}

uint8_t hw_in8(uint16_t port)
{
    hw_poll();
    if (video_handles_port(port)) return video_in8(port);
    switch (port) {
    case 0x20: case 0xA0: return 0;
    case 0x21: case 0xA1: return 0;
    case 0x40: case 0x41: case 0x42: return timer_in8(port);
    case 0x60: return kbd_port60();
    case 0x61: return kbd_port61();
    case 0x201: return joy_in();
    case 0x388: case 0x389: return sound_adlib_in(port);
    default:
        hw_log(1, "hw: unhandled in from port %03Xh", port);
        return 0xFF;
    }
}

uint16_t hw_in16(uint16_t port)
{
    uint8_t lo = hw_in8(port);
    return (uint16_t)(lo | hw_in8((uint16_t)(port + 1)) << 8);
}
