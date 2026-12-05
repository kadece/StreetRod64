#include "png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];
static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
    c ^= 0xffffffffu;
    while (n--) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8_t)v; }

static int chunk(FILE *f, const char *type, const uint8_t *data, size_t n)
{
    uint8_t hdr[8];
    be32(hdr, (uint32_t)n);
    memcpy(hdr + 4, type, 4);
    uint32_t c = crc(crc(0, (const uint8_t *)type, 4), data, n);
    uint8_t t[4];
    be32(t, c);
    return fwrite(hdr, 1, 8, f) == 8 && (n == 0 || fwrite(data, 1, n, f) == n) &&
           fwrite(t, 1, 4, f) == 4;
}

static int write_png(const char *path, unsigned w, unsigned h, const uint8_t *rgb, unsigned ch)
{
    static int inited;
    if (!inited) { crc_init(); inited = 1; }
    size_t row = (size_t)w * ch + 1, raw_n = row * h;
    size_t blocks = (raw_n + 65534) / 65535;
    size_t z_n = 2 + raw_n + blocks * 5 + 4;
    uint8_t *raw = malloc(raw_n), *z = malloc(z_n);
    if (!raw || !z) { free(raw); free(z); return -1; }
    for (unsigned y = 0; y < h; y++) {
        raw[y * row] = 0;
        memcpy(raw + y * row + 1, rgb + (size_t)y * w * ch, (size_t)w * ch);
    }
    uint8_t *q = z;
    *q++ = 0x78; *q++ = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t off = 0; off < raw_n;) {
        size_t n = raw_n - off > 65535 ? 65535 : raw_n - off;
        *q++ = (off + n == raw_n) ? 1 : 0;
        *q++ = n & 0xff; *q++ = (uint8_t)(n >> 8);
        *q++ = ~n & 0xff; *q++ = (uint8_t)(~n >> 8);
        memcpy(q, raw + off, n);
        for (size_t i = 0; i < n; i++) { a = (a + raw[off + i]) % 65521; b = (b + a) % 65521; }
        q += n;
        off += n;
    }
    be32(q, (b << 16) | a);
    q += 4;

    FILE *f = fopen(path, "wb");
    int ok = f != NULL;
    if (ok) {
        static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
        uint8_t ihdr[13];
        be32(ihdr, w); be32(ihdr + 4, h);
        ihdr[8] = 8; ihdr[9] = ch == 4 ? 6 : 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
        ok = fwrite(sig, 1, 8, f) == 8 && chunk(f, "IHDR", ihdr, 13) &&
             chunk(f, "IDAT", z, (size_t)(q - z)) && chunk(f, "IEND", NULL, 0);
        ok = (fclose(f) == 0) && ok;
    }
    free(raw);
    free(z);
    return ok ? 0 : -1;
}

int sr_png_write_rgb(const char *path, unsigned w, unsigned h, const uint8_t *rgb)
{
    return write_png(path, w, h, rgb, 3);
}

int sr_png_write_rgba(const char *path, unsigned w, unsigned h, const uint8_t *rgba)
{
    return write_png(path, w, h, rgba, 4);
}
