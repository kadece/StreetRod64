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
- SRSE.EXE differs from SR1's SR.EXE in 39 bytes (the copy-protection screen
  was removed and a splash screen fixed).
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

## Street Rod 2

SR2's LIB files use a different entry layout and are not decoded yet.
SR2 adds AdLib music: `MSR.SND` (instrument bank with names such as
`piano1`, `jazzguit`) and six `.MUS` files.
