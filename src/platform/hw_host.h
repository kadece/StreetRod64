/* hw_host.h - the side of the virtual hardware that faces the host.
 *
 * The device models (video, timer, keyboard, sound, ...) are plain C with no
 * SDL dependency, so they can be tested headless. The front end (SDL3 in
 * frontend_sdl.c, a fake clock in the tests) fills a hw_host with its
 * services, feeds input in and takes frames and audio out. */
#ifndef SR_PLATFORM_HW_HOST_H
#define SR_PLATFORM_HW_HOST_H

#include "hw.h"

#ifdef __cplusplus
extern "C" {
#endif

enum hw_sound { HW_SOUND_NONE = 0, HW_SOUND_SPEAKER = 1, HW_SOUND_ADLIB = 2 };

struct hw_config {
    enum hw_adapter adapter;  /* what the machine has; NONE = ask (acts as VGA) */
    enum hw_sound sound;      /* ADLIB = AdLib card plus PC speaker */
    double speed;             /* virtual time factor, 1.0 = original speed */
    int mouse;                /* report a mouse on INT 33h */
    int joystick;             /* report a game port on 201h */
    int audio_rate;           /* output sample rate, e.g. 48000 */
    int volume;               /* 0-100 */
    unsigned mono_color;      /* Hercules foreground, 0xRRGGBB */
    char game_dir[1024];      /* original game files (read only) */
    char save_dir[1024];      /* saves and anything the game writes */
};

void hw_config_defaults(struct hw_config *cfg);

struct hw_host {
    uint64_t (*time_us)(void);                   /* monotonic host time */
    void (*sleep_us)(uint32_t us);
    void (*pump_events)(void);                   /* feeds hw_input_* */
    void (*present)(void);                       /* a frame is due: call hw_video_render */
    void (*audio_push)(const int16_t *stereo, int frames);
    int (*audio_queued)(void);                   /* frames still queued */
    void (*exit)(int code);                      /* must not return */
    void (*log)(const char *msg);
    void (*fatal)(const char *msg);              /* tell the user; may be NULL */
    /* Front-end settings a game's own setup screen may show (see hw_option).
     * set != NULL: change and keep it; cur != NULL: the value now. Returns
     * 0, or -1 for a key the front end does not know. May be NULL. */
    int (*option)(const char *key, const char *set, char *cur, int cur_len);
};

int hw_init(const struct hw_config *cfg, const struct hw_host *host);
void hw_shutdown(void);
const struct hw_config *hw_get_config(void);

/* Largest frame hw_video_render produces (Hercules 720x348, VGA 640x480). */
#define HW_FRAME_MAX_W 720
#define HW_FRAME_MAX_H 480

/* Render what the monitor shows now, as 0xAARRGGBB pixels, row pitch = w.
 * Every mode is meant to fill a 4:3 screen. Returns a frame counter. */
unsigned hw_video_render(uint32_t *pixels, int *w, int *h);

/* Keyboard: XT (set 1) scan code; extended keys as 0xE0nn. Repeats are
 * sent as further presses, like typematic. */
void hw_input_key(uint16_t xt_code, int down);
/* Mouse: position as a fraction of the visible frame (0..1), buttons bit
 * 0 left, 1 right, 2 middle. */
void hw_input_mouse(double fx, double fy, int buttons);
/* Relative motion (mouse captured): dx, dy as fractions of the visible
 * frame. Moves the driver position and adds mickeys at the driver's default
 * ratio (8 mickeys per 8 virtual pixels across, 16 per 8 down). */
void hw_input_mouse_rel(double dx, double dy, int buttons);
/* Nonzero once the game has reset the INT 33h driver: only then is there a
 * game cursor worth capturing the host mouse for. */
int hw_mouse_in_use(void);
/* Joystick A: axes -1..1, buttons bit 0/1. present = a device is attached. */
void hw_input_joystick(int present, double x, double y, int buttons);

/* Map an ASCII character to its XT scan code (tests, scripted input). */
uint16_t hw_xt_from_ascii(char c, int *needs_shift);

#ifdef __cplusplus
}
#endif

#endif
