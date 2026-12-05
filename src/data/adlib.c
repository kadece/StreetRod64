#include "adlib.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)rd16(p) | ((uint32_t)rd16(p + 2) << 16); }

/* ---- .SND timbre bank ---- */

int sr_snd_open(sr_snd_bank *bank, const uint8_t *d, size_t size, const char **err)
{
    memset(bank, 0, sizeof *bank);
    if (size < 6) { if (err) *err = "file too small"; return -1; }
    unsigned count = rd16(d + 2), off = rd16(d + 4);
    if (count == 0 || off < 6 + count * 9 || off + (size_t)count * 56 > size) {
        if (err) *err = "not a timbre bank";
        return -1;
    }
    bank->timbres = calloc(count, sizeof *bank->timbres);
    if (!bank->timbres) { if (err) *err = "out of memory"; return -1; }
    bank->count = count;
    for (unsigned i = 0; i < count; i++) {
        sr_snd_timbre *t = &bank->timbres[i];
        memcpy(t->name, d + 6 + i * 9, 9);
        t->name[9] = 0;
        const uint8_t *p = d + off + i * 56;
        for (int o = 0; o < 2; o++)
            for (int k = 0; k < 13; k++) t->op[o][k] = (int16_t)rd16(p + (o * 13 + k) * 2);
        t->wave[0] = (int16_t)rd16(p + 52);
        t->wave[1] = (int16_t)rd16(p + 54);
    }
    return 0;
}

void sr_snd_close(sr_snd_bank *bank)
{
    free(bank->timbres);
    memset(bank, 0, sizeof *bank);
}

int sr_snd_find(const sr_snd_bank *bank, const char *name)
{
    for (unsigned i = 0; i < bank->count; i++) {
        const char *a = bank->timbres[i].name, *b = name;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
        if (!*a && !*b) return (int)i;
    }
    return -1;
}

/* ---- .MUS songs ---- */

#define MUS_HEADER 70

int sr_mus_open(sr_mus *m, const uint8_t *d, size_t size, const char **err)
{
    memset(m, 0, sizeof *m);
    if (size < MUS_HEADER) { if (err) *err = "file too small"; return -1; }
    m->major = d[0];
    m->minor = d[1];
    m->ticks_per_beat = d[36];
    m->beats_per_measure = d[37];
    m->total_ticks = rd32(d + 38);
    m->data_size = rd32(d + 42);
    m->command_count = rd32(d + 46);
    m->sound_mode = d[58];
    m->pitch_bend_range = d[59];
    m->basic_tempo = rd16(d + 60);
    if (m->major != 1 || m->ticks_per_beat == 0 || m->basic_tempo == 0 ||
        m->data_size > size - MUS_HEADER) {
        if (err) *err = "not an AdLib MUS file";
        return -1;
    }
    m->events = d + MUS_HEADER;
    m->events_size = m->data_size;
    return 0;
}

void sr_mus_iter_init(sr_mus_iter *it, const sr_mus *mus)
{
    memset(it, 0, sizeof *it);
    it->mus = mus;
}

static int data_bytes(uint8_t status)
{
    switch (status & 0xf0) {
    case 0x80: case 0x90: case 0xb0: case 0xe0: return 2;
    case 0xa0: case 0xc0: case 0xd0: return 1; /* A0: one byte, voice volume */
    default: return -1;
    }
}

int sr_mus_next(sr_mus_iter *it, sr_mus_event *ev, const char **err)
{
    const uint8_t *d = it->mus->events;
    size_t n = it->mus->events_size;
    if (it->done) return 0;
    memset(ev, 0, sizeof *ev);
    for (;;) {
        if (it->pos >= n) { if (err) *err = "song ends without end mark"; return -1; }
        uint8_t delay = d[it->pos++];
        if (delay == 0xf8) { it->tick += 240; continue; }
        it->tick += delay;
        break;
    }
    if (it->pos >= n) { if (err) *err = "truncated event"; return -1; }
    ev->tick = it->tick;
    uint8_t b = d[it->pos];
    if (b == 0xfc) {
        it->pos++;
        it->done = 1;
        ev->status = 0xfc;
        return 1;
    }
    if (b >= 0x80) { it->status = b; it->pos++; }
    if (it->status == 0xf0) {
        size_t s = it->pos;
        while (it->pos < n && d[it->pos] != 0xf7) it->pos++;
        if (it->pos >= n) { if (err) *err = "unterminated sysex"; return -1; }
        ev->status = 0xf0;
        ev->sysex = d + s;
        ev->sysex_len = it->pos - s;
        it->pos++;
        return 1;
    }
    int k = it->status ? data_bytes(it->status) : -1;
    if (k < 0 || it->pos + (size_t)k > n) { if (err) *err = "bad event"; return -1; }
    ev->status = it->status;
    ev->ndata = (uint8_t)k;
    for (int i = 0; i < k; i++) ev->data[i] = d[it->pos++];
    return 1;
}

/* ---- MIDI export ---- */

typedef struct { uint8_t *p; size_t n, cap; int fail; } buf;

static void put(buf *b, const void *src, size_t n)
{
    if (b->fail) return;
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + n) c *= 2;
        uint8_t *q = realloc(b->p, c);
        if (!q) { b->fail = 1; return; }
        b->p = q;
        b->cap = c;
    }
    memcpy(b->p + b->n, src, n);
    b->n += n;
}
static void put1(buf *b, uint8_t v) { put(b, &v, 1); }
static void putvlq(buf *b, uint32_t v)
{
    uint8_t t[5];
    int k = 0;
    t[k++] = v & 0x7f;
    while (v >>= 7) t[k++] = (uint8_t)(0x80 | (v & 0x7f));
    while (k--) put1(b, t[k]);
}

/* General MIDI program guessed from an AdLib timbre name. */
static int gm_program(const char *name)
{
    static const struct { const char *key; int prog; } map[] = {
        {"elpiano", 4}, {"piano", 0}, {"jazzguit", 26}, {"fuzguit", 30}, {"elguit", 27},
        {"guitar", 25}, {"bass", 33}, {"moog", 81}, {"syn", 80}, {"snake", 75},
        {"logdrum", 116}, {"police", 124}, {"motor", 122}, {"crash", 127}, {"scratch", 120}};
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (strstr(name, map[i].key)) return map[i].prog;
    return 0;
}

int sr_mus_to_midi(const sr_mus *mus, const sr_snd_bank *bank, uint8_t **out, size_t *out_size,
                   const char **err)
{
    /* Percussive voices 6-10 -> GM drum notes on channel 10 (index 9). */
    static const uint8_t drum_note[5] = {36, 38, 45, 49, 42};
    buf t = {0};
    uint32_t last = 0;
    int perc = mus->sound_mode == 1;

    /* Tempo and pitch-bend range for every melodic channel. */
    uint32_t us = 60000000u / mus->basic_tempo;
    uint8_t tempo[] = {0, 0xff, 0x51, 3, (uint8_t)(us >> 16), (uint8_t)(us >> 8), (uint8_t)us};
    put(&t, tempo, sizeof tempo);
    for (int c = 0; c < 9; c++) {
        uint8_t rpn[] = {0, (uint8_t)(0xb0 | c), 101, 0, 0, 100, 0, 0, 6, mus->pitch_bend_range};
        put(&t, rpn, sizeof rpn);
    }

    sr_mus_iter it;
    sr_mus_event ev;
    sr_mus_iter_init(&it, mus);
    int r;
    while ((r = sr_mus_next(&it, &ev, err)) == 1) {
        if (ev.status == 0xfc) break;
        uint8_t msg[3];
        int len = 0;
        if (ev.status == 0xf0) {
            /* F0 7F 00 i f: tempo = basic_tempo * (i + f/128) */
            if (ev.sysex_len >= 4 && ev.sysex[0] == 0x7f && ev.sysex[1] == 0) {
                double mult = ev.sysex[2] + ev.sysex[3] / 128.0;
                if (mult > 0) {
                    uint32_t u = (uint32_t)(60000000.0 / (mus->basic_tempo * mult));
                    uint8_t m[] = {0xff, 0x51, 3, (uint8_t)(u >> 16), (uint8_t)(u >> 8), (uint8_t)u};
                    putvlq(&t, ev.tick - last);
                    last = ev.tick;
                    put(&t, m, sizeof m);
                }
            }
            continue;
        }
        int ch = ev.status & 15, type = ev.status & 0xf0;
        int drum = perc && ch >= 6 && ch <= 10;
        int mch = drum ? 9 : (ch >= 9 ? ch + 1 : ch);
        switch (type) {
        case 0x80: case 0x90:
            msg[0] = (uint8_t)(type | mch);
            msg[1] = drum ? drum_note[ch - 6] : ev.data[0];
            msg[2] = ev.data[1];
            len = 3;
            break;
        case 0xa0: /* voice volume -> channel volume */
            msg[0] = (uint8_t)(0xb0 | mch); msg[1] = 7; msg[2] = ev.data[0] & 0x7f;
            len = drum ? 0 : 3;
            break;
        case 0xc0:
            if (drum) break;
            msg[0] = (uint8_t)(0xc0 | mch);
            msg[1] = (uint8_t)(bank && ev.data[0] < bank->count ? gm_program(bank->timbres[ev.data[0]].name) : 0);
            len = 2;
            break;
        case 0xe0:
            if (drum) break;
            msg[0] = (uint8_t)(0xe0 | mch); msg[1] = ev.data[0]; msg[2] = ev.data[1];
            len = 3;
            break;
        default:
            break;
        }
        if (!len) continue;
        putvlq(&t, ev.tick - last);
        last = ev.tick;
        put(&t, msg, (size_t)len);
    }
    if (r < 0) { free(t.p); return -1; }
    uint8_t eot[] = {0, 0xff, 0x2f, 0};
    put(&t, eot, sizeof eot);

    buf f = {0};
    uint8_t hdr[] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, mus->ticks_per_beat,
                     'M', 'T', 'r', 'k', (uint8_t)(t.n >> 24), (uint8_t)(t.n >> 16),
                     (uint8_t)(t.n >> 8), (uint8_t)t.n};
    put(&f, hdr, sizeof hdr);
    put(&f, t.p, t.n);
    int fail = t.fail || f.fail;
    free(t.p);
    if (fail) { free(f.p); if (err) *err = "out of memory"; return -1; }
    *out = f.p;
    *out_size = f.n;
    return 0;
}
