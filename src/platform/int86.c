/* int86.c - the BIOS and DOS services the game calls by interrupt. */
#include "hw_internal.h"

#include <time.h>

static void int10(union hw_regs *r, uint8_t *buf)
{
    switch (r->h.ah) {
    case 0x00: video_set_mode(r->h.al); break;
    case 0x01: break; /* cursor shape */
    case 0x02: video_set_cursor(r->h.dh, r->h.dl); break;
    case 0x03: video_get_cursor(&r->h.dh, &r->h.dl); r->x.cx = 0x0607; break;
    case 0x05: break; /* active page: single page text only */
    case 0x0B: video_cga_palette(r->h.bh, r->h.bl); break;
    case 0x0E: video_tty_putc(r->h.al); break;
    case 0x0F:
        r->h.al = video_get_mode();
        r->h.ah = (uint8_t)hw_mem_read8(0x44A);
        r->h.bh = 0;
        break;
    case 0x10: video_int10_palette(r, buf); break;
    case 0x12:
        if (r->h.bl == 0x10) { /* EGA information */
            enum hw_adapter a = g_cfg.adapter;
            if (a == HW_ADAPTER_CGA || a == HW_ADAPTER_HERCULES || a == HW_ADAPTER_TANDY) break; /* no EGA: BL stays 10h */
            r->h.bh = 0;      /* colour */
            r->h.bl = 3;      /* 256 KB */
            r->x.cx = 0x0009; /* switch settings: EGA, enhanced colour display */
        }
        break;
    case 0x1A:
        if (r->h.al == 0x00) {
            enum hw_adapter a = g_cfg.adapter;
            if (a == HW_ADAPTER_VGA || a == HW_ADAPTER_NONE) {
                r->h.al = 0x1A;
                r->h.bl = 0x08; /* VGA, colour analogue display */
                r->h.bh = 0x00;
            }
            /* Other adapters: AL unchanged = function not supported. */
        }
        break;
    default:
        hw_log(1, "int86: INT 10h AH=%02Xh not supported", r->h.ah);
        r->x.cflag = 1;
    }
}

static void int16(union hw_regs *r)
{
    switch (r->h.ah) {
    case 0x00: case 0x10: r->x.ax = hw_bios_key_read(); break;
    case 0x01: case 0x11:
        if (hw_bios_key_available()) { r->x.ax = hw_bios_key_peek(); r->x.cflag = 0; }
        else r->x.ax = 0; /* no key: AX = 0 (ZF is not visible through REGS) */
        break;
    case 0x02: case 0x12: r->h.al = hw_bios_shift_flags(); break;
    default:
        hw_log(1, "int86: INT 16h AH=%02Xh not supported", r->h.ah);
        r->x.cflag = 1;
    }
}

static void int1a(union hw_regs *r)
{
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    uint32_t t;
    switch (r->h.ah) {
    case 0x00:
        t = hw_bios_ticks();
        r->x.cx = (uint16_t)(t >> 16);
        r->x.dx = (uint16_t)t;
        r->h.al = 0;
        break;
#define BCD(v) (uint8_t)(((v) / 10) << 4 | ((v) % 10))
    case 0x02: r->h.ch = BCD(tm->tm_hour); r->h.cl = BCD(tm->tm_min); r->h.dh = BCD(tm->tm_sec); break;
    case 0x04:
        r->h.ch = BCD((tm->tm_year + 1900) / 100);
        r->h.cl = BCD(tm->tm_year % 100);
        r->h.dh = BCD(tm->tm_mon + 1);
        r->h.dl = BCD(tm->tm_mday);
        break;
#undef BCD
    default: hw_log(1, "int86: INT 1Ah AH=%02Xh not supported", r->h.ah); r->x.cflag = 1;
    }
}

static void int21(union hw_regs *r, uint8_t *buf)
{
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    switch (r->h.ah) {
    case 0x02: video_tty_putc(r->h.dl); r->h.al = r->h.dl; break;
    case 0x06:
        if (r->h.dl != 0xFF) { video_tty_putc(r->h.dl); break; }
        if (hw_kbhit()) r->h.al = (uint8_t)hw_getch();
        else r->h.al = 0;
        break;
    case 0x01: r->h.al = (uint8_t)hw_getch(); video_tty_putc(r->h.al); break;
    case 0x07: case 0x08: r->h.al = (uint8_t)hw_getch(); break;
    case 0x0B: r->h.al = hw_kbhit() ? 0xFF : 0x00; break;
    case 0x09:
        if (!buf) { r->x.cflag = 1; break; }
        for (int i = 0; i < 65535 && buf[i] != '$'; i++) video_tty_putc(buf[i]);
        r->h.al = '$';
        break;
    case 0x2A:
        r->x.cx = (uint16_t)(tm->tm_year + 1900);
        r->h.dh = (uint8_t)(tm->tm_mon + 1);
        r->h.dl = (uint8_t)tm->tm_mday;
        r->h.al = (uint8_t)tm->tm_wday;
        break;
    case 0x2C: {
        r->h.ch = (uint8_t)tm->tm_hour;
        r->h.cl = (uint8_t)tm->tm_min;
        r->h.dh = (uint8_t)tm->tm_sec;
        r->h.dl = (uint8_t)((hw_time_us() / 10000) % 100);
        break;
    }
    case 0x30: r->x.ax = 0x1605; r->x.bx = 0; r->x.cx = 0; break; /* DOS 5.22 */
    case 0x4C: hw_exit(r->h.al); break;
    default:
        hw_log(1, "int86: INT 21h AH=%02Xh not supported", r->h.ah);
        r->x.cflag = 1;
    }
}

int hw_int86(int intno, const union hw_regs *in, union hw_regs *out)
{
    return hw_int86x(intno, in, out, NULL);
}

int hw_int86x(int intno, const union hw_regs *in, union hw_regs *out, uint8_t *buf)
{
    union hw_regs r = *in;
    r.x.cflag = 0;
    switch (intno) {
    case 0x10: int10(&r, buf); break;
    case 0x11: r.x.ax = (uint16_t)(hw_mem_read8(0x410) | hw_mem_read8(0x411) << 8); break;
    case 0x16: int16(&r); break;
    case 0x1A: int1a(&r); break;
    case 0x21: int21(&r, buf); break;
    case 0x33: {
        uint16_t m[4] = {r.x.ax, r.x.bx, r.x.cx, r.x.dx};
        hw_int33(m);
        r.x.ax = m[0]; r.x.bx = m[1]; r.x.cx = m[2]; r.x.dx = m[3];
        break;
    }
    default:
        hw_log(1, "int86: INT %02Xh not supported", intno);
        r.x.cflag = 1;
    }
    *out = r;
    return out->x.ax;
}
