#include "gfx_2d.h"
#include "disp_drv.h"

void gfx_clear(uint16_t *fb, uint16_t color)
{
    uint16_t sw = gfx_swap16(color);
    uint32_t pair = ((uint32_t)sw << 16) | sw;
    uint32_t *p32 = (uint32_t *)fb;
    const int n32 = (DISP_W * DISP_H) / 2;
    for (int i = 0; i < n32; i++) {
        p32[i] = pair;
    }
}

void gfx_put_pixel(uint16_t *fb, int x, int y, uint16_t color)
{
    if ((unsigned)x >= DISP_W || (unsigned)y >= DISP_H) {
        return;
    }
    fb[y * DISP_W + x] = gfx_swap16(color);
}

void gfx_draw_hline(uint16_t *fb, int x, int y, int w, uint16_t color)
{
    if ((unsigned)y >= DISP_H || w <= 0) {
        return;
    }
    int x0 = (x < 0) ? 0 : x;
    int x1 = x + w;
    if (x1 > DISP_W) {
        x1 = DISP_W;
    }
    if (x0 >= x1) {
        return;
    }
    uint16_t sw = gfx_swap16(color);
    uint16_t *row = &fb[y * DISP_W + x0];
    for (int i = 0; i < (x1 - x0); i++) {
        row[i] = sw;
    }
}

void gfx_draw_vline(uint16_t *fb, int x, int y, int h, uint16_t color)
{
    if ((unsigned)x >= DISP_W || h <= 0) {
        return;
    }
    int y0 = (y < 0) ? 0 : y;
    int y1 = y + h;
    if (y1 > DISP_H) {
        y1 = DISP_H;
    }
    uint16_t sw = gfx_swap16(color);
    for (int row = y0; row < y1; row++) {
        fb[row * DISP_W + x] = sw;
    }
}

void gfx_fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    int y0 = (y < 0) ? 0 : y;
    int y1 = y + h;
    if (y1 > DISP_H) {
        y1 = DISP_H;
    }
    for (int row = y0; row < y1; row++) {
        gfx_draw_hline(fb, x, row, w, color);
    }
}

void gfx_draw_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    gfx_draw_hline(fb, x, y, w, color);
    gfx_draw_hline(fb, x, y + h - 1, w, color);
    gfx_draw_vline(fb, x, y, h, color);
    gfx_draw_vline(fb, x + w - 1, y, h, color);
}

void gfx_fill_round_rect(uint16_t *fb, int x, int y, int w, int h, int r, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (r <= 0) {
        gfx_fill_rect(fb, x, y, w, h, color);
        return;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r * 2 > h) {
        r = h / 2;
    }

    gfx_fill_rect(fb, x, y + r, w, h - 2 * r, color);
    for (int dy = 0; dy < r; dy++) {
        int dx = r;
        int ry = r - dy;
        while (dx * dx + ry * ry > r * r && dx > 0) {
            dx--;
        }
        int span = w - 2 * (r - dx);
        gfx_draw_hline(fb, x + (r - dx), y + dy, span, color);
        gfx_draw_hline(fb, x + (r - dx), y + h - 1 - dy, span, color);
    }
}

void gfx_blit_colorkey(uint16_t *fb, int dst_x, int dst_y,
                       const uint16_t *sprite, int src_w, int src_h)
{
    gfx_blit_colorkey_scaled(fb, dst_x, dst_y, sprite, src_w, src_h, 1);
}

void gfx_blit_colorkey_scaled(uint16_t *fb, int dst_x, int dst_y,
                              const uint16_t *sprite, int src_w, int src_h, int scale)
{
    if (sprite == NULL || src_w <= 0 || src_h <= 0 || scale <= 0) {
        return;
    }
    if (scale == 1) {
        int x0 = (dst_x < 0) ? -dst_x : 0;
        int y0 = (dst_y < 0) ? -dst_y : 0;
        int x1 = (dst_x + src_w > DISP_W) ? (DISP_W - dst_x) : src_w;
        int y1 = (dst_y + src_h > DISP_H) ? (DISP_H - dst_y) : src_h;
        for (int sy = y0; sy < y1; sy++) {
            uint16_t *dst_row = &fb[(dst_y + sy) * DISP_W + dst_x];
            const uint16_t *src_row = &sprite[sy * src_w];
            for (int sx = x0; sx < x1; sx++) {
                uint16_t px = src_row[sx];
                if (px != GFX_COLOR_KEY) {
                    dst_row[sx] = gfx_swap16(px);
                }
            }
        }
        return;
    }
    for (int sy = 0; sy < src_h; sy++) {
        for (int sx = 0; sx < src_w; sx++) {
            uint16_t px = sprite[sy * src_w + sx];
            if (px == GFX_COLOR_KEY) {
                continue;
            }
            gfx_fill_rect(fb, dst_x + sx * scale, dst_y + sy * scale, scale, scale, px);
        }
    }
}
