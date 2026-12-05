/* Minimal PNG writer (8-bit RGB, stored deflate blocks, no zlib needed). */
#ifndef SR_PNG_H
#define SR_PNG_H
#include <stdint.h>
int sr_png_write_rgb(const char *path, unsigned w, unsigned h, const uint8_t *rgb);
#endif
