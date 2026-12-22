/* settings.h - front-end settings: INI file and command line. */
#ifndef SR_PLATFORM_SETTINGS_H
#define SR_PLATFORM_SETTINGS_H

#include <stdio.h>

#include "hw_host.h"

enum sr_scale { SR_SCALE_ASPECT, SR_SCALE_INTEGER, SR_SCALE_STRETCH, SR_SCALE_COUNT };
enum sr_filter { SR_FILTER_SHARP, SR_FILTER_NEAREST, SR_FILTER_LINEAR, SR_FILTER_COUNT };

struct sr_settings {
    struct hw_config hw;
    int fullscreen;
    int fs_w, fs_h;        /* exclusive full-screen mode; 0 = desktop */
    float fs_hz;
    int win_w, win_h;
    enum sr_scale scale;
    enum sr_filter filter;
    int vsync;
    int mouse_capture;     /* relative mouse while the window has focus */
    double mouse_speed;    /* captured: game pixels per host pixel */
    int extra_sound;       /* the game's replacement sounds: 0 off, 1 effects, 2 effects + music */
    int list_modes;        /* --list-modes: print and exit */
    char title[64];
    int file_version;      /* settings_version read from the ini (0 = none) */
};

/* Bumped when a default changes in a way old ini files must not keep. */
#define SR_SETTINGS_VERSION 2

void sr_settings_defaults(struct sr_settings *s);
/* Missing file: keeps the defaults. Returns 0 if the file was read. */
int sr_settings_load(struct sr_settings *s, const char *path);
int sr_settings_save(const struct sr_settings *s, const char *path);
/* Set one "key = value"; returns 0 if the key is known and the value valid. */
int sr_settings_set(struct sr_settings *s, const char *key, const char *value);
/* Parse a command-line option at argv[0]. Returns how many arguments it
 * used, 0 if it is not a platform option (it goes to the game), -1 on an
 * error, -2 for --help. */
int sr_settings_option(struct sr_settings *s, int argc, char **argv);
void sr_settings_usage(FILE *out);

#endif
