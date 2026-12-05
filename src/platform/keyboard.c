/* keyboard.c - keyboard controller (ports 60h/61h), BIOS INT 9 and INT 16h.
 *
 * Host key events become XT scan code bytes in a queue. hw_poll() delivers
 * each byte as an INT 9: port 60h holds the byte while the handler runs. The
 * default handler (bios_int9) keeps the shift flags and the 16-key BIOS
 * buffer that INT 16h and DOS console input read. */
#include "hw_internal.h"

#include <string.h>

static struct {
    uint8_t queue[256];
    unsigned head, tail;        /* scan code bytes waiting for INT 9 */
    uint8_t port60;
    uint8_t port61;
    uint8_t shift;              /* 0040:0017 */
    int e0;                     /* previous byte was E0h */
    uint16_t buf[16];           /* BIOS key buffer */
    unsigned bhead, btail;
    int pending_scan;           /* getch: second byte of an extended key */
} k;

/* ASCII for scan codes 00h-39h: normal and shifted (US layout). */
static const char kb_normal[0x3A] =
    "\0\x1b" "1234567890-=\b\t" "qwertyuiop[]\r\0" "asdfghjkl;'`\0\\" "zxcvbnm,./\0*\0 ";
static const char kb_shift[0x3A] =
    "\0\x1b" "!@#$%^&*()_+\b\0" "QWERTYUIOP{}\r\0" "ASDFGHJKL:\"~\0|" "ZXCVBNM<>?\0*\0 ";
/* Keypad 47h-53h with Num Lock on. */
static const char kb_pad[13] = "789-456+1230.";

void kbd_init(void)
{
    memset(&k, 0, sizeof k);
    k.shift = 0x20; /* Num Lock on, as after boot on most machines */
}

void hw_input_key(uint16_t code, int down)
{
    uint8_t c = (uint8_t)code;
    if ((code >> 8) == 0xE0) {
        k.queue[k.tail++ & 255] = 0xE0;
    }
    k.queue[k.tail++ & 255] = down ? c : (uint8_t)(c | 0x80);
    if (k.tail - k.head > 200) k.head = k.tail - 200; /* nobody reads: drop old */
}

void kbd_deliver(void)
{
    while (k.head != k.tail) {
        k.port60 = k.queue[k.head++ & 255];
        hw_call_vector(0x09);
    }
}

uint8_t kbd_port60(void) { return k.port60; }

uint8_t kbd_port61(void)
{
    /* Bit 4 toggles with DRAM refresh (every 15 us); some delay loops
     * count it. Bit 5 is PIT channel 2 output; reported low. */
    uint8_t refresh = (uint8_t)(((hw_now_us() * 1000 / 15085) & 1) << 4);
    return (uint8_t)((k.port61 & 0x0F) | refresh);
}

void kbd_out61(uint8_t v)
{
    uint8_t old = k.port61;
    k.port61 = v;
    if ((old ^ v) & 3) sound_speaker_changed();
}

uint8_t kbd_port61_raw(void) { return k.port61; }

/* ------------------------------------------------------- BIOS INT 9 */

static void buf_put(uint16_t w)
{
    if (k.btail - k.bhead >= 15) return; /* full: the BIOS would beep */
    k.buf[k.btail++ & 15] = w;
}

static uint16_t translate(uint8_t sc, int ext)
{
    int shift = (k.shift & 3) != 0, ctrl = (k.shift & 4) != 0, alt = (k.shift & 8) != 0;
    int caps = (k.shift & 0x40) != 0, num = (k.shift & 0x20) != 0;

    if (ext) {
        if (sc == 0x1C) return ctrl ? 0x1C0A : 0x1C0D;   /* keypad Enter */
        if (sc == 0x35) return 0x352F;                    /* keypad / */
        if (sc >= 0x47 && sc <= 0x53) {
            if (alt) return (uint16_t)((sc + 0x50) << 8);
            if (ctrl) {
                static const uint8_t c[13] = {0x77, 0x8D, 0x84, 0, 0x73, 0, 0x74, 0, 0x75, 0x91, 0x76, 0x92, 0x93};
                return (uint16_t)(c[sc - 0x47] << 8);
            }
            return (uint16_t)(sc << 8);
        }
        return 0;
    }
    if (sc >= 0x3B && sc <= 0x44) { /* F1-F10 */
        if (alt) return (uint16_t)((sc + 0x2D) << 8);
        if (ctrl) return (uint16_t)((sc + 0x23) << 8);
        if (shift) return (uint16_t)((sc + 0x19) << 8);
        return (uint16_t)(sc << 8);
    }
    if (sc == 0x57 || sc == 0x58) { /* F11, F12 */
        uint8_t base = sc == 0x57 ? 0x85 : 0x86;
        if (alt) return (uint16_t)((base + 6) << 8);
        if (ctrl) return (uint16_t)((base + 4) << 8);
        if (shift) return (uint16_t)((base + 2) << 8);
        return (uint16_t)(base << 8);
    }
    if (sc >= 0x47 && sc <= 0x53) { /* keypad */
        if (sc == 0x4A) return 0x4A2D;
        if (sc == 0x4E) return 0x4E2B;
        if (alt || ctrl) return (uint16_t)(sc << 8);
        if (num != shift) return (uint16_t)(sc << 8 | (uint8_t)kb_pad[sc - 0x47]);
        return (uint16_t)(sc << 8);
    }
    if (sc >= 0x3A) return 0;
    char ch = kb_normal[sc];
    if (!ch && sc != 0x0F) return 0;
    if (alt) {
        if (sc >= 0x02 && sc <= 0x0D) return (uint16_t)((sc + 0x76) << 8); /* Alt+digits */
        return (uint16_t)(sc << 8);
    }
    if (ctrl) {
        if (ch >= 'a' && ch <= 'z') return (uint16_t)(sc << 8 | (ch - 'a' + 1));
        if (sc == 0x1C) return 0x1C0A;
        if (sc == 0x0E) return 0x0E7F;
        if (sc == 0x01) return 0x011B;
        if (sc == 0x39) return 0x3920;
        return (uint16_t)(sc << 8);
    }
    if (sc == 0x0F) return shift ? 0x0F00 : 0x0F09;
    int letter = ch >= 'a' && ch <= 'z';
    int up = letter ? (shift != caps) : shift;
    return (uint16_t)(sc << 8 | (uint8_t)(up ? kb_shift[sc] : ch));
}

void bios_int9(void)
{
    uint8_t b = k.port60;
    if (b == 0xE0 || b == 0xE1) { k.e0 = 1; return; }
    int ext = k.e0;
    k.e0 = 0;
    int up = b & 0x80;
    uint8_t sc = b & 0x7F;

    if (ext && (sc == 0x2A || sc == 0x36)) return; /* fake shifts */
    uint8_t bit = 0;
    switch (sc) {
    case 0x2A: bit = 0x02; break;
    case 0x36: bit = 0x01; break;
    case 0x1D: bit = 0x04; break;
    case 0x38: bit = 0x08; break;
    }
    if (bit) {
        if (up) k.shift &= (uint8_t)~bit;
        else k.shift |= bit;
        return;
    }
    if (up) return;
    switch (sc) {
    case 0x3A: k.shift ^= 0x40; return;
    case 0x45: k.shift ^= 0x20; return;
    case 0x46: k.shift ^= 0x10; return;
    case 0x52: if (!ext && !(k.shift & 0x20)) k.shift ^= 0x80; break;
    }
    if (ext && sc == 0x52) k.shift ^= 0x80;
    uint16_t w = translate(sc, ext);
    if (w) buf_put(w);
}

/* ---------------------------------------------------- INT 16h / DOS */

uint8_t hw_bios_shift_flags(void) { return k.shift; }

int hw_bios_key_available(void)
{
    hw_poll();
    return k.bhead != k.btail;
}

uint16_t hw_bios_key_peek(void)
{
    hw_poll();
    return k.bhead != k.btail ? k.buf[k.bhead & 15] : 0;
}

uint16_t hw_bios_key_read(void)
{
    while (!hw_bios_key_available()) hw_idle();
    return k.buf[k.bhead++ & 15];
}

int hw_kbhit(void)
{
    if (k.pending_scan) return 1;
    return hw_bios_key_available();
}

int hw_getch(void)
{
    if (k.pending_scan) {
        int s = k.pending_scan;
        k.pending_scan = 0;
        return s;
    }
    uint16_t w = hw_bios_key_read();
    uint8_t ascii = (uint8_t)w;
    if (ascii == 0 || ascii == 0xE0) {
        k.pending_scan = w >> 8;
        return 0;
    }
    return ascii;
}

uint16_t hw_xt_from_ascii(char c, int *needs_shift)
{
    *needs_shift = 0;
    for (int i = 1; i < 0x3A; i++) {
        if (kb_normal[i] == c) return (uint16_t)i;
        if (kb_shift[i] == c) { *needs_shift = 1; return (uint16_t)i; }
    }
    if (c == '\n') return 0x1C;
    return 0;
}
