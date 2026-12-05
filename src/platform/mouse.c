/* mouse.c - INT 33h mouse driver. The cursor is drawn over the rendered
 * frame (not into video memory), so it never disturbs the game's drawing. */
#include "hw_internal.h"

#include <string.h>

static struct {
    double fx, fy;          /* host position, fraction of the frame */
    int buttons;
    int x, y;               /* driver coordinates */
    int visible;            /* show/hide counter: shown when 0 */
    int minx, maxx, miny, maxy;
    int last_mx, last_my;   /* for mickey counts */
    int presses[3], releases[3];
    int prev_buttons;
} m;

static void space(int *w, int *h) { video_mouse_cursor_space(w, h); }

static void reset(void)
{
    int w, h;
    space(&w, &h);
    m.visible = -1;
    m.minx = 0; m.maxx = w - 1;
    m.miny = 0; m.maxy = h - 1;
    m.x = w / 2; m.y = h / 2;
    memset(m.presses, 0, sizeof m.presses);
    memset(m.releases, 0, sizeof m.releases);
}

void mouse_init(void)
{
    memset(&m, 0, sizeof m);
    reset();
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void hw_input_mouse(double fx, double fy, int buttons)
{
    int w, h;
    space(&w, &h);
    m.fx = fx; m.fy = fy;
    m.x = clampi((int)(fx * w), m.minx, m.maxx);
    m.y = clampi((int)(fy * h), m.miny, m.maxy);
    for (int b = 0; b < 3; b++) {
        int was = (m.prev_buttons >> b) & 1, is = (buttons >> b) & 1;
        if (is && !was) m.presses[b]++;
        if (!is && was) m.releases[b]++;
    }
    m.prev_buttons = m.buttons = buttons;
}

void hw_int33(uint16_t r[4])
{
    hw_poll();
    if (!g_cfg.mouse) { r[0] = 0; return; }
    int b;
    switch (r[0]) {
    case 0x00: case 0x21: reset(); r[0] = 0xFFFF; r[1] = 2; break;
    case 0x01: if (m.visible < 0) m.visible++; break;
    case 0x02: m.visible--; break;
    case 0x03: r[1] = (uint16_t)m.buttons; r[2] = (uint16_t)m.x; r[3] = (uint16_t)m.y; break;
    case 0x04: m.x = clampi(r[2], m.minx, m.maxx); m.y = clampi(r[3], m.miny, m.maxy); break;
    case 0x05: case 0x06: {
        int press = r[0] == 0x05;
        b = r[1] > 2 ? 2 : r[1];
        r[1] = (uint16_t)(press ? m.presses[b] : m.releases[b]);
        if (press) m.presses[b] = 0; else m.releases[b] = 0;
        r[0] = (uint16_t)m.buttons;
        r[2] = (uint16_t)m.x; r[3] = (uint16_t)m.y;
        break;
    }
    case 0x07: m.minx = r[2] < r[3] ? r[2] : r[3]; m.maxx = r[2] < r[3] ? r[3] : r[2]; break;
    case 0x08: m.miny = r[2] < r[3] ? r[2] : r[3]; m.maxy = r[2] < r[3] ? r[3] : r[2]; break;
    case 0x0B: {
        int dx = m.x - m.last_mx, dy = m.y - m.last_my;
        m.last_mx = m.x; m.last_my = m.y;
        r[2] = (uint16_t)(int16_t)(dx * 2);
        r[3] = (uint16_t)(int16_t)(dy * 2);
        break;
    }
    case 0x0F: break; /* mickey ratio: ignored */
    default: hw_log(1, "mouse: INT 33h AX=%04Xh not supported", r[0]);
    }
}

void mouse_draw(uint32_t *px, int w, int h)
{
    static const char *arrow[] = {
        "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X",
        "X....XXXX", "X..X..X", "X.X X..X", "XX  X..X", "X    X..X", "     X..X", "      XX"};
    if (!g_cfg.mouse || m.visible < 0) return;
    int sw, sh;
    space(&sw, &sh);
    int cx = m.x * w / sw, cy = m.y * h / sh;
    /* Arrow size follows the frame so it looks the same in every mode. */
    int sx = w >= 640 ? 2 : 1, sy = h >= 350 ? 2 : 1;
    for (int r = 0; r < 16; r++)
        for (int c = 0; arrow[r][c]; c++) {
            char ch = arrow[r][c];
            if (ch == ' ') continue;
            uint32_t col = ch == 'X' ? 0xFF000000u : 0xFFFFFFFFu;
            for (int yy = 0; yy < sy; yy++)
                for (int xx = 0; xx < sx; xx++) {
                    int x = cx + c * sx + xx, y = cy + r * sy + yy;
                    if (x >= 0 && y >= 0 && x < w && y < h) px[y * w + x] = col;
                }
        }
}
