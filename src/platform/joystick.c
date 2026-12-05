/* joystick.c - game port 201h.
 *
 * A write starts the four one-shots; each axis bit then reads 1 until its
 * timer runs out, after a time proportional to the stick position. DOS games
 * measure that by counting loop iterations, which on a modern CPU would give
 * enormous counts, so here the time is measured in reads of port 201h: an
 * axis bit stays set for 16 + position * 480 reads (centre about 256). A
 * time limit of 3 ms (virtual) stops loops that do not read the port
 * between checks. Buttons read 0 when pressed. */
#include "hw_internal.h"

#define READS_MIN 16
#define READS_RANGE 480

static struct {
    int present;
    double x, y;      /* -1..1 */
    int buttons;
    int remaining[2];
    uint64_t start_us;
} j;

void hw_input_joystick(int present, double x, double y, int buttons)
{
    j.present = present;
    j.x = x < -1 ? -1 : x > 1 ? 1 : x;
    j.y = y < -1 ? -1 : y > 1 ? 1 : y;
    j.buttons = buttons;
}

void joy_out(void)
{
    j.remaining[0] = READS_MIN + (int)((j.x + 1) / 2 * READS_RANGE);
    j.remaining[1] = READS_MIN + (int)((j.y + 1) / 2 * READS_RANGE);
    j.start_us = hw_now_us();
}

uint8_t joy_in(void)
{
    if (!g_cfg.joystick) return 0xFF;
    uint8_t r = 0xF0;
    if (j.present) {
        if (j.buttons & 1) r &= (uint8_t)~0x10;
        if (j.buttons & 2) r &= (uint8_t)~0x20;
        int timed_out = hw_now_us() - j.start_us > 3000;
        for (int a = 0; a < 2; a++)
            if (j.remaining[a] > 0) {
                j.remaining[a]--;
                if (!timed_out) r |= (uint8_t)(1 << a);
            }
    } else {
        /* Port present, no stick: axes never time out. */
        r |= 0x0F;
    }
    return r;
}
