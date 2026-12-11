#ifndef SR_FILE_H
#define SR_FILE_H
#include <stddef.h>
#include <stdint.h>
/* Reads a whole file into a malloc'd buffer. Returns NULL on failure. */
uint8_t *sr_read_file(const char *path, size_t *size);
int sr_write_file(const char *path, const uint8_t *data, size_t size);
#endif
