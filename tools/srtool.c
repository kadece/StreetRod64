/* srtool: command-line helper for Street Rod data files.
 *
 *   srtool unpack SR.EXE SR_unpacked.exe   remove Microsoft EXEPACK
 *   srtool list LIB1                       list images in a LIB archive
 *   srtool export LIB1 outdir              write every image as PNG
 *   srtool snd MSR.SND                     list AdLib instruments (SR2)
 *   srtool mus SONG.MUS [events]           song header, optionally all events
 *   srtool mus2mid SONG.MUS MSR.SND out.mid  convert a song to MIDI
 */
#include "data/adlib.h"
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
            "  srtool export <LIBFILE> <outdir>\n"
            "  srtool snd <MSR.SND>\n"
            "  srtool mus <SONG.MUS> [events]\n"
            "  srtool mus2mid <SONG.MUS> <MSR.SND> <out.mid>\n");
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
    printf("%s: %u images (%s layout)\n", path, lib.count,
           lib.layout == SR_LIB_LAYOUT_SR2 ? "Street Rod 2" : "Street Rod 1/SE");
    for (unsigned i = 0; i < lib.count; i++) {
        const sr_lib_entry *e = &lib.entries[i];
        int cga = sr_lib_entry_format(e) == SR_PIX_CGA_PACKED;
        printf("%4u  %3ux%-3u  %s  flags=%u  packed=%u unpacked=%u%s\n", i, e->width, e->height,
               cga ? "CGA" : "EGA", e->flags, e->packed_size, e->unpacked_size,
               e->has_mask ? "  +mask" : "");
        if (!outdir) continue;

        uint8_t *raw = malloc(e->unpacked_size);
        uint8_t *idx = malloc((size_t)e->width * e->height);
        uint8_t *rgb = malloc((size_t)e->width * e->height * 4);
        if (!raw || !idx || !rgb || sr_lib_unpack(&lib, i, raw, &err)) {
            fprintf(stderr, "  image %u: %s\n", i, raw && idx && rgb ? err : "out of memory");
            failures++;
        } else {
            size_t np = (size_t)e->width * e->height;
            sr_image_to_indexed(e, raw, idx);
            for (size_t p = 0; p < np; p++) {
                memcpy(rgb + p * 4, cga ? sr_palette_cga[idx[p] & 3] : sr_palette_ega[sr_image_palette_map[idx[p] & 15]], 3);
                rgb[p * 4 + 3] = 255;
            }
            if (e->has_mask) { /* reuse idx for the mask */
                sr_image_mask(e, raw, idx);
                for (size_t p = 0; p < np; p++)
                    if (idx[p]) rgb[p * 4 + 3] = 0;
            }
            char name[1024];
            snprintf(name, sizeof name, "%s/%03u.png", outdir, i);
            if (sr_png_write_rgba(name, e->width, e->height, rgb)) {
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

static int cmd_snd(const char *path)
{
    size_t n;
    uint8_t *d = sr_read_file(path, &n);
    if (!d) { fprintf(stderr, "cannot read %s\n", path); return 1; }
    sr_snd_bank bank;
    const char *err = NULL;
    if (sr_snd_open(&bank, d, n, &err)) { fprintf(stderr, "%s: %s\n", path, err); free(d); return 1; }
    printf("%s: %u timbres\n", path, bank.count);
    printf("  #  name       op  ksl mul fb  ar  sl  eg  dr  rr  tl  am vib ksr con wave\n");
    for (unsigned i = 0; i < bank.count; i++) {
        const sr_snd_timbre *t = &bank.timbres[i];
        for (int o = 0; o < 2; o++) {
            if (o == 0) printf("%3u  %-9s  ", i, t->name); else printf("%16s", "");
            printf("%d ", o);
            for (int k = 0; k < 13; k++) printf(" %3d", t->op[o][k]);
            printf("  %3d\n", t->wave[o]);
        }
    }
    sr_snd_close(&bank);
    free(d);
    return 0;
}

static int cmd_mus(const char *path, int events)
{
    size_t n;
    uint8_t *d = sr_read_file(path, &n);
    if (!d) { fprintf(stderr, "cannot read %s\n", path); return 1; }
    sr_mus m;
    const char *err = NULL;
    if (sr_mus_open(&m, d, n, &err)) { fprintf(stderr, "%s: %s\n", path, err); free(d); return 1; }
    printf("%s: AdLib MUS %u.%u, %s mode, %u BPM, %u ticks/beat, %u beats/measure,\n"
           "  %u ticks (%.1f s at base tempo), %u commands, pitch bend range %u\n",
           path, m.major, m.minor, m.sound_mode ? "percussive" : "melodic", m.basic_tempo,
           m.ticks_per_beat, m.beats_per_measure, m.total_ticks,
           m.total_ticks * 60.0 / (m.ticks_per_beat * (double)m.basic_tempo), m.command_count,
           m.pitch_bend_range);
    sr_mus_iter it;
    sr_mus_event ev;
    sr_mus_iter_init(&it, &m);
    unsigned count = 0;
    int r;
    while ((r = sr_mus_next(&it, &ev, &err)) == 1) {
        count++;
        if (!events) continue;
        printf("%8u  ", ev.tick);
        if (ev.status == 0xfc) { printf("end\n"); break; }
        if (ev.status == 0xf0) {
            printf("sysex");
            for (size_t i = 0; i < ev.sysex_len; i++) printf(" %02X", ev.sysex[i]);
            printf("\n");
            continue;
        }
        static const char *names[8] = {"note off", "note", "volume", "control", "timbre", "pressure", "bend", "?"};
        printf("v%-2d %-8s", ev.status & 15, names[(ev.status >> 4) & 7]);
        for (int i = 0; i < ev.ndata; i++) printf(" %3u", ev.data[i]);
        printf("\n");
    }
    if (r < 0) { fprintf(stderr, "%s: %s\n", path, err); free(d); return 1; }
    printf("  %u events, final tick %u%s\n", count, it.tick,
           it.tick == m.total_ticks ? " (matches header)" : " (header differs)");
    free(d);
    return 0;
}

static int cmd_mus2mid(const char *mus_path, const char *snd_path, const char *out)
{
    size_t n, sn;
    uint8_t *d = sr_read_file(mus_path, &n), *sd = sr_read_file(snd_path, &sn);
    int rc = 1;
    const char *err = NULL;
    sr_mus m;
    sr_snd_bank bank = {0};
    uint8_t *mid = NULL;
    size_t mid_n = 0;
    if (!d || !sd) { fprintf(stderr, "cannot read input\n"); goto done; }
    if (sr_mus_open(&m, d, n, &err) || sr_snd_open(&bank, sd, sn, &err) ||
        sr_mus_to_midi(&m, &bank, &mid, &mid_n, &err)) {
        fprintf(stderr, "%s\n", err);
        goto done;
    }
    if (sr_write_file(out, mid, mid_n)) { fprintf(stderr, "cannot write %s\n", out); goto done; }
    printf("%s -> %s (%zu bytes)\n", mus_path, out, mid_n);
    rc = 0;
done:
    free(mid);
    sr_snd_close(&bank);
    free(d);
    free(sd);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "unpack")) return cmd_unpack(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "list")) return cmd_lib(argv[2], NULL);
    if (argc == 4 && !strcmp(argv[1], "export")) return cmd_lib(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "snd")) return cmd_snd(argv[2]);
    if ((argc == 3 || (argc == 4 && !strcmp(argv[3], "events"))) && !strcmp(argv[1], "mus"))
        return cmd_mus(argv[2], argc == 4);
    if (argc == 5 && !strcmp(argv[1], "mus2mid")) return cmd_mus2mid(argv[2], argv[3], argv[4]);
    return usage();
}
