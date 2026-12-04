/*
 * ZhouSensor DIVA Pro sub-boards (IO/button board + 32-pad slider board).
 * Protocols: see PROTOCOLS.md in the parent project.
 */
#ifndef ZIOS_H
#define ZIOS_H

#include <stdint.h>
#include <stdbool.h>

/* Raw input bits: IO board reply bytes 0..2, then the three local buttons */
enum {
    ZIOS_TRIANGLE = 0, ZIOS_SQUARE = 1, ZIOS_CIRCLE = 2, ZIOS_CROSS = 3,
    ZIOS_L = 4, ZIOS_ZL = 5, ZIOS_LS = 6,
    ZIOS_R = 8, ZIOS_ZR = 9, ZIOS_RS = 10,
    ZIOS_UP = 12, ZIOS_DOWN = 13, ZIOS_LEFT = 14, ZIOS_RIGHT = 15,
    ZIOS_MINUS = 16, ZIOS_PLUS = 17, ZIOS_CAPTURE = 18, ZIOS_HOME = 19,
    ZIOS_LOCAL0 = 20, ZIOS_LOCAL1 = 21, ZIOS_LOCAL2 = 22,
};
#define ZIOS_BIT(n) (1u << (n))

void zios_init();     /* serial ports, port detection, wait for first input */
void zios_update();   /* call every main-loop pass */

uint32_t zios_raw_buttons();          /* ZIOS_* bits */
uint32_t zios_slider_mask();          /* bit p = pad p touched (after reverse) */
const uint8_t *zios_slider_values();  /* 32 raw capacitance values */
uint8_t zios_slider_glow(int pad);    /* 0..255 analog glow level (logical order) */

/* IR analog face buttons (IO board in stock calibration mode) */
void zios_set_analog(bool on);
bool zios_analog_mode();
bool zios_ir_fresh();             /* live IR frame within the last 50 ms */
uint8_t zios_ir_value(int channel);
uint32_t zios_ir_rate();          /* live IR frames per second */

/* Slide directions (-1/0/+1, two fingers) to forward to the Brook PS4 board */
void zios_set_slide(int dir_a, int dir_b);

void zios_cli_init(); /* registers the "zios" CLI command */

#endif
