/* Shared state between the device models. Not for game code. */
#ifndef SR_PLATFORM_HW_INTERNAL_H
#define SR_PLATFORM_HW_INTERNAL_H

#include "hw_host.h"

/* hw.c */
extern struct hw_config g_cfg;
extern struct hw_host g_host;
uint64_t hw_now_us(void); /* virtual time */
void hw_call_vector(uint8_t vector);

/* video.c */
void video_init(void);
void video_out8(uint16_t port, uint8_t v);
uint8_t video_in8(uint16_t port);
int video_handles_port(uint16_t port);
double video_frame_hz(void);
void video_set_mode(uint8_t mode);
uint8_t video_get_mode(void);
void video_set_cursor(uint8_t row, uint8_t col);
void video_get_cursor(uint8_t *row, uint8_t *col);
void video_tty_putc(uint8_t c);
void video_cga_palette(uint8_t bh, uint8_t bl);
void video_int10_palette(union hw_regs *r, uint8_t *es_di_buf);
void video_mouse_cursor_space(int *w, int *h); /* INT 33h coordinate space */

/* timer.c */
void timer_init(void);
void timer_out8(uint16_t port, uint8_t v);
uint8_t timer_in8(uint16_t port);
void timer_deliver(uint64_t now);
void bios_int8(void);
uint16_t timer_pit2_divisor(void);
uint32_t bios_ticks_get(void);

/* keyboard.c */
void kbd_init(void);
void kbd_deliver(void);
uint8_t kbd_port60(void);
uint8_t kbd_port61(void);
void kbd_out61(uint8_t v);
uint8_t kbd_port61_raw(void);
void bios_int9(void);

/* sound.c */
void sound_init(void);
void sound_shutdown(void);
void sound_speaker_changed(void);          /* port 61h or PIT channel 2 */
void sound_adlib_out(uint16_t port, uint8_t v);
uint8_t sound_adlib_in(uint16_t port);
void sound_update(uint64_t now);

/* pcm.c */
void pcm_init(void);
void pcm_render(double t_us, double dt_us, double *l, double *r); /* one output sample */

/* joystick.c */
void joy_out(void);
uint8_t joy_in(void);

/* mouse.c */
void mouse_init(void);
void mouse_draw(uint32_t *pixels, int w, int h);

/* files.c */
void files_init(void);

#endif
