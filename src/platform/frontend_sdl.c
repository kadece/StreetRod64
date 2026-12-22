/* frontend_sdl.c - SDL3 host for the virtual PC: window, full screen,
 * scaling, input, audio, settings. Owns main() and calls game_main().
 *
 * Keys handled here (never passed to the game):
 *   Alt+Enter, F11   full screen on/off
 *   Alt+R            next full-screen resolution (desktop, then each mode)
 *   Alt+S            scaling: 4:3, integer, stretch
 *   Alt+F            filter: sharp, nearest, linear
 *   Ctrl+F12         capture/release the mouse (captured by default while the
 *                    window has focus: relative motion for INT 33h AX=0Bh)
 *   Ctrl+F11         screenshot (BMP) into the save folder
 * Settings are kept in streetrod64.ini in the user's folder.
 *
 * For automated checks, SR64_TEST_SCRIPT holds space-separated steps run
 * one after another: wait:MS, key:HEX (XT code, press and release),
 * type:TEXT, shot:PATH (BMP of the window), quit. */
#include "hw_host.h"
#include "settings.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    struct sr_settings set;
    char ini_path[1100];
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;      /* emulated frame, max size */
    SDL_Texture *sharp;    /* integer prescale target for the sharp filter */
    int sharp_w, sharp_h;
    SDL_AudioStream *audio;
    SDL_Gamepad *pad;
    SDL_Joystick *joy;
    SDL_FRect dst;         /* where the frame was drawn last */
    int frame_w, frame_h;
    uint32_t pixels[HW_FRAME_MAX_W * HW_FRAME_MAX_H];
    int mouse_buttons;
    int quitting;
    const char *script;    /* SR64_TEST_SCRIPT, consumed as it runs */
    uint64_t script_wait;  /* SDL ticks (ms) when the next step may run */
    int shot_count;
    uint8_t swallow_up;   /* mouse button whose release the game must not see */
    int released;         /* Esc freed the mouse; a click takes it back */
    FILE *log;             /* streetrod64.log in the save folder */
} f;

/* ------------------------------------------------- SDL scancode -> XT */

static uint16_t xt_code(SDL_Scancode sc)
{
    switch (sc) {
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_1: return 0x02; case SDL_SCANCODE_2: return 0x03; case SDL_SCANCODE_3: return 0x04;
    case SDL_SCANCODE_4: return 0x05; case SDL_SCANCODE_5: return 0x06; case SDL_SCANCODE_6: return 0x07;
    case SDL_SCANCODE_7: return 0x08; case SDL_SCANCODE_8: return 0x09; case SDL_SCANCODE_9: return 0x0A;
    case SDL_SCANCODE_0: return 0x0B; case SDL_SCANCODE_MINUS: return 0x0C; case SDL_SCANCODE_EQUALS: return 0x0D;
    case SDL_SCANCODE_BACKSPACE: return 0x0E; case SDL_SCANCODE_TAB: return 0x0F;
    case SDL_SCANCODE_Q: return 0x10; case SDL_SCANCODE_W: return 0x11; case SDL_SCANCODE_E: return 0x12;
    case SDL_SCANCODE_R: return 0x13; case SDL_SCANCODE_T: return 0x14; case SDL_SCANCODE_Y: return 0x15;
    case SDL_SCANCODE_U: return 0x16; case SDL_SCANCODE_I: return 0x17; case SDL_SCANCODE_O: return 0x18;
    case SDL_SCANCODE_P: return 0x19; case SDL_SCANCODE_LEFTBRACKET: return 0x1A;
    case SDL_SCANCODE_RIGHTBRACKET: return 0x1B; case SDL_SCANCODE_RETURN: return 0x1C;
    case SDL_SCANCODE_LCTRL: return 0x1D;
    case SDL_SCANCODE_A: return 0x1E; case SDL_SCANCODE_S: return 0x1F; case SDL_SCANCODE_D: return 0x20;
    case SDL_SCANCODE_F: return 0x21; case SDL_SCANCODE_G: return 0x22; case SDL_SCANCODE_H: return 0x23;
    case SDL_SCANCODE_J: return 0x24; case SDL_SCANCODE_K: return 0x25; case SDL_SCANCODE_L: return 0x26;
    case SDL_SCANCODE_SEMICOLON: return 0x27; case SDL_SCANCODE_APOSTROPHE: return 0x28;
    case SDL_SCANCODE_GRAVE: return 0x29; case SDL_SCANCODE_LSHIFT: return 0x2A;
    case SDL_SCANCODE_BACKSLASH: return 0x2B; case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
    case SDL_SCANCODE_Z: return 0x2C; case SDL_SCANCODE_X: return 0x2D; case SDL_SCANCODE_C: return 0x2E;
    case SDL_SCANCODE_V: return 0x2F; case SDL_SCANCODE_B: return 0x30; case SDL_SCANCODE_N: return 0x31;
    case SDL_SCANCODE_M: return 0x32; case SDL_SCANCODE_COMMA: return 0x33; case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35; case SDL_SCANCODE_RSHIFT: return 0x36;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x37; case SDL_SCANCODE_LALT: return 0x38;
    case SDL_SCANCODE_SPACE: return 0x39; case SDL_SCANCODE_CAPSLOCK: return 0x3A;
    case SDL_SCANCODE_F1: return 0x3B; case SDL_SCANCODE_F2: return 0x3C; case SDL_SCANCODE_F3: return 0x3D;
    case SDL_SCANCODE_F4: return 0x3E; case SDL_SCANCODE_F5: return 0x3F; case SDL_SCANCODE_F6: return 0x40;
    case SDL_SCANCODE_F7: return 0x41; case SDL_SCANCODE_F8: return 0x42; case SDL_SCANCODE_F9: return 0x43;
    case SDL_SCANCODE_F10: return 0x44; case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
    case SDL_SCANCODE_SCROLLLOCK: return 0x46;
    case SDL_SCANCODE_KP_7: return 0x47; case SDL_SCANCODE_KP_8: return 0x48; case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_MINUS: return 0x4A; case SDL_SCANCODE_KP_4: return 0x4B; case SDL_SCANCODE_KP_5: return 0x4C;
    case SDL_SCANCODE_KP_6: return 0x4D; case SDL_SCANCODE_KP_PLUS: return 0x4E; case SDL_SCANCODE_KP_1: return 0x4F;
    case SDL_SCANCODE_KP_2: return 0x50; case SDL_SCANCODE_KP_3: return 0x51; case SDL_SCANCODE_KP_0: return 0x52;
    case SDL_SCANCODE_KP_PERIOD: return 0x53;
    case SDL_SCANCODE_F11: return 0x57; case SDL_SCANCODE_F12: return 0x58;
    /* Enhanced keyboard: E0 prefix. */
    case SDL_SCANCODE_KP_ENTER: return 0xE01C; case SDL_SCANCODE_RCTRL: return 0xE01D;
    case SDL_SCANCODE_KP_DIVIDE: return 0xE035; case SDL_SCANCODE_RALT: return 0xE038;
    case SDL_SCANCODE_HOME: return 0xE047; case SDL_SCANCODE_UP: return 0xE048;
    case SDL_SCANCODE_PAGEUP: return 0xE049; case SDL_SCANCODE_LEFT: return 0xE04B;
    case SDL_SCANCODE_RIGHT: return 0xE04D; case SDL_SCANCODE_END: return 0xE04F;
    case SDL_SCANCODE_DOWN: return 0xE050; case SDL_SCANCODE_PAGEDOWN: return 0xE051;
    case SDL_SCANCODE_INSERT: return 0xE052; case SDL_SCANCODE_DELETE: return 0xE053;
    default: return 0;
    }
}

/* ------------------------------------------------------- presentation */

static void compute_dst(int out_w, int out_h, int fw, int fh, SDL_FRect *r)
{
    float w, h;
    switch (f.set.scale) {
    case SR_SCALE_INTEGER: {
        int k = 1;
        while (fw * (k + 1) <= out_w && fh * (k + 1) <= out_h) k++;
        w = (float)(fw * k);
        h = (float)(fh * k);
        break;
    }
    case SR_SCALE_STRETCH:
        w = (float)out_w;
        h = (float)out_h;
        break;
    default: /* every DOS mode filled a 4:3 screen */
        if (out_w * 3 > out_h * 4) { h = (float)out_h; w = h * 4.0f / 3.0f; }
        else { w = (float)out_w; h = w * 3.0f / 4.0f; }
        break;
    }
    r->w = w;
    r->h = h;
    r->x = (float)((out_w - w) / 2);
    r->y = (float)((out_h - h) / 2);
}

/* Draw the current frame into the back buffer (no present). */
static void draw_frame(void)
{
    int fw, fh;
    hw_video_render(f.pixels, &fw, &fh);
    f.frame_w = fw;
    f.frame_h = fh;
    SDL_Rect src = {0, 0, fw, fh};
    SDL_UpdateTexture(f.tex, &src, f.pixels, fw * 4);

    int ow, oh;
    SDL_GetCurrentRenderOutputSize(f.ren, &ow, &oh);
    compute_dst(ow, oh, fw, fh, &f.dst);
    SDL_SetRenderDrawColor(f.ren, 0, 0, 0, 255);
    SDL_RenderClear(f.ren);

    SDL_FRect fsrc = {0, 0, (float)fw, (float)fh};
    if (f.set.filter == SR_FILTER_SHARP) {
        /* Nearest-neighbour to the largest integer multiple that fits,
         * then linear to the final size: crisp pixels without uneven
         * widths. */
        int kx = (int)(f.dst.w / fw), ky = (int)(f.dst.h / fh);
        if (kx < 1) kx = 1;
        if (ky < 1) ky = 1;
        int sw = fw * kx, sh = fh * ky;
        if (!f.sharp || f.sharp_w < sw || f.sharp_h < sh) {
            if (f.sharp) SDL_DestroyTexture(f.sharp);
            f.sharp_w = sw > f.sharp_w ? sw : f.sharp_w;
            f.sharp_h = sh > f.sharp_h ? sh : f.sharp_h;
            f.sharp = SDL_CreateTexture(f.ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET,
                                        f.sharp_w, f.sharp_h);
            SDL_SetTextureScaleMode(f.sharp, SDL_SCALEMODE_LINEAR);
        }
        if (f.sharp) {
            SDL_FRect mid = {0, 0, (float)sw, (float)sh};
            SDL_SetTextureScaleMode(f.tex, SDL_SCALEMODE_NEAREST);
            SDL_SetRenderTarget(f.ren, f.sharp);
            SDL_RenderTexture(f.ren, f.tex, &fsrc, &mid);
            SDL_SetRenderTarget(f.ren, NULL);
            SDL_RenderTexture(f.ren, f.sharp, &mid, &f.dst);
        } else {
            SDL_RenderTexture(f.ren, f.tex, &fsrc, &f.dst);
        }
    } else {
        SDL_SetTextureScaleMode(f.tex, f.set.filter == SR_FILTER_LINEAR ? SDL_SCALEMODE_LINEAR
                                                                         : SDL_SCALEMODE_NEAREST);
        SDL_RenderTexture(f.ren, f.tex, &fsrc, &f.dst);
    }
}

static void host_present(void)
{
    if (!f.ren) return;
    draw_frame();
    SDL_RenderPresent(f.ren);
}

/* ------------------------------------------------------- full screen */

static void apply_fullscreen(void)
{
    const SDL_DisplayMode *mode = NULL;
    if (f.set.fs_w > 0) {
        SDL_DisplayMode m;
        SDL_DisplayID d = SDL_GetDisplayForWindow(f.win);
        if (SDL_GetClosestFullscreenDisplayMode(d, f.set.fs_w, f.set.fs_h, f.set.fs_hz, true, &m)) {
            static SDL_DisplayMode keep;
            keep = m;
            mode = &keep;
        }
    }
    SDL_SetWindowFullscreenMode(f.win, mode);
    SDL_SetWindowFullscreen(f.win, f.set.fullscreen != 0);
}

static void next_resolution(void)
{
    int n = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(f.win), &n);
    if (!modes) return;
    int cur = -1;
    for (int i = 0; i < n; i++)
        if (modes[i]->w == f.set.fs_w && modes[i]->h == f.set.fs_h &&
            (int)(modes[i]->refresh_rate + 0.5f) == (int)(f.set.fs_hz + 0.5f))
            cur = i;
    int next = cur + 1;
    if (next >= n) { f.set.fs_w = f.set.fs_h = 0; f.set.fs_hz = 0; }
    else { f.set.fs_w = modes[next]->w; f.set.fs_h = modes[next]->h; f.set.fs_hz = modes[next]->refresh_rate; }
    SDL_free(modes);
    f.set.fullscreen = 1;
    apply_fullscreen();
}

static void update_title(void)
{
    static const char *scale[] = {"4:3", "integer", "stretch"};
    static const char *filter[] = {"sharp", "nearest", "linear"};
    char t[256], res[64] = "desktop";
    if (f.set.fs_w > 0) SDL_snprintf(res, sizeof res, "%dx%d@%.0fHz", f.set.fs_w, f.set.fs_h, f.set.fs_hz);
    SDL_snprintf(t, sizeof t, "%s  [%s, %s, full screen %s]", f.set.title, scale[f.set.scale],
                 filter[f.set.filter], res);
    SDL_SetWindowTitle(f.win, t);
}

/* ------------------------------------------------------------- events */

static void screenshot(const char *path);

/* The host mouse is captured (relative mode) while the game uses a mouse,
 * capture is enabled, the window has focus and Esc has not freed it. The
 * launcher has no mouse, so its Esc (quit) is never needed to free one. */
static int capture_wanted(void)
{
    return f.set.hw.mouse && f.set.mouse_capture && hw_mouse_in_use() && !f.released &&
           (SDL_GetWindowFlags(f.win) & SDL_WINDOW_INPUT_FOCUS);
}

static void sync_capture(void)
{
    bool want = capture_wanted() != 0;
    if (SDL_GetWindowRelativeMouseMode(f.win) != want) SDL_SetWindowRelativeMouseMode(f.win, want);
}

static int hotkey(const SDL_KeyboardEvent *k)
{
    SDL_Keymod mod = k->mod;
    int alt = (mod & SDL_KMOD_ALT) != 0, ctrl = (mod & SDL_KMOD_CTRL) != 0;
    if (!k->down) return 0;
    if ((alt && k->scancode == SDL_SCANCODE_RETURN) || (!ctrl && k->scancode == SDL_SCANCODE_F11)) {
        if (k->repeat) return 1;
        f.set.fullscreen = !f.set.fullscreen;
        apply_fullscreen();
        return 1;
    }
    if (alt && k->scancode == SDL_SCANCODE_R) { if (!k->repeat) next_resolution(); update_title(); return 1; }
    if (alt && k->scancode == SDL_SCANCODE_S) {
        if (!k->repeat) f.set.scale = (f.set.scale + 1) % SR_SCALE_COUNT;
        update_title();
        return 1;
    }
    if (alt && k->scancode == SDL_SCANCODE_F) {
        if (!k->repeat) f.set.filter = (f.set.filter + 1) % SR_FILTER_COUNT;
        update_title();
        return 1;
    }
    if (ctrl && k->scancode == SDL_SCANCODE_F11) {
        if (!k->repeat) screenshot(NULL);
        return 1;
    }
    if (ctrl && k->scancode == SDL_SCANCODE_F12) {
        if (!k->repeat) {
            f.set.mouse_capture = !SDL_GetWindowRelativeMouseMode(f.win);
            f.released = 0;
            sync_capture();
        }
        return 1;
    }
    return 0;
}

static void open_pad(SDL_JoystickID id)
{
    if (f.pad || f.joy) return;
    if (SDL_IsGamepad(id)) f.pad = SDL_OpenGamepad(id);
    else f.joy = SDL_OpenJoystick(id);
}

static void update_joystick(void)
{
    double x = 0, y = 0;
    int b = 0, present = 0;
    if (f.pad) {
        present = 1;
        x = SDL_GetGamepadAxis(f.pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.0;
        y = SDL_GetGamepadAxis(f.pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.0;
        if (SDL_GetGamepadButton(f.pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) x = -1;
        if (SDL_GetGamepadButton(f.pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) x = 1;
        if (SDL_GetGamepadButton(f.pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) y = -1;
        if (SDL_GetGamepadButton(f.pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) y = 1;
        if (SDL_GetGamepadButton(f.pad, SDL_GAMEPAD_BUTTON_SOUTH)) b |= 1;
        if (SDL_GetGamepadButton(f.pad, SDL_GAMEPAD_BUTTON_EAST)) b |= 2;
    } else if (f.joy) {
        present = 1;
        x = SDL_GetJoystickAxis(f.joy, 0) / 32767.0;
        y = SDL_GetJoystickAxis(f.joy, 1) / 32767.0;
        if (SDL_GetJoystickButton(f.joy, 0)) b |= 1;
        if (SDL_GetJoystickButton(f.joy, 1)) b |= 2;
    }
    hw_input_joystick(present, x, y, b);
}

static void screenshot(const char *path)
{
    draw_frame(); /* the back buffer is undefined after a present */
    SDL_Surface *surf = SDL_RenderReadPixels(f.ren, NULL);
    if (!surf) return;
    char auto_path[1200];
    if (!path) {
        SDL_snprintf(auto_path, sizeof auto_path, "%s/shot%03d.bmp", f.set.hw.save_dir, ++f.shot_count);
        path = auto_path;
    }
    if (!SDL_SaveBMP(surf, path)) SDL_Log("screenshot: %s", SDL_GetError());
    SDL_DestroySurface(surf);
}

static void key_tap(uint16_t xt, int shift)
{
    if (shift) hw_input_key(0x2A, 1);
    hw_input_key(xt, 1);
    hw_input_key(xt, 0);
    if (shift) hw_input_key(0x2A, 0);
}

static void run_script(void)
{
    while (f.script && *f.script && SDL_GetTicks() >= f.script_wait) {
        while (*f.script == ' ') f.script++;
        if (!*f.script) break;
        const char *end = strchr(f.script, ' ');
        size_t n = end ? (size_t)(end - f.script) : strlen(f.script);
        char step[512];
        if (n >= sizeof step) n = sizeof step - 1;
        memcpy(step, f.script, n);
        step[n] = 0;
        f.script += n;
        if (!strncmp(step, "wait:", 5)) f.script_wait = SDL_GetTicks() + (uint64_t)atoi(step + 5);
        else if (!strncmp(step, "key:", 4)) key_tap((uint16_t)strtoul(step + 4, NULL, 16), 0);
        else if (!strncmp(step, "type:", 5))
            for (const char *c = step + 5; *c; c++) {
                int sh;
                uint16_t xt = hw_xt_from_ascii(*c == '_' ? ' ' : *c, &sh);
                if (xt) key_tap(xt, sh);
            }
        else if (!strncmp(step, "shot:", 5)) screenshot(step + 5);
        else if (!strcmp(step, "quit")) hw_exit(0);
    }
}

static void host_pump(void)
{
    SDL_Event e;
    run_script();
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_EVENT_QUIT:
            hw_exit(0);
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            if (hotkey(&e.key)) break;
            /* Esc frees a captured mouse (to resize or leave the window) and
             * still reaches the game, which uses it itself. A click in the
             * window captures the mouse again. */
            if (e.key.down && !e.key.repeat && e.key.scancode == SDL_SCANCODE_ESCAPE &&
                SDL_GetWindowRelativeMouseMode(f.win)) {
                f.released = 1;
                sync_capture();
            }
            uint16_t c = xt_code(e.key.scancode);
            if (c) hw_input_key(c, e.key.down);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && f.released) {
                /* This click only takes the mouse back; the game never sees it. */
                f.released = 0;
                sync_capture();
                f.swallow_up = e.button.button;
                break;
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && f.swallow_up == e.button.button) {
                f.swallow_up = 0;
                break;
            }
            float mx, my;
            SDL_MouseButtonFlags b = SDL_GetMouseState(&mx, &my);
            int buttons = ((b & SDL_BUTTON_LMASK) ? 1 : 0) | ((b & SDL_BUTTON_RMASK) ? 2 : 0) |
                          ((b & SDL_BUTTON_MMASK) ? 4 : 0);
            if (f.swallow_up == SDL_BUTTON_LEFT) buttons &= ~1;
            if (f.swallow_up == SDL_BUTTON_RIGHT) buttons &= ~2;
            if (f.swallow_up == SDL_BUTTON_MIDDLE) buttons &= ~4;
            if (SDL_GetWindowRelativeMouseMode(f.win)) {
                /* Captured: 1 host pixel moves about 1 game pixel (times
                 * mouse_speed), and the motion never stops at a window edge. */
                double dx = 0, dy = 0;
                if (e.type == SDL_EVENT_MOUSE_MOTION && f.frame_w > 0 && f.frame_h > 0) {
                    dx = e.motion.xrel * f.set.mouse_speed / f.frame_w;
                    dy = e.motion.yrel * f.set.mouse_speed / f.frame_h;
                }
                hw_input_mouse_rel(dx, dy, buttons);
                break;
            }
            float px = mx, py = my;
            SDL_RenderCoordinatesFromWindow(f.ren, mx, my, &px, &py);
            double fx = f.dst.w > 0 ? (px - f.dst.x) / f.dst.w : 0;
            double fy = f.dst.h > 0 ? (py - f.dst.y) / f.dst.h : 0;
            hw_input_mouse(fx < 0 ? 0 : fx > 1 ? 1 : fx, fy < 0 ? 0 : fy > 1 ? 1 : fy, buttons);
            break;
        }
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            f.released = 0;
            sync_capture();
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            sync_capture();
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_JOYSTICK_ADDED:
            open_pad(e.jdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
        case SDL_EVENT_JOYSTICK_REMOVED:
            if (f.pad && SDL_GetGamepadID(f.pad) == e.jdevice.which) { SDL_CloseGamepad(f.pad); f.pad = NULL; }
            if (f.joy && SDL_GetJoystickID(f.joy) == e.jdevice.which) { SDL_CloseJoystick(f.joy); f.joy = NULL; }
            break;
        case SDL_EVENT_WINDOW_RESIZED:
            if (!f.set.fullscreen) {
                SDL_GetWindowSize(f.win, &f.set.win_w, &f.set.win_h);
            }
            break;
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN: f.set.fullscreen = 1; break;
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN: f.set.fullscreen = 0; break;
        default: break;
        }
    }
    sync_capture(); /* the game may have just reset its mouse driver */
    update_joystick();
}

/* --------------------------------------------------------- host glue */

static uint64_t host_time_us(void) { return SDL_GetTicksNS() / 1000; }
static void host_sleep_us(uint32_t us) { SDL_DelayPrecise((Uint64)us * 1000); }

static void host_audio_push(const int16_t *stereo, int frames)
{
    if (f.audio) SDL_PutAudioStreamData(f.audio, stereo, frames * 4);
}

static int host_audio_queued(void) { return f.audio ? SDL_GetAudioStreamQueued(f.audio) / 4 : 0; }

/* hw_option for the game's setup screen: change a setting, keep it in the
 * ini, report it. */
static int host_option(const char *key, const char *set, char *cur, int cur_len)
{
    static const char *scale[] = {"4:3", "integer", "stretch"};
    if (!SDL_strcasecmp(key, "fullscreen")) {
        if (set) { f.set.fullscreen = set[0] == '1'; apply_fullscreen(); }
        if (cur) SDL_snprintf(cur, (size_t)cur_len, "%d", f.set.fullscreen ? 1 : 0);
    } else if (!SDL_strcasecmp(key, "scale")) {
        if (set && sr_settings_set(&f.set, "scale", set) != 0) return -1;
        if (cur) SDL_snprintf(cur, (size_t)cur_len, "%s", scale[f.set.scale]);
    } else if (!SDL_strcasecmp(key, "mouse")) {
        if (set) f.set.hw.mouse = set[0] == '1';
        if (cur) SDL_snprintf(cur, (size_t)cur_len, "%d", f.set.hw.mouse ? 1 : 0);
    } else if (!SDL_strcasecmp(key, "extra_sound")) {
        static const char *extra[] = {"off", "effects", "all"};
        if (set && sr_settings_set(&f.set, "extra_sound", set) != 0) return -1;
        if (cur) SDL_snprintf(cur, (size_t)cur_len, "%s", extra[f.set.extra_sound]);
    } else {
        return -1;
    }
    if (set) { update_title(); sr_settings_save(&f.set, f.ini_path); }
    return 0;
}

static void shutdown_all(void)
{
    if (f.quitting) return;
    f.quitting = 1;
    sr_settings_save(&f.set, f.ini_path);
    if (f.audio) SDL_DestroyAudioStream(f.audio);
    if (f.pad) SDL_CloseGamepad(f.pad);
    if (f.joy) SDL_CloseJoystick(f.joy);
    if (f.sharp) SDL_DestroyTexture(f.sharp);
    if (f.tex) SDL_DestroyTexture(f.tex);
    if (f.ren) SDL_DestroyRenderer(f.ren);
    if (f.win) SDL_DestroyWindow(f.win);
    if (f.log) fclose(f.log);
    f.log = NULL;
    SDL_Quit();
}

static void host_exit(int code)
{
    shutdown_all();
    exit(code);
}

static void host_log(const char *msg)
{
    SDL_Log("%s", msg);
    if (f.log) {
        fprintf(f.log, "[%8.3f] %s\n", (double)SDL_GetTicks() / 1000.0, msg);
        fflush(f.log);
    }
}

static void host_fatal(const char *msg)
{
    char text[1400];
    SDL_snprintf(text, sizeof text, "%s\n\nDetails: %s/streetrod64.log", msg, f.set.hw.save_dir);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, f.set.title, text, f.win);
}

/* --------------------------------------------------------------- main */

int main(int argc, char **argv)
{
    char *pref = NULL;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--help")) { sr_settings_usage(stdout); return 0; }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    pref = SDL_GetPrefPath("StreetRod64", "StreetRod64");

    sr_settings_defaults(&f.set);
    if (pref) {
        SDL_snprintf(f.ini_path, sizeof f.ini_path, "%sstreetrod64.ini", pref);
        SDL_snprintf(f.set.hw.save_dir, sizeof f.set.hw.save_dir, "%ssaves", pref);
    }
    sr_settings_load(&f.set, f.ini_path);
    /* The game files are next to the exe (--game-dir overrides). The ini is
     * shared by every copy of the exe, so a folder stored there by another
     * copy must not win. */
    const char *base = SDL_GetBasePath();
    if (base) SDL_snprintf(f.set.hw.game_dir, sizeof f.set.hw.game_dir, "%s", base);

    /* Platform options come out of argv; the rest go to the game. */
    char **game_argv = calloc((size_t)argc + 1, sizeof *game_argv);
    int game_argc = 0;
    game_argv[game_argc++] = argv[0];
    for (int i = 1; i < argc; i++) {
        int used = sr_settings_option(&f.set, argc - i, argv + i);
        if (used < 0) {
            sr_settings_usage(stdout);
            return used == -2 ? 0 : 2;
        }
        if (used == 0) game_argv[game_argc++] = argv[i];
        else i += used - 1;
    }
    if (f.set.list_modes) {
        int n = 0;
        SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(SDL_GetPrimaryDisplay(), &n);
        for (int i = 0; i < n; i++) printf("%dx%d@%.0f\n", modes[i]->w, modes[i]->h, modes[i]->refresh_rate);
        SDL_free(modes);
        return 0;
    }

    SDL_WindowFlags wf = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    f.win = SDL_CreateWindow(f.set.title, f.set.win_w, f.set.win_h, wf);
    if (!f.win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
    f.ren = SDL_CreateRenderer(f.win, NULL);
    if (!f.ren) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return 1; }
    SDL_SetRenderVSync(f.ren, f.set.vsync ? 1 : 0);
    f.tex = SDL_CreateTexture(f.ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, HW_FRAME_MAX_W,
                              HW_FRAME_MAX_H);
    apply_fullscreen();
    update_title();
    SDL_HideCursor();
    sync_capture();

    if (f.set.hw.sound != HW_SOUND_NONE) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, f.set.hw.audio_rate};
        f.audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (f.audio) SDL_ResumeAudioStreamDevice(f.audio);
        else SDL_Log("audio: %s", SDL_GetError());
    }

    struct hw_host host = {
        host_time_us, host_sleep_us, host_pump, host_present,
        host_audio_push, host_audio_queued, host_exit, host_log, host_fatal, host_option,
    };
    SDL_CreateDirectory(f.set.hw.save_dir);
    {
        char lp[1200];
        SDL_snprintf(lp, sizeof lp, "%s/streetrod64.log", f.set.hw.save_dir);
        f.log = fopen(lp, "w");
        if (f.log) fprintf(f.log, "%s log\n", f.set.title);
    }
    hw_init(&f.set.hw, &host);
    f.script = SDL_getenv("SR64_TEST_SCRIPT");
    atexit(shutdown_all);

    int rc = game_main(game_argc, game_argv);
    hw_shutdown();
    shutdown_all();
    free(game_argv);
    SDL_free(pref);
    return rc;
}
