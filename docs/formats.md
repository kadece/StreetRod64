# Street Rod data formats

Findings so far, checked against the game code and the original files.
"SR1" means Street Rod 1.0 (1989); Street Rod SE uses the same code.

## SR.EXE / SRSE.EXE

- 16-bit real-mode DOS executables, Microsoft C (runtime copyright 1988 in
  SR1/SE, 1990 in SR2), large memory model, floating point through the
  Microsoft emulator interrupts (INT 34h-3Dh).
- Packed with **Microsoft EXEPACK** (`RB` signature in the stub segment, no
  relocations in the outer header). `srtool unpack` restores a normal MZ file:

  | Game | Unpacked image | Relocations | Entry (CS:IP) |
  | --- | --- | --- | --- |
  | SR1, SE | 284,048 bytes | 2,218 | 1E16:001E |
  | SR2 | 288,912 bytes | 2,721 | 34B0:0018 |

  The entry point starts with `mov ah,30h; int 21h`, the Microsoft C startup.
- SRSE.EXE differs from SR1's SR.EXE in 39 bytes, all in four places of the
  unpacked image (file offsets of the unpacked exe):

  | Offset | SR1 | SE |
  | --- | --- | --- |
  | 0x54B5 | code continues | `mov ax,1; mov sp,bp; pop bp; retf`: the copy-protection check returns "passed" at once |
  | 0x554E | six `nop` | the original `je; sub ax,ax; jmp` |
  | 0x40DCF | `1 - CGA 320 x 200 x 4 colors` | `1 - CGA Not Avail.` |
  | 0x40E74 | `4 - Hercules monochrome` | `4 - Hercules Not Avail.` |

  So the SR1 copy we have is itself patched (the protection result is
  ignored through the six NOPs), and SE bypasses the check cleanly. The
  port skips the copy-protection screen in every game. SE only relabels the
  CGA and Hercules menu entries; nothing else in the code changed.
- SR1's SR.EXE has 5 extra bytes (`MsDos`) after the image; they are ignored.

## LIB archives (LIB1, LIB2, LIB1C, LIB2C) - SR1 and SE

Image archives. `LIB1`/`LIB2` hold 16-colour images (EGA, VGA and Tandy
modes), the `C` files hold CGA images (2 bits per pixel). SR1 ships without
`LIB2C`, although the code asks for it; SE includes it.

```
u16 count
count x 30-byte entries:
  u16 width
  u16 height
  u16 unpacked_size     EGA: width*height/2, CGA: width*height/4
  u8  flags             0 opaque image, 1 sprite, 2 single bit plane
  u8  dict[16]
  u8  reserved          always 0 so far
  u32 offset            from the end of the entry table
  u16 packed_size
packed data
```

The unpacking routine is at `0E92:0005` (segment:offset in the unpacked SR1 image). It
reads the stream byte by byte:

| Byte | Output |
| --- | --- |
| `00 n` or `FF n` | n+1 copies of that byte |
| `dict[k]` | `count[k]` copies of `value[k]` |
| any other | the byte itself |

The run template is stored at `DS:4EEEh` (counts) and `DS:4EFEh` (values):

```
count: 1 1 2 3 4 2 3 5 6 6 4 7 7 5 8 8
value: 00 FF 00 00 00 FF FF 00 FF 00 FF FF 00 FF FF 00
```

Every stream decodes to exactly one byte more than `unpacked_size`; the first
byte is not part of the image and is skipped (keeping it shifts the picture
8 pixels). Flag 2 streams hold one plane (`unpacked_size/4` bytes).

Pixel layout: EGA images are 4 consecutive bit planes, each `width/8 x height`
bytes, most significant bit = leftmost pixel. CGA images are packed 2 bits per
pixel.

All 9 + 268 (SR1 LIB1, LIB2), 4 (LIB1C) and 273 (SE LIB2C) images unpack.

### Open questions

- **Colours.** Solved: images use colour indices that the game maps to EGA
  colours through a table at file offset 0x411A0 of the unpacked SR1 image:
  `0 0 8 7 15 7 9 11 3 2 4 12 5 10 6 14`. With it the decoded title screen
  matches a DOSBox screenshot pixel for pixel. A second table at 0x411C2
  (`9 1 8 0 15 7 11 3 14 2 4 12 13 10 6 14`) is not explained yet.
- What flag 1 means for transparency, and how flag 2 masks are used.

### CGA sprites

A flag 1 entry in a CGA library holds the 2-bit image followed by a 2-bit
AND mask of the same size (so its `unpacked_size` looks like a 16-colour
image). Mask bits `11` keep the background, `00` draw the image pixel.
Checked visually on SE LIB2C (218 sprites) and SR2 LIB1C/2C/3C. `srtool
export` writes these with transparency.

## Street Rod SE data files

SE ("Special Edition", a 2014 fan release) is SR1 with 25 replacement cars
from the Street Rod car data disks:

| File | Compared with SR1 |
| --- | --- |
| SRSE.EXE | 39 bytes, see above |
| LIB1 | image 2 (256x97, splash screen): 25 bytes differ (the "I" highlight fix) |
| LIB1C | identical |
| LIB2 | same 268 entries; 106 pictures replaced (cars and their parts, often with new sizes) |
| LIB2C | new; SR1 has none although the code asks for it (273 images) |
| HOT_DATA | different car ads (4,064 bytes instead of 4,116) |
| HALL_DAT, SR.COD, SR.FDL | not shipped (the game recreates the hall of fame) |

`HOT_DATA` holds the classified ads: binary records followed by the ad texts
("1940 Chevrolet 2-dr coupe.", price lines). Its record layout is not
decoded yet.

## Street Rod 2

Engine and file names follow SR1. The unpacked SR.EXE has the entry point
34B0:0018 and DGROUP at 3E08h (SR1: 1E16:001E, 3E96h). The video menu offers
CGA, EGA, VGA (16 colours), Hercules and Tandy; the sound menu AdLib or
"Normal" (PC speaker).

### LIB1..LIB3, LIB1C..LIB3C

Same packed streams, run template and colour map as SR1 (both tables are in
SR2's data segment too: palette map at file offset 0x42A48, run counts at
0x457F2). Only the entry table changed, to 28 bytes:

```
u16 count
count x 28-byte entries:
  u16 width
  u16 height
  u8  bpp               4: 16-colour planar, 2: CGA packed
  u8  flags             0 opaque, 1 sprite (CGA: image + mask), 2 one plane
  u8  dict[16]          unused slots are 0
  u32 offset            from the end of the entry table
  u16 packed_size
packed data, then one spare byte at the end of every file
```

The unpacked size is not stored. It is `width*height*bpp/8`, doubled for
CGA sprites; a flag 2 entry holds one plane (`width*height/8` for EGA, a whole
CGA image for CGA). As in SR1 every stream yields one leading byte that is
skipped. Two streams decode to a few bytes more than needed (LIB2 61: 7,
LIB2C 18: 6); the extra bytes are ignored.

| File | Images | Content |
| --- | --- | --- |
| LIB1 / LIB1C | 4 | title screen, logo, start screens |
| LIB2 / LIB2C | 212 | garage, newspapers, licence, shop, cars, parts |
| LIB3 / LIB3C | 83 | driving: dashboards, cars from behind, police, roadside signs pre-scaled to several sizes, speeding ticket |

`srtool list` detects the layout; `srtool export` decodes all 598 SR2
images. The title screen looks right with SR1's colour map; it has not been
compared with DOSBox yet.

### Music: MSR.SND and *.MUS

The AdLib music uses Ad Lib Inc.'s own Visual Composer formats, played by a
driver compiled into the game (segment 2C57, the loader at 2C57:0AA2):

- `MSR.SND`: a timbre bank of 30 named instruments. Header `01 00`, u16
  count, u16 offset of the data (0x114), then 9-byte names and 28 int16
  values per instrument (two OPL2 operators of 13 parameters each, then two
  wave selects). Besides the music voices (`piano1`, `bass1`, `bdrum1`,
  `snare1`, `hihat1` ...) it holds the sound effects the game plays itself:
  `police`, `motor`, `motor1`, `crash`, `turn`, `turn1`, `paint`, `hitcar`,
  `part`, `tuexplos`, `scratch`.
- `*.MUS`: a 70-byte header (ticks per beat 240, basic tempo in BPM, sound
  mode, pitch-bend range, total ticks) and a MIDI-like event stream with a
  delay byte before every event (F8h = 240 ticks), running status, `Ax v` as
  a one-byte voice volume, `Cx t` selecting timbre t of MSR.SND, tempo changes
  as `F0 7F 00 int frac F7`, and `FC` at the end. All six songs use the
  percussive mode: voices 0-5 melodic, 6 bass drum, 7 snare, 8 tom,
  10 hi-hat. Full details are in `src/data/adlib.h`.

| File | Use (order of loading in 2C57:0AA2/0ADE) | Length at base tempo |
| --- | --- | --- |
| MSRBEG.MUS | song 1, title | 37 s |
| MSR2.MUS | song 2 | 64 s |
| MSR24.MUS | song 3 | 26 s |
| MSR21.MUS | song 4 | 36 s (60 BPM) |
| PAUSE.MUS | song 5, one quiet note (pause) | 4 s |
| MSR20.MUS | not referenced by the code | 8 s |

The song file names have a drive prefix (`" :msr2.mus"`) that the game fills
in at run time. `srtool snd`, `srtool mus` and `srtool mus2mid` list the
bank, dump songs and convert them to MIDI for listening. MIDI is only an
approximation: the port needs an OPL2 emulator fed with these timbres to
sound like the original.

### Not decoded yet

- `SR2_SHP` (42,742 bytes): starts with u16 count = 7 and small records,
  followed by signed byte triples; probably shapes drawn as vectors in the
  race view. Used by code in segment 1A21 (from 1A21:701C).
- `SR2_DATA` (3,607 bytes) and `SR2_END` (1,236 bytes): fixed-size tables,
  read with the names `SR2_data` / `SR2_end`. `SR2_END` looks like
  6-byte rectangles (width, height, x, y).
- `HALL_DAT` (hall of fame) and `HOTROD?.SAV` (saved games) are written by
  the game.
