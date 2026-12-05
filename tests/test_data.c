/* Unit tests for the data formats.
 * Without arguments: synthetic data only.
 * With a directory argument: also checks real game files found there
 * (SR.EXE or SRSE.EXE and LIB* archives). */
#include "data/adlib.h"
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

static void test_lib_sr2_synthetic(void)
{
    /* SR2 layout: 28-byte entries, bpp and flags instead of unpacked size.
     * One 4x2 CGA sprite (flags 1): 2 bytes image + 2 bytes mask. */
    uint8_t file[2 + 28 + 6];
    memset(file, 0, sizeof file);
    file[0] = 1;
    file[2] = 4; file[4] = 2;   /* width, height */
    file[6] = 2; file[7] = 1;   /* bpp 2, flags 1 */
    file[2 + 26] = 6;           /* packed size */
    const uint8_t stream[] = {0x55, 0x1b, 0xe4, 0x00, 0x00, 0xff};
    /* skipped byte, image 1B E4, then "00 00" (one 00 byte) and a lone FF
     * whose count byte is missing: the mask is one byte short. */
    memcpy(file + 30, stream, sizeof stream);
    file[2 + 26] = sizeof stream;

    sr_lib lib;
    const char *err = NULL;
    CHECK(sr_lib_open(&lib, file, sizeof file, &err) == 0);
    if (lib.count != 1) { failures++; return; }
    const sr_lib_entry *e = &lib.entries[0];
    CHECK(lib.layout == SR_LIB_LAYOUT_SR2);
    CHECK(e->bpp == 2 && e->has_mask && e->unpacked_size == 4);
    CHECK(sr_lib_entry_format(e) == SR_PIX_CGA_PACKED);
    uint8_t out[4] = {0}, px[8], tr[8];
    CHECK(sr_lib_unpack(&lib, 0, out, &err) != 0);
    sr_lib_close(&lib);

    const uint8_t good[] = {0x55, 0x1b, 0xe4, 0x00, 0x00, 0xff, 0x00};
    uint8_t file2[2 + 28 + sizeof good];
    memcpy(file2, file, 30);
    file2[2 + 26] = sizeof good;
    memcpy(file2 + 30, good, sizeof good);
    CHECK(sr_lib_open(&lib, file2, sizeof file2, &err) == 0);
    CHECK(sr_lib_unpack(&lib, 0, out, &err) == 0);
    CHECK(out[0] == 0x1b && out[1] == 0xe4 && out[2] == 0x00 && out[3] == 0xff);
    sr_image_to_indexed(&lib.entries[0], out, px);
    CHECK(px[0] == 0 && px[1] == 1 && px[2] == 2 && px[3] == 3 && px[4] == 3);
    sr_image_mask(&lib.entries[0], out, tr);
    CHECK(tr[0] == 0 && tr[3] == 0 && tr[4] == 1 && tr[7] == 1);
    sr_lib_close(&lib);
}

static void test_mus_synthetic(void)
{
    uint8_t f[70 + 16];
    memset(f, 0, sizeof f);
    f[0] = 1; f[36] = 240; f[37] = 4; f[38] = 0xe0; f[39] = 1; /* 480 ticks */
    f[58] = 1; f[59] = 2; f[60] = 120;
    const uint8_t ev[] = {0x00, 0xc0, 0x05,       /* timbre 5 */
                          0x00, 0x90, 60, 100,    /* note on */
                          0xf8, 0xf0, 60, 0,      /* 240+240 ticks, running status off */
                          0x00, 0xa0, 50,         /* volume, one data byte */
                          0x00, 0xfc};
    memcpy(f + 70, ev, sizeof ev);
    f[42] = sizeof ev;
    sr_mus m;
    const char *err = NULL;
    CHECK(sr_mus_open(&m, f, 70 + sizeof ev, &err) == 0);
    CHECK(m.basic_tempo == 120 && m.sound_mode == 1 && m.total_ticks == 480);
    sr_mus_iter it;
    sr_mus_event e;
    sr_mus_iter_init(&it, &m);
    CHECK(sr_mus_next(&it, &e, &err) == 1 && e.status == 0xc0 && e.data[0] == 5);
    CHECK(sr_mus_next(&it, &e, &err) == 1 && e.status == 0x90 && e.data[0] == 60 && e.data[1] == 100);
    CHECK(sr_mus_next(&it, &e, &err) == 1 && e.tick == 480 && e.status == 0x90 && e.data[1] == 0);
    CHECK(sr_mus_next(&it, &e, &err) == 1 && e.status == 0xa0 && e.ndata == 1 && e.data[0] == 50);
    CHECK(sr_mus_next(&it, &e, &err) == 1 && e.status == 0xfc);
    CHECK(sr_mus_next(&it, &e, &err) == 0);
    uint8_t *mid = NULL;
    size_t n = 0;
    CHECK(sr_mus_to_midi(&m, NULL, &mid, &n, &err) == 0);
    CHECK(n > 22 && memcmp(mid, "MThd", 4) == 0 && mid[13] == 240);
    free(mid);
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
    static const char *libs[] = {"LIB1", "LIB1C", "LIB2", "LIB2C", "LIB3", "LIB3C"};
    for (int i = 0; i < 6; i++) {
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
    /* Street Rod 2 music: every song must parse to its header's length. */
    static const char *songs[] = {"MSRBEG.MUS", "MSR2.MUS", "MSR20.MUS", "MSR21.MUS", "MSR24.MUS", "PAUSE.MUS"};
    for (int i = 0; i < 6; i++) {
        size_t n;
        snprintf(path, sizeof path, "%s/%s", dir, songs[i]);
        uint8_t *d = sr_read_file(path, &n);
        if (!d) continue;
        sr_mus m;
        const char *err = NULL;
        CHECK(sr_mus_open(&m, d, n, &err) == 0);
        sr_mus_iter it;
        sr_mus_event e;
        sr_mus_iter_init(&it, &m);
        int r;
        while ((r = sr_mus_next(&it, &e, &err)) == 1) {}
        CHECK(r == 0 && it.tick == m.total_ticks);
        printf("%s: %u ticks\n", path, it.tick);
        free(d);
    }
    size_t n;
    snprintf(path, sizeof path, "%s/MSR.SND", dir);
    uint8_t *d = sr_read_file(path, &n);
    if (d) {
        sr_snd_bank bank;
        const char *err = NULL;
        CHECK(sr_snd_open(&bank, d, n, &err) == 0);
        CHECK(bank.count == 30 && sr_snd_find(&bank, "bdrum1") == 3);
        printf("%s: %u timbres\n", path, bank.count);
        sr_snd_close(&bank);
        free(d);
    }
}

int main(int argc, char **argv)
{
    test_lib_synthetic();
    test_lib_sr2_synthetic();
    test_mus_synthetic();
    if (argc > 1) test_game_dir(argv[1]);
    if (failures) { fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    printf("all tests passed\n");
    return 0;
}
