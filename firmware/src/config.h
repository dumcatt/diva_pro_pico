/*
 * Controller Config
 * WHowe <github.com/whowechina>
 */

#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <stdbool.h>

typedef struct __attribute__((packed)) {
    struct {
        struct {
            uint8_t slider;
            uint8_t button;
        } level;
        uint8_t reserved[2];
    } light;
    struct {
        uint8_t filter;
        int8_t global;
        uint8_t debounce_touch;
        uint8_t debounce_release;        
        int8_t keys[32];
    } sense;
    struct {
        uint8_t joy_map : 4;
        uint8_t ps4_arcade : 1;
        uint8_t empty_bits : 3;
        uint8_t reserved[3];
    } hid;
    struct {
        uint16_t cali_up[4];
        uint16_t cali_down[4];
        uint8_t trig_on[4];
        uint8_t trig_off[4];
    } hall;
    struct {
        uint8_t slider_reverse; /* DIVA Pro: flip pad order */
        uint8_t settle_ms;      /* DIVA Pro: slider BB -> read-out delay (stock 12) */
        uint8_t ir_analog;      /* DIVA Pro: 1 = face buttons from IR analog values */
        uint8_t version;        /* DIVA Pro settings migration marker */
        uint8_t slider_glow;    /* DIVA Pro: 1 = slider LEDs brighten with pad reading */
        uint8_t glow_full;      /* DIVA Pro: reading for full glow, 0 = auto per pad */
        uint8_t glow_smooth;    /* DIVA Pro: glow smoothing 0 (off) .. 9 (heaviest) */
        uint8_t button_fade;    /* DIVA Pro: 1 = face-button LEDs fade with IR press depth */
        /* Appended in v5. diva_cfg is the only savedata module, so growing
         * the struct at the end keeps older saved settings intact. */
        uint8_t brook_slide;    /* DIVA Pro: 1 = slides sent to the Brook board as presses */
        uint8_t slide_swap;     /* DIVA Pro: 1 = swap left/right slide directions */
        uint8_t spare[6];
    } zios;
} diva_cfg_t;

typedef struct {
    bool diva_plus;
    bool hid_ps4;
    struct {
        bool sensor;
        bool slide_cluster;
    } debug;
} diva_runtime_t;

extern diva_cfg_t *diva_cfg;
extern diva_runtime_t diva_runtime;

void config_init();
void config_changed(); // Notify the config has changed
void config_factory_reset(); // Reset the config to factory default

#endif
