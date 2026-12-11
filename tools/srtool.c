/* srtool: command-line helper for Street Rod data files.
 *
 *   srtool unpack SR.EXE SR_unpacked.exe   remove Microsoft EXEPACK
 *   srtool list LIB1                       list images in a LIB archive
 *   srtool export LIB1 outdir              write every image as PNG
 */
#include "data/exepack.h"
#include "data/file.h"
#include "data/lib.h"
#include "data/png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void)
{
    fprintf(stderr,
            "usage:\n"
            "  srtool unpack <packed.exe> <out.exe>\n"
            "  srtool list <LIBFILE>\n"
            "  srtool export <LIBFILE> <outdir>\n");
    return 2;
}

static int cmd_unpack(const char *in, const char *out)
{
    size_t n;
    uint8_t *d = sr_read_file(in, &n);
    if (!d) { fprintf(stderr, "cannot read %s\n", in); return 1; }
    sr_exe_unpacked u;
    const char *err = NULL;
    int rc = sr_exepack_unpack(d, n, &u, &err);
    free(d);
    if (rc) { fprintf(stderr, "%s: %s\n", in, err); return 1; }
    if (sr_write_file(out, u.data, u.size)) {
        fprintf(stderr, "cannot write %s\n", out);
        sr_exe_unpacked_free(&u);
        return 1;
    }
    printf("%s -> %s: %zu bytes, %u relocations, entry %04X:%04X, stack %04X:%04X\n",
           in, out, u.size, u.relocs, u.cs, u.ip, u.ss, u.sp);
    sr_exe_unpacked_free(&u);
    return 0;
}

static int cmd_lib(const char *path, const char *outdir)
{
    size_t n;
    uint8_t *d = sr_read_file(path, &n);
    if (!d) { fprintf(stderr, "cannot read %s\n", path); return 1; }
    sr_lib lib;
    const char *err = NULL;
    if (sr_lib_open(&lib, d, n, &err)) {
        fprintf(stderr, "%s: %s\n", path, err);
        free(d);
        return 1;
    }
    int failures = 0;
    printf("%s: %u images\n", path, lib.count);
    for (unsigned i = 0; i < lib.count; i++) {
        const sr_lib_entry *e = &lib.entries[i];
        int cga = sr_lib_entry_format(e) == SR_PIX_CGA_PACKED;
        printf("%4u  %3ux%-3u  %s  flags=%u  packed=%u unpacked=%u\n", i, e->width, e->height,
               cga ? "CGA" : "EGA", e->flags, e->packed_size, e->unpacked_size);
        if (!outdir) continue;

        uint8_t *raw = malloc(e->unpacked_size);
        uint8_t *idx = malloc((size_t)e->width * e->height);
        uint8_t *rgb = malloc((size_t)e->width * e->height * 3);
        if (!raw || !idx || !rgb || sr_lib_unpack(&lib, i, raw, &err)) {
            fprintf(stderr, "  image %u: %s\n", i, raw && idx && rgb ? err : "out of memory");
            failures++;
        } else {
            sr_image_to_indexed(e, raw, idx);
            for (size_t p = 0; p < (size_t)e->width * e->height; p++)
                memcpy(rgb + p * 3, cga ? sr_palette_cga[idx[p] & 3] : sr_palette_ega[sr_image_palette_map[idx[p] & 15]], 3);
            char name[1024];
            snprintf(name, sizeof name, "%s/%03u.png", outdir, i);
            if (sr_png_write_rgb(name, e->width, e->height, rgb)) {
                fprintf(stderr, "  cannot write %s\n", name);
                failures++;
            }
        }
        free(raw); free(idx); free(rgb);
    }
    sr_lib_close(&lib);
    free(d);
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "unpack")) return cmd_unpack(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "list")) return cmd_lib(argv[2], NULL);
    if (argc == 4 && !strcmp(argv[1], "export")) return cmd_lib(argv[2], argv[3]);
    return usage();
}
