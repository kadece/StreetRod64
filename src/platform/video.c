/* video.c - display adapters: EGA/VGA planar memory, CGA, Tandy, Hercules.
 *
 * The machine is a superset: it accepts every adapter's ports and modes, and
 * the monitor shows whatever the last mode set (or Hercules port write)
 * selected. The configured adapter only changes what detection code sees
 * (BIOS EGA info, ROM signature) and how 200-line EGA colours are produced
 * (EGA: attribute value as IRGB; VGA: through the DAC). */
#include "hw_internal.h"

#include <math.h>
#include <string.h>

#include "../../third_party/font8x8/font8x8_basic.h"

enum disp {
    DISP_TEXT,      /* CGA/EGA/VGA colour text at B8000 */
    DISP_CGA4,      /* 320x200x4 */
    DISP_CGA2,      /* 640x200x2 */
    DISP_TANDY16,   /* 320x200x16, Tandy / PCjr mode 9 */
    DISP_PLANAR,    /* EGA/VGA 16-colour planar, 320 or 640 wide */
    DISP_VGA256,    /* mode 13h and unchained variants */
    DISP_HERC_GFX,  /* 720x348 monochrome */
    DISP_MONO_TEXT  /* MDA/Hercules text at B0000 */
};

static const uint32_t cga_rgb[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

static struct {
    uint8_t mode;
    enum disp disp;
    int width, height, cols, rows;

    /* EGA/VGA */
    uint8_t planes[4][65536];
    uint8_t latch[4];
    uint8_t seq_idx, seq[8];
    uint8_t gc_idx, gc[16];
    uint8_t crtc_idx, crtc[32];
    uint8_t attr_idx, attr[32];
    int attr_flip;
    uint8_t misc;
    uint8_t dac[256][3];
    uint8_t dac_widx, dac_ridx, dac_wcomp, dac_rcomp, pel_mask;

    /* CGA / Tandy: Tandy video RAM is 8 pages of 16 KB at the top of
     * system memory; B8000 is a window onto it. CGA uses the same model
     * with the default page. */
    uint8_t sysvid[8 * 16384];
    uint8_t cga_mode, cga_color;
    uint8_t tandy_page;
    uint8_t tandy_idx, tandy_pal[16], tandy_palmask, tandy_border, tandy_modectl;

    /* Hercules */
    uint8_t herc[65536];
    uint8_t herc_mode, herc_config;
    uint8_t herc_crtc_idx, herc_crtc[32];

    uint8_t cur_row, cur_col;
    unsigned frames;
} v;

/* ------------------------------------------------------------ helpers */

static int is_vga(void) { return g_cfg.adapter != HW_ADAPTER_EGA; }

static void dac_set(int i, uint32_t rgb)
{
    v.dac[i][0] = (uint8_t)((rgb >> 16 & 0xFF) >> 2);
    v.dac[i][1] = (uint8_t)((rgb >> 8 & 0xFF) >> 2);
    v.dac[i][2] = (uint8_t)((rgb & 0xFF) >> 2);
}

static uint32_t ega64_rgb(uint8_t c)
{
    unsigned r = ((c >> 2) & 1) * 0xAA + ((c >> 5) & 1) * 0x55;
    unsigned g = ((c >> 1) & 1) * 0xAA + ((c >> 4) & 1) * 0x55;
    unsigned b = ((c >> 0) & 1) * 0xAA + ((c >> 3) & 1) * 0x55;
    return r << 16 | g << 8 | b;
}

/* 200-line EGA modes drive the monitor with IRGB: bit 4 is intensity. */
static uint32_t ega200_rgb(uint8_t c) { return cga_rgb[(c & 7) | ((c & 0x10) >> 1)]; }

static void load_default_dac(int lines200)
{
    for (int i = 0; i < 64; i++) dac_set(i, lines200 ? ega200_rgb((uint8_t)i) : ega64_rgb((uint8_t)i));
    for (int i = 64; i < 256; i++) dac_set(i, 0);
}

static void load_vga256_dac(void)
{
    for (int i = 0; i < 16; i++) dac_set(i, cga_rgb[i]);
    for (int i = 0; i < 16; i++) {
        unsigned g = (unsigned)(i * 255 / 15);
        dac_set(16 + i, g << 16 | g << 8 | g);
    }
    /* Not the exact BIOS table: a hue wheel at three brightness levels. */
    for (int i = 32; i < 248; i++) {
        int k = i - 32, level = k / 72, hue = k % 72;
        int seg = hue / 12, f = (hue % 12) * 255 / 12;
        int r, g, b;
        switch (seg) {
        case 0: r = 255; g = f; b = 0; break;
        case 1: r = 255 - f; g = 255; b = 0; break;
        case 2: r = 0; g = 255; b = f; break;
        case 3: r = 0; g = 255 - f; b = 255; break;
        case 4: r = f; g = 0; b = 255; break;
        default: r = 255; g = 0; b = 255 - f; break;
        }
        int scale = 255 - level * 80;
        dac_set(i, (unsigned)(r * scale / 255) << 16 | (unsigned)(g * scale / 255) << 8 |
                       (unsigned)(b * scale / 255));
    }
    for (int i = 248; i < 256; i++) dac_set(i, 0);
}

void video_init(void)
{
    memset(&v, 0, sizeof v);
    v.pel_mask = 0xFF;
    for (int i = 0; i < 16; i++) v.tandy_pal[i] = (uint8_t)i;
    v.tandy_palmask = 0x0F;
    video_set_mode(0x03);
}

/* --------------------------------------------------------- mode set */

void video_set_mode(uint8_t mode)
{
    int keep = mode & 0x80;
    mode &= 0x7F;
    v.mode = mode;
    v.herc_mode = 0;
    v.cur_row = v.cur_col = 0;

    memset(v.seq, 0, sizeof v.seq);
    memset(v.gc, 0, sizeof v.gc);
    memset(v.crtc, 0, sizeof v.crtc);
    v.seq[2] = 0x0F;
    v.seq[4] = 0x06;
    v.gc[5] = 0x00;
    v.gc[6] = 0x05;
    v.gc[7] = 0x0F;
    v.gc[8] = 0xFF;
    v.attr[0x10] = 0x01;
    v.attr[0x12] = 0x0F;
    v.attr_flip = 0;
    v.tandy_page = 0x3F;
    v.cga_color = 0x30;
    v.cols = 80;
    v.rows = 25;

    int lines200 = 1;
    switch (mode) {
    case 0x00: case 0x01:
        v.disp = DISP_TEXT; v.cols = 40; v.width = 320; v.height = 200; v.cga_mode = 0x28; break;
    case 0x02: case 0x03:
        v.disp = DISP_TEXT; v.width = 640; v.height = 200; v.cga_mode = 0x29; break;
    case 0x04: case 0x05:
        v.disp = DISP_CGA4; v.width = 320; v.height = 200;
        v.cga_mode = mode == 4 ? 0x2A : 0x2E; break;
    case 0x06:
        v.disp = DISP_CGA2; v.width = 640; v.height = 200; v.cga_mode = 0x1E; v.cga_color = 0x0F; break;
    case 0x07:
        v.disp = DISP_MONO_TEXT; v.width = 720; v.height = 350; lines200 = 0; break;
    case 0x08: case 0x09: case 0x0A:
        /* Modes 8 and 0Ah are rare; show them as mode 9. */
        v.disp = DISP_TANDY16; v.width = 320; v.height = 200; v.cga_mode = 0x1A; v.tandy_page = 0xF6;
        v.tandy_modectl = 0x1B; break;
    case 0x0D:
        v.disp = DISP_PLANAR; v.width = 320; v.height = 200; v.crtc[0x13] = 20; break;
    case 0x0E:
        v.disp = DISP_PLANAR; v.width = 640; v.height = 200; v.crtc[0x13] = 40; break;
    case 0x0F: case 0x10:
        v.disp = DISP_PLANAR; v.width = 640; v.height = 350; v.crtc[0x13] = 40; lines200 = 0; break;
    case 0x11: case 0x12:
        v.disp = DISP_PLANAR; v.width = 640; v.height = 480; v.crtc[0x13] = 40; lines200 = 0; break;
    case 0x13:
        v.disp = DISP_VGA256; v.width = 320; v.height = 200; v.crtc[0x13] = 40;
        v.seq[4] = 0x0E; v.gc[5] = 0x40; v.attr[0x10] = 0x41; break;
    default:
        hw_log(1, "video: mode %02Xh not supported, using 03h", mode);
        video_set_mode(0x03 | (uint8_t)keep);
        return;
    }

    /* CRTC split-screen registers as the BIOS leaves them: line compare off
     * (all ones), and on VGA the 200-line modes are double scanned. */
    v.crtc[0x18] = 0xFF;
    v.crtc[0x07] |= 0x10;
    v.crtc[0x09] = is_vga() ? (uint8_t)(0x40 | (lines200 && v.disp != DISP_TEXT ? 0x80 : 0)) : 0;

    if (lines200) {
        for (int i = 0; i < 8; i++) {
            v.attr[i] = (uint8_t)i;
            v.attr[i + 8] = (uint8_t)(0x10 + i);
        }
    } else {
        static const uint8_t ega350[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07,
                                           0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F};
        memcpy(v.attr, ega350, 16);
    }
    if (mode == 0x13) {
        for (int i = 0; i < 16; i++) v.attr[i] = (uint8_t)i;
        load_vga256_dac();
    } else {
        load_default_dac(lines200);
    }
    for (int i = 0; i < 16; i++) v.tandy_pal[i] = (uint8_t)i;
    v.tandy_palmask = 0x0F;

    if (!keep) {
        memset(v.planes, 0, sizeof v.planes);
        if (v.disp == DISP_TEXT || v.disp == DISP_MONO_TEXT) {
            /* Blank text: spaces in light grey. */
            uint8_t *mem = v.disp == DISP_TEXT ? v.sysvid + 7 * 16384 : v.herc;
            for (int i = 0; i < 4000; i += 2) { mem[i] = ' '; mem[i + 1] = 0x07; }
            if (v.disp == DISP_TEXT) memset(v.sysvid, 0, 7 * 16384);
        } else {
            memset(v.sysvid, 0, sizeof v.sysvid);
        }
        if (v.disp != DISP_MONO_TEXT) memset(v.herc, 0, sizeof v.herc);
    }
}

uint8_t video_get_mode(void) { return v.disp == DISP_HERC_GFX ? 0x07 : v.mode; }

void hw_set_video_mode(uint8_t mode) { video_set_mode(mode); }
uint8_t hw_get_video_mode(void) { return video_get_mode(); }

void video_set_cursor(uint8_t row, uint8_t col) { v.cur_row = row; v.cur_col = col; }
void video_get_cursor(uint8_t *row, uint8_t *col) { *row = v.cur_row; *col = v.cur_col; }

void video_mouse_cursor_space(int *w, int *h)
{
    /* The mouse driver's virtual screen: 640 wide in 320-pixel modes. */
    *w = v.width < 640 ? 640 : v.width;
    *h = v.height;
    if (v.disp == DISP_TEXT || v.disp == DISP_MONO_TEXT) { *w = v.cols * 8; *h = 200; }
}

/* ------------------------------------------------- B8000 window (CGA) */

static int tandy32k(void) { return (v.tandy_page & 0xC0) == 0xC0; }

static uint32_t sysvid_cpu_base(void)
{
    unsigned page = (v.tandy_page >> 3) & 7;
    if (tandy32k()) page &= 6;
    return page * 16384u;
}

static uint32_t sysvid_crt_base(void)
{
    unsigned page = v.tandy_page & 7;
    if (tandy32k()) page &= 6;
    return page * 16384u;
}

static uint8_t *sysvid_ptr(uint32_t off)
{
    off &= tandy32k() ? 0x7FFF : 0x3FFF;
    return &v.sysvid[(sysvid_cpu_base() + off) & (sizeof v.sysvid - 1)];
}

/* ------------------------------------------------- EGA/VGA planar */

static uint8_t alu(uint8_t d, uint8_t latch)
{
    switch ((v.gc[3] >> 3) & 3) {
    case 1: return d & latch;
    case 2: return d | latch;
    case 3: return d ^ latch;
    default: return d;
    }
}

static uint8_t ror8(uint8_t x, int n) { n &= 7; return (uint8_t)((x >> n) | (x << ((8 - n) & 7))); }

static void planar_write(uint32_t off, uint8_t val)
{
    if (v.seq[4] & 0x08) { /* chain 4 (mode 13h) */
        int p = off & 3;
        if (v.seq[2] & (1 << p)) v.planes[p][(off >> 2) & 0xFFFF] = val;
        return;
    }
    off &= 0xFFFF;
    uint8_t mask = v.gc[8], mapmask = v.seq[2] & 0x0F;
    int wmode = v.gc[5] & 3;
    for (int p = 0; p < 4; p++) {
        if (!(mapmask & (1 << p))) continue;
        uint8_t d, l = v.latch[p];
        switch (wmode) {
        case 0: {
            d = ror8(val, v.gc[3] & 7);
            if (v.gc[1] & (1 << p)) d = (v.gc[0] & (1 << p)) ? 0xFF : 0x00;
            d = alu(d, l);
            d = (uint8_t)((d & mask) | (l & ~mask));
            break;
        }
        case 1:
            d = l;
            break;
        case 2:
            d = (val & (1 << p)) ? 0xFF : 0x00;
            d = alu(d, l);
            d = (uint8_t)((d & mask) | (l & ~mask));
            break;
        default: { /* VGA write mode 3 */
            uint8_t m = ror8(val, v.gc[3] & 7) & mask;
            d = (v.gc[0] & (1 << p)) ? 0xFF : 0x00;
            d = alu(d, l);
            d = (uint8_t)((d & m) | (l & ~m));
            break;
        }
        }
        v.planes[p][off] = d;
    }
}

static uint8_t planar_read(uint32_t off)
{
    if (v.seq[4] & 0x08) return v.planes[off & 3][(off >> 2) & 0xFFFF];
    off &= 0xFFFF;
    for (int p = 0; p < 4; p++) v.latch[p] = v.planes[p][off];
    if (!(v.gc[5] & 0x08)) return v.latch[v.gc[4] & 3];
    /* Read mode 1: colour compare. */
    uint8_t result = 0xFF;
    for (int p = 0; p < 4; p++) {
        if (!(v.gc[7] & (1 << p))) continue;
        uint8_t want = (v.gc[2] & (1 << p)) ? 0xFF : 0x00;
        result &= (uint8_t)~(v.latch[p] ^ want);
    }
    return result;
}

/* ------------------------------------------------------ memory access */

static int herc_page1_mapped(void) { return (v.herc_config & 2) && v.disp == DISP_HERC_GFX; }

uint8_t vram_read(uint32_t a)
{
    if (a >= 0xA0000 && a < 0xB0000) return planar_read(a - 0xA0000);
    if (a >= 0xB0000 && a < 0xB8000) return v.herc[a - 0xB0000];
    if (a >= 0xB8000 && a < 0xC0000) {
        if (herc_page1_mapped()) return v.herc[a - 0xB0000];
        return *sysvid_ptr(a - 0xB8000);
    }
    return hw_mem_read8(a);
}

void vram_write(uint32_t a, uint8_t val)
{
    if (a >= 0xA0000 && a < 0xB0000) planar_write(a - 0xA0000, val);
    else if (a >= 0xB0000 && a < 0xB8000) v.herc[a - 0xB0000] = val;
    else if (a >= 0xB8000 && a < 0xC0000) {
        if (herc_page1_mapped()) v.herc[a - 0xB0000] = val;
        else *sysvid_ptr(a - 0xB8000) = val;
    }
}

uint16_t vram_read16(uint32_t a) { return (uint16_t)(vram_read(a) | vram_read(a + 1) << 8); }

void vram_write16(uint32_t a, uint16_t val)
{
    vram_write(a, (uint8_t)val);
    vram_write(a + 1, (uint8_t)(val >> 8));
}

/* ------------------------------------------------------------- ports */

int video_handles_port(uint16_t p)
{
    return (p >= 0x3B0 && p <= 0x3BF) || (p >= 0x3C0 && p <= 0x3CF) || (p >= 0x3D0 && p <= 0x3DF);
}

double video_frame_hz(void)
{
    if (v.disp == DISP_HERC_GFX || v.disp == DISP_MONO_TEXT) return 50.0;
    if (is_vga() && (v.disp == DISP_PLANAR || v.disp == DISP_VGA256 || v.disp == DISP_TEXT))
        return v.height == 480 ? 60.0 : 70.0;
    return 60.0;
}

/* Vertical retrace and display-enable status from virtual time. */
static void raster_state(int *vretrace, int *hblank)
{
    double hz = video_frame_hz();
    double frame_us = 1e6 / hz;
    double t = fmod((double)hw_now_us(), frame_us) / frame_us; /* 0..1 in the frame */
    double visible = hz > 65 ? 400.0 / 449 : (v.height == 480 ? 480.0 / 525 : 200.0 / 262);
    double lines = hz > 65 ? 449 : (v.height == 480 ? 525 : 262);
    /* Retrace is made about 5% of the frame: long enough that a wait loop
     * doing some work between reads still sees it. */
    *vretrace = t >= visible + 0.01 && t < visible + 0.06;
    double in_line = fmod(t * lines, 1.0);
    *hblank = t >= visible || in_line > 0.8;
}

static void herc_check_display(void)
{
    if (v.herc_mode & 0x02) v.disp = DISP_HERC_GFX;
    else if (v.disp == DISP_HERC_GFX) v.disp = DISP_MONO_TEXT;
    if (v.disp == DISP_HERC_GFX) { v.width = 720; v.height = 348; }
    else if (v.disp == DISP_MONO_TEXT) { v.width = 720; v.height = 350; v.cols = 80; v.rows = 25; }
}

void video_out8(uint16_t p, uint8_t val)
{
    switch (p) {
    /* Hercules / MDA */
    case 0x3B4: v.herc_crtc_idx = val & 31; break;
    case 0x3B5: v.herc_crtc[v.herc_crtc_idx] = val; break;
    case 0x3B8:
        if (!(v.herc_config & 1)) val &= (uint8_t)~0x02; /* graphics not allowed yet */
        if (!(v.herc_config & 2)) val &= 0x7F;
        v.herc_mode = val;
        if ((val & 0x02) || v.disp == DISP_HERC_GFX) herc_check_display();
        break;
    case 0x3BF: v.herc_config = val & 3; break;

    /* EGA/VGA */
    case 0x3C0:
        if (!v.attr_flip) v.attr_idx = val & 0x3F;
        else if ((v.attr_idx & 0x1F) < 0x15) v.attr[v.attr_idx & 0x1F] = val;
        v.attr_flip ^= 1;
        break;
    case 0x3C2: v.misc = val; break;
    case 0x3C4: v.seq_idx = val & 7; break;
    case 0x3C5: v.seq[v.seq_idx] = val; break;
    case 0x3C6: v.pel_mask = val; break;
    case 0x3C7: v.dac_ridx = val; v.dac_rcomp = 0; break;
    case 0x3C8: v.dac_widx = val; v.dac_wcomp = 0; break;
    case 0x3C9:
        v.dac[v.dac_widx][v.dac_wcomp] = val & 0x3F;
        if (++v.dac_wcomp == 3) { v.dac_wcomp = 0; v.dac_widx++; }
        break;
    case 0x3CE: v.gc_idx = val & 15; break;
    case 0x3CF: v.gc[v.gc_idx] = val; break;

    /* CRTC (colour) */
    case 0x3D4: v.crtc_idx = val & 31; break;
    case 0x3D5: v.crtc[v.crtc_idx] = val; break;

    /* CGA */
    case 0x3D8: v.cga_mode = val; break;
    case 0x3D9: v.cga_color = val; break;

    /* Tandy video gate array: index at 3DAh, data at 3DEh. */
    case 0x3DA: v.tandy_idx = val & 0x1F; break;
    case 0x3DE:
        if (v.tandy_idx >= 0x10) v.tandy_pal[v.tandy_idx - 0x10] = val & 0x0F;
        else if (v.tandy_idx == 1) v.tandy_palmask = val & 0x0F;
        else if (v.tandy_idx == 2) v.tandy_border = val & 0x0F;
        else if (v.tandy_idx == 3) v.tandy_modectl = val;
        break;
    case 0x3DF: v.tandy_page = val; break;
    default:
        hw_log(1, "video: unhandled out to port %03Xh", p);
    }
}

uint8_t video_in8(uint16_t p)
{
    int vr, hb;
    switch (p) {
    case 0x3B5: return v.herc_crtc[v.herc_crtc_idx];
    case 0x3BA:
        /* Hercules status: bit 7 low during vertical retrace, bit 0 hsync. */
        raster_state(&vr, &hb);
        return (uint8_t)((vr ? 0x00 : 0x80) | (hb ? 0x01 : 0x00) | 0x70);
    case 0x3C1: return v.attr[v.attr_idx & 0x1F];
    case 0x3C5: return v.seq[v.seq_idx];
    case 0x3C6: return v.pel_mask;
    case 0x3C7: return v.dac_wcomp ? 0x00 : 0x03;
    case 0x3C8: return v.dac_widx;
    case 0x3C9: {
        uint8_t r = v.dac[v.dac_ridx][v.dac_rcomp];
        if (++v.dac_rcomp == 3) { v.dac_rcomp = 0; v.dac_ridx++; }
        return r;
    }
    case 0x3CC: return v.misc;
    case 0x3CF: return v.gc[v.gc_idx];
    case 0x3D5: return v.crtc[v.crtc_idx];
    case 0x3DA:
        v.attr_flip = 0;
        raster_state(&vr, &hb);
        return (uint8_t)((vr ? 0x08 : 0) | (hb ? 0x01 : 0));
    default:
        return 0xFF;
    }
}

/* ------------------------------------------------------- BIOS helpers */

void video_tty_putc(uint8_t c)
{
    if (v.disp != DISP_TEXT && v.disp != DISP_MONO_TEXT) {
        /* Teletype in graphics modes: track the cursor only. */
        if (c == '\n') v.cur_row++;
        else if (c == '\r') v.cur_col = 0;
        else if (++v.cur_col >= v.cols) { v.cur_col = 0; v.cur_row++; }
        if (v.cur_row >= v.rows) v.cur_row = (uint8_t)(v.rows - 1);
        return;
    }
    uint8_t *mem = v.disp == DISP_TEXT ? &v.sysvid[sysvid_crt_base()] : v.herc;
    int cols = v.cols, rows = v.rows;
    switch (c) {
    case '\r': v.cur_col = 0; break;
    case '\n': v.cur_row++; break;
    case '\b': if (v.cur_col) v.cur_col--; break;
    case 7: break;
    default:
        mem[(v.cur_row * cols + v.cur_col) * 2] = c;
        if (++v.cur_col >= cols) { v.cur_col = 0; v.cur_row++; }
    }
    if (v.cur_row >= rows) {
        memmove(mem, mem + cols * 2, (size_t)(rows - 1) * cols * 2);
        for (int i = 0; i < cols; i++) {
            mem[((rows - 1) * cols + i) * 2] = ' ';
            mem[((rows - 1) * cols + i) * 2 + 1] = 0x07;
        }
        v.cur_row = (uint8_t)(rows - 1);
    }
}

void video_cga_palette(uint8_t bh, uint8_t bl)
{
    if (bh == 0) v.cga_color = (uint8_t)((v.cga_color & 0xE0) | (bl & 0x1F));
    else v.cga_color = (uint8_t)((v.cga_color & 0xDF) | ((bl & 1) << 5));
}

void video_int10_palette(union hw_regs *r, uint8_t *table)
{
    if (v.disp == DISP_TANDY16) {
        /* Tandy 1000 BIOS: the same calls set the video gate array's
         * 4-bit (IRGB) palette registers. */
        switch (r->h.al) {
        case 0x00: v.tandy_pal[r->h.bl & 15] = r->h.bh & 15; return;
        case 0x01: v.tandy_border = r->h.bh & 15; return;
        case 0x02:
            if (table) { for (int i = 0; i < 16; i++) v.tandy_pal[i] = table[i] & 15; v.tandy_border = table[16] & 15; }
            return;
        default: break;
        }
    }
    switch (r->h.al) {
    case 0x00: if (r->h.bl < 16) v.attr[r->h.bl] = r->h.bh; break;
    case 0x01: v.attr[0x11] = r->h.bh; break;
    case 0x02:
        if (table) { memcpy(v.attr, table, 16); v.attr[0x11] = table[16]; }
        break;
    case 0x07: r->h.bh = r->h.bl < 16 ? v.attr[r->h.bl] : 0; break;
    case 0x10:
        v.dac[r->x.bx & 0xFF][0] = r->h.dh & 0x3F;
        v.dac[r->x.bx & 0xFF][1] = r->h.ch & 0x3F;
        v.dac[r->x.bx & 0xFF][2] = r->h.cl & 0x3F;
        break;
    case 0x09: /* read all palette registers + overscan */
        if (table) { memcpy(table, v.attr, 16); table[16] = v.attr[0x11]; }
        break;
    case 0x12:
        if (table)
            for (unsigned i = 0; i < r->x.cx && r->x.bx + i < 256; i++)
                for (int k = 0; k < 3; k++) v.dac[r->x.bx + i][k] = table[i * 3 + k] & 0x3F;
        break;
    case 0x17:
        if (table)
            for (unsigned i = 0; i < r->x.cx && r->x.bx + i < 256; i++)
                for (int k = 0; k < 3; k++) table[i * 3 + k] = v.dac[r->x.bx + i][k];
        break;
    case 0x15:
        r->h.dh = v.dac[r->x.bx & 0xFF][0];
        r->h.ch = v.dac[r->x.bx & 0xFF][1];
        r->h.cl = v.dac[r->x.bx & 0xFF][2];
        break;
    default:
        hw_log(1, "video: INT 10h AX=10%02Xh not supported", r->h.al);
    }
}

/* --------------------------------------------------------- rendering */

static uint32_t dac_rgb(uint8_t i)
{
    i &= v.pel_mask;
    uint32_t r = v.dac[i][0], g = v.dac[i][1], b = v.dac[i][2];
    r = r << 2 | r >> 4;
    g = g << 2 | g >> 4;
    b = b << 2 | b >> 4;
    return r << 16 | g << 8 | b;
}

/* Colour of a 4-bit pixel through the attribute controller. */
static uint32_t attr_rgb(uint8_t pix, int lines200)
{
    uint8_t a = v.attr[pix & v.attr[0x12] & 0x0F];
    if (!is_vga()) return lines200 ? ega200_rgb(a) : ega64_rgb(a);
    uint8_t idx;
    if (v.attr[0x10] & 0x80) idx = (uint8_t)((a & 0x0F) | (v.attr[0x14] & 0x0F) << 4);
    else idx = (uint8_t)((a & 0x3F) | (v.attr[0x14] & 0x0C) << 4);
    return dac_rgb(idx);
}

static void render_text(uint32_t *px, const uint8_t *mem, int mono, int *w, int *h)
{
    int cols = v.cols, rows = v.rows;
    *w = cols * 8;
    *h = rows * 8;
    uint32_t start = mono ? 0 : (uint32_t)(v.crtc[0x0C] << 8 | v.crtc[0x0D]) * 2;
    uint32_t mono_fg = g_cfg.mono_color & 0xFFFFFF;
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            uint32_t o = (start + (uint32_t)(r * cols + c) * 2) & 0x3FFF;
            uint8_t ch = mem[o], at = mem[o + 1];
            uint32_t fg, bg;
            if (mono) {
                fg = (at & 0x07) ? mono_fg : 0;
                if (at & 0x08) fg = mono_fg | 0x202020;
                bg = (at & 0x70) == 0x70 ? mono_fg : 0;
                if (bg) fg = 0;
            } else {
                fg = cga_rgb[at & 0x0F];
                bg = cga_rgb[(at >> 4) & 0x07];
            }
            const char *glyph = ch < 128 ? font8x8_basic[ch] : font8x8_basic['?'];
            if (ch >= 0xB0 && ch <= 0xDF) glyph = NULL; /* box/shade: draw a block */
            for (int y = 0; y < 8; y++) {
                uint8_t bits = glyph ? (uint8_t)glyph[y] : (uint8_t)(ch == 0xB0 ? 0x22 : ch == 0xB1 ? 0x55 : 0xFF);
                uint32_t *row = px + (r * 8 + y) * *w + c * 8;
                for (int x = 0; x < 8; x++) row[x] = 0xFF000000u | ((bits >> x) & 1 ? fg : bg);
            }
        }
    if (!mono && cols == 40) { /* keep the 4:3 frame consistent */ }
}

unsigned hw_video_render(uint32_t *px, int *w, int *h)
{
    int x, y;
    v.frames++;
    switch (v.disp) {
    case DISP_TEXT:
        render_text(px, &v.sysvid[sysvid_crt_base()], 0, w, h);
        break;
    case DISP_MONO_TEXT:
        render_text(px, v.herc, 1, w, h);
        break;
    case DISP_CGA4: {
        *w = 320; *h = 200;
        const uint8_t *mem = &v.sysvid[sysvid_crt_base()];
        uint32_t start = (uint32_t)(v.crtc[0x0C] << 8 | v.crtc[0x0D]) * 2;
        int set = (v.cga_color >> 5) & 1, bright = (v.cga_color & 0x10) ? 8 : 0;
        uint32_t lut[4];
        lut[0] = cga_rgb[v.cga_color & 0x0F];
        if (v.cga_mode & 0x04) { lut[1] = cga_rgb[3 + bright]; lut[2] = cga_rgb[4 + bright]; lut[3] = cga_rgb[7 + bright]; }
        else if (set) { lut[1] = cga_rgb[3 + bright]; lut[2] = cga_rgb[5 + bright]; lut[3] = cga_rgb[7 + bright]; }
        else { lut[1] = cga_rgb[2 + bright]; lut[2] = cga_rgb[4 + bright]; lut[3] = cga_rgb[6 + bright]; }
        for (y = 0; y < 200; y++) {
            uint32_t line = start + (uint32_t)((y & 1) << 13) + (uint32_t)(y >> 1) * 80;
            for (x = 0; x < 320; x++) {
                uint8_t b = mem[(line + (uint32_t)(x >> 2)) & 0x3FFF];
                px[y * 320 + x] = 0xFF000000u | lut[(b >> (6 - (x & 3) * 2)) & 3];
            }
        }
        break;
    }
    case DISP_CGA2: {
        *w = 640; *h = 200;
        const uint8_t *mem = &v.sysvid[sysvid_crt_base()];
        uint32_t fg = cga_rgb[v.cga_color & 0x0F];
        for (y = 0; y < 200; y++) {
            uint32_t line = (uint32_t)((y & 1) << 13) + (uint32_t)(y >> 1) * 80;
            for (x = 0; x < 640; x++) {
                uint8_t b = mem[(line + (uint32_t)(x >> 3)) & 0x3FFF];
                px[y * 640 + x] = 0xFF000000u | ((b >> (7 - (x & 7))) & 1 ? fg : 0);
            }
        }
        break;
    }
    case DISP_TANDY16: {
        *w = 320; *h = 200;
        uint32_t base = sysvid_crt_base();
        uint32_t start = (uint32_t)(v.crtc[0x0C] << 8 | v.crtc[0x0D]) * 2;
        uint32_t lut[16];
        for (int i = 0; i < 16; i++) lut[i] = cga_rgb[v.tandy_pal[i & v.tandy_palmask]];
        for (y = 0; y < 200; y++) {
            uint32_t line = start + (uint32_t)((y & 3) << 13) + (uint32_t)(y >> 2) * 160;
            for (x = 0; x < 320; x += 2) {
                uint8_t b = v.sysvid[(base + ((line + (uint32_t)(x >> 1)) & 0x7FFF)) & (sizeof v.sysvid - 1)];
                px[y * 320 + x] = 0xFF000000u | lut[b >> 4];
                px[y * 320 + x + 1] = 0xFF000000u | lut[b & 15];
            }
        }
        break;
    }
    case DISP_PLANAR: {
        *w = v.width; *h = v.height;
        int lines200 = v.height == 200;
        uint32_t lut[16];
        for (int i = 0; i < 16; i++) lut[i] = 0xFF000000u | attr_rgb((uint8_t)i, lines200);
        uint32_t start = (uint32_t)(v.crtc[0x0C] << 8 | v.crtc[0x0D]);
        uint32_t pitch = (uint32_t)v.crtc[0x13] * 2;
        if (!pitch) pitch = (uint32_t)v.width / 8;
        /* Line compare: from the scan line after it, the display restarts
         * at address 0 (split screen; SR1 keeps its dashboard there). */
        uint32_t lc = v.crtc[0x18] | (uint32_t)(v.crtc[0x07] & 0x10) << 4;
        if (is_vga()) lc |= (uint32_t)(v.crtc[0x09] & 0x40) << 3;
        uint32_t scans = ((uint32_t)(v.crtc[0x09] & 0x1F) + 1) * (is_vga() && (v.crtc[0x09] & 0x80) ? 2 : 1);
        int split = (int)((lc + scans) / scans);
        for (y = 0; y < v.height; y++) {
            uint32_t line = y < split ? start + (uint32_t)y * pitch : (uint32_t)(y - split) * pitch;
            for (x = 0; x < v.width; x += 8) {
                uint32_t o = (line + (uint32_t)(x >> 3)) & 0xFFFF;
                uint8_t p0 = v.planes[0][o], p1 = v.planes[1][o], p2 = v.planes[2][o], p3 = v.planes[3][o];
                uint32_t *dst = px + y * v.width + x;
                for (int b = 0; b < 8; b++) {
                    int s = 7 - b;
                    int c = ((p0 >> s) & 1) | ((p1 >> s) & 1) << 1 | ((p2 >> s) & 1) << 2 | ((p3 >> s) & 1) << 3;
                    dst[b] = lut[c];
                }
            }
        }
        break;
    }
    case DISP_VGA256: {
        *w = 320; *h = 200;
        uint32_t lut[256];
        for (int i = 0; i < 256; i++) lut[i] = 0xFF000000u | dac_rgb((uint8_t)i);
        uint32_t start = (uint32_t)(v.crtc[0x0C] << 8 | v.crtc[0x0D]);
        for (y = 0; y < 200; y++)
            for (x = 0; x < 320; x++) {
                uint8_t c;
                if (v.seq[4] & 0x08) {
                    uint32_t a = start * 4 + (uint32_t)(y * 320 + x);
                    c = v.planes[a & 3][(a >> 2) & 0xFFFF];
                } else {
                    c = v.planes[x & 3][(start + (uint32_t)y * v.crtc[0x13] * 2 + (uint32_t)(x >> 2)) & 0xFFFF];
                }
                px[y * 320 + x] = lut[c];
            }
        break;
    }
    case DISP_HERC_GFX: {
        /* Geometry from the CRTC, as games reprogram it (SR1 uses 640x300:
         * 40 characters, 100 rows of 3 scan lines, so 3 banks). The BIOS
         * graphics setup is 45 characters, 87 rows of 4 scan lines. */
        int bytes = v.herc_crtc[1] * 2, scans = (v.herc_crtc[9] & 3) + 1, rows = v.herc_crtc[6];
        if (bytes < 16 || bytes > 90 || rows < 10 || rows * scans > 350) { bytes = 90; scans = 4; rows = 87; }
        int pw = bytes * 8, ph = rows * scans;
        *w = pw; *h = ph;
        const uint8_t *mem = v.herc + ((v.herc_mode & 0x80) ? 0x8000 : 0);
        uint32_t start = (uint32_t)(v.herc_crtc[0x0C] << 8 | v.herc_crtc[0x0D]) * 2;
        uint32_t fg = 0xFF000000u | (g_cfg.mono_color & 0xFFFFFF);
        int on = (v.herc_mode & 0x08) != 0;
        for (y = 0; y < ph; y++) {
            uint32_t line = (uint32_t)((y % scans) << 13) + ((start + (uint32_t)(y / scans) * (uint32_t)bytes) & 0x1FFF);
            for (x = 0; x < pw; x++)
                px[y * pw + x] = on && ((mem[(line + (uint32_t)(x >> 3)) & 0x7FFF] >> (7 - (x & 7))) & 1) ? fg : 0xFF000000u;
        }
        break;
    }
    }
    mouse_draw(px, *w, *h);
    return v.frames;
}

/* ------------------------------------------------- BIOS data and ROM */

uint8_t hw_mem_read8(uint32_t a)
{
    if (a >= 0xA0000 && a < 0xC0000) return vram_read(a);
    if (a >= 0x400 && a < 0x500) {
        uint32_t t;
        switch (a) {
        case 0x410: { /* equipment word, low byte */
            uint8_t eq = 0x21; /* diskette, 80x25 colour */
            if (g_cfg.adapter == HW_ADAPTER_HERCULES) eq = 0x31;
            else if (g_cfg.adapter == HW_ADAPTER_EGA || g_cfg.adapter == HW_ADAPTER_VGA ||
                     g_cfg.adapter == HW_ADAPTER_NONE) eq = 0x01;
            return eq;
        }
        case 0x411: return g_cfg.joystick ? 0x10 : 0x00;
        case 0x413: return 640 & 0xFF;
        case 0x414: return 640 >> 8;
        case 0x417: return hw_bios_shift_flags();
        case 0x449: return video_get_mode();
        case 0x44A: return (uint8_t)v.cols;
        case 0x450: return v.cur_col;
        case 0x451: return v.cur_row;
        case 0x463: return (v.disp == DISP_MONO_TEXT || v.disp == DISP_HERC_GFX) ? 0xB4 : 0xD4;
        case 0x464: return 0x03;
        case 0x465: return v.cga_mode;
        case 0x466: return v.cga_color;
        case 0x46C: case 0x46D: case 0x46E: case 0x46F:
            t = bios_ticks_get();
            return (uint8_t)(t >> ((a - 0x46C) * 8));
        case 0x484: return (uint8_t)(v.rows - 1);
        case 0x485: return 8;
        case 0x487: return g_cfg.adapter == HW_ADAPTER_EGA ? 0x60 : 0x60;
        case 0x488: return 0x09;
        default: return 0;
        }
    }
    if (a >= 0xF0000 && a < 0x100000) {
        if (a == 0xFFFFE) return 0xFF; /* PC/XT/Tandy 1000 machine id */
        if (g_cfg.adapter == HW_ADAPTER_TANDY) {
            if (a == 0xFC000) return 0x21; /* Tandy 1000 BIOS marker */
            static const char sig[] = "Tandy Corporation";
            if (a >= 0xFC001 && a < 0xFC001 + sizeof sig - 1) return (uint8_t)sig[a - 0xFC001];
            static const char sig2[] = "TANDY";
            if (a >= 0xFC020 && a < 0xFC020 + sizeof sig2 - 1) return (uint8_t)sig2[a - 0xFC020];
        }
        return 0;
    }
    return 0;
}

void hw_mem_sync_image(uint8_t *img)
{
    for (uint32_t a = 0x400; a < 0x500; a++) img[a] = hw_mem_read8(a);
    for (uint32_t a = 0xF0000; a < 0x100000; a++) img[a] = hw_mem_read8(a);
}
