/*
 * DIVA Pro IR analog face buttons, behind diva_pico's hall-key interface
 * (replaces hebtn.c). Triggering maths is identical to hebtn.c, so the
 * existing "calibrate", "trigger" and "display" commands work unchanged.
 *
 * Readings come from the IO board's live analog frames (reply 10), which it
 * sends while in its IR calibration mode ("zios analog on"). Measured on
 * hardware: about 190-200 at rest, falling to about 20-50 when pressed.
 * If the IR stream is not live, no key is reported and the face buttons
 * fall back to the IO board's own digital thresholds (button_zios.c).
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "hebtn.h"

#include "pico/stdlib.h"
#include "tusb.h"

#include "config.h"
#include "zios.h"

#define KEY_NUM 4
/* key i = button bit i = Triangle, Square, Cross, Circle -> IR channel */
static const uint8_t key_channel[KEY_NUM] = { 3, 2, 0, 1 };

/* IR values span ~170 counts, vs ~1500 for diva_pico's 12-bit hall sensors */
#define MIN_CALI_RANGE 60
#define START_DEAD_ZONE 4

static struct {
    void *cali_up;
    void *cali_down;
    uint8_t *trig_on;
    uint8_t *trig_off;
} setup;

static bool sensor_debug = false;
static uint16_t reading[KEY_NUM];
static bool key_actuated[KEY_NUM];

static inline void pack16(void *dest, int index, uint16_t value)
{
    uint8_t *d = (uint8_t *)dest + index * 2;
    d[0] = value & 0xff;
    d[1] = value >> 8;
}

static inline uint16_t unpack16(void *src, int index)
{
    uint8_t *s = (uint8_t *)src + index * 2;
    return s[0] | (s[1] << 8);
}

static void read_all_sensors()
{
    for (int i = 0; i < KEY_NUM; i++) {
        reading[i] = zios_ir_value(key_channel[i]);
    }
    if (sensor_debug && zios_ir_fresh()) {
        printf("\n");
        for (int i = 0; i < KEY_NUM; i++) {
            printf(" %d:%4d,", i, reading[i]);
        }
    }
}

void hebtn_init(void *cali_up, void *cali_down, uint8_t *trig_on, uint8_t *trig_off)
{
    setup.cali_up = cali_up;
    setup.cali_down = cali_down;
    setup.trig_on = trig_on;
    setup.trig_off = trig_off;

    if (diva_cfg->zios.ir_analog) {
        zios_set_analog(true);
        /* wait briefly for the first live frame so boot combos see the keys */
        uint64_t stop = time_us_64() + 400000;
        while (!zios_ir_fresh() && (time_us_64() < stop)) {
            zios_update();
        }
        read_all_sensors();
    }
}

uint8_t hebtn_keynum()
{
    return KEY_NUM;
}

bool hebtn_any_present()
{
    return zios_ir_fresh();
}

bool hebtn_present(uint8_t chn)
{
    return (chn < KEY_NUM) && zios_ir_fresh();
}

uint32_t hebtn_presence_map()
{
    return zios_ir_fresh() ? (1u << KEY_NUM) - 1 : 0;
}

uint16_t hebtn_range(uint8_t chn)
{
    if (chn >= KEY_NUM) {
        return 0;
    }
    return abs(unpack16(setup.cali_down, chn) - unpack16(setup.cali_up, chn));
}

uint16_t hebtn_travel(uint8_t chn)
{
    if ((chn >= KEY_NUM) || !hebtn_present(chn)) {
        return 0;
    }

    int up = unpack16(setup.cali_up, chn);
    int down = unpack16(setup.cali_down, chn);
    int range = down - up;
    int travel = reading[chn] - up;
    if (range < 0) {
        travel = -travel;
        range = -range;
    }

    if (travel < START_DEAD_ZONE) {
        travel = 0;
    } else if (travel > range) {
        travel = range;
    }
    return travel;
}

static void do_triggering()
{
    for (int i = 0; i < KEY_NUM; i++) {
        if (!hebtn_present(i) || (hebtn_range(i) < MIN_CALI_RANGE)) {
            key_actuated[i] = false;
            continue;
        }

        int travel = hebtn_travel(i);

        int on_trig = setup.trig_on[i] % 36 + 1;
        on_trig = on_trig * hebtn_range(i) / 37;

        int off_trig = (35 - setup.trig_off[i] % 36) + 1;
        off_trig = off_trig * on_trig / 38; // 38 for just a bit more dead zone

        key_actuated[i] = key_actuated[i] ? (travel > off_trig)
                                          : (travel >= on_trig);
    }
}

void hebtn_update()
{
    read_all_sensors();
    do_triggering();
}

bool hebtn_actuated(uint8_t chn)
{
    return (chn < KEY_NUM) && key_actuated[chn];
}

uint32_t hebtn_read()
{
    uint32_t bitmap = 0;
    for (int i = 0; i < KEY_NUM; i++) {
        bitmap |= (key_actuated[i] << i);
    }
    return bitmap;
}

uint16_t hebtn_raw(uint8_t chn)
{
    return (chn < KEY_NUM) ? reading[chn] : 0;
}

uint8_t hebtn_travel_byte(uint8_t chn)
{
    int range = hebtn_range(chn);
    int pos = hebtn_travel(chn);
    return (range != 0) ? pos * 255 / range : 0;
}

uint8_t hebtn_trigger_byte(uint8_t chn)
{
    if (chn >= KEY_NUM) {
        return 0;
    }
    int trig = setup.trig_on[chn] % 36 + 1;
    return trig * 255 / 37;
}

/* Keep USB and both serial links alive during blocking calibration loops. */
static void pump(uint32_t us)
{
    uint64_t stop = time_us_64() + us;
    while (time_us_64() < stop) {
        tud_task();
        zios_update();
    }
}

void hebtn_calibrate()
{
    if (!zios_ir_fresh()) {
        printf("No live IR data. Run 'zios analog on' first.\n");
        return;
    }

    printf("Calibrating key RELEASED... keep hands off the buttons.\n");
    uint32_t sum[KEY_NUM] = {0};
    const int samples = 100;
    for (int s = 0; s < samples; s++) {
        pump(10000);
        read_all_sensors();
        for (int i = 0; i < KEY_NUM; i++) {
            sum[i] += reading[i];
        }
    }
    uint16_t up_val[KEY_NUM];
    for (int i = 0; i < KEY_NUM; i++) {
        up_val[i] = sum[i] / samples;
    }

    printf("Calibrating key PRESSED...\n");
    printf("Press each of the 4 buttons all the way down (10 seconds).\n");

    uint16_t min[KEY_NUM], max[KEY_NUM];
    for (int i = 0; i < KEY_NUM; i++) {
        min[i] = max[i] = up_val[i];
    }
    uint64_t stop = time_us_64() + 10000000;
    while (time_us_64() < stop) {
        pump(2000);
        read_all_sensors();
        for (int i = 0; i < KEY_NUM; i++) {
            if (reading[i] < min[i]) {
                min[i] = reading[i];
            }
            if (reading[i] > max[i]) {
                max[i] = reading[i];
            }
        }
    }

    uint16_t down_val[KEY_NUM];
    bool success = true;
    for (int i = 0; i < KEY_NUM; i++) {
        int trim = (max[i] - min[i]) / 50; // 2% dead zone at two sides
        max[i] -= trim;
        min[i] += trim;

        bool max_is_down = abs(max[i] - up_val[i]) > abs(min[i] - up_val[i]);
        down_val[i] = max_is_down ? max[i] : min[i];
        up_val[i] = max_is_down ? min[i] : max[i];
        if (abs(down_val[i] - up_val[i]) < MIN_CALI_RANGE) {
            printf("Key %d calibration failed. [%4d->%4d].\n", i + 1, up_val[i], down_val[i]);
            success = false;
        }
    }

    printf("Calibration %s.\n", success ? "succeeded" : "failed");
    if (!success) {
        return;
    }

    for (int i = 0; i < KEY_NUM; i++) {
        pack16(setup.cali_up, i, up_val[i]);
        pack16(setup.cali_down, i, down_val[i]);
        printf("Key %d: %4d -> %4d.\n", i + 1, up_val[i], down_val[i]);
    }
    config_changed();
}

void hebtn_debug(bool on)
{
    sensor_debug = on;
}
