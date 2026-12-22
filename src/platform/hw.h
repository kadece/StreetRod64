/* hw.h - virtual PC hardware for the translated Street Rod game code.
 *
 * The game code was written for a real-mode DOS PC and talks to the hardware
 * directly: video memory at A0000-BFFFF, I/O ports (EGA/VGA, CGA, Tandy,
 * Hercules, PIT, PC speaker, keyboard, joystick, AdLib) and BIOS/DOS
 * interrupts. This header is the whole contract between that code and the
 * platform layer. Nothing here emulates a CPU: the game is native C, and only
 * the devices it touches are modelled.
 *
 * Threading: everything runs on the game's thread. There are no host threads
 * calling into game code. Interrupt handlers that the game installs (INT 8
 * timer, INT 9 keyboard, INT 1Ch user tick) are called from inside hw_poll(),
 * which every hw_in8() and every keyboard/BIOS query calls. A loop that waits
 * on a memory variable must call hw_poll() (or hw_idle(), which also sleeps)
 * in its body, or the handlers never run.
 *
 * Time: device time ("virtual time") follows the host's monotonic clock,
 * multiplied by the speed factor in the configuration (1.0 = original
 * speed). Game speed therefore depends on the PIT rate, not on host CPU speed.
 */
#ifndef SR_PLATFORM_HW_H
#define SR_PLATFORM_HW_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- entry */

/* The game provides this. The platform owns main(): it parses the command
 * line and configuration, opens the window and audio, then calls game_main()
 * with the arguments that were not platform options. Returning from it (or
 * calling hw_exit) ends the program. */
int game_main(int argc, char **argv);

/* Clean shutdown from anywhere in game code (DOS INT 21h/4Ch, exit()). */
void hw_exit(int code);

/* ---------------------------------------------------------------- ports */

void hw_out8(uint16_t port, uint8_t value);
/* out dx,ax: low byte to port, high byte to port+1 (index/data pairs). */
void hw_out16(uint16_t port, uint16_t value);
uint8_t hw_in8(uint16_t port);
uint16_t hw_in16(uint16_t port);

/* --------------------------------------------------------------- memory */

/* Video memory and adapter-dependent memory, by linear (seg*16+off)
 * address. Covers A0000-BFFFF (EGA/VGA planar window, Hercules B0000,
 * CGA/Tandy B8000). Other addresses go to hw_mem_*. */
uint8_t vram_read(uint32_t linear);
void vram_write(uint32_t linear, uint8_t value);
uint16_t vram_read16(uint32_t linear);
void vram_write16(uint32_t linear, uint16_t value);

/* True for addresses that vram_* handles (A0000-BFFFF). */
static inline int hw_is_vram(uint32_t linear) { return linear >= 0xA0000u && linear < 0xC0000u; }

/* Read-only view of the parts of the first megabyte that are not RAM the
 * game owns: the BIOS data area (0400-04FF, live fields: equipment word,
 * video mode, shift flags at 0417, tick count at 046C, ...) and ROM
 * (F0000-FFFFF: machine id byte at FFFFE, Tandy signature when the
 * configured adapter is Tandy). Other addresses read 0. */
uint8_t hw_mem_read8(uint32_t linear);
/* Copy the BIOS data area and ROM into a 1 MB memory image (for a static
 * recompiler that keeps its own image); call again to refresh the BDA. */
void hw_mem_sync_image(uint8_t *image_1mb);

/* ---------------------------------------------------------------- video */

/* INT 10h AH=00h. Modes: 03h (80x25 text), 04h/05h (CGA 320x200x4),
 * 06h (CGA 640x200x2), 09h (Tandy 320x200x16), 0Dh (EGA/VGA 320x200x16),
 * 0Eh (EGA 640x200x16), 10h (EGA 640x350x16), 13h (VGA 320x200x256).
 * Bit 7 set: do not clear video memory. Hercules graphics is entered through
 * ports 3BFh/3B8h, as on the real card. */
void hw_set_video_mode(uint8_t mode);
uint8_t hw_get_video_mode(void);

/* Display adapter the configuration selected (what "the machine has").
 * HW_ADAPTER_NONE means "ask": the game shows its own graphics menu. */
enum hw_adapter {
    HW_ADAPTER_NONE = 0,
    HW_ADAPTER_CGA = 1,
    HW_ADAPTER_EGA = 2,
    HW_ADAPTER_VGA = 3,
    HW_ADAPTER_HERCULES = 4,
    HW_ADAPTER_TANDY = 5
};
enum hw_adapter hw_config_adapter(void);

/* ---------------------------------------------------------------- timer */

typedef void (*hw_isr)(void);

/* Install a handler for an interrupt vector and return the previous one.
 * Vectors that hardware raises: 08h (PIT channel 0), 09h (keyboard), 1Ch
 * (called by the default INT 8 handler at 18.2 Hz). Others are stored and
 * returned but never raised. The previous handler of 08h/09h is the BIOS
 * one; calling it ("chaining") does what the BIOS did: INT 8 advances the
 * tick count at 0040:006C and raises INT 1Ch, INT 9 reads port 60h and
 * updates the BIOS keyboard buffer and shift flags. Passing NULL restores
 * the BIOS handler. */
hw_isr hw_setvect(uint8_t vector, hw_isr handler);
hw_isr hw_getvect(uint8_t vector);
/* Convenience forms of hw_setvect(0x08 / 0x09, fn). */
hw_isr hw_set_timer_handler(hw_isr fn);
hw_isr hw_set_keyboard_handler(hw_isr fn);

/* cli/sti: while disabled, interrupts are held and delivered at hw_sti(). */
void hw_cli(void);
void hw_sti(void);

/* Deliver due interrupts, generate audio, present a frame when one is due,
 * handle window events. Cheap when nothing is due. */
void hw_poll(void);
/* hw_poll() and give the host CPU a rest (about 1 ms). For wait loops. */
void hw_idle(void);
/* Wait this much virtual time, delivering interrupts meanwhile. Use for
 * CPU-speed delay loops in the original. */
void hw_delay_us(uint32_t microseconds);

/* BIOS tick count (0040:006C), 18.2 Hz while the BIOS INT 8 runs. */
uint32_t hw_bios_ticks(void);
/* Virtual time since start, microseconds. */
uint64_t hw_time_us(void);

/* ------------------------------------------------------------- keyboard */

/* DOS-style console input (INT 21h 06h/07h/08h/0Bh, MS C kbhit/getch):
 * hw_getch returns the ASCII code, or 0 and then the scan code on the next
 * call for keys without one. hw_getch blocks (polling). */
int hw_kbhit(void);
int hw_getch(void);

/* BIOS INT 16h: 16-bit key words (scan << 8 | ascii). */
int hw_bios_key_available(void);      /* AH=01h without removing; 0 if empty */
uint16_t hw_bios_key_peek(void);      /* the word AH=01h would return */
uint16_t hw_bios_key_read(void);      /* AH=00h, blocks */
uint8_t hw_bios_shift_flags(void);    /* AH=02h, also 0040:0017 */

/* -------------------------------------------------------------- mouse */

/* INT 33h. regs[0..3] = AX, BX, CX, DX in and out. Functions 00h-08h,
 * 0Bh, 0Fh, 21h. Reports no mouse when the configuration disables it. */
void hw_int33(uint16_t regs[4]);

/* ------------------------------------------------------ sampled sound */

/* Four sample channels for replacement sounds, modelled on the Amiga's:
 * channels 0 and 3 play on the left, 1 and 2 on the right. Not a PC device;
 * the original game code never uses them. Sample data is 8-bit signed and
 * must stay valid while it plays. */
#define HW_PCM_CHANNELS 4
/* Start a sample on a channel, replacing what it played. hz = samples per
 * second, volume 0-64, loops = number of passes, 0 = until stopped. */
void hw_pcm_play(int ch, const int8_t *data, uint32_t len, double hz, int volume, int loops);
/* Change the rate and volume of a playing channel (hz 0 keeps the rate). */
void hw_pcm_set(int ch, double hz, int volume);
void hw_pcm_stop(int ch);
int hw_pcm_busy(int ch);
/* A player routine, called at its exact place in the audio stream while
 * sound is rendered (from hw_poll()). It returns the microseconds until its
 * next call. NULL removes it. Not called when there is no sound output. */
typedef uint32_t (*hw_pcm_tick_fn)(void);
void hw_pcm_set_tick(hw_pcm_tick_fn fn);

/* -------------------------------------------------------- interrupts */

/* The Microsoft C union REGS layout (little endian), so int86() calls can
 * be translated as they are. */
union hw_regs {
    struct { uint16_t ax, bx, cx, dx, si, di, cflag; } x;
    struct { uint8_t al, ah, bl, bh, cl, ch, dl, dh; } h;
};
struct hw_sregs { uint16_t es, cs, ss, ds; };

/* Software interrupts the platform answers: 10h (video: 00h, 02h, 03h,
 * 05h, 0Bh, 0Eh, 0Fh, 10h, 12h, 1Ah), 11h (equipment), 16h (keyboard),
 * 1Ah (ticks, RTC), 21h (02h, 06h-09h, 0Bh, 2Ah, 2Ch, 30h, 4Ch), 33h
 * (mouse). Returns out->x.ax. Unknown functions set cflag and log once. */
int hw_int86(int intno, const union hw_regs *in, union hw_regs *out);
/* The same for calls that pass a far pointer (ES:DX, ES:DI or DS:DX):
 * buf points at that memory in the caller's address space. Used by INT 10h
 * AX=1002h (17 palette registers), AX=1012h (DAC block, CX entries),
 * AX=1017h (read DAC block into buf) and INT 21h AH=09h ('$'-terminated
 * string). */
int hw_int86x(int intno, const union hw_regs *in, union hw_regs *out, uint8_t *buf);

/* ---------------------------------------------------------------- files */

/* Open a file by the name the game uses ("LIB1", "C:\\SR\\CAR.SAV", ...).
 * The name is resolved case-insensitively; drive letters and absolute DOS
 * paths are dropped. Reads look in the save folder first, then in the game
 * folder. Writes ("w", "a", "r+", ...) always go to the save folder, so the
 * original game files are never changed; a file opened for update is
 * copied there first. Mode letters are as for fopen ("b" is implied). */
FILE *hw_fopen(const char *dos_name, const char *mode);
int hw_remove(const char *dos_name);
/* Host path the name resolves to for reading, or NULL if it does not
 * exist. Valid until the next call. */
const char *hw_resolve_path(const char *dos_name);

/* Folder the game files are read from (host path). */
const char *hw_game_dir(void);
/* Switch to another game folder, for front ends that pick one of several
 * games: a relative path is taken from the current game folder. */
void hw_set_game_dir(const char *host_dir);
/* Keep this game's saves in a subfolder of the save folder (created on
 * demand), so games sharing one save folder do not see each other's files. */
void hw_set_save_subdir(const char *name);

/* ---------------------------------------------------------------- misc */

/* Log a message (once per distinct message when once != 0). The SDL front
 * end writes the log to streetrod64.log in the save folder (new file each
 * run) as well as to SDL_Log. */
void hw_log(int once, const char *fmt, ...);
/* Unrecoverable error: logs, shows a message box, exits with code 3. */
void hw_fatal(const char *fmt, ...);

/* Front-end options for a game's setup screen, by name: "fullscreen" (0/1),
 * "scale" (4:3, integer, stretch), "mouse" (0/1), "extra_sound" (off,
 * effects, all: replacement sounds the game may offer). set != NULL changes the
 * option (kept in the settings file); cur receives the current value.
 * Returns 0, or -1 if the option is unknown or there is no front end. */
int hw_option(const char *key, const char *set, char *cur, size_t cur_len);

#ifdef __cplusplus
}
#endif

#endif
