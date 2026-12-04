/*
 * DIVA Pro 32-pad slider, read from the slider board (replaces slider.c).
 * Thresholds and debounce come from the existing "sense" and "debounce"
 * settings; see zios.c. The MPR121 "filter" setting has no effect here.
 */

#include "slider.h"

#include <string.h>

#include "zios.h"

static unsigned touch_count[32];
static uint32_t touch_bits;

void slider_init()
{
    /* the slider link is brought up by zios_init() in button_init() */
}

uint16_t slider_zone_num()
{
    return 32;
}

void slider_update()
{
    static uint32_t last;
    touch_bits = zios_slider_mask();
    uint32_t just = touch_bits & ~last;
    last = touch_bits;
    for (int i = 0; i < 32; i++) {
        if (just & (1u << i)) {
            touch_count[i]++;
        }
    }
}

bool slider_touched(unsigned zone)
{
    return (zone < 32) && (touch_bits & (1u << zone));
}

uint32_t slider_touch_bits()
{
    return touch_bits;
}

const uint16_t *slider_raw()
{
    static uint16_t raw[32];
    const uint8_t *v = zios_slider_values();
    for (int i = 0; i < 32; i++) {
        raw[i] = v[i];
    }
    return raw;
}

void slider_update_config()
{
    /* thresholds are read live from diva_cfg */
}

unsigned slider_count(unsigned zone)
{
    return zone < 32 ? touch_count[zone] : 0;
}

void slider_reset_stat()
{
    memset(touch_count, 0, sizeof(touch_count));
}
