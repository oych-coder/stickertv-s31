#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_psram.h"
#include "esp_timer.h"

#include "bsp_input.h"
#include "bsp_power.h"
#include "bsp_sdcard.h"
#include "disp_drv.h"
#include "pixel_font.h"
#include "scene_mgr.h"
#include "sticker_core.h"
#include "stv_paths.h"
#include "lan_portal.h"
#include "app_scenes.h"

static const char *TAG = "sim_main";

void sim_disp_copy_argb8888(uint32_t *dst_argb);
void sim_bsp_set_input(bsp_key_id_t adkey, bsp_joy_dir_t joy_dir, bool wake, bool joy_sel);
void sim_bsp_cycle_battery(void);

#define WIN_SCALE   4
#define BEZEL_PAD   24
#define WIN_W       (DISP_W * WIN_SCALE + BEZEL_PAD * 2)
#define WIN_H       (DISP_H * WIN_SCALE + BEZEL_PAD * 2)

static void save_bmp_file(const char *path, const uint32_t *argb, int w, int h)
{
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(
        (void *)argb, w, h, 32, w * 4, SDL_PIXELFORMAT_ARGB8888);
    if (surf == NULL) {
        ESP_LOGE(TAG, "SDL_CreateRGBSurfaceWithFormatFrom failed: %s", SDL_GetError());
        return;
    }
    if (SDL_SaveBMP(surf, path) == 0) {
        ESP_LOGI(TAG, "Saved screenshot -> %s", path);
    } else {
        ESP_LOGE(TAG, "SDL_SaveBMP failed: %s", SDL_GetError());
    }
    SDL_FreeSurface(surf);
}

static void poll_keyboard_to_bsp(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    bool shift = (SDL_GetModState() & KMOD_SHIFT) != 0;

    bsp_key_id_t adkey = BSP_KEY_NONE;
    bsp_joy_dir_t joy_dir = BSP_JOY_CENTER;

    bool up    = k[SDL_SCANCODE_W] || k[SDL_SCANCODE_UP];
    bool down  = k[SDL_SCANCODE_S] || k[SDL_SCANCODE_DOWN];
    bool left  = k[SDL_SCANCODE_A] || k[SDL_SCANCODE_LEFT];
    bool right = k[SDL_SCANCODE_D] || k[SDL_SCANCODE_RIGHT];

    if (shift) {
        if (left)       joy_dir = BSP_JOY_LEFT;
        else if (right) joy_dir = BSP_JOY_RIGHT;
        else if (up)    joy_dir = BSP_JOY_UP;
        else if (down)  joy_dir = BSP_JOY_DOWN;
    } else {
        if (up)                             adkey = BSP_KEY_AD1_UP;
        else if (down)                      adkey = BSP_KEY_AD2_DOWN;
        else if (left)                      adkey = BSP_KEY_AD3_LEFT;
        else if (right)                     adkey = BSP_KEY_AD4_RIGHT;
        else if (k[SDL_SCANCODE_M])         adkey = BSP_KEY_AD5_MENU;
        else if (k[SDL_SCANCODE_ESCAPE] ||
                 k[SDL_SCANCODE_BACKSPACE]) adkey = BSP_KEY_AD6_BACK;
    }

    bool wake = k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_SPACE];
    bool joy_sel = k[SDL_SCANCODE_J];
    sim_bsp_set_input(adkey, joy_dir, wake, joy_sel);
}

int main(int argc, char **argv)
{
    int headless_frames = 0;
    const char *dump_bmp = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--headless-frames") == 0 && i + 1 < argc) {
            headless_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--dump-bmp") == 0 && i + 1 < argc) {
            dump_bmp = argv[++i];
        }
    }

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "StickerTV-S31 PC SDL2 Simulator");
    ESP_LOGI(TAG, "Virtual SD path: %s", BSP_SDCARD_MOUNT_POINT);
    ESP_LOGI(TAG, "========================================");

    ESP_ERROR_CHECK(sticker_core_init());
    ESP_ERROR_CHECK(bsp_input_init());
    ESP_ERROR_CHECK(bsp_power_init());
    (void)bsp_sdcard_mount();
    ESP_ERROR_CHECK(lan_portal_init());

    ESP_ERROR_CHECK(pixel_font_init());
    if (bsp_sdcard_is_mounted()) {
        (void)pixel_font_load_bin(PIXEL_FONT_12, STV_PATH_FONT_12);
        (void)pixel_font_load_bin(PIXEL_FONT_16, STV_PATH_FONT_16);
    }
    ESP_ERROR_CHECK(sticker_core_load_assets());

    ESP_ERROR_CHECK(disp_drv_init());
    ESP_ERROR_CHECK(scene_mgr_init());
    ESP_ERROR_CHECK(scene_mgr_push(app_home_clock_get_scene()));

    if (SDL_Init(headless_frames > 0 ? 0 : SDL_INIT_VIDEO) != 0) {
        ESP_LOGE(TAG, "SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    SDL_Window *win = NULL;
    SDL_Renderer *ren = NULL;
    SDL_Texture *tex = NULL;

    if (headless_frames <= 0) {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        win = SDL_CreateWindow("StickerTV-S31 PC Simulator (128x160 @ 4x)",
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               WIN_W, WIN_H, SDL_WINDOW_SHOWN);
        if (win == NULL) {
            ESP_LOGE(TAG, "SDL_CreateWindow failed: %s", SDL_GetError());
            SDL_Quit();
            return 1;
        }
        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (ren == NULL) {
            ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        }
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STREAMING, DISP_W, DISP_H);
    }

    uint32_t argb_fb[DISP_W * DISP_H];
    memset(argb_fb, 0, sizeof(argb_fb));

    bsp_key_id_t last_adkey = BSP_KEY_NONE;
    bool last_wake = false;
    bool wake_long_fired = false;
    int64_t wake_down_us = 0;
    bool last_sel = false;
    bsp_joy_dir_t last_dir = BSP_JOY_CENTER;

    int64_t last_frame_us = esp_timer_get_time();
    bool running = true;
    int frame_idx = 0;
    int screenshot_idx = 0;

    while (running) {
        if (headless_frames <= 0) {
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_QUIT) {
                    running = false;
                } else if (ev.type == SDL_KEYDOWN && ev.key.repeat == 0) {
                    SDL_Scancode sc = ev.key.keysym.scancode;
                    if (sc == SDL_SCANCODE_F5) {
                        if (bsp_sdcard_is_mounted()) bsp_sdcard_unmount();
                        else (void)bsp_sdcard_mount();
                        (void)sticker_core_load_assets();
                        sticker_core_post_event(STV_EVT_SD_STATE, bsp_sdcard_is_mounted() ? 1 : 0, 0);
                    } else if (sc == SDL_SCANCODE_B) {
                        sim_bsp_cycle_battery();
                    } else if (sc == SDL_SCANCODE_F12) {
                        char shot[64];
                        snprintf(shot, sizeof(shot), "screenshot_%03d.bmp", ++screenshot_idx);
                        save_bmp_file(shot, argb_fb, DISP_W, DISP_H);
                    }
                }
            }
            poll_keyboard_to_bsp();
        }

        int64_t frame_start_us = esp_timer_get_time();
        uint32_t dt_ms = (headless_frames > 0) ? 16U : (uint32_t)((frame_start_us - last_frame_us) / 1000);
        if (dt_ms == 0) dt_ms = 1;
        last_frame_us = frame_start_us;

        bsp_input_state_t inp = {0};
        bsp_input_sample(&inp);

        if (inp.adkey_id != last_adkey) {
            if (inp.adkey_id != BSP_KEY_NONE) {
                sticker_core_post_event(STV_EVT_KEY_DOWN, inp.adkey_id, inp.adkey_mv);
            } else {
                sticker_core_post_event(STV_EVT_KEY_UP, last_adkey, inp.adkey_mv);
            }
            last_adkey = inp.adkey_id;
        }

        if (inp.wake_pressed && !last_wake) {
            wake_down_us = frame_start_us;
            wake_long_fired = false;
        } else if (inp.wake_pressed && !wake_long_fired &&
                   (frame_start_us - wake_down_us) >= 1200000LL) {
            wake_long_fired = true;
            sticker_core_post_event(STV_EVT_KEY_LONG, BSP_KEY_WAKE_OK, 0);
        } else if (!inp.wake_pressed && last_wake && !wake_long_fired) {
            sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_WAKE_OK, 0);
        }
        last_wake = inp.wake_pressed;

        if (inp.joy_sel_pressed != last_sel) {
            last_sel = inp.joy_sel_pressed;
            if (inp.joy_sel_pressed) {
                sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_JOY_SEL, 0);
            }
        }
        if (inp.joy_dir != last_dir) {
            last_dir = inp.joy_dir;
            if (inp.joy_dir != BSP_JOY_CENTER) {
                sticker_core_post_event(STV_EVT_JOY_DIR, inp.joy_dir, 0);
            }
        }

        stv_event_t evt;
        while (sticker_core_poll_event(&evt)) {
            scene_mgr_dispatch_event((int)evt.type, (int)evt.arg0);
        }

        bsp_power_status_t pwr = {0};
        bsp_power_read(&pwr);
        uint32_t psram_mb = (uint32_t)(esp_psram_get_size() / (1024U * 1024U));
        app_scenes_set_telemetry(&inp, pwr.vbat_mv, pwr.bat_pct, bsp_sdcard_is_mounted(), psram_mb);
        app_selftest_update_telemetry(&inp, pwr.vbat_mv, pwr.bat_pct, bsp_sdcard_is_mounted(), psram_mb);

        uint16_t *fb = disp_drv_get_back_buffer();
        int64_t r0 = esp_timer_get_time();
        scene_mgr_tick(dt_ms, fb);
        uint32_t render_us = (uint32_t)(esp_timer_get_time() - r0);
        disp_drv_swap_and_flush(render_us);

        sim_disp_copy_argb8888(argb_fb);

        if (headless_frames > 0) {
            frame_idx++;
            if (frame_idx >= headless_frames) {
                if (dump_bmp != NULL) {
                    save_bmp_file(dump_bmp, argb_fb, DISP_W, DISP_H);
                }
                running = false;
            }
        } else {
            SDL_UpdateTexture(tex, NULL, argb_fb, DISP_W * 4);
            SDL_SetRenderDrawColor(ren, 26, 28, 36, 255);
            SDL_RenderClear(ren);

            /* Outer MiniToo-style bezel */
            SDL_Rect bezel = { BEZEL_PAD - 6, BEZEL_PAD - 6, DISP_W * WIN_SCALE + 12, DISP_H * WIN_SCALE + 12 };
            SDL_SetRenderDrawColor(ren, 64, 70, 86, 255);
            SDL_RenderFillRect(ren, &bezel);

            SDL_Rect dst = { BEZEL_PAD, BEZEL_PAD, DISP_W * WIN_SCALE, DISP_H * WIN_SCALE };
            SDL_RenderCopy(ren, tex, NULL, &dst);
            SDL_RenderPresent(ren);

            int64_t elapsed_ms = (esp_timer_get_time() - frame_start_us) / 1000LL;
            if (elapsed_ms < 16) {
                SDL_Delay((Uint32)(16 - elapsed_ms));
            }
        }
    }

    if (tex) SDL_DestroyTexture(tex);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
