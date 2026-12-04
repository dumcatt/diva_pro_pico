/*
 * Controller Config and Runtime Data
 * WHowe <github.com/whowechina>
 * 
 * Config is a global data structure that stores all the configuration
 * Runtime is something to share between files.
 */

#include "config.h"
#include "savedata.h"

diva_cfg_t *diva_cfg;

static diva_cfg_t default_cfg = {
    .light = {
        .level = { 100, 200 },
    },
    .sense = {
        .filter = 0x10,
        .debounce_touch = 1,
        .debounce_release = 2,
     },
    .hid = {
        .joy_map = 0,
    },
    .hall = {
#ifdef BOARD_DIVA_PRO
        /* IR analog values measured on a DIVA Pro: ~195 at rest, ~35 pressed.
         * trig_on 7 = 8/37 of travel (~160), close to the IO board's own point. */
        .cali_up = { 195, 195, 195, 195 },
        .cali_down = { 35, 35, 35, 35 },
        .trig_on = { 7, 7, 7, 7 },
        .trig_off = { 20, 20, 20, 20 }
#else
        .cali_up = { 3600, 3600, 3600, 3600},
        .cali_down = { 2100, 2100, 2100, 2100},
        .trig_on = { 24, 24, 24, 24 },
        .trig_off = { 20, 20, 20, 20 }
#endif
    },
    .zios = {
        .slider_reverse = 0,
        .settle_ms = 12,
        .ir_analog = 1,
        .version = 5,
        .slider_glow = 1,
        .glow_full = 0,
        .glow_smooth = 4,
        .button_fade = 1,
        .brook_slide = 2, /* 0 off, 1 on, 2 auto (only without a USB host) */
        .slide_swap = 0,
    },
};

diva_runtime_t diva_runtime = {
    .hid_ps4 = false,
};

static void config_loaded()
{
    if (diva_cfg->hid.joy_map > 3) {
        diva_cfg->hid.joy_map = default_cfg.hid.joy_map;
        config_changed();
    }
    if ((diva_cfg->sense.filter & 0x0f) > 3 ||
        ((diva_cfg->sense.filter >> 4) & 0x0f) > 3) {
        diva_cfg->sense.filter = default_cfg.sense.filter;
        config_changed();
    }
    if ((diva_cfg->sense.global > 9) || (diva_cfg->sense.global < -9)) {
        diva_cfg->sense.global = default_cfg.sense.global;
        config_changed();
    }
    for (int i = 0; i < 32; i++) {
        if ((diva_cfg->sense.keys[i] > 9) || (diva_cfg->sense.keys[i] < -9)) {
            diva_cfg->sense.keys[i] = default_cfg.sense.keys[i];
            config_changed();
        }
    }
    if ((diva_cfg->sense.debounce_touch > 7) |
        (diva_cfg->sense.debounce_release > 7)) {
        diva_cfg->sense.debounce_touch = default_cfg.sense.debounce_touch;
        diva_cfg->sense.debounce_release = default_cfg.sense.debounce_release;
        config_changed();
    }
    if ((diva_cfg->zios.settle_ms < 1) || (diva_cfg->zios.settle_ms > 30) ||
        (diva_cfg->zios.slider_reverse > 1) || (diva_cfg->zios.ir_analog > 1)) {
        diva_cfg->zios = default_cfg.zios;
        config_changed();
    }
#ifdef BOARD_DIVA_PRO
    /* v1: IR analog face buttons became the default */
    if (diva_cfg->zios.version < 1) {
        diva_cfg->zios.ir_analog = 1;
        diva_cfg->zios.version = 1;
        config_changed();
    }
    /* v2: analog slider glow added, on by default, auto full-scale */
    if (diva_cfg->zios.version < 2) {
        diva_cfg->zios.slider_glow = 1;
        diva_cfg->zios.glow_full = 0;
        diva_cfg->zios.version = 2;
        config_changed();
    }
    /* v3: glow smoothing added */
    if (diva_cfg->zios.version < 3) {
        diva_cfg->zios.glow_smooth = 4;
        diva_cfg->zios.version = 3;
        config_changed();
    }
    /* v4: button fade became a setting */
    if (diva_cfg->zios.version < 4) {
        diva_cfg->zios.button_fade = 1;
        diva_cfg->zios.version = 4;
        config_changed();
    }
    /* v5: slides forwarded to the Brook PS4 board, as stock does */
    if (diva_cfg->zios.version < 5) {
        diva_cfg->zios.brook_slide = 2;
        diva_cfg->zios.slide_swap = 0;
        for (int i = 0; i < (int)sizeof(diva_cfg->zios.spare); i++) {
            diva_cfg->zios.spare[i] = 0;
        }
        diva_cfg->zios.version = 5;
        config_changed();
    }
    if ((diva_cfg->zios.brook_slide > 2) || (diva_cfg->zios.slide_swap > 1)) {
        diva_cfg->zios.brook_slide = 2;
        diva_cfg->zios.slide_swap = 0;
        config_changed();
    }
    if (diva_cfg->zios.button_fade > 1) {
        diva_cfg->zios.button_fade = 1;
        config_changed();
    }
    if (diva_cfg->zios.glow_smooth > 9) {
        diva_cfg->zios.glow_smooth = 4;
        config_changed();
    }
    if (diva_cfg->zios.slider_glow > 1) {
        diva_cfg->zios.slider_glow = 1;
        config_changed();
    }
    /* Older configs carry diva_pico's 12-bit hall calibration (3600/2100), which
     * against 0..255 IR values would hold every face button down. */
    for (int i = 0; i < 4; i++) {
        if ((diva_cfg->hall.cali_up[i] > 255) || (diva_cfg->hall.cali_down[i] > 255)) {
            diva_cfg->hall = default_cfg.hall;
            config_changed();
            break;
        }
    }
#endif
}

void config_changed()
{
    savedata_request(false);
}

void config_factory_reset()
{
    *diva_cfg = default_cfg;
    savedata_request(true);
}

void config_init()
{
    diva_cfg = (diva_cfg_t *)savedata_alloc(sizeof(*diva_cfg), &default_cfg, config_loaded);
}
