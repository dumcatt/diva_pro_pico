/*
 * Controller Main
 * WHowe <github.com/whowechina>
 */

#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

#include "pico/stdio.h"
#include "pico/stdlib.h"
#include "bsp/board.h"
#include "pico/multicore.h"
#include "pico/bootrom.h"

#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/clocks.h"
#include "hardware/structs/ioqspi.h"
#include "hardware/structs/sio.h"

#include "tusb.h"
#include "usb_descriptors.h"

#include "board_defs.h"

#include "savedata.h"
#include "config.h"
#include "cli.h"
#include "commands.h"
#include "hid.h"

#include "slider.h"
#include "rgb.h"
#include "button.h"
#include "hebtn.h"
#include "lzfx.h"
#include "ps4key.h"
#include "gesture.h"
#ifdef BOARD_DIVA_PRO
#include "zios.h"
#endif

#define LOG_SAVE_DELAY_SEC 600

static uint16_t unified_button_read()
{
    return button_read() | hebtn_read();
}

static uint32_t touch_mask_raw(void)
{
    uint32_t mask = 0;
    int zone_num = slider_zone_num();

    for (int i = 0; i < zone_num; i++) {
        if (slider_touched(i)) {
            mask |= (1u << i);
        }
    }

    return mask;
}

static void run_lights()
{
    struct {
        int led;
        uint32_t color;
    } button_colors[7] = {
        {0, rgb32(0, 0xff, 0, false)},
        {1, rgb32(0xe0, 0x10, 0xe0, false)},
        {2, rgb32(0, 0, 0xff, false)},
        {3, rgb32(0xff, 0, 0, false)},
        {-1, 0},
        {-1, 0},
        {4, rgb32(0xf0, 0xf0, 0x00, false)},
    };

    uint64_t now = time_us_64();

    uint16_t buttons = unified_button_read();
    for (int i = 0; i < count_of(button_colors); i++) {
        if (button_colors[i].led < 0) {
            continue;
        }
        bool pressed = buttons & (1 << i);
        uint32_t shifted_color = ((now >> 17) % 3) ? 0x7f7f00 : 0x1f1f00;
        uint32_t off_color = hid_shift_activated() ? shifted_color : 0x505050;
        uint32_t color = pressed ? button_colors[i].color : off_color;
#ifdef BOARD_DIVA_PRO
        /* IR analog keys: fade from the idle colour toward the pressed colour
         * as the key travels toward its trigger point, with an ease-out curve
         * so the change is visible from the first millimetre; full colour
         * exactly when the press registers. */
        if (diva_cfg->zios.button_fade && (i < 4) && hebtn_present(i) && !pressed) {
            uint32_t travel = hebtn_travel_byte(i);
            uint32_t trig = hebtn_trigger_byte(i);
            uint32_t p = trig ? travel * 255 / trig : 255; /* 0..255 progress to trigger */
            if (p > 255) {
                p = 255;
            }
            uint32_t inv = 255 - p;
            uint32_t t = 255 - inv * inv / 255; /* ease-out: 1 - (1 - p)^2 */
            uint32_t on = button_colors[i].color;
            color = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                uint32_t a = (off_color >> sh) & 0xff;
                uint32_t b = (on >> sh) & 0xff;
                color |= ((a + ((int)b - (int)a) * (int)t / 255) & 0xff) << sh;
            }
        }
#endif
        rgb_button_color(button_colors[i].led, color);
    }

    static int rainbow_level = 0;

    int zone_num = slider_zone_num();
    uint32_t phase = ((now >> 10) / zone_num) & 0xff;
    uint32_t touch_bits = slider_touch_bits();

    if ((touch_bits) && (rainbow_level > 80)) {
        rainbow_level -= (rainbow_level > 168) ? 2 : 1;
    }
    if ((!touch_bits) && (rainbow_level < 256)) {
        rainbow_level += (rainbow_level < 168) ? 2 : 1;
    }

#ifdef BOARD_DIVA_PRO
    /* The glow only runs while the slider is being touched; it fades in fast
     * (~40 ms) and out a little slower (~150 ms) so sliding stays smooth and
     * idle pads never shimmer from sensor noise. Runs once per ms. */
    static int glow_gate = 0;
    if (touch_bits) {
        glow_gate = (glow_gate + 7 > 255) ? 255 : glow_gate + 7;
    } else if (glow_gate > 0) {
        glow_gate = (glow_gate - 2 < 0) ? 0 : glow_gate - 2;
    }
#endif

    for (int i = 0; i < zone_num; i++) {
        uint32_t color = rgb32_from_hsv(i * 256 / zone_num + phase, 255, rainbow_level / 2);
#ifdef BOARD_DIVA_PRO
        /* Analog glow: blend the dim rainbow toward white with the pad's live
         * reading (ease-out, so light touches already show clearly). */
        /* Per-pad smoothing, run every 1 ms. Rises follow quickly, falls ease
         * out more slowly; smoothing level n gives a fall time constant of
         * n * 12 ms and a rise of a third of that. Tiny levels (sensor noise
         * around a resting pad) count as zero. */
        static int32_t smooth[32]; /* glow level x256 */
        int32_t target = zios_slider_glow(i);
        if (target < 10) {
            target = 0;
        }
        target <<= 8;
        int n = diva_cfg->zios.glow_smooth;
        if (n == 0) {
            smooth[i] = target;
        } else {
            int32_t tau = (target > smooth[i]) ? (n * 4) : (n * 12);
            smooth[i] += (target - smooth[i]) / tau;
        }
        if (diva_cfg->zios.slider_glow && (touch_bits & (1u << i))) {
            /* past the touch threshold: the pad registers, so it's solid white */
            rgb_slider_color(i, 0xffffff);
            continue;
        }
        if (diva_cfg->zios.slider_glow && (glow_gate > 0)) {
            uint32_t inv = 255 - (uint32_t)(smooth[i] >> 8);
            uint32_t t = (255 - inv * inv / 255) * glow_gate / 255;
            uint32_t mixed = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                uint32_t a = (color >> sh) & 0xff;
                mixed |= ((a + (255 - a) * t / 255) & 0xff) << sh;
            }
            rgb_slider_color(i, mixed);
            continue;
        }
#endif
        rgb_slider_color(i, touch_bits & (1 << i) ? 0xffffff: color);
    }
}

static void light_update()
{
    run_lights();
    rgb_update();
}

static void core1_init()
{
    flash_safe_execute_core_init();
}

static void core1_loop()
{
    core1_init();
    while (1) {
        ps4key_job_loop();
        sleep_us(1000);
    }
}

static void core0_loop()
{
    uint64_t next_frame = time_us_64();

    while(1) {
        tud_task();

        cli_run();
    
        if (time_us_64() > LOG_SAVE_DELAY_SEC * 1000000ULL) {
            savedata_save_log();
        }

        savedata_loop();
        cli_fps_count(0);

        button_update();
        slider_update();
        hebtn_update();

#ifdef BOARD_DIVA_PRO
        /* Slide detection runs every frame in every mode: the Brook PS4 board
         * gets slides as button presses through the IO board (see zios.c) */
        uint32_t touch = touch_mask_raw();
        uint8_t ga, gb;
        gesture_process(touch, &ga, &gb);
        int da, db;
        gesture_last_dirs(&da, &db);
        zios_set_slide(da, db);
        hid_update(unified_button_read(), touch);
#else
        hid_update(unified_button_read(), touch_mask_raw());
#endif

        light_update();
   
        next_frame += 1000;
        sleep_until(next_frame);
    }
}

void tud_mount_cb(void)
{
    savedata_logf("usb mount");
}

void tud_umount_cb(void)
{
    savedata_logf("usb unmount");
}

void tud_suspend_cb(bool remote_wakeup_en)
{
    (void)remote_wakeup_en;
    savedata_logf("usb suspend");
}

void tud_resume_cb(void)
{
    savedata_logf("usb resume");
}

/* if certain key pressed when booting, enter update mode */
static void update_check()
{
    button_update();
#ifdef BOARD_DIVA_PRO
    if (button_update_combo()) {
#else
    uint16_t buttons = button_read();
    if (((buttons >> 4) & 0x03) == 0x03) {
#endif
        sleep_ms(100);
        reset_usb_boot(0, 2);
        return;
    }
}

static void keymap_check()
{
    button_update();
    hebtn_update();

    uint16_t buttons = unified_button_read();
    if (buttons == 0x01) {
        diva_cfg->hid.joy_map = 0;
    } else if (buttons == 0x02) {
        diva_cfg->hid.joy_map = 1;
    } else if (buttons == 0x04) {
        diva_cfg->hid.joy_map = 2;
    } else if (buttons == 0x08) {
        diva_cfg->hid.joy_map = 3;
        diva_cfg->hid.ps4_arcade = false;
    } else if (buttons == (0x08 | 0x04)) {
        diva_cfg->hid.joy_map = 3;
        diva_cfg->hid.ps4_arcade = true;

    } else {
        return;
    }

    hid_apply_mode();
    config_changed();
}

void init()
{
    sleep_ms(50);
    set_sys_clock_khz(180000, true);

    button_init();
    update_check();

    config_init();
    savedata_init(0xca44cafe);

    slider_init();
    rgb_init();
    rgb_set_half_mode(slider_zone_num() <= 16);

    hebtn_init(diva_cfg->hall.cali_up, diva_cfg->hall.cali_down,
               diva_cfg->hall.trig_on, diva_cfg->hall.trig_off);

    keymap_check();

    gesture_init(slider_zone_num());

    board_init();
    tusb_init();
    stdio_init_all();

    ps4key_init();

#ifdef BOARD_DIVA_PRO
    cli_init("diva_pro>", "\n   << Diva Pico firmware on a ZhouSensor DIVA Pro >>\n"
                          " based on https://github.com/whowechina/diva_pico\n\n");
#else
    cli_init("diva_pico>", "\n   << Diva Pico Controller >>\n"
                            " https://github.com/whowechina\n\n");
#endif

    commands_init();
#ifdef BOARD_DIVA_PRO
    zios_cli_init();
#endif
}

int main(void)
{
    init();
    multicore_launch_core1(core1_loop);
    core0_loop();
    return 0;
}

// Invoked when received GET_REPORT control request
// Application must fill buffer report's content and return its length.
// Return zero will cause the stack to STALL request
uint16_t tud_hid_get_report_cb(uint8_t itf, uint8_t report_id,
                               hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen)
{
    return hid_get_report(report_id, report_type, buffer, reqlen);
}

// Invoked when received SET_REPORT control request or
// received data on OUT endpoint ( Report ID = 0, Type = 0 )
void tud_hid_set_report_cb(uint8_t itf, uint8_t report_id,
                           hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize)
{
    if (diva_runtime.hid_ps4) {
        ps4key_set_report(report_id, report_type, buffer, bufsize);
        return;
    }

    if (report_type == HID_REPORT_TYPE_OUTPUT) {
        uint8_t obuf[48];
        memcpy(obuf, buffer, bufsize);
        if (report_id == REPORT_ID_LED_SLIDER_1) {
            rgb_set_hid_slider(0, 16, obuf, true);
        } else if (report_id == REPORT_ID_LED_SLIDER_2) {
            rgb_set_hid_slider(16, 16, obuf, true);
        } else if (report_id == REPORT_ID_LED_BUTTON) {
            rgb_set_hid_button(obuf);
        }
    } else if (report_type == HID_REPORT_TYPE_FEATURE) {
        if (report_id == REPORT_ID_LED_COMPRESSED) {
            uint8_t fbuf[64];
            memcpy(fbuf, buffer, bufsize);
            uint8_t decomp[100];
            unsigned int olen = sizeof(decomp);
            if (lzfx_decompress(fbuf + 1, fbuf[0], decomp, &olen) != 0) {
                return;
            }
            if (olen < 96) {
                return;
            }
            rgb_set_hid_slider(0, 32, decomp, false);
        }
    }
}
