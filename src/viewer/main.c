/* srviewer: SDL3 image viewer for Street Rod LIB archives.
 *
 * It is the first piece of the port's platform layer: it shows the game's
 * 320x200 images scaled to the window or to a full-screen display mode.
 *
 *   srviewer LIB1 [LIB2 ...]
 *
 * Keys: Left/Right image, PgUp/PgDn file, F11 or Alt+Enter full screen,
 *       R next full-screen resolution, S scaling mode, Esc quit. */
#define SDL_MAIN_USE_CALLBACKS 0
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/file.h"
#include "data/lib.h"

#define SCREEN_W 320
#define SCREEN_H 200

typedef enum { SCALE_ASPECT_4_3, SCALE_INTEGER, SCALE_STRETCH, SCALE_COUNT } scale_mode;
static const char *scale_names[SCALE_COUNT] = {"4:3", "integer", "stretch"};

typedef struct {
    const char *path;
    uint8_t *data;
    sr_lib lib;
} lib_file;

typedef struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    lib_file *files;
    int nfiles, file, image;
    scale_mode scale;
    SDL_DisplayMode **modes; /* exclusive full-screen modes, NULL-terminated */
    int nmodes, mode;        /* mode == -1: desktop (borderless) full screen */
    uint8_t rgb[SCREEN_W * SCREEN_H * 3];
} viewer;

static void apply_presentation(viewer *v)
{
    switch (v->scale) {
    case SCALE_ASPECT_4_3:
        /* 320x200 shown on a 4:3 screen, as on a CRT: pixels are 1.2x taller. */
        SDL_SetRenderLogicalPresentation(v->ren, SCREEN_W, 240, SDL_LOGICAL_PRESENTATION_LETTERBOX);
        break;
    case SCALE_INTEGER:
        SDL_SetRenderLogicalPresentation(v->ren, SCREEN_W, SCREEN_H,
                                         SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
        break;
    default:
        SDL_SetRenderLogicalPresentation(v->ren, SCREEN_W, SCREEN_H, SDL_LOGICAL_PRESENTATION_STRETCH);
        break;
    }
}

static void update_title(viewer *v)
{
    char title[512];
    const lib_file *f = &v->files[v->file];
    const sr_lib_entry *e = &f->lib.entries[v->image];
    char res[64] = "desktop";
    if (v->mode >= 0 && v->modes)
        SDL_snprintf(res, sizeof res, "%dx%d@%.0fHz", v->modes[v->mode]->w, v->modes[v->mode]->h,
                     v->modes[v->mode]->refresh_rate);
    SDL_snprintf(title, sizeof title, "srviewer - %s [%d/%u] %ux%u - scale %s - fullscreen %s",
                 f->path, v->image, f->lib.count, e->width, e->height, scale_names[v->scale], res);
    SDL_SetWindowTitle(v->win, title);
}

static void load_image(viewer *v)
{
    const lib_file *f = &v->files[v->file];
    const sr_lib_entry *e = &f->lib.entries[v->image];
    memset(v->rgb, 0, sizeof v->rgb);

    uint8_t *raw = malloc(e->unpacked_size);
    uint8_t *idx = malloc((size_t)e->width * e->height);
    const char *err = NULL;
    if (raw && idx && sr_lib_unpack(&f->lib, (unsigned)v->image, raw, &err) == 0) {
        int cga = sr_lib_entry_format(e) == SR_PIX_CGA_PACKED;
        sr_image_to_indexed(e, raw, idx);
        int w = e->width < SCREEN_W ? e->width : SCREEN_W;
        int h = e->height < SCREEN_H ? e->height : SCREEN_H;
        int ox = (SCREEN_W - w) / 2, oy = (SCREEN_H - h) / 2;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint8_t c = idx[y * e->width + x];
                memcpy(&v->rgb[((oy + y) * SCREEN_W + ox + x) * 3],
                       cga ? sr_palette_cga[c & 3] : sr_palette_ega[sr_image_palette_map[c & 15]], 3);
            }
    } else {
        SDL_Log("image %d: %s", v->image, err ? err : "out of memory");
    }
    free(raw);
    free(idx);
    SDL_UpdateTexture(v->tex, NULL, v->rgb, SCREEN_W * 3);
    update_title(v);
}

static void toggle_fullscreen(viewer *v)
{
    bool fs = (SDL_GetWindowFlags(v->win) & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_SetWindowFullscreen(v->win, !fs);
}

static void next_resolution(viewer *v)
{
    /* Cycle: desktop -> each exclusive mode -> desktop. */
    if (v->nmodes == 0) return;
    v->mode = (v->mode + 1 < v->nmodes) ? v->mode + 1 : -1;
    SDL_SetWindowFullscreenMode(v->win, v->mode >= 0 ? v->modes[v->mode] : NULL);
    SDL_SetWindowFullscreen(v->win, true);
    update_title(v);
}

static void render(viewer *v)
{
    SDL_SetRenderDrawColor(v->ren, 0, 0, 0, 255);
    SDL_RenderClear(v->ren);
    SDL_FRect dst = {0, 0, SCREEN_W, v->scale == SCALE_ASPECT_4_3 ? 240.0f : (float)SCREEN_H};
    SDL_RenderTexture(v->ren, v->tex, NULL, &dst);
    SDL_RenderPresent(v->ren);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: srviewer <LIBFILE> [LIBFILE...]\n");
        return 2;
    }
    viewer v;
    memset(&v, 0, sizeof v);
    v.mode = -1;
    v.files = calloc((size_t)argc - 1, sizeof *v.files);
    for (int i = 1; i < argc; i++) {
        lib_file *f = &v.files[v.nfiles];
        size_t n;
        const char *err = NULL;
        f->path = argv[i];
        f->data = sr_read_file(argv[i], &n);
        if (!f->data || sr_lib_open(&f->lib, f->data, n, &err)) {
            fprintf(stderr, "%s: %s\n", argv[i], f->data ? err : "cannot read");
            free(f->data);
            continue;
        }
        v.nfiles++;
    }
    if (v.nfiles == 0) return 1;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (!SDL_CreateWindowAndRenderer("srviewer", 960, 720, SDL_WINDOW_RESIZABLE, &v.win, &v.ren)) {
        fprintf(stderr, "SDL_CreateWindowAndRenderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderVSync(v.ren, 1);
    v.tex = SDL_CreateTexture(v.ren, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, SCREEN_W, SCREEN_H);
    SDL_SetTextureScaleMode(v.tex, SDL_SCALEMODE_NEAREST);
    v.modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(v.win), &v.nmodes);
    apply_presentation(&v);
    load_image(&v);

    bool running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) running = false;
            if (ev.type != SDL_EVENT_KEY_DOWN) continue;
            int count = (int)v.files[v.file].lib.count;
            switch (ev.key.key) {
            case SDLK_ESCAPE: running = false; break;
            case SDLK_RIGHT: v.image = (v.image + 1) % count; load_image(&v); break;
            case SDLK_LEFT: v.image = (v.image + count - 1) % count; load_image(&v); break;
            case SDLK_PAGEDOWN:
                v.file = (v.file + 1) % v.nfiles; v.image = 0; load_image(&v); break;
            case SDLK_PAGEUP:
                v.file = (v.file + v.nfiles - 1) % v.nfiles; v.image = 0; load_image(&v); break;
            case SDLK_F11: toggle_fullscreen(&v); break;
            case SDLK_RETURN:
                if (ev.key.mod & SDL_KMOD_ALT) toggle_fullscreen(&v);
                break;
            case SDLK_R: next_resolution(&v); break;
            case SDLK_S:
                v.scale = (scale_mode)((v.scale + 1) % SCALE_COUNT);
                apply_presentation(&v);
                update_title(&v);
                break;
            default: break;
            }
        }
        render(&v);
    }

    SDL_free(v.modes);
    SDL_DestroyTexture(v.tex);
    SDL_DestroyRenderer(v.ren);
    SDL_DestroyWindow(v.win);
    SDL_Quit();
    for (int i = 0; i < v.nfiles; i++) {
        sr_lib_close(&v.files[i].lib);
        free(v.files[i].data);
    }
    free(v.files);
    return 0;
}
