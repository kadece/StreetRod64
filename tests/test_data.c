/* Unit tests for the data formats.
 * Without arguments: synthetic data only.
 * With a directory argument: also checks real game files found there
 * (SR.EXE or SRSE.EXE and LIB* archives). */
#include "data/exepack.h"
#include "data/file.h"
#include "data/lib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void test_lib_synthetic(void)
{
    /* One 8x4 EGA image: 4 planes x 4 rows x 1 byte = 16 bytes unpacked. */
    uint8_t f[2 + 30 + 16];
    memset(f, 0, sizeof f);
    f[0] = 1;
    f[2] = 8; f[4] = 4; f[6] = 16; /* width, height, unpacked size */
    f[9] = 0x42;                   /* dict[0] = 0x42 -> 1 x 0x00 (slot 0) */
    f[10] = 0x43;                  /* dict[1] = 0x43 -> 1 x 0xFF (slot 1) */
    f[24 + 7] = 0;                 /* dict[15] stays 0: ignored, 0x00 is an RLE escape */
    const uint8_t stream[] = {
        0x55,             /* leading byte the game also produces; skipped */
        0xff, 3,          /* plane 0: 4 x FF */
        0x00, 2, 0x81,    /* plane 1: 3 x 00, 81 */
        0x42, 0x43, 0x18, 0x24, /* plane 2: 00 FF 18 24 */
        0x00, 3           /* plane 3: 4 x 00 */
    };
    uint8_t file[2 + 30 + sizeof stream];
    memcpy(file, f, 32);
    file[2 + 28] = sizeof stream;
    memcpy(file + 32, stream, sizeof stream);

    sr_lib lib;
    const char *err = NULL;
    CHECK(sr_lib_open(&lib, file, sizeof file, &err) == 0);
    if (lib.count != 1) { failures++; return; }
    uint8_t out[16];
    CHECK(sr_lib_unpack(&lib, 0, out, &err) == 0);
    const uint8_t want[16] = {0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0x81,
                              0x00, 0xff, 0x18, 0x24, 0, 0, 0, 0};
    CHECK(memcmp(out, want, 16) == 0);
    CHECK(sr_lib_entry_format(&lib.entries[0]) == SR_PIX_EGA_PLANAR);

    uint8_t px[32];
    sr_image_to_indexed(&lib.entries[0], out, px);
    CHECK(px[0] == 1);           /* row 0: only plane 0 set */
    CHECK(px[3 * 8 + 0] == 3);   /* row 3, x 0: planes 0 and 1 (0x81) */
    CHECK(px[2 * 8 + 3] == 5);   /* row 2, x 3: plane 0 and plane 2 (0x18) */
    sr_lib_close(&lib);
}

static void test_game_dir(const char *dir)
{
    char path[1024];
    static const char *exes[] = {"SR.EXE", "SRSE.EXE"};
    for (int i = 0; i < 2; i++) {
        size_t n;
        snprintf(path, sizeof path, "%s/%s", dir, exes[i]);
        uint8_t *d = sr_read_file(path, &n);
        if (!d) continue;
        sr_exe_unpacked u;
        const char *err = NULL;
        CHECK(sr_exepack_unpack(d, n, &u, &err) == 0);
        if (u.data) {
            /* Microsoft C startup begins with "mov ah,30h; int 21h". */
            size_t hdr = (size_t)(u.data[8] | (u.data[9] << 8)) * 16;
            size_t entry = hdr + (size_t)u.cs * 16 + u.ip;
            CHECK(entry + 4 <= u.size && memcmp(u.data + entry, "\xb4\x30\xcd\x21", 4) == 0);
            printf("%s: %u relocations, entry %04X:%04X\n", path, u.relocs, u.cs, u.ip);
        }
        sr_exe_unpacked_free(&u);
        free(d);
    }
    static const char *libs[] = {"LIB1", "LIB1C", "LIB2", "LIB2C"};
    for (int i = 0; i < 4; i++) {
        size_t n;
        snprintf(path, sizeof path, "%s/%s", dir, libs[i]);
        uint8_t *d = sr_read_file(path, &n);
        if (!d) continue;
        sr_lib lib;
        const char *err = NULL;
        CHECK(sr_lib_open(&lib, d, n, &err) == 0);
        unsigned ok = 0;
        for (unsigned k = 0; k < lib.count; k++) {
            uint8_t *out = malloc(lib.entries[k].unpacked_size);
            if (out && sr_lib_unpack(&lib, k, out, &err) == 0) ok++;
            free(out);
        }
        CHECK(ok == lib.count);
        printf("%s: %u/%u images unpacked\n", path, ok, lib.count);
        sr_lib_close(&lib);
        free(d);
    }
}

int main(int argc, char **argv)
{
    test_lib_synthetic();
    if (argc > 1) test_game_dir(argv[1]);
    if (failures) { fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    printf("all tests passed\n");
    return 0;
}
