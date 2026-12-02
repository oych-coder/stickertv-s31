#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PIXEL_FONT_12 = 0,
    PIXEL_FONT_16 = 1,
    PIXEL_FONT_SLOT_COUNT
} pixel_font_slot_t;

/* Built-in 5x7 1-bit ASCII bitmap renderer (ultra-light fallback for HUD numbers) */
void pixel_font_draw_char(uint16_t *fb, int x, int y, char ch, uint16_t color, int scale);
void pixel_font_draw_text(uint16_t *fb, int x, int y, const char *text, uint16_t color, int scale);
void pixel_font_draw_text_clip(uint16_t *fb, int x, int y, int max_w,
                               const char *text, uint16_t color, int scale);

/* Ark Pixel / STVF 1-bit UTF-8 font engine (12px & 16px, PSRAM + Flash fallback) */
esp_err_t pixel_font_init(void);
esp_err_t pixel_font_load_bin(pixel_font_slot_t slot, const char *path);
bool pixel_font_is_from_sd(pixel_font_slot_t slot);
uint32_t pixel_font_glyph_count(pixel_font_slot_t slot);

int pixel_font_measure_utf8(pixel_font_slot_t slot, const char *text);
void pixel_font_draw_utf8(uint16_t *fb, pixel_font_slot_t slot,
                          int x, int y, const char *text, uint16_t color);
void pixel_font_draw_utf8_marquee(uint16_t *fb, pixel_font_slot_t slot,
                                  int x, int y, int max_w,
                                  const char *text, uint16_t color, uint32_t tick_ms);

#ifdef __cplusplus
}
#endif
