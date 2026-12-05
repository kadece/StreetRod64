#include "exepack.h"
#include <stdlib.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

#define FAIL(msg) do { if (err) *err = (msg); free(image); free(relocs); return -1; } while (0)

int sr_exepack_unpack(const uint8_t *in, size_t in_size, sr_exe_unpacked *out,
                      const char **err)
{
    uint8_t *image = NULL;
    uint32_t *relocs = NULL;
    memset(out, 0, sizeof *out);
    if (in_size < 0x20 || in[0] != 'M' || in[1] != 'Z') FAIL("not an MZ executable");

    size_t hdr = (size_t)rd16(in + 8) * 16;
    size_t cs = rd16(in + 0x16);
    uint16_t minalloc = rd16(in + 0x0a);
    size_t img_size = in_size - hdr;
    size_t stub_off = cs * 16;
    if (hdr >= in_size || stub_off + 18 > img_size) FAIL("header points outside file");

    const uint8_t *img = in + hdr;
    const uint8_t *stub = img + stub_off;
    if (stub[14] != 'R' || stub[15] != 'B') FAIL("no EXEPACK signature (RB)");

    uint16_t real_ip = rd16(stub + 0), real_cs = rd16(stub + 2);
    uint16_t exepack_size = rd16(stub + 6);
    uint16_t real_sp = rd16(stub + 8), real_ss = rd16(stub + 10);
    size_t dest_len = (size_t)rd16(stub + 12) * 16;
    if (stub_off + exepack_size > img_size) FAIL("EXEPACK block truncated");

    /* Decompress backwards. The compressed image is everything before the stub. */
    size_t comp_len = stub_off;
    image = calloc(1, dest_len > comp_len ? dest_len : comp_len);
    if (!image) FAIL("out of memory");
    memcpy(image, img, comp_len < dest_len ? comp_len : dest_len);

    size_t src = comp_len, dst = dest_len;
    while (src > 0 && img[src - 1] == 0xff) src--;
    for (;;) {
        if (src < 3) FAIL("compressed stream underflow");
        uint8_t cmd = img[--src];
        src -= 2;
        size_t len = rd16(img + src);
        if (len > dst) FAIL("output underflow");
        if ((cmd & 0xfe) == 0xb0) {
            if (src < 1) FAIL("fill underflow");
            uint8_t fill = img[--src];
            dst -= len;
            memset(image + dst, fill, len);
        } else if ((cmd & 0xfe) == 0xb2) {
            if (src < len) FAIL("copy underflow");
            src -= len;
            dst -= len;
            memmove(image + dst, img + src, len);
        } else {
            FAIL("unknown EXEPACK command");
        }
        if (cmd & 1) break;
    }

    /* Relocation table: 16 groups (count + offsets) ending exactly at
     * exepack_size. Its start follows the stub code, whose length varies
     * between EXEPACK versions, so search for the start that fits. */
    unsigned nrel = 0;
    int found = 0;
    for (size_t start = 18; start + 32 <= exepack_size && !found; start++) {
        size_t p = start;
        unsigned n = 0;
        int ok = 1;
        for (int g = 0; g < 16; g++) {
            if (p + 2 > exepack_size) { ok = 0; break; }
            unsigned c = rd16(stub + p);
            p += 2 + 2u * c;
            n += c;
            if (p > exepack_size) { ok = 0; break; }
        }
        if (ok && p == exepack_size) {
            relocs = malloc(sizeof *relocs * (n ? n : 1));
            if (!relocs) FAIL("out of memory");
            p = start;
            for (int g = 0; g < 16; g++) {
                unsigned c = rd16(stub + p);
                p += 2;
                for (unsigned k = 0; k < c; k++, p += 2)
                    relocs[nrel++] = ((uint32_t)(g * 0x1000) << 16) | rd16(stub + p);
            }
            found = 1;
        }
    }
    if (!found) FAIL("relocation table not found");

    /* Build a plain MZ file. */
    size_t new_hdr = 0x1c + 4u * nrel;
    new_hdr = (new_hdr + 511) / 512 * 512;
    size_t total = new_hdr + dest_len;
    uint8_t *o = calloc(1, total);
    if (!o) FAIL("out of memory");
    o[0] = 'M'; o[1] = 'Z';
    wr16(o + 0x02, (uint16_t)(total % 512));
    wr16(o + 0x04, (uint16_t)((total + 511) / 512));
    wr16(o + 0x06, (uint16_t)nrel);
    wr16(o + 0x08, (uint16_t)(new_hdr / 16));
    wr16(o + 0x0a, minalloc);
    wr16(o + 0x0c, 0xffff);
    wr16(o + 0x0e, real_ss);
    wr16(o + 0x10, real_sp);
    wr16(o + 0x14, real_ip);
    wr16(o + 0x16, real_cs);
    wr16(o + 0x18, 0x1c);
    for (unsigned i = 0; i < nrel; i++) {
        wr16(o + 0x1c + 4 * i, (uint16_t)(relocs[i] & 0xffff));
        wr16(o + 0x1e + 4 * i, (uint16_t)(relocs[i] >> 16));
    }
    memcpy(o + new_hdr, image, dest_len);
    free(image);
    free(relocs);

    out->data = o;
    out->size = total;
    out->relocs = nrel;
    out->cs = real_cs; out->ip = real_ip; out->ss = real_ss; out->sp = real_sp;
    return 0;
}

void sr_exe_unpacked_free(sr_exe_unpacked *u)
{
    free(u->data);
    memset(u, 0, sizeof *u);
}
