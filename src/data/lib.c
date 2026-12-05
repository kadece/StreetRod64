#include "lib.h"
#include <stdlib.h>
#include <string.h>

#define ENTRY_SIZE 30

/* Run template from the game's data segment (DS:4EEEh in SR1). */
static const uint8_t run_count[16] = {1, 1, 2, 3, 4, 2, 3, 5, 6, 6, 4, 7, 7, 5, 8, 8};
static const uint8_t run_value[16] = {0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0xff, 0x00,
                                      0xff, 0x00, 0xff, 0xff, 0x00, 0xff, 0xff, 0x00};

const uint8_t sr_palette_ega[16][3] = {
    {0, 0, 0},       {0, 0, 170},     {0, 170, 0},     {0, 170, 170},
    {170, 0, 0},     {170, 0, 170},   {170, 85, 0},    {170, 170, 170},
    {85, 85, 85},    {85, 85, 255},   {85, 255, 85},   {85, 255, 255},
    {255, 85, 85},   {255, 85, 255},  {255, 255, 85},  {255, 255, 255}};
/* Image colour index -> EGA colour, from SR1's data segment (file offset
 * 0x411A0 of the unpacked SR.EXE). Matches the DOSBox title screen exactly. */
const uint8_t sr_image_palette_map[16] = {0, 0, 8, 7, 15, 7, 9, 11, 3, 2, 4, 12, 5, 10, 6, 14};

const uint8_t sr_palette_cga[4][3] = {
    {0, 0, 0}, {85, 255, 255}, {255, 85, 255}, {255, 255, 255}};

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)rd16(p) | ((uint32_t)rd16(p + 2) << 16); }

int sr_lib_open(sr_lib *lib, const uint8_t *data, size_t size, const char **err)
{
    memset(lib, 0, sizeof *lib);
    if (size < 2) { if (err) *err = "file too small"; return -1; }
    unsigned count = rd16(data);
    size_t base = 2 + (size_t)count * ENTRY_SIZE;
    if (count == 0 || base > size) { if (err) *err = "bad entry count"; return -1; }

    sr_lib_entry *es = calloc(count, sizeof *es);
    if (!es) { if (err) *err = "out of memory"; return -1; }
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *p = data + 2 + (size_t)i * ENTRY_SIZE;
        sr_lib_entry *e = &es[i];
        e->width = rd16(p);
        e->height = rd16(p + 2);
        e->unpacked_size = rd16(p + 4);
        e->flags = p[6];
        memcpy(e->dict, p + 7, 16);
        e->reserved = p[23];
        e->offset = rd32(p + 24);
        e->packed_size = rd16(p + 28);
        if (base + e->offset + e->packed_size > size || e->width == 0 || e->height == 0) {
            free(es);
            if (err) *err = "entry outside file (unsupported LIB layout?)";
            return -1;
        }
    }
    lib->data = data;
    lib->size = size;
    lib->count = count;
    lib->data_base = base;
    lib->entries = es;
    return 0;
}

void sr_lib_close(sr_lib *lib)
{
    free(lib->entries);
    memset(lib, 0, sizeof *lib);
}

int sr_lib_unpack(const sr_lib *lib, unsigned index, uint8_t *out, const char **err)
{
    if (index >= lib->count) { if (err) *err = "index out of range"; return -1; }
    const sr_lib_entry *e = &lib->entries[index];
    const uint8_t *src = lib->data + lib->data_base + e->offset;
    size_t n = e->packed_size, i = 0, o = 0, cap = e->unpacked_size;
    /* Flag 2: the stream holds a single bit plane that is used for all four
     * planes (a one-colour image). */
    int single_plane = (e->flags == 2 && sr_lib_entry_format(e) == SR_PIX_EGA_PLANAR);
    if (single_plane) cap /= 4;

    /* Same lookup as the game: a later dictionary slot wins on duplicates. */
    uint8_t slot[256] = {0};
    for (int k = 0; k < 16; k++) slot[e->dict[k]] = (uint8_t)(k + 1);

    /* Every stream decodes to unpacked_size + 1 bytes. The first output byte
     * is not part of the image (checked against a DOSBox screenshot: keeping
     * it shifts the picture 8 pixels), so it is skipped. */
    int skip = 1;
    while (i < n) {
        uint8_t b = src[i++];
        size_t run;
        uint8_t v;
        if (b == 0x00 || b == 0xff) {
            if (i >= n) break;
            run = (size_t)src[i++] + 1;
            v = b;
        } else if (slot[b]) {
            run = run_count[slot[b] - 1];
            v = run_value[slot[b] - 1];
        } else {
            run = 1;
            v = b;
        }
        while (run && skip) { run--; skip = 0; }
        while (run-- && o < cap) out[o++] = v;
    }
    if (o < cap) { if (err) *err = "packed stream ended early"; return -1; }
    if (single_plane)
        for (int p = 1; p < 4; p++) memcpy(out + p * cap, out, cap);
    return 0;
}

sr_pixel_format sr_lib_entry_format(const sr_lib_entry *e)
{
    size_t px = (size_t)e->width * e->height;
    return (e->unpacked_size == px / 4) ? SR_PIX_CGA_PACKED : SR_PIX_EGA_PLANAR;
}

void sr_image_to_indexed(const sr_lib_entry *e, const uint8_t *in, uint8_t *pixels)
{
    unsigned w = e->width, h = e->height;
    if (sr_lib_entry_format(e) == SR_PIX_CGA_PACKED) {
        unsigned bpr = (w + 3) / 4;
        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++)
                pixels[y * w + x] = (in[y * bpr + x / 4] >> (6 - 2 * (x % 4))) & 3;
        return;
    }
    unsigned bpr = (w + 7) / 8;
    size_t plane = (size_t)bpr * h;
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            uint8_t c = 0;
            for (unsigned p = 0; p < 4; p++)
                c |= (uint8_t)(((in[p * plane + y * bpr + x / 8] >> (7 - x % 8)) & 1) << p);
            pixels[y * w + x] = c;
        }
}
