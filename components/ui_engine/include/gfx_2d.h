#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Logical RGB565 colors (stored byte-swapped in SPI framebuffer via GFX_SWAP16) */
#define GFX_COLOR_KEY       0xF81F  /* Pure magenta transparent ColorKey */
#define GFX_COLOR_BLACK     0x0000
#define GFX_COLOR_WHITE     0xFFFF
#define GFX_COLOR_RED       0xF800
#define GFX_COLOR_GREEN     0x07E0
#define GFX_COLOR_BLUE      0x001F
#define GFX_COLOR_YELLOW    0xFFE0
#define GFX_COLOR_CYAN      0x07FF
#define GFX_COLOR_ORANGE    0xFD20
#define GFX_COLOR_DARK_BG   0x10A3  /* Deep slate blue-black */
#define GFX_COLOR_PANEL_BG  0x2124  /* Dark charcoal card */
#define GFX_COLOR_GRAY      0x8410

static inline uint16_t gfx_swap16(uint16_t c)
{
    return (uint16_t)((c << 8) | (c >> 8));
}

void gfx_clear(uint16_t *fb, uint16_t color);
void gfx_put_pixel(uint16_t *fb, int x, int y, uint16_t color);
void gfx_draw_hline(uint16_t *fb, int x, int y, int w, uint16_t color);
void gfx_draw_vline(uint16_t *fb, int x, int y, int h, uint16_t color);
void gfx_fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color);
void gfx_draw_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color);
void gfx_fill_round_rect(uint16_t *fb, int x, int y, int w, int h, int r, uint16_t color);

/* Blit RGB565 sprite (native logical RGB565 array), skipping GFX_COLOR_KEY pixels */
void gfx_blit_colorkey(uint16_t *fb, int dst_x, int dst_y,
                       const uint16_t *sprite, int src_w, int src_h);
void gfx_blit_colorkey_scaled(uint16_t *fb, int dst_x, int dst_y,
                              const uint16_t *sprite, int src_w, int src_h, int scale);

#ifdef __cplusplus
}
#endif
