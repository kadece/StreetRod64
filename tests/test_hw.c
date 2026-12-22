/* Tests for the virtual PC hardware (srhw), headless, with a fake clock.
 * Argument: a scratch directory (created) for file tests and PNG renders. */
#include "hw_host.h"
#include "settings.h"
#include "data/png.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MKDIR(p) mkdir((p), 0755)
#endif

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ------------------------------------------------------------ fake host */

static uint64_t fake_now;
static int presents;
static int16_t audio[48000 * 2 * 4];
static int audio_frames;

static uint64_t f_time(void) { return fake_now; }
static void f_sleep(uint32_t us) { fake_now += us; }
static void f_present(void) { presents++; }
static void f_push(const int16_t *s, int n)
{
    int room = (int)(sizeof audio / 4) - audio_frames;
    if (n > room) n = room;
    memcpy(audio + audio_frames * 2, s, (size_t)n * 4);
    audio_frames += n;
}
static int f_queued(void) { return 2400; } /* steady: never under/overrun */
static void f_log(const char *m) { fprintf(stderr, "  log: %s\n", m); }

static struct hw_config cfg;
static char scratch[512];

static void boot(enum hw_adapter a, enum hw_sound snd)
{
    struct hw_host host = {f_time, f_sleep, NULL, f_present, f_push, f_queued, NULL, f_log, NULL};
    hw_config_defaults(&cfg);
    cfg.adapter = a;
    cfg.sound = snd;
    cfg.mouse = 1;
    snprintf(cfg.game_dir, sizeof cfg.game_dir, "%s/game", scratch);
    snprintf(cfg.save_dir, sizeof cfg.save_dir, "%s/save", scratch);
    fake_now = 1000000;
    audio_frames = 0;
    hw_init(&cfg, &host);
}

static void advance(uint64_t us)
{
    uint64_t end = fake_now + us;
    while (fake_now < end) {
        fake_now += 100;
        hw_poll();
    }
}

static uint32_t frame[HW_FRAME_MAX_W * HW_FRAME_MAX_H];

static void save_png(const char *name, int w, int h)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s", scratch, name);
    uint8_t *rgb = malloc((size_t)w * h * 3);
    for (int i = 0; i < w * h; i++) {
        rgb[i * 3] = (uint8_t)(frame[i] >> 16);
        rgb[i * 3 + 1] = (uint8_t)(frame[i] >> 8);
        rgb[i * 3 + 2] = (uint8_t)frame[i];
    }
    sr_png_write_rgb(path, (unsigned)w, (unsigned)h, rgb);
    free(rgb);
}

static void set_mode(uint8_t m)
{
    union hw_regs r;
    r.h.ah = 0;
    r.h.al = m;
    hw_int86(0x10, &r, &r);
}

/* ------------------------------------------------------------- video */

static void test_ega_planar(void)
{
    boot(HW_ADAPTER_EGA, HW_SOUND_NONE);
    set_mode(0x0D);

    /* Write mode 0, map mask = plane 0 and 2: colour 5 at the first 8 px. */
    hw_out16(0x3C4, 0x0502);
    vram_write(0xA0000, 0xFF);
    hw_out16(0x3C4, 0x0F02);
    /* Write mode 2 with bit mask 01h: pixel 15 (last of byte 1) = colour 12. */
    hw_out16(0x3CE, 0x0205);
    hw_out16(0x3CE, 0x0108);
    (void)vram_read(0xA0001);
    vram_write(0xA0001, 12);
    hw_out16(0x3CE, 0x0005);
    hw_out16(0x3CE, 0xFF08);

    /* Read map select returns single planes. */
    hw_out16(0x3CE, 0x0004);
    CHECK(vram_read(0xA0000) == 0xFF);
    hw_out16(0x3CE, 0x0104);
    CHECK(vram_read(0xA0000) == 0x00);
    hw_out16(0x3CE, 0x0304);
    CHECK(vram_read(0xA0001) == 0x01);
    hw_out16(0x3CE, 0x0004);

    /* Latch copy (write mode 1): byte 0 to byte 100 copies all 4 planes. */
    hw_out16(0x3CE, 0x0105);
    (void)vram_read(0xA0000);
    vram_write(0xA0064, 0);
    hw_out16(0x3CE, 0x0005);

    /* Set/reset: colour 9 into byte 200 regardless of the CPU data. */
    hw_out16(0x3CE, 0x0900);
    hw_out16(0x3CE, 0x0F01);
    vram_write(0xA00C8, 0x00);
    hw_out16(0x3CE, 0x0001);

    /* Colour compare (read mode 1): looking for colour 9 in byte 200. */
    hw_out16(0x3CE, 0x0902);
    hw_out16(0x3CE, 0x0805);
    CHECK(vram_read(0xA00C8) == 0xFF);
    CHECK(vram_read(0xA0000) == 0x00);
    hw_out16(0x3CE, 0x0005);

    int w, h;
    hw_video_render(frame, &w, &h);
    CHECK(w == 320 && h == 200);
    CHECK((frame[0] & 0xFFFFFF) == 0xAA00AA);      /* colour 5: magenta */
    CHECK((frame[15] & 0xFFFFFF) == 0xFF5555);     /* colour 12: light red */
    CHECK((frame[14] & 0xFFFFFF) == 0x000000);
    CHECK((frame[800] & 0xFFFFFF) == 0xAA00AA);    /* copied to byte 100 = x 800 -> y 2, x 160 */
    CHECK((frame[1600] & 0xFFFFFF) == 0x5555FF);   /* colour 9 at byte 200 */

    /* Page flip: CRTC start address 2000h shows the second page. */
    hw_out16(0x3C4, 0x0F02);
    vram_write(0xA2000, 0xFF); /* colour 15 */
    hw_out16(0x3D4, 0x200C);
    hw_out16(0x3D4, 0x000D);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0xFFFFFF);
    save_png("ega.png", w, h);

    /* Attribute controller: in 200-line modes bit 4 is intensity, so 14h is
     * light red and 06h is brown. */
    (void)hw_in8(0x3DA);
    hw_out8(0x3C0, 0x0F);
    hw_out8(0x3C0, 0x14);
    hw_out8(0x3C0, 0x20);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0xFF5555);
    (void)hw_in8(0x3DA);
    hw_out8(0x3C0, 0x0F);
    hw_out8(0x3C0, 0x06);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0xAA5500);

    /* INT 10h AX=1002h: all 16 registers + overscan from a buffer. */
    uint8_t pal[17] = {0, 1, 2, 3, 4, 5, 6, 7, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x02, 0};
    union hw_regs r;
    r.x.ax = 0x1002;
    hw_int86x(0x10, &r, &r, pal);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0x00AA00);
}

static void test_vga_dac(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    set_mode(0x0D);
    hw_out16(0x3C4, 0x0F02);
    vram_write(0xA0000, 0x80); /* first pixel colour 15 */
    int w, h;
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0xFFFFFF);
    /* Colour 15 -> attribute 17h -> DAC 17h; reprogram DAC 17h to pure green. */
    hw_out8(0x3C8, 0x17);
    hw_out8(0x3C9, 0);
    hw_out8(0x3C9, 63);
    hw_out8(0x3C9, 0);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0x00FF00);
    hw_out8(0x3C7, 0x17);
    CHECK(hw_in8(0x3C9) == 0 && hw_in8(0x3C9) == 63 && hw_in8(0x3C9) == 0);

    /* Split screen: top from page 2000h, rows from 100 down from address 0
     * (SR1's dashboard). VGA line compare counts double-scanned lines. */
    hw_out16(0x3C4, 0x0F02);
    vram_write(0xA2000 + 99 * 40, 0x00); /* page row 99: colour 0 */
    vram_write(0xA0000, 0xFF);           /* address 0: colour 15 (dashboard) */
    hw_out16(0x3D4, 0x200C);
    hw_out16(0x3D4, 0x000D);
    hw_out16(0x3D4, (uint16_t)(0xC7 << 8 | 0x18)); /* LC = 199 */
    hw_out8(0x3D4, 0x07);
    uint8_t r7 = hw_in8(0x3D5);
    hw_out8(0x3D5, r7 & (uint8_t)~0x10);
    hw_out8(0x3D4, 0x09);
    uint8_t r9 = hw_in8(0x3D5);
    CHECK(r9 & 0x80);
    hw_out8(0x3D5, r9 & (uint8_t)~0x40);
    hw_video_render(frame, &w, &h);
    CHECK((frame[99 * 320] & 0xFFFFFF) == 0x000000);
    CHECK((frame[100 * 320] & 0xFFFFFF) == 0x00FF00); /* DAC 17h set green above */

    set_mode(0x13);
    for (int x = 0; x < 256; x++) vram_write(0xA0000 + (uint32_t)x, (uint8_t)x);
    hw_video_render(frame, &w, &h);
    CHECK((frame[4] & 0xFFFFFF) == 0xAA0000);
    CHECK((frame[15] & 0xFFFFFF) == 0xFFFFFF);
}

static void test_cga(void)
{
    boot(HW_ADAPTER_CGA, HW_SOUND_NONE);
    set_mode(0x04);
    /* Row 0: pixels 0-3 = colours 0,1,2,3. Row 1 is in the odd bank. */
    vram_write(0xB8000, 0x1B);
    vram_write(0xBA000, 0xFF);
    int w, h;
    hw_video_render(frame, &w, &h);
    CHECK(w == 320 && h == 200);
    CHECK((frame[0] & 0xFFFFFF) == 0x000000);
    CHECK((frame[1] & 0xFFFFFF) == 0x55FFFF); /* palette 1, bright: cyan */
    CHECK((frame[2] & 0xFFFFFF) == 0xFF55FF);
    CHECK((frame[3] & 0xFFFFFF) == 0xFFFFFF);
    CHECK((frame[320] & 0xFFFFFF) == 0xFFFFFF);
    /* Palette 0, low intensity, blue background through 3D9h. */
    hw_out8(0x3D9, 0x01);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0x0000AA);
    CHECK((frame[1] & 0xFFFFFF) == 0x00AA00);
    CHECK((frame[3] & 0xFFFFFF) == 0xAA5500);
    save_png("cga.png", w, h);
}

static void test_tandy(void)
{
    boot(HW_ADAPTER_TANDY, HW_SOUND_NONE);
    CHECK(hw_mem_read8(0xFFFFE) == 0xFF);
    /* The game searches F000:0000-FFFF for "Tandy". */
    int found = 0;
    for (uint32_t a = 0xF0000; a < 0xFFFFB; a++)
        if (hw_mem_read8(a) == 'T' && hw_mem_read8(a + 1) == 'a' && hw_mem_read8(a + 2) == 'n') found = 1;
    CHECK(found);
    set_mode(0x09);
    /* 4 banks of 8 KB, 160 bytes per line, high nibble = left pixel. */
    vram_write(0xB8000, 0x1F);
    vram_write(0xB8000 + 0x2000 * 3 + 160, 0xE0); /* line 7 */
    int w, h;
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0x0000AA);
    CHECK((frame[1] & 0xFFFFFF) == 0xFFFFFF);
    CHECK((frame[7 * 320] & 0xFFFFFF) == 0xFFFF55);
    /* Palette register through the video gate array. */
    hw_out8(0x3DA, 0x11);
    hw_out8(0x3DE, 0x04);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0xAA0000);
    save_png("tandy.png", w, h);
    /* Tandy BIOS: INT 10h AX=1000h sets the gate-array palette. */
    union hw_regs r;
    r.x.ax = 0x1000;
    r.h.bl = 1;
    r.h.bh = 0x0E;
    hw_int86(0x10, &r, &r);
    hw_video_render(frame, &w, &h);
    CHECK((frame[0] & 0xFFFFFF) == 0xFFFF55);

    /* Not a Tandy: no signature. */
    boot(HW_ADAPTER_EGA, HW_SOUND_NONE);
    found = 0;
    for (uint32_t a = 0xF0000; a < 0xFFFFB; a++)
        if (hw_mem_read8(a) == 'T') found = 1;
    CHECK(!found);
}

static void test_hercules(void)
{
    boot(HW_ADAPTER_HERCULES, HW_SOUND_NONE);
    hw_out8(0x3BF, 0x03);
    hw_out8(0x3B8, 0x0A); /* graphics, video on, page 0 */
    vram_write(0xB0000, 0x80);
    vram_write(0xB2000, 0x01); /* line 1, pixel 7 */
    vram_write(0xB8000, 0xFF); /* page 1 */
    int w, h;
    hw_video_render(frame, &w, &h);
    CHECK(w == 720 && h == 348);
    CHECK((frame[0] & 0xFFFFFF) == cfg.mono_color);
    CHECK((frame[1] & 0xFFFFFF) == 0);
    CHECK((frame[720 + 7] & 0xFFFFFF) == cfg.mono_color);
    hw_out8(0x3B8, 0x8A); /* show page 1 */
    hw_video_render(frame, &w, &h);
    CHECK((frame[1] & 0xFFFFFF) == cfg.mono_color);
    save_png("herc.png", w, h);
    /* SR1's 640x300: 40 characters, 100 rows of 3 scan lines (3 banks). */
    static const uint8_t sr1[12] = {0x31, 0x28, 0x29, 0x07, 0x6F, 0x02, 0x64, 0x6B, 0x02, 0x02, 0, 0};
    for (int i = 0; i < 12; i++) { hw_out8(0x3B4, (uint8_t)i); hw_out8(0x3B5, sr1[i]); }
    hw_out8(0x3B8, 0x0A);
    vram_write(0xB4000 + 80, 0x80); /* bank 2, row 1 -> scan line 5 */
    hw_video_render(frame, &w, &h);
    CHECK(w == 640 && h == 300);
    CHECK((frame[5 * 640] & 0xFFFFFF) == cfg.mono_color);
    /* Back to text. */
    hw_out8(0x3B8, 0x28);
    hw_video_render(frame, &w, &h);
    CHECK(w == 640);
}

static void test_text(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    set_mode(0x03);
    union hw_regs r;
    const char *s = "Hi";
    for (; *s; s++) { r.h.ah = 0x0E; r.h.al = (uint8_t)*s; hw_int86(0x10, &r, &r); }
    CHECK(vram_read(0xB8000) == 'H' && vram_read(0xB8002) == 'i' && vram_read(0xB8001) == 0x07);
    r.h.ah = 0x0F;
    hw_int86(0x10, &r, &r);
    CHECK(r.h.al == 3 && r.h.ah == 80);
    CHECK(hw_get_video_mode() == 3);
    uint8_t msg[] = "ok$";
    r.h.ah = 0x09;
    hw_int86x(0x21, &r, &r, msg);
    CHECK(vram_read(0xB8004) == 'o' && vram_read(0xB8006) == 'k');
    int w, h;
    hw_video_render(frame, &w, &h);
    CHECK(w == 640 && h == 200);
    int lit = 0;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 16; x++) lit += (frame[y * 640 + x] & 0xFFFFFF) == 0xAAAAAA;
    CHECK(lit > 10);
    save_png("text.png", w, h);
}

static void test_retrace(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    set_mode(0x0D);
    /* Over 100 ms the status bit must go on and off about 7 times. */
    int edges = 0, prev = 0;
    for (int i = 0; i < 100000; i++) {
        fake_now += 1;
        int r = (hw_in8(0x3DA) & 8) != 0;
        if (r && !prev) edges++;
        prev = r;
    }
    CHECK(edges >= 6 && edges <= 8);
}

/* ------------------------------------------------------------- timer */

static int isr_calls, chained_1c;
static hw_isr bios8;
static void my_int8(void) { isr_calls++; if ((isr_calls & 3) == 0) bios8(); }
static void my_int1c(void) { chained_1c++; }

static void test_timer(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    isr_calls = chained_1c = 0;
    bios8 = hw_set_timer_handler(my_int8);
    hw_setvect(0x1C, my_int1c);
    hw_out8(0x43, 0x36);
    hw_out8(0x40, 0x00);
    hw_out8(0x40, 0x40);
    uint32_t t0 = hw_bios_ticks();
    advance(10000000); /* 10 s */
    CHECK(isr_calls >= 726 && isr_calls <= 730); /* 72.8 Hz */
    CHECK(hw_bios_ticks() - t0 >= 181 && hw_bios_ticks() - t0 <= 183);
    CHECK(chained_1c == (int)(hw_bios_ticks() - t0));

    /* cli holds the interrupt back. */
    int before = isr_calls;
    hw_cli();
    fake_now += 100000;
    hw_poll();
    CHECK(isr_calls == before);
    hw_sti();
    CHECK(isr_calls > before);

    /* Speed factor 2: twice the interrupts per host second. */
    hw_set_timer_handler(NULL);
    struct hw_host host = {f_time, f_sleep, NULL, f_present, f_push, f_queued, NULL, f_log, NULL};
    cfg.speed = 2.0;
    hw_init(&cfg, &host);
    isr_calls = 0;
    bios8 = hw_set_timer_handler(my_int8);
    hw_out8(0x43, 0x36);
    hw_out8(0x40, 0x00);
    hw_out8(0x40, 0x40);
    advance(1000000);
    CHECK(isr_calls >= 144 && isr_calls <= 147);

    /* Frames are presented at the mode's refresh rate (70 Hz). */
    presents = 0;
    advance(1000000);
    CHECK(presents >= 138 && presents <= 142); /* 2 virtual seconds */

    /* Counter latch reads count down. */
    hw_out8(0x43, 0x00);
    unsigned a = hw_in8(0x40);
    a |= (unsigned)hw_in8(0x40) << 8;
    fake_now += 3;
    hw_out8(0x43, 0x00);
    unsigned b = hw_in8(0x40);
    b |= (unsigned)hw_in8(0x40) << 8;
    CHECK(a != b);
}

/* ---------------------------------------------------------- keyboard */

static uint8_t seen[16];
static int nseen;
static hw_isr bios9;
static void my_int9(void)
{
    uint8_t sc = hw_in8(0x60);
    if (nseen < 16) seen[nseen++] = sc;
    uint8_t p61 = hw_in8(0x61);
    hw_out8(0x61, p61 | 0x80);
    hw_out8(0x61, p61);
    hw_out8(0x20, 0x20);
}

static void test_keyboard(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    /* BIOS path: 'a', Shift+'a', Up arrow. */
    hw_input_key(0x1E, 1);
    hw_input_key(0x1E, 0);
    hw_input_key(0x2A, 1);
    hw_input_key(0x1E, 1);
    hw_input_key(0x1E, 0);
    hw_input_key(0x2A, 0);
    hw_input_key(0xE048, 1);
    hw_input_key(0xE048, 0);
    hw_input_key(0x3B, 1); /* F1 */
    CHECK(hw_kbhit());
    CHECK(hw_getch() == 'a');
    CHECK(hw_getch() == 'A');
    CHECK(hw_getch() == 0);
    CHECK(hw_getch() == 0x48);
    union hw_regs r;
    r.h.ah = 0x01;
    hw_int86(0x16, &r, &r);
    CHECK(r.x.ax == 0x3B00);
    r.h.ah = 0x00;
    hw_int86(0x16, &r, &r);
    CHECK(r.x.ax == 0x3B00);
    CHECK(!hw_kbhit());

    /* Shift flags. */
    hw_input_key(0x1D, 1);
    hw_poll();
    CHECK(hw_bios_shift_flags() & 0x04);
    CHECK(hw_mem_read8(0x417) & 0x04);
    hw_input_key(0x1D, 0);
    hw_poll();
    CHECK(!(hw_bios_shift_flags() & 0x04));

    /* Game handler: raw scan codes through port 60h, BIOS buffer untouched. */
    nseen = 0;
    bios9 = hw_set_keyboard_handler(my_int9);
    hw_input_key(0x48, 1);
    hw_input_key(0xE04B, 1);
    hw_input_key(0x48, 0);
    hw_poll();
    CHECK(nseen == 4);
    CHECK(seen[0] == 0x48 && seen[1] == 0xE0 && seen[2] == 0x4B && seen[3] == 0xC8);
    CHECK(!hw_kbhit());
    hw_set_keyboard_handler(bios9);
}

/* ------------------------------------------------------- joystick */

static void test_joystick(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    int counts[3];
    double pos[3] = {-1, 0, 1};
    for (int i = 0; i < 3; i++) {
        hw_input_joystick(1, pos[i], 0, 1);
        hw_out8(0x201, 0);
        int n = 0;
        uint8_t v;
        while ((v = hw_in8(0x201)) & 1) n++;
        CHECK(!(v & 0x10)); /* button 1 pressed */
        counts[i] = n;
    }
    CHECK(counts[0] < counts[1] && counts[1] < counts[2]);
    CHECK(counts[2] < 1000);
}

/* ------------------------------------------------------------ mouse */

static void test_mouse(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);
    set_mode(0x0D);
    uint16_t r[4] = {0, 0, 0, 0};
    hw_int33(r);
    CHECK(r[0] == 0xFFFF && r[1] == 2);
    hw_input_mouse(0.5, 0.25, 1);
    r[0] = 3;
    hw_int33(r);
    CHECK(r[1] == 1 && r[2] == 320 && r[3] == 50);
    r[0] = 0x0B;
    hw_int33(r); /* clear the counters */
    /* Relative: one game pixel right = 2 mickeys; keeps counting at the
     * right edge while the position stops. */
    hw_input_mouse_rel(1.0 / 320, 0, 0);
    r[0] = 0x0B;
    hw_int33(r);
    CHECK((int16_t)r[2] == 2 && r[3] == 0);
    hw_input_mouse_rel(2.0, 0.5, 0);
    r[0] = 0x0B;
    hw_int33(r);
    CHECK((int16_t)r[2] == 1280 && (int16_t)r[3] == 200);
    r[0] = 3;
    hw_int33(r);
    CHECK(r[2] == 639 && r[3] == 150);
    hw_input_mouse_rel(0.1, 0, 0);
    r[0] = 0x0B;
    hw_int33(r);
    CHECK((int16_t)r[2] == 64);
}

/* ------------------------------------------------------------- sound */

int sound_render_for_test(int16_t *dst, int frames);

static void test_speaker(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_SPEAKER);
    /* 1000 Hz for 0.5 s. */
    unsigned div = 1193182 / 1000;
    hw_out8(0x43, 0xB6);
    hw_out8(0x42, (uint8_t)div);
    hw_out8(0x42, (uint8_t)(div >> 8));
    hw_out8(0x61, hw_in8(0x61) | 3);
    audio_frames = 0;
    advance(500000);
    hw_out8(0x61, hw_in8(0x61) & 0xFC);
    advance(100000);
    /* Count rising zero crossings in the first 0.5 s. */
    int crossings = 0, n = audio_frames < 24000 ? audio_frames : 24000;
    for (int i = 1; i < n; i++)
        if (audio[(i - 1) * 2] < 0 && audio[i * 2] >= 0) crossings++;
    CHECK(audio_frames >= 28000);
    CHECK(crossings >= 490 && crossings <= 505);
    /* Silent after the speaker is switched off (DC blocker settles). */
    int loud = 0;
    for (int i = audio_frames - 2000; i < audio_frames; i++)
        if (abs(audio[i * 2]) > 300) loud++;
    CHECK(loud == 0);
}

static void adlib_w(uint8_t reg, uint8_t v)
{
    hw_out8(0x388, reg);
    hw_out8(0x389, v);
}

/* Frequency (rising zero crossings a second) and peak of one side of the
 * last n frames. */
static void measure(int side, int n, double *hz, int *peak)
{
    int c = 0, top = 0;
    for (int i = audio_frames - n + 1; i < audio_frames; i++) {
        int a = audio[(i - 1) * 2 + side], b = audio[i * 2 + side];
        if (a < 0 && b >= 0) c++;
        if (abs(b) > top) top = abs(b);
    }
    *hz = c * 48000.0 / n;
    *peak = top;
}

static int pcm_ticks;
static uint32_t pcm_tick(void) { pcm_ticks++; return 10000; }

static void test_pcm(void)
{
    static const int8_t square[8] = {100, 100, 100, 100, -100, -100, -100, -100};
    double hz;
    int l, r;
    boot(HW_ADAPTER_VGA, HW_SOUND_SPEAKER);
    audio_frames = 0;
    hw_pcm_play(0, square, 8, 8000, 64, 0); /* 1 kHz, left, for ever */
    advance(300000);
    measure(0, 9600, &hz, &l);
    measure(1, 9600, &hz, &r);
    CHECK(hz > 990 && hz < 1010);
    CHECK(l > 3000 && l > r * 3);
    hw_pcm_set(0, 4000, 32);
    advance(300000);
    int l2;
    measure(0, 9600, &hz, &l2);
    CHECK(hz > 490 && hz < 510);
    CHECK(l2 < l * 0.6);
    hw_pcm_stop(0);
    CHECK(!hw_pcm_busy(0));
    /* 100 passes of 1 ms end by themselves. */
    hw_pcm_play(1, square, 8, 8000, 64, 100);
    advance(50000);
    CHECK(hw_pcm_busy(1));
    advance(60000);
    CHECK(!hw_pcm_busy(1));
    pcm_ticks = 0;
    hw_pcm_set_tick(pcm_tick);
    advance(1000000);
    CHECK(pcm_ticks >= 98 && pcm_ticks <= 102);
    hw_pcm_set_tick(NULL);
    measure(1, 9600, &hz, &r);
    CHECK(r < 10);
}

static void test_adlib(void)
{
    boot(HW_ADAPTER_VGA, HW_SOUND_ADLIB);
    /* Standard detection sequence. */
    adlib_w(4, 0x60);
    adlib_w(4, 0x80);
    uint8_t a = hw_in8(0x388);
    adlib_w(2, 0xFF);
    adlib_w(4, 0x21);
    fake_now += 100;
    uint8_t b = hw_in8(0x388);
    CHECK((a & 0xE0) == 0x00);
    CHECK((b & 0xE0) == 0xC0);
    adlib_w(4, 0x60);
    adlib_w(4, 0x80);

    audio_frames = 0;
    adlib_w(0x20, 0x01); adlib_w(0x40, 0x10); adlib_w(0x60, 0xF0); adlib_w(0x80, 0x77);
    adlib_w(0x23, 0x01); adlib_w(0x43, 0x00); adlib_w(0x63, 0xF0); adlib_w(0x83, 0x77);
    adlib_w(0xA0, 0x41);
    adlib_w(0xB0, 0x32);
    advance(200000);
    int peak = 0;
    for (int i = 0; i < audio_frames; i++) if (abs(audio[i * 2]) > peak) peak = abs(audio[i * 2]);
#ifdef SR_TEST_NO_OPL
    (void)peak;
#else
    CHECK(peak > 1000);
#endif

    /* No AdLib configured: detection fails. */
    boot(HW_ADAPTER_VGA, HW_SOUND_SPEAKER);
    adlib_w(4, 0x60);
    adlib_w(4, 0x80);
    a = hw_in8(0x388);
    CHECK((a & 0xE0) != 0x00);
}

/* ------------------------------------------------------------- files */

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

static void test_files(void)
{
    char p[700];
    /* Start clean: earlier runs leave saves behind. */
    snprintf(p, sizeof p, "%s/save/CAR.DAT", scratch);
    remove(p);
    snprintf(p, sizeof p, "%s/save/LIB1", scratch);
    remove(p);
    snprintf(p, sizeof p, "%s/game", scratch);
    MKDIR(p);
    snprintf(p, sizeof p, "%s/game/LIB1", scratch);
    write_file(p, "original");
    snprintf(p, sizeof p, "%s/game/Car.Dat", scratch);
    write_file(p, "car");
    boot(HW_ADAPTER_VGA, HW_SOUND_NONE);

    char buf[64] = {0};
    FILE *f = hw_fopen("lib1", "rb");
    CHECK(f != NULL);
    if (f) { CHECK(fread(buf, 1, 63, f) == 8); fclose(f); }
    CHECK(strcmp(buf, "original") == 0);
    f = hw_fopen("C:\\SR\\CAR.DAT", "r");
    CHECK(f != NULL);
    if (f) fclose(f);
    CHECK(hw_fopen("NOPE", "rb") == NULL);

    /* Writing goes to the save folder and shadows the original. */
    f = hw_fopen("LIB1", "wb");
    CHECK(f != NULL);
    if (f) { fputs("saved", f); fclose(f); }
    memset(buf, 0, sizeof buf);
    f = hw_fopen("LIB1", "rb");
    if (f) { CHECK(fread(buf, 1, 63, f) == 5); fclose(f); }
    CHECK(strcmp(buf, "saved") == 0);
    snprintf(p, sizeof p, "%s/game/LIB1", scratch);
    f = fopen(p, "rb");
    memset(buf, 0, sizeof buf);
    if (f) { CHECK(fread(buf, 1, 63, f) == 8); fclose(f); }
    CHECK(strcmp(buf, "original") == 0);

    /* r+ copies the original first. */
    f = hw_fopen("car.dat", "r+b");
    CHECK(f != NULL);
    if (f) { fseek(f, 0, SEEK_END); fputs("2", f); fclose(f); }
    memset(buf, 0, sizeof buf);
    f = hw_fopen("CAR.DAT", "rb");
    if (f) { CHECK(fread(buf, 1, 63, f) == 4); fclose(f); }
    CHECK(strcmp(buf, "car2") == 0);

    /* Saves in a subfolder. */
    f = hw_fopen("SAVES\\GAME1.SAV", "wb");
    CHECK(f != NULL);
    if (f) { fputs("x", f); fclose(f); }
    CHECK(hw_resolve_path("saves/game1.sav") != NULL);
    CHECK(hw_remove("SAVES\\GAME1.SAV") == 0);
    CHECK(hw_resolve_path("saves/game1.sav") == NULL);
    CHECK(hw_remove("LIB1") == 0);   /* the saved copy */
    CHECK(hw_remove("LIB1") != 0);   /* the original stays */
    CHECK(hw_resolve_path("LIB1") != NULL);
}

/* ---------------------------------------------------------- settings */

static void test_settings(void)
{
    struct sr_settings s;
    sr_settings_defaults(&s);
    char *argv[] = {"--res", "1920x1080@60", "--adapter=tandy", "--sound", "speaker", "--scale", "integer", "GAMEARG"};
    int i = 0, used, game = 0;
    while (i < 8) {
        used = sr_settings_option(&s, 8 - i, argv + i);
        CHECK(used >= 0);
        if (used == 0) { game++; i++; } else i += used;
    }
    CHECK(game == 1);
    CHECK(s.fs_w == 1920 && s.fs_h == 1080 && (int)s.fs_hz == 60);
    CHECK(s.hw.adapter == HW_ADAPTER_TANDY && s.hw.sound == HW_SOUND_SPEAKER && s.scale == SR_SCALE_INTEGER);
    char path[600];
    snprintf(path, sizeof path, "%s/test.ini", scratch);
    s.fullscreen = 1;
    CHECK(sr_settings_save(&s, path) == 0);
    struct sr_settings t;
    sr_settings_defaults(&t);
    CHECK(sr_settings_load(&t, path) == 0);
    CHECK(t.fullscreen == 1 && t.fs_w == 1920 && t.hw.adapter == HW_ADAPTER_TANDY && t.scale == SR_SCALE_INTEGER);
    CHECK(sr_settings_set(&t, "adapter", "matrox") != 0);

    /* Mouse on by default; an old ini without a version loses mouse = 0,
     * a current one keeps it. */
    sr_settings_defaults(&t);
    CHECK(t.hw.mouse == 1);
    FILE *f = fopen(path, "w");
    if (f) { fputs("[input]\nmouse = 0\n", f); fclose(f); }
    sr_settings_load(&t, path);
    CHECK(t.hw.mouse == 1);
    t.hw.mouse = 0;
    CHECK(sr_settings_save(&t, path) == 0);
    sr_settings_defaults(&t);
    sr_settings_load(&t, path);
    CHECK(t.hw.mouse == 0);
}

int game_main(int argc, char **argv) { (void)argc; (void)argv; return 0; }

int main(int argc, char **argv)
{
    snprintf(scratch, sizeof scratch, "%s", argc > 1 ? argv[1] : "test_hw_out");
    MKDIR(scratch);
    test_ega_planar();
    test_vga_dac();
    test_cga();
    test_tandy();
    test_hercules();
    test_text();
    test_retrace();
    test_timer();
    test_keyboard();
    test_joystick();
    test_mouse();
    test_speaker();
    test_pcm();
    test_adlib();
    test_files();
    test_settings();
    hw_shutdown();
    if (failures) { fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    printf("all hw tests passed (renders in %s)\n", scratch);
    return 0;
}
