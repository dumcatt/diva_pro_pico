/*
 * DIVA Pro buttons, read from the IO board (replaces button.c).
 *
 * button_read() keeps diva_pico's layout: bits 0..3 = B1..B4
 * (Triangle, Square, Cross, Circle). R1/R2/L1 (bits 4..6) are not used,
 * because the DIVA Pro has dedicated buttons for those functions;
 * button_direct() passes them straight into the HID report instead.
 */

#include "button.h"

#include <stdint.h>
#include <stdbool.h>

#include "zios.h"

void button_init()
{
    zios_init();
}

uint8_t button_num()
{
    return 7;
}

void button_update()
{
    zios_update();
}

uint16_t button_read()
{
    /* With live IR analog data the face buttons come from hebtn_ir.c instead
     * (main.c ORs hebtn_read() into the same bits 0..3). */
    if (zios_ir_fresh()) {
        return 0;
    }
    uint32_t raw = zios_raw_buttons();
    uint16_t b = 0;
    if (raw & ZIOS_BIT(ZIOS_TRIANGLE)) b |= 1 << 0;
    if (raw & ZIOS_BIT(ZIOS_SQUARE))   b |= 1 << 1;
    if (raw & ZIOS_BIT(ZIOS_CROSS))    b |= 1 << 2;
    if (raw & ZIOS_BIT(ZIOS_CIRCLE))   b |= 1 << 3;
    return b;
}

/* Dedicated buttons in HORI / PS4 bit positions (they coincide for these). */
uint16_t button_direct(uint8_t *hat)
{
    static const struct { uint8_t raw, bit; } map[] = {
        { ZIOS_L, 4 },     { ZIOS_R, 5 },     { ZIOS_ZL, 6 },   { ZIOS_ZR, 7 },
        { ZIOS_MINUS, 8 }, { ZIOS_PLUS, 9 },  { ZIOS_LS, 10 },  { ZIOS_RS, 11 },
        { ZIOS_HOME, 12 }, { ZIOS_CAPTURE, 13 },
    };
    uint32_t raw = zios_raw_buttons();
    uint16_t out = 0;
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (raw & ZIOS_BIT(map[i].raw)) {
            out |= 1 << map[i].bit;
        }
    }

    bool up = raw & ZIOS_BIT(ZIOS_UP), down = raw & ZIOS_BIT(ZIOS_DOWN);
    bool left = raw & ZIOS_BIT(ZIOS_LEFT), right = raw & ZIOS_BIT(ZIOS_RIGHT);
    if (up) {
        *hat = left ? 7 : right ? 1 : 0;
    } else if (down) {
        *hat = left ? 5 : right ? 3 : 4;
    } else if (left) {
        *hat = 6;
    } else if (right) {
        *hat = 2;
    } else {
        *hat = 8;
    }
    return out;
}

/* Boot combo for UF2 update mode: Plus + Minus held while plugging in. */
bool button_update_combo()
{
    uint32_t raw = zios_raw_buttons();
    uint32_t want = ZIOS_BIT(ZIOS_PLUS) | ZIOS_BIT(ZIOS_MINUS);
    return (raw & want) == want;
}
