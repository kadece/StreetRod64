/* Street Rod LIB image archives (LIB1, LIB2, LIB1C, ...).
 *
 * Layout (all little-endian):
 *   u16 count
 *   count x 30-byte entries:
 *     u16 width, u16 height
 *     u16 unpacked_size   (EGA: width*height/2, CGA: width*height/4)
 *     u8  flags           0: opaque image, 1: sprite (cars, parts; transparency
 *                         handling not confirmed yet), 2: one bit plane only
 *                         (looks like a mask; used for all four planes here)
 *     u8  dict[16]        (byte values that stand for runs from the template)
 *     u8  reserved
 *     u32 offset          (relative to the end of the entry table)
 *     u16 packed_size
 *   packed data
 *
 * Packed stream (confirmed in SR.EXE, segment 0E92h):
 *   0x00 n / 0xFF n  -> n+1 copies of that byte
 *   dict[k]          -> count[k] copies of value[k] (template below)
 *   anything else    -> literal byte
 *
 * Street Rod 2's LIB3 uses a different layout and is not handled yet. */
#ifndef SR_LIB_H
#define SR_LIB_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t width, height;
    uint16_t unpacked_size;
    uint8_t flags;
    uint8_t dict[16];
    uint8_t reserved;
    uint32_t offset;
    uint16_t packed_size;
} sr_lib_entry;

typedef struct {
    const uint8_t *data; /* not owned */
    size_t size;
    unsigned count;
    size_t data_base;    /* offset of packed data area */
    sr_lib_entry *entries;
} sr_lib;

typedef enum { SR_PIX_EGA_PLANAR, SR_PIX_CGA_PACKED } sr_pixel_format;

/* Parses the entry table. Returns 0 on success. */
int sr_lib_open(sr_lib *lib, const uint8_t *data, size_t size, const char **err);
void sr_lib_close(sr_lib *lib);

/* Unpacks one entry into out (exactly entry.unpacked_size bytes).
 * Returns 0 on success. */
int sr_lib_unpack(const sr_lib *lib, unsigned index, uint8_t *out, const char **err);

sr_pixel_format sr_lib_entry_format(const sr_lib_entry *e);

/* Converts unpacked data to one palette index per pixel (width*height bytes).
 * EGA: 4 consecutive bit planes, plane 0 = bit 0. CGA: 2 bits per pixel. */
void sr_image_to_indexed(const sr_lib_entry *e, const uint8_t *unpacked, uint8_t *pixels);

/* Default EGA and CGA (palette 1, high intensity) colours as RGB triplets. */
extern const uint8_t sr_palette_ega[16][3];
extern const uint8_t sr_palette_cga[4][3];

/* Maps an image colour index (0-15) to an EGA colour (index into
 * sr_palette_ega). The game programs the EGA palette this way. */
extern const uint8_t sr_image_palette_map[16];

#endif
