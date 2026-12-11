/* Microsoft EXEPACK unpacker.
 * The original SR.EXE files are packed with EXEPACK; disassemblers need the
 * unpacked image. */
#ifndef SR_EXEPACK_H
#define SR_EXEPACK_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;   /* complete unpacked MZ file (header + image), malloc'd */
    size_t size;
    unsigned relocs; /* number of relocation entries */
    uint16_t cs, ip, ss, sp;
} sr_exe_unpacked;

/* Returns 0 on success, otherwise a negative error code and *err is set. */
int sr_exepack_unpack(const uint8_t *in, size_t in_size, sr_exe_unpacked *out,
                      const char **err);
void sr_exe_unpacked_free(sr_exe_unpacked *u);

#endif
