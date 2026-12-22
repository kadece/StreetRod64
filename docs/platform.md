# Platform layer (virtual PC hardware)

The translated Street Rod code still talks to a 1989 PC: video memory, I/O
ports, BIOS and DOS interrupts. The platform layer gives it exactly that,
without emulating a CPU: only the devices the game touches are modelled, and
their output goes to SDL3.

```
game code (C, from SR64-Game)
   |  hw.h: hw_out8/hw_in8, vram_read/vram_write, hw_setvect, hw_int86, hw_fopen ...
srhw  (plain C, no SDL)       video.c timer.c keyboard.c sound.c joystick.c mouse.c files.c int86.c
   |  hw_host.h: frames, audio, input, clock
srplat (frontend_sdl.c)       window, full screen, scaling, audio stream, gamepad, settings, main()
```

The game links `srplat` (an OBJECT library, so `main`/`WinMain` are always
linked in) and defines `int game_main(int argc, char **argv)`. Calls that
pass a far pointer (INT 10h AX=1002h/1012h/1017h, INT 21h AH=09h) use
`hw_int86x()` with a host pointer to that memory.
Logs (`hw_log`) go to `streetrod64.log` in the save folder; `hw_fatal()`
logs, shows a message box and exits with code 3.

`hwdemo` (tools/hwdemo.c) is a small program written the way the game is: it
sets modes through INT 10h, draws through ports and video memory, installs a
72.8 Hz timer handler, and plays the PC speaker and the AdLib.

## Execution model

Everything runs on one thread. The game's interrupt handlers (INT 8, INT 9,
INT 1Ch) are called from `hw_poll()`, which every `hw_in8()` and every
keyboard query calls. A loop that only reads a memory variable must call
`hw_poll()` or `hw_idle()`; the static recompiler calls `hw_poll()` on
backward branches. Handlers are not nested, and `hw_cli()`/`hw_sti()` hold
delivery back.

Virtual time follows the host's monotonic clock (times the `speed` factor).
PIT channel 0 raises INT 8 at 1193182 / divisor Hz of virtual time, so the
game runs at the original speed on any CPU. If the game stalls for more than
a quarter second, the missed ticks are dropped instead of being delivered in
a burst. Frames are presented at the mode's refresh rate (70 Hz VGA, 60 Hz
EGA/CGA/Tandy, 50 Hz Hercules); vsync is off by default so a present never
blocks the game.

## Devices

| Device | Ports / memory | Notes |
| --- | --- | --- |
| EGA/VGA | 3C0-3CF, 3D4/3D5, 3DA, A0000 | 4 x 64 KB planes, latches, write modes 0-3, read modes 0-1, rotate/ALU, set/reset, bit mask, map mask, CRTC start address (page flipping) and offset, attribute palette, DAC (VGA). Modes 0Dh, 0Eh, 10h, 12h, 13h. |
| CGA | 3D8, 3D9, B8000 | Modes 04h/05h/06h, palettes and intensity through 3D9h, text modes 00h-03h. |
| Tandy 1000 | 3DA/3DE (video array), 3DF (page), B8000 | Mode 09h, 4 banks of 8 KB, CRT and CPU pages for double buffering, palette registers (also through INT 10h AX=1000h-1002h, as the Tandy BIOS does). ROM signature "Tandy" and machine id FFh when `adapter = tandy`. |
| Hercules | 3B4/3B5, 3B8, 3BA, 3BF, B0000 | Geometry from the CRTC (720x348 BIOS setup, 640x300 in SR1), two pages, mode/config registers as on the card; colour of the monitor is a setting. MDA text mode 07h. |
| PIT | 40h-43h | Channels 0 and 2, latch reads. |
| Keyboard | 60h, 61h | XT scan codes (E0 prefix for extended keys); BIOS INT 9 keeps shift flags and the 16-key buffer; INT 16h; DOS getch/kbhit. |
| PC speaker | 61h + PIT channel 2 | Square wave or direct bit toggling, with timing kept to the microsecond. |
| AdLib | 388h/389h | Nuked-OPL3 in OPL2 mode, timers for the detection routine. |
| Sample channels | none (`hw_pcm_*`) | Four Amiga-style 8-bit channels for replacement sounds a game may offer (ini key `extra_sound` = off, effects, all). The platform ships no samples. |
| Game port | 201h | Axis time counted in port reads (centre about 256), 3 ms time-out; gamepads through SDL. |
| Mouse | INT 33h | Functions 00h-08h, 0Bh, 0Fh, 21h; cursor drawn over the frame, not into video memory. |
| BIOS data | 0400-04FF | Equipment word, video mode, shift flags, tick count; `hw_mem_sync_image()` copies it (and the ROM) into a recompiler's memory image. |

The machine is a superset: all adapters' ports and modes work whatever
`adapter` says. The setting only changes what detection sees (INT 10h/12h,
INT 10h/1Ah, the Tandy ROM signature) and whether 200-line colours go
through the VGA DAC or straight to the EGA monitor. `adapter = ask` (the
default) behaves as a VGA and lets the game show its own graphics menu.

## Files

`hw_fopen()` takes the name the game uses (`LIB1`, `C:\SR\CAR.SAV`). Names
are matched case-insensitively. Reads look in the save folder first, then in
the game folder; writes always go to the save folder (new files get upper
case DOS names), and a file opened for update is copied there first. The
original game files are never changed or deleted.

## Settings

`streetrod64.ini` in the user's folder (`%APPDATA%\StreetRod64\StreetRod64`
on Windows), written on exit; command-line options override it. `--help`
lists them. Keys: Alt+Enter or F11 full screen, Alt+R next full-screen
resolution, Alt+S scaling (4:3, integer, stretch), Alt+F filter (sharp,
nearest, linear), Ctrl+F11 screenshot, Ctrl+F12 capture/release the mouse.
Esc releases a captured mouse (the key still reaches the game); a click in
the window captures it again (that click is not passed to the game).
The mouse is captured while the window has focus: relative motion feeds the
INT 33h motion counters (AX=0Bh) at about 1 game pixel per host pixel
(`mouse_speed`), so it never stops at a window edge.

## Third-party code

- `third_party/nuked-opl3`: Nuked-OPL3 by Nuke.YKT, LGPL 2.1 or later
  (commit 765ec96). Linked statically: whoever distributes a binary must also
  offer this source (it is in this repository) so the library can be
  replaced. Build with `-DSR_WITH_OPL=OFF` to leave it out (no AdLib).
- `third_party/font8x8`: 8x8 font by Daniel Hepper, public domain. Used for
  text modes, so no IBM ROM font is needed.
- SDL3 (zlib licence), fetched at build time if not installed.

## Testing

`test_hw` runs headless with a fake clock: EGA write/read modes and latch
copies, page flipping, attribute and DAC palettes, CGA/Tandy/Hercules/text
rendering, retrace timing, PIT rate and BIOS tick chaining, cli/sti, speed
factor, keyboard (BIOS buffer and raw INT 9), joystick, mouse, speaker
frequency, AdLib detection and output, file redirection, settings. It writes
PNG renders of each mode into its scratch folder.

`SR64_TEST_SCRIPT` drives a build of the front end without a person:
`wait:MS key:HEX type:TEXT shot:PATH quit`, for example

```
SR64_TEST_SCRIPT="wait:800 type:2 wait:1500 shot:ega.bmp quit" hwdemo
```
