/* settings.c - front-end settings: INI file and command line. */
#include "settings.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

static const char *adapter_names[] = {"ask", "cga", "ega", "vga", "hercules", "tandy"};
static const char *sound_names[] = {"none", "speaker", "adlib"};
static const char *extra_names[] = {"off", "effects", "all"};
static const char *scale_names[] = {"4:3", "integer", "stretch"};
static const char *filter_names[] = {"sharp", "nearest", "linear"};

void sr_settings_defaults(struct sr_settings *s)
{
    memset(s, 0, sizeof *s);
    hw_config_defaults(&s->hw);
    s->win_w = 960;
    s->win_h = 720;
    s->scale = SR_SCALE_ASPECT;
    s->filter = SR_FILTER_SHARP;
    s->mouse_capture = 1;
    s->mouse_speed = 1.0;
    s->vsync = 0; /* a blocking present would stall the game thread */
    strcpy(s->title, "StreetRod64");
}

static int lookup(const char *v, const char **names, int n)
{
    for (int i = 0; i < n; i++)
        if (strcasecmp(v, names[i]) == 0) return i;
    return -1;
}

static int parse_bool(const char *v, int *out)
{
    if (!strcasecmp(v, "1") || !strcasecmp(v, "yes") || !strcasecmp(v, "on") || !strcasecmp(v, "true")) { *out = 1; return 0; }
    if (!strcasecmp(v, "0") || !strcasecmp(v, "no") || !strcasecmp(v, "off") || !strcasecmp(v, "false")) { *out = 0; return 0; }
    return -1;
}

int sr_settings_set(struct sr_settings *s, const char *key, const char *v)
{
    int i;
    if (!strcasecmp(key, "fullscreen")) return parse_bool(v, &s->fullscreen);
    if (!strcasecmp(key, "fullscreen_mode")) {
        if (!strcasecmp(v, "desktop")) { s->fs_w = s->fs_h = 0; s->fs_hz = 0; return 0; }
        int w, h;
        float hz = 0;
        int n = sscanf(v, "%dx%d@%f", &w, &h, &hz);
        if (n < 2 || w < 320 || h < 200) return -1;
        s->fs_w = w; s->fs_h = h; s->fs_hz = n == 3 ? hz : 0;
        return 0;
    }
    if (!strcasecmp(key, "window")) {
        int w, h;
        if (sscanf(v, "%dx%d", &w, &h) != 2 || w < 320 || h < 200) return -1;
        s->win_w = w; s->win_h = h;
        return 0;
    }
    if (!strcasecmp(key, "scale")) {
        if (!strcasecmp(v, "aspect")) v = "4:3";
        if ((i = lookup(v, scale_names, 3)) < 0) return -1;
        s->scale = (enum sr_scale)i;
        return 0;
    }
    if (!strcasecmp(key, "filter")) {
        if ((i = lookup(v, filter_names, 3)) < 0) return -1;
        s->filter = (enum sr_filter)i;
        return 0;
    }
    if (!strcasecmp(key, "vsync")) return parse_bool(v, &s->vsync);
    if (!strcasecmp(key, "adapter") || !strcasecmp(key, "graphics")) {
        if (!strcasecmp(v, "herc")) v = "hercules";
        if ((i = lookup(v, adapter_names, 6)) < 0) return -1;
        s->hw.adapter = (enum hw_adapter)i;
        return 0;
    }
    if (!strcasecmp(key, "sound")) {
        if ((i = lookup(v, sound_names, 3)) < 0) return -1;
        s->hw.sound = (enum hw_sound)i;
        return 0;
    }
    if (!strcasecmp(key, "volume")) {
        i = atoi(v);
        if (i < 0 || i > 100) return -1;
        s->hw.volume = i;
        return 0;
    }
    if (!strcasecmp(key, "extra_sound")) {
        if ((i = lookup(v, extra_names, 3)) < 0) return -1;
        s->extra_sound = i;
        return 0;
    }
    if (!strcasecmp(key, "audio_rate")) {
        i = atoi(v);
        if (i < 8000 || i > 192000) return -1;
        s->hw.audio_rate = i;
        return 0;
    }
    if (!strcasecmp(key, "speed")) {
        double d = atof(v);
        if (d < 0.1 || d > 10) return -1;
        s->hw.speed = d;
        return 0;
    }
    if (!strcasecmp(key, "mouse")) return parse_bool(v, &s->hw.mouse);
    if (!strcasecmp(key, "mouse_capture")) return parse_bool(v, &s->mouse_capture);
    if (!strcasecmp(key, "mouse_speed")) {
        double d = atof(v);
        if (d < 0.1 || d > 10) return -1;
        s->mouse_speed = d;
        return 0;
    }
    if (!strcasecmp(key, "joystick")) return parse_bool(v, &s->hw.joystick);
    if (!strcasecmp(key, "mono_color")) {
        if (!strcasecmp(v, "white")) s->hw.mono_color = 0xE8E8E8;
        else if (!strcasecmp(v, "green")) s->hw.mono_color = 0x33FF66;
        else if (!strcasecmp(v, "amber")) s->hw.mono_color = 0xFFB000;
        else {
            char *end;
            unsigned long c = strtoul(v[0] == '#' ? v + 1 : v, &end, 16);
            if (*end || c > 0xFFFFFF) return -1;
            s->hw.mono_color = (unsigned)c;
        }
        return 0;
    }
    if (!strcasecmp(key, "settings_version")) { s->file_version = atoi(v); return 0; }
    if (!strcasecmp(key, "game_dir")) { snprintf(s->hw.game_dir, sizeof s->hw.game_dir, "%s", v); return 0; }
    if (!strcasecmp(key, "save_dir")) { snprintf(s->hw.save_dir, sizeof s->hw.save_dir, "%s", v); return 0; }
    return -1;
}

static char *trim(char *p)
{
    while (isspace((unsigned char)*p)) p++;
    size_t n = strlen(p);
    while (n && isspace((unsigned char)p[n - 1])) p[--n] = 0;
    return p;
}

int sr_settings_load(struct sr_settings *s, const char *path)
{
    if (!path || !path[0]) return -1;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[1200];
    while (fgets(line, sizeof line, f)) {
        char *p = trim(line);
        if (!*p || *p == ';' || *p == '#' || *p == '[') continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(p), *v = trim(eq + 1);
        if (sr_settings_set(s, k, v) != 0) fprintf(stderr, "%s: ignoring \"%s = %s\"\n", path, k, v);
    }
    fclose(f);
    /* Version 1 files (no settings_version) stored mouse = 0, the old
     * default, for everyone: take the new default instead. */
    if (s->file_version < 2) s->hw.mouse = 1;
    s->file_version = SR_SETTINGS_VERSION;
    return 0;
}

int sr_settings_save(const struct sr_settings *s, const char *path)
{
    if (!path || !path[0]) return -1;
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "; StreetRod64 settings. Written on exit; edit while the game is closed.\n");
    fprintf(f, "settings_version = %d\n[video]\n", SR_SETTINGS_VERSION);
    fprintf(f, "fullscreen = %d\n", s->fullscreen);
    if (s->fs_w > 0) fprintf(f, "fullscreen_mode = %dx%d@%.0f\n", s->fs_w, s->fs_h, s->fs_hz);
    else fprintf(f, "fullscreen_mode = desktop\n");
    fprintf(f, "window = %dx%d\n", s->win_w, s->win_h);
    fprintf(f, "scale = %s\nfilter = %s\nvsync = %d\n", scale_names[s->scale], filter_names[s->filter], s->vsync);
    fprintf(f, "adapter = %s\nmono_color = %06X\n", adapter_names[s->hw.adapter], s->hw.mono_color);
    fprintf(f, "[sound]\nsound = %s\nvolume = %d\naudio_rate = %d\nextra_sound = %s\n", sound_names[s->hw.sound],
            s->hw.volume, s->hw.audio_rate, extra_names[s->extra_sound]);
    fprintf(f, "[input]\nmouse = %d\nmouse_capture = %d\nmouse_speed = %g\njoystick = %d\n", s->hw.mouse,
            s->mouse_capture, s->mouse_speed, s->hw.joystick);
    /* game_dir is not stored: it is the exe's folder unless --game-dir says otherwise */
    fprintf(f, "[game]\nspeed = %g\nsave_dir = %s\n", s->hw.speed, s->hw.save_dir);
    return fclose(f);
}

int sr_settings_option(struct sr_settings *s, int argc, char **argv)
{
    static const struct { const char *opt, *key; } with_value[] = {
        {"--res", "fullscreen_mode"}, {"--window", "window"}, {"--scale", "scale"},
        {"--filter", "filter"}, {"--adapter", "adapter"}, {"--graphics", "adapter"},
        {"--sound", "sound"}, {"--volume", "volume"}, {"--speed", "speed"},
        {"--game-dir", "game_dir"}, {"--save-dir", "save_dir"}, {"--mono-color", "mono_color"},
        {"--audio-rate", "audio_rate"}, {"--mouse-speed", "mouse_speed"},
    };
    const char *a = argv[0];
    if (strncmp(a, "--", 2) != 0) return 0;
    if (!strcmp(a, "--help")) return -2;
    if (!strcmp(a, "--fullscreen")) { s->fullscreen = 1; return 1; }
    if (!strcmp(a, "--windowed")) { s->fullscreen = 0; return 1; }
    if (!strcmp(a, "--mouse")) { s->hw.mouse = 1; return 1; }
    if (!strcmp(a, "--no-mouse")) { s->hw.mouse = 0; return 1; }
    if (!strcmp(a, "--no-joystick")) { s->hw.joystick = 0; return 1; }
    if (!strcmp(a, "--no-vsync")) { s->vsync = 0; return 1; }
    if (!strcmp(a, "--vsync")) { s->vsync = 1; return 1; }
    if (!strcmp(a, "--list-modes")) { s->list_modes = 1; return 1; }
    for (size_t i = 0; i < sizeof with_value / sizeof with_value[0]; i++) {
        size_t n = strlen(with_value[i].opt);
        if (strncmp(a, with_value[i].opt, n) != 0) continue;
        const char *val = NULL;
        int used = 1;
        if (a[n] == '=') val = a + n + 1;
        else if (a[n] == 0 && argc > 1) { val = argv[1]; used = 2; }
        else if (a[n] != 0) continue;
        if (!val || sr_settings_set(s, with_value[i].key, val) != 0) {
            fprintf(stderr, "bad value for %s\n", with_value[i].opt);
            return -1;
        }
        return used;
    }
    return 0; /* unknown --option: leave it to the game */
}

void sr_settings_usage(FILE *out)
{
    fprintf(out,
            "Platform options:\n"
            "  --fullscreen | --windowed    start in full screen or in a window\n"
            "  --res WxH[@Hz] | desktop     full-screen resolution (default desktop)\n"
            "  --window WxH                 window size\n"
            "  --scale 4:3|integer|stretch  how the picture fills the screen\n"
            "  --filter sharp|nearest|linear\n"
            "  --vsync | --no-vsync         wait for the monitor's refresh (default off:\n"
            "                               timing stays exact, tearing is possible)\n"
            "  --adapter ask|cga|ega|vga|hercules|tandy   graphics card of the machine\n"
            "  --mono-color white|green|amber|RRGGBB      Hercules monitor colour\n"
            "  --sound adlib|speaker|none   sound hardware (adlib includes the speaker)\n"
            "  --volume 0-100  --audio-rate HZ\n"
            "  --mouse | --no-mouse  --no-joystick  --mouse-speed F (default 1)\n"
            "  --speed FACTOR               game speed, 1 = original\n"
            "  --game-dir DIR               folder with the original game files\n"
            "  --save-dir DIR               folder for saved games\n"
            "  --list-modes                 print full-screen resolutions and exit\n"
            "Keys: Alt+Enter/F11 full screen, Alt+R resolution, Alt+S scaling,\n"
            "      Alt+F filter, Ctrl+F11 screenshot, Ctrl+F12 capture/release mouse,\n"
            "      Esc releases the mouse, a click captures it again.\n");
}
