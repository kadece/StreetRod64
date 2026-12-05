/* hwdemo: exercises the platform layer the way the DOS game code does,
 * through ports, video memory and interrupt handlers only.
 *
 * Text menu: 1 CGA, 2 EGA, 3 VGA, 4 Hercules, 5 Tandy (like the game's own
 * graphics menu). In a graphics mode: a test pattern with a bar moving at
 * the 72.8 Hz timer rate, page flipping in EGA/VGA. Space beeps through the
 * PC speaker, A plays an AdLib note, Esc returns to the menu, Esc in the
 * menu quits. */
#include <stdio.h>
#include <string.h>

#include "hw.h"

static volatile unsigned ticks;
static hw_isr old_int8;

/* Like the game: PIT at 4x the normal rate, the BIOS handler chained every
 * fourth tick. */
static void timer_isr(void)
{
    ticks++;
    if ((ticks & 3) == 0) old_int8();
    hw_out8(0x20, 0x20);
}

static void print(const char *s)
{
    union hw_regs r;
    for (; *s; s++) {
        if (*s == '\n') { r.h.ah = 0x0E; r.h.al = '\r'; hw_int86(0x10, &r, &r); }
        r.h.ah = 0x0E;
        r.h.al = (uint8_t)*s;
        hw_int86(0x10, &r, &r);
    }
}

static void set_mode(uint8_t m)
{
    union hw_regs r;
    r.h.ah = 0;
    r.h.al = m;
    hw_int86(0x10, &r, &r);
}

static void beep(unsigned hz, unsigned ms)
{
    unsigned div = 1193182 / hz;
    hw_out8(0x43, 0xB6);
    hw_out8(0x42, (uint8_t)div);
    hw_out8(0x42, (uint8_t)(div >> 8));
    hw_out8(0x61, hw_in8(0x61) | 3);
    hw_delay_us(ms * 1000);
    hw_out8(0x61, hw_in8(0x61) & 0xFC);
}

static void adlib(uint8_t reg, uint8_t val)
{
    hw_out8(0x388, reg);
    for (int i = 0; i < 6; i++) hw_in8(0x388);
    hw_out8(0x389, val);
    for (int i = 0; i < 35; i++) hw_in8(0x388);
}

static int adlib_detect(void)
{
    adlib(4, 0x60);
    adlib(4, 0x80);
    uint8_t a = hw_in8(0x388);
    adlib(2, 0xFF);
    adlib(4, 0x21);
    hw_delay_us(100);
    uint8_t b = hw_in8(0x388);
    adlib(4, 0x60);
    adlib(4, 0x80);
    return (a & 0xE0) == 0 && (b & 0xE0) == 0xC0;
}

static void adlib_note(void)
{
    /* Channel 0: a simple organ-like voice, A4. */
    adlib(0x20, 0x01); adlib(0x40, 0x10); adlib(0x60, 0xF0); adlib(0x80, 0x77);
    adlib(0x23, 0x01); adlib(0x43, 0x00); adlib(0x63, 0xF0); adlib(0x83, 0x77);
    adlib(0xA0, 0x41);
    adlib(0xB0, 0x32); /* key on, block 4 */
    hw_delay_us(400000);
    adlib(0xB0, 0x12); /* key off */
}

/* ------------------------------------------------------- pixel writers */

static int cur_mode;

static void ega_pixel(uint32_t page, int x, int y, int c)
{
    uint32_t a = 0xA0000 + page + (uint32_t)(y * 40 + x / 8);
    hw_out16(0x3CE, (uint16_t)(0x8000 >> (x & 7) << 0) | 0x08); /* bit mask */
    hw_out16(0x3CE, 0x0205);                                    /* write mode 2 */
    vram_read(a);                                               /* load latches */
    vram_write(a, (uint8_t)c);
    hw_out16(0x3CE, 0x0005);
    hw_out16(0x3CE, 0xFF08);
}

static void cga_pixel(int x, int y, int c)
{
    uint32_t a = 0xB8000 + (uint32_t)((y & 1) * 0x2000 + (y >> 1) * 80 + x / 4);
    int sh = 6 - (x & 3) * 2;
    vram_write(a, (uint8_t)((vram_read(a) & ~(3 << sh)) | (c & 3) << sh));
}

static void tandy_pixel(int x, int y, int c)
{
    uint32_t a = 0xB8000 + (uint32_t)((y & 3) * 0x2000 + (y >> 2) * 160 + x / 2);
    uint8_t b = vram_read(a);
    b = (x & 1) ? (uint8_t)((b & 0xF0) | (c & 15)) : (uint8_t)((b & 0x0F) | (c & 15) << 4);
    vram_write(a, b);
}

static void herc_pixel(int x, int y, int c)
{
    uint32_t a = 0xB0000 + (uint32_t)((y & 3) * 0x2000 + (y >> 2) * 90 + x / 8);
    uint8_t m = (uint8_t)(0x80 >> (x & 7));
    vram_write(a, c ? (vram_read(a) | m) : (vram_read(a) & (uint8_t)~m));
}

static void pixel(uint32_t page, int x, int y, int c)
{
    switch (cur_mode) {
    case 1: cga_pixel(x, y, c); break;
    case 2: case 3: ega_pixel(page, x, y, c); break;
    case 4: herc_pixel(x * 9 / 4, y * 348 / 200, c & 1); herc_pixel(x * 9 / 4 + 1, y * 348 / 200, c & 1); break;
    case 5: tandy_pixel(x, y, c); break;
    }
}

static void herc_graphics(int on)
{
    static const uint8_t gfx[12] = {0x35, 0x2D, 0x2E, 0x07, 0x5B, 0x02, 0x57, 0x57, 0x02, 0x03, 0x00, 0x00};
    hw_out8(0x3BF, on ? 3 : 0);
    hw_out8(0x3B8, on ? 0x02 : 0x20);
    for (int i = 0; i < 12 && on; i++) { hw_out8(0x3B4, (uint8_t)i); hw_out8(0x3B5, gfx[i]); }
    for (uint32_t a = 0xB0000; a < 0xB8000 && on; a++) vram_write(a, 0);
    hw_out8(0x3B8, on ? 0x0A : 0x28);
}

static void draw_scene(uint32_t page, int frame)
{
    int colors = cur_mode == 1 ? 4 : cur_mode == 4 ? 2 : 16;
    for (int y = 0; y < 160; y += 4)
        for (int x = 0; x < 320; x += 4) {
            int c = (x / 20) % colors;
            for (int dy = 0; dy < 4; dy++)
                for (int dx = 0; dx < 4; dx++) pixel(page, x + dx, y + dy, c);
        }
    for (int y = 160; y < 200; y++)
        for (int x = 0; x < 320; x++) {
            int bar = (x - frame) & 255;
            pixel(page, x, y, bar < 24 ? colors - 1 : 0);
        }
}

static void graphics(int choice)
{
    cur_mode = choice;
    switch (choice) {
    case 1: set_mode(0x04); break;
    case 2: case 3: set_mode(0x0D); break;
    case 4: set_mode(0x03); herc_graphics(1); break;
    case 5: set_mode(0x09); break;
    }
    uint32_t page = 0;
    unsigned last = ~0u;
    for (;;) {
        while (ticks / 2 == last) hw_idle();
        last = ticks / 2;
        if (cur_mode == 2 || cur_mode == 3) {
            /* Draw the hidden page, flip at retrace like the game. */
            page = page ? 0 : 0x2000;
            draw_scene(page, (int)last * 2);
            while (hw_in8(0x3DA) & 8) {}
            hw_out16(0x3D4, (uint16_t)(0x0C | (page >> 8) << 8));
            hw_out16(0x3D4, (uint16_t)(0x0D | (page & 0xFF) << 8));
            while (!(hw_in8(0x3DA) & 8)) {}
        } else {
            draw_scene(0, (int)last * 2);
        }
        while (hw_kbhit()) {
            int k = hw_getch();
            if (k == 0) { hw_getch(); continue; }
            if (k == 27) {
                if (cur_mode == 4) herc_graphics(0);
                return;
            }
            if (k == ' ') beep(880, 120);
            if (k == 'a' || k == 'A') adlib_note();
        }
    }
}

int game_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    old_int8 = hw_set_timer_handler(timer_isr);
    hw_cli();
    hw_out8(0x43, 0x36);
    hw_out8(0x40, 0x00);
    hw_out8(0x40, 0x40); /* divisor 4000h: 72.8 Hz */
    hw_sti();
    int have_adlib = adlib_detect();

    for (;;) {
        set_mode(0x03);
        print("StreetRod64 platform test\n\n");
        print("    1 - CGA      320 x 200 x  4 colors\n");
        print("    2 - EGA      320 x 200 x 16 colors\n");
        print("    3 - VGA      320 x 200 x 16 colors\n");
        print("    4 - Hercules monochrome\n");
        print("    5 - Tandy    320 x 200 x 16 colors\n\n");
        print(have_adlib ? "AdLib found. " : "No AdLib. ");
        print("In a mode: Space = speaker, A = AdLib, Esc = back.\n");
        print("Esc here quits.\n");
        int k;
        do k = hw_getch(); while (!(k == 27 || (k >= '1' && k <= '5')));
        if (k == 27) break;
        graphics(k - '0');
    }
    hw_set_timer_handler(old_int8);
    return 0;
}
