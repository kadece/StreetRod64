/* AdLib music data used by Street Rod 2: MSR.SND (instrument bank) and the
 * *.MUS songs. Both are the Ad Lib Inc. Visual Composer formats.
 *
 * MSR.SND, the timbre bank (little-endian):
 *   u8  major, minor        1, 0
 *   u16 count               30
 *   u16 data_offset         4 + 2 + count*9 = 0x114
 *   count x char name[9]    NUL-padded ("piano1", "bdrum1", "police", ...)
 *   count x 28 x i16        operator 0 (modulator): 13 values, operator 1
 *                           (carrier): 13 values, then wave select 0 and 1.
 *   The 13 operator values, in order: key scale level, frequency multiplier,
 *   feedback, attack, sustain level, sustaining (EG type), decay, release,
 *   output level (attenuation), amplitude vibrato, frequency vibrato, key
 *   scale rate, connection (0 = FM, 1 = additive). Feedback and connection
 *   are only meaningful on operator 0.
 *
 * *.MUS, a song (header 70 bytes):
 *   u8  major, minor; u32 tune_id; char name[30]
 *   u8  ticks_per_beat (240); u8 beats_per_measure
 *   u32 total_ticks; u32 data_size; u32 command_count (includes the end mark)
 *   u8  filler[8]
 *   u8  sound_mode          0 melodic (9 voices), 1 percussive (6 melodic +
 *                           bass drum 6, snare 7, tom 8, cymbal 9, hi-hat 10)
 *   u8  pitch_bend_range    semitones
 *   u16 basic_tempo         beats per minute
 *   u8  filler[8]
 * then MIDI-like events, each preceded by a delay byte (ticks). Delay F8h
 * means 240 ticks with no event. Running status is used.
 *   8c/9c note velocity     note on; velocity 0 = note off
 *   Ac v                    voice volume (0-127), one data byte
 *   Bc x y, Dc x            not used by Street Rod 2's songs
 *   Cc t                    timbre: index into the .SND bank
 *   Ec lo hi                pitch bend, 14 bits, 2000h = centre
 *   F0 7F 00 i f F7         tempo multiplier i + f/128 of basic_tempo
 *   FC                      end of song
 * Program change indices of every song point into MSR.SND; the drums use
 * bdrum1/snare1/tom1/hihat1. */
#ifndef SR_ADLIB_H
#define SR_ADLIB_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[10];
    int16_t op[2][13];
    int16_t wave[2];
} sr_snd_timbre;

typedef struct {
    unsigned count;
    sr_snd_timbre *timbres;
} sr_snd_bank;

int sr_snd_open(sr_snd_bank *bank, const uint8_t *data, size_t size, const char **err);
void sr_snd_close(sr_snd_bank *bank);
/* Index of a timbre by name (case-insensitive), or -1. */
int sr_snd_find(const sr_snd_bank *bank, const char *name);

typedef struct {
    uint8_t major, minor;
    uint8_t ticks_per_beat, beats_per_measure;
    uint32_t total_ticks, data_size, command_count;
    uint8_t sound_mode, pitch_bend_range;
    uint16_t basic_tempo;
    const uint8_t *events; /* not owned */
    size_t events_size;
} sr_mus;

typedef struct {
    uint32_t tick;      /* absolute time */
    uint8_t status;     /* 0x80-0xEF channel message, 0xF0 sysex, 0xFC end */
    uint8_t data[2];
    uint8_t ndata;
    const uint8_t *sysex; /* for 0xF0: bytes after F0, up to (not incl.) F7 */
    size_t sysex_len;
} sr_mus_event;

typedef struct {
    const sr_mus *mus;
    size_t pos;
    uint32_t tick;
    uint8_t status;
    int done;
} sr_mus_iter;

int sr_mus_open(sr_mus *mus, const uint8_t *data, size_t size, const char **err);
void sr_mus_iter_init(sr_mus_iter *it, const sr_mus *mus);
/* Returns 1 with an event, 0 after the end mark, -1 on a malformed stream. */
int sr_mus_next(sr_mus_iter *it, sr_mus_event *ev, const char **err);

/* Converts a song to a Standard MIDI File (format 0) for listening on a PC
 * synthesizer. Timbres become General MIDI programs guessed from their bank
 * names, percussive voices go to MIDI channel 10. The result is an
 * approximation of the OPL2 sound. *out is malloc'ed. Returns 0 on success. */
int sr_mus_to_midi(const sr_mus *mus, const sr_snd_bank *bank, uint8_t **out, size_t *out_size,
                   const char **err);

#endif
