/*
 * ZhouSensor DIVA Pro sub-boards, driven from a Pico.
 *
 * IO board (framed protocol, stock 0x080062F4):
 *   E0 | LEN | CMD | DATA[LEN-2] | SUM,  SUM = (CMD + sum(DATA)) & 0xFF,
 *   CMD/DATA/SUM byte-stuffed: E0 -> D0 DF, D0 -> D0 CF.
 *   00 (info) -> FF (start) -> E1 F0 3F 00 (config) -> 01 o0 o1 o2 polls,
 *   reply 01 carries 5 input bytes. No valid frame for 150 ms -> restart.
 *
 * Slider board (stock 0x08007778): commands are single raw bytes, but
 *   replies use the same E0 framing as the IO board.
 *   -> BB, wait ~12 ms, then -> A0..A3; each reply is the frame
 *   E0 0A <A0+g> <8 capacitance bytes> SUM (confirmed on hardware).
 *   Reply to A0+g lands in slot {0,3,1,2}[g]; pad = slot * 8 + byte.
 */

#include "zios.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "tusb.h"

#include "board_defs.h"
#include "config.h"
#include "links.h"
#include "cli.h"

static int iob_port = -1;
static int sld_port = -1;
static const char *detect_how = "not run";

static inline uint32_t now_ms() { return to_ms_since_boot(get_absolute_time()); }

/* ------------------------------------------------------------------ */
/* IO board                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t buf[80];
    uint8_t len, n, esc, sum, in_frame;
} frame_parser_t;

/* returns true when a complete, valid frame is in p->buf (buf[0] = cmd) */
static bool frame_feed(frame_parser_t *p, uint8_t c)
{
    if (c == 0xE0) {
        p->in_frame = 1;
        p->n = 0;
        p->esc = 0;
        p->sum = 0;
        return false;
    }
    if (!p->in_frame) {
        return false;
    }
    if (c == 0xD0) {
        p->esc = 1;
        return false;
    }
    if (p->esc) {
        c = (c == 0xDF) ? 0xE0 : 0xD0;
        p->esc = 0;
    }
    if (p->n == 0) {
        p->len = c;
        p->n = 1;
        if ((p->len < 2) || (p->len > sizeof(p->buf))) {
            p->in_frame = 0;
        }
        return false;
    }
    if (p->n < p->len) {
        p->buf[p->n - 1] = c;
        p->sum += c;
        p->n++;
        return false;
    }
    p->in_frame = 0;
    return c == p->sum;
}

static void frame_send(int port, uint8_t cmd, const uint8_t *data, uint8_t n)
{
    uint8_t out[2 + 2 * (1 + 32 + 1)];
    unsigned k = 0;
    uint8_t sum = cmd;
    out[k++] = 0xE0;
    out[k++] = n + 2;

    uint8_t bytes[1 + 32 + 1];
    unsigned m = 0;
    bytes[m++] = cmd;
    for (int i = 0; i < n; i++) {
        bytes[m++] = data[i];
        sum += data[i];
    }
    bytes[m++] = sum;
    for (unsigned i = 0; i < m; i++) {
        if (bytes[i] == 0xE0) {
            out[k++] = 0xD0;
            out[k++] = 0xDF;
        } else if (bytes[i] == 0xD0) {
            out[k++] = 0xD0;
            out[k++] = 0xCF;
        } else {
            out[k++] = bytes[i];
        }
    }
    link_write(port, out, k);
}

enum { IOB_INFO, IOB_START, IOB_RUN };

/* IR button -> analog channel (stock table at 0x080090C0) */
static const uint8_t face_channel[4] = { 3, 2, 0, 1 }; /* Triangle, Square, Cross, Circle */
static const char *face_name[4] = { "Triangle", "Square", "Cross", "Circle" };

static struct {
    frame_parser_t parser;
    uint8_t state;
    bool online;
    bool waiting;
    bool pending_cfg;
    uint8_t pending_cmd;     /* FA / F0 queued for the next send slot, 0 = none */
    bool analog_mode;        /* IR analog streaming, entered with FA */
    bool analog_lamp;        /* fallback: also send stock's o1=02, which lights the
                                R3 lamp and makes R3 read as held; only used if FA alone
                                does not start the IR stream */
    uint32_t analog_since;   /* when FA was last queued */
    bool monitor;            /* print input changes and non-poll frames */
    uint32_t last_rx, last_tx;
    uint8_t input[5];
    uint8_t outputs[3];
    uint8_t ana[3][16];      /* replies 10 (live), 11, 12 */
    uint32_t ana_frames[3];
    uint32_t ana_last;       /* time of the last live (10) frame */
    uint32_t rate_t0, rate_count, rate;
    uint32_t last_print;
    uint32_t frames, resets;
} iob;

static void iob_restart()
{
    iob.state = IOB_INFO;
    iob.online = false;
    iob.waiting = false;
    iob.pending_cfg = true;
    iob.pending_cmd = iob.analog_mode ? 0xFA : 0; /* re-enter analog mode after a restart */
    iob.analog_since = now_ms();
    iob.last_rx = now_ms();
}

static void iob_send(uint8_t cmd, const uint8_t *data, uint8_t n)
{
    frame_send(iob_port, cmd, data, n);
    iob.last_tx = now_ms();
    iob.waiting = true;
}

static void iob_frame(const uint8_t *f, uint8_t len)
{
    uint8_t cmd = f[0];
    const uint8_t *d = f + 1;
    uint8_t n = len - 2;

    iob.frames++;
    iob.last_rx = now_ms();
    iob.waiting = false;

    if ((cmd == 0x00) && (iob.state == IOB_INFO)) {
        iob.state = IOB_START;
    } else if (cmd == 0x01) {
        uint8_t old[5];
        memcpy(old, iob.input, 5);
        memcpy(iob.input, d, n > 5 ? 5 : n);
        iob.online = true;
        if (iob.monitor && memcmp(old, iob.input, 5) != 0) {
            printf("[zios %lu] input %02x %02x %02x %02x %02x\n", (unsigned long)now_ms(),
                   iob.input[0], iob.input[1], iob.input[2], iob.input[3], iob.input[4]);
        }
    } else if ((cmd >= 0x10) && (cmd <= 0x12)) {
        int t = cmd - 0x10;
        memcpy(iob.ana[t], d, n > 16 ? 16 : n);
        iob.ana_frames[t]++;
        if (t == 0) {
            uint32_t now = now_ms();
            iob.ana_last = now;
            iob.rate_count++;
            if (now - iob.rate_t0 >= 1000) {
                iob.rate = iob.rate_count * 1000 / (now - iob.rate_t0);
                iob.rate_count = 0;
                iob.rate_t0 = now;
            }
        }
    } else if (iob.monitor) {
        printf("[zios %lu] frame %02x:", (unsigned long)now_ms(), cmd);
        for (int i = 0; i < n; i++) {
            printf(" %02x", d[i]);
        }
        printf("\n");
    }
}

/* Live analog values, at most 10 lines a second so the console keeps up. */
static void iob_monitor_analog()
{
    if (!iob.monitor || !iob.analog_mode || (iob.ana_frames[0] == 0)) {
        return;
    }
    uint32_t now = now_ms();
    if (now - iob.last_print < 100) {
        return;
    }
    iob.last_print = now;
    printf("[zios %lu] IR live:", (unsigned long)now);
    for (int k = 0; k < 4; k++) {
        printf(" %s=%3u", face_name[k], iob.ana[0][face_channel[k]]);
    }
    printf("  | ch0-7:");
    for (int c = 0; c < 8; c++) {
        printf(" %3u", iob.ana[0][c]);
    }
    printf("\n");
}

/* Slides for the Brook PS4 board.
 *
 * The Brook sits on the IO board, and the IO board presses buttons on it for
 * the main board: some poll output bits make the IO board hold a button, on
 * the Brook and in its own reply alike (o1 bit 1 -> R3 and o1 bit 2 -> Up were
 * seen on hardware). Stock (0x080058B8) turns slides into these bits:
 *   sliding left:  1 finger -> o0 bit 4, 2 fingers -> o0 bits 4 + 5
 *   sliding right: 1 finger -> o0 bit 7, 2 fingers -> o0 bit 7 + o1 bit 0
 * (stock gives a lone finger the first bit of its pair; slide directions come
 * from its 5-finger tracker at 0x080047D4, here from diva_pico's gesture.c).
 *
 * The echoed presses would also reach the Pico's own USB report, so "auto"
 * only forwards while the Pico isn't connected to a USB host, which is the
 * case when the console is on the Brook. */
static int slide_dir[2];

void zios_set_slide(int dir_a, int dir_b)
{
    slide_dir[0] = dir_a;
    slide_dir[1] = dir_b;
}

static bool brook_forwarding()
{
    if (!diva_cfg) {
        return false;
    }
    switch (diva_cfg->zios.brook_slide) {
        case 1: return true;
        case 2: return !tud_mounted();
        default: return false;
    }
}

static void brook_slide_outputs(uint8_t *out)
{
    if (!brook_forwarding()) {
        return;
    }
    int left = 0, right = 0;
    for (int i = 0; i < 2; i++) {
        int d = diva_cfg->zios.slide_swap ? -slide_dir[i] : slide_dir[i];
        if (d < 0) {
            left++;
        } else if (d > 0) {
            right++;
        }
    }
    if (left >= 1) {
        out[0] |= 0x10;
    }
    if (left >= 2) {
        out[0] |= 0x20;
    }
    if (right >= 1) {
        out[0] |= 0x80;
    }
    if (right >= 2) {
        out[1] |= 0x01;
    }
}

static void iob_update()
{
    int c;
    while ((c = link_getc(iob_port)) >= 0) {
        if (frame_feed(&iob.parser, (uint8_t)c)) {
            iob_frame(iob.parser.buf, iob.parser.len);
        }
    }

    uint32_t now = now_ms();
    if (now - iob.last_rx > 150) {
        iob.resets++;
        iob_restart();
    }

    if (iob.waiting && (now - iob.last_tx < 10)) {
        return;
    }
    if (!link_tx_idle(iob_port)) {
        return;
    }

    /* Poll outputs drive the lamps in the small (capacitive) buttons, and a
     * lit lamp makes the board report that button as held (o1 bit 2 -> Up,
     * o1 bit 1 -> R3, both seen on hardware; cause unknown, possibly LED
     * interference with the touch pad). Keep them all off. Stock lights R3
     * (o1 = 02) as its calibration-menu indicator; that is only used as a
     * fallback if FA alone does not start the IR stream within 300 ms. */
    if (iob.analog_mode && !iob.analog_lamp && (iob.ana_frames[0] == 0) &&
        (iob.state == IOB_RUN) && (now - iob.analog_since > 300)) {
        iob.analog_lamp = true;
    }
    iob.outputs[0] = 0;
    iob.outputs[1] = (iob.analog_mode && iob.analog_lamp) ? 0x02 : 0x00;
    iob.outputs[2] = 0;
    brook_slide_outputs(iob.outputs);

    switch (iob.state) {
        case IOB_INFO:
            if (now - iob.last_tx >= 20) {
                iob_send(0x00, NULL, 0);
            }
            break;
        case IOB_START:
            iob_send(0xFF, NULL, 0);
            iob.waiting = false; /* stock does not wait for an answer */
            iob.state = IOB_RUN;
            break;
        default:
            if (iob.pending_cfg) {
                static const uint8_t cfg[3] = { 0xF0, 0x3F, 0x00 };
                iob.pending_cfg = false;
                iob_send(0xE1, cfg, 3);
            } else if (iob.pending_cmd) {
                uint8_t cmd = iob.pending_cmd;
                iob.pending_cmd = 0;
                iob_send(cmd, NULL, 0);
                if (cmd == 0xF0) {
                    /* stock leaves its menu with F0, then restarts the board (FF) */
                    iob.waiting = false;
                    iob.state = IOB_START;
                }
            } else {
                iob_send(0x01, iob.outputs, 3);
            }
            break;
    }
    iob_monitor_analog();
}

static void iob_set_analog(bool on)
{
    if (on == iob.analog_mode) {
        return;
    }
    iob.analog_mode = on;
    iob.analog_lamp = false;
    iob.analog_since = now_ms();
    memset(iob.ana_frames, 0, sizeof(iob.ana_frames));
    iob.ana_last = 0;
    iob.rate = 0;
    iob.rate_count = 0;
    iob.rate_t0 = now_ms();
    iob.pending_cmd = on ? 0xFA : 0xF0; /* stock menu entry / exit */
}

void zios_set_analog(bool on)
{
    iob_set_analog(on);
}

bool zios_analog_mode()
{
    return iob.analog_mode;
}

bool zios_ir_fresh()
{
    return iob.analog_mode && (iob.ana_frames[0] > 0) && (now_ms() - iob.ana_last < 50);
}

uint8_t zios_ir_value(int channel)
{
    return (channel >= 0 && channel < 16) ? iob.ana[0][channel] : 0;
}

uint32_t zios_ir_rate()
{
    return (now_ms() - iob.ana_last < 1000) ? iob.rate : 0;
}

/* ------------------------------------------------------------------ */
/* Slider board                                                       */
/* ------------------------------------------------------------------ */

static const uint8_t slot_of_group[4] = { 0, 3, 1, 2 };

static struct {
    uint8_t state, group;
    frame_parser_t parser;
    uint8_t hw[32];      /* hardware pad order */
    uint8_t values[32];  /* logical order */
    uint8_t on_count[32], off_count[32];
    uint8_t peak[32];    /* auto full-scale for the glow effect */
    uint8_t glow[32];    /* 0..255 analog glow level per pad */
    uint32_t mask;
    uint32_t t0;
    bool online;
    uint32_t scans, timeouts;
} sld;

static uint8_t settle_ms()
{
    uint8_t ms = diva_cfg ? diva_cfg->zios.settle_ms : 12;
    return (ms >= 1 && ms <= 30) ? ms : 12;
}

static void sld_request(uint8_t cmd)
{
    link_flush_rx(sld_port);
    link_write(sld_port, &cmd, 1);
    sld.parser.in_frame = 0;
    sld.t0 = now_ms();
}

/* Stock thresholds are touch > 13, release < 3. The diva_pico "sense" setting
 * (global + per key, each -9..+9) shifts them: higher = more sensitive. */
static void sld_thresholds(int pad, int *touch, int *release)
{
    int delta = 0;
    if (diva_cfg) {
        delta = diva_cfg->sense.global + diva_cfg->sense.keys[pad];
    }
    int t = 13 - delta;
    if (t < 2) {
        t = 2;
    }
    int r = (t * 3 + 6) / 13;
    if (r < 1) {
        r = 1;
    }
    if (r >= t) {
        r = t - 1;
    }
    *touch = t;
    *release = r;
}

static void sld_compute()
{
    bool reverse = diva_cfg && diva_cfg->zios.slider_reverse;
    uint8_t need_on = diva_cfg ? diva_cfg->sense.debounce_touch : 1;
    uint8_t need_off = diva_cfg ? diva_cfg->sense.debounce_release : 2;
    if (need_on < 1) {
        need_on = 1;
    }
    if (need_off < 1) {
        need_off = 1;
    }

    for (int p = 0; p < 32; p++) {
        uint8_t v = sld.hw[reverse ? 31 - p : p];
        sld.values[p] = v;
        int touch, release;
        sld_thresholds(p, &touch, &release);
        uint32_t bit = 1u << p;
        if (v > touch) {
            sld.off_count[p] = 0;
            if (!(sld.mask & bit) && (++sld.on_count[p] >= need_on)) {
                sld.mask |= bit;
            }
        } else if (v < release) {
            sld.on_count[p] = 0;
            if ((sld.mask & bit) && (++sld.off_count[p] >= need_off)) {
                sld.mask &= ~bit;
            }
        } else {
            sld.on_count[p] = 0;
            sld.off_count[p] = 0;
        }
    }
    sld.scans++;

    /* Analog glow: 0 at the release threshold, 255 at "full" (a fixed reading,
     * or per pad the strongest recent reading, never below 3x the touch
     * threshold so one light brush can't become full brightness). */
    for (int p = 0; p < 32; p++) {
        int touch, release;
        sld_thresholds(p, &touch, &release);
        int v = sld.values[p];
        int full = diva_cfg ? diva_cfg->zios.glow_full : 0;
        if (full == 0) {
            int floor = touch * 3;
            if (sld.peak[p] < floor) {
                sld.peak[p] = floor > 255 ? 255 : floor;
            }
            if (v > sld.peak[p]) {
                sld.peak[p] = v;
            } else if ((sld.scans & 31) == 0 && sld.peak[p] > floor) {
                sld.peak[p]--; /* slow decay, about 2 counts a second */
            }
            full = sld.peak[p];
        }
        int span = full - release;
        int g = (span > 0) ? (v - release) * 255 / span : 0;
        sld.glow[p] = g < 0 ? 0 : (g > 255 ? 255 : g);
    }
}

static void sld_update()
{
    uint32_t now = now_ms();
    switch (sld.state) {
        case 0:
            sld_request(0xBB);
            sld.state = 1;
            break;
        case 1:
            if (now - sld.t0 >= settle_ms()) {
                sld.group = 0;
                sld_request(0xA0);
                sld.state = 2;
            }
            break;
        default: {
            int c;
            bool got = false;
            while (!got && ((c = link_getc(sld_port)) >= 0)) {
                if (frame_feed(&sld.parser, (uint8_t)c) &&
                    (sld.parser.buf[0] == (0xA0 | sld.group)) &&
                    (sld.parser.len >= 2 + 8)) {
                    got = true;
                }
            }
            if (got) {
                /* buf[0] = command echo, buf[1..8] = capacitance per pad */
                memcpy(&sld.hw[slot_of_group[sld.group] * 8], &sld.parser.buf[1], 8);
                if (++sld.group == 4) {
                    sld_compute();
                    sld.online = true;
                    sld.state = 0; /* stock re-triggers BB after every read-out */
                } else {
                    sld_request(0xA0 | sld.group);
                }
            } else if (now - sld.t0 >= 12) {
                sld.timeouts++;
                sld.online = false;
                sld.mask = 0;
                sld.state = 0;
            }
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Port detection                                                     */
/* ------------------------------------------------------------------ */

/* The slider answers a bare A0 byte with a frame whose command is A0.
 * Bare bytes are ignored by the IO board's parser (frames only start at E0),
 * so this probe is harmless to it. */
static int probe_slider()
{
    for (int round = 0; round < 5; round++) {
        uint8_t bb = 0xBB, a0 = 0xA0;
        for (int p = 0; p < LINK_NUM; p++) {
            link_write(p, &bb, 1);
        }
        sleep_ms(15);
        for (int p = 0; p < LINK_NUM; p++) {
            link_flush_rx(p);
            link_write(p, &a0, 1);
        }
        sleep_ms(10);
        bool found[LINK_NUM] = { false };
        for (int p = 0; p < LINK_NUM; p++) {
            frame_parser_t parser;
            memset(&parser, 0, sizeof(parser));
            int c;
            while ((c = link_getc(p)) >= 0) {
                if (frame_feed(&parser, (uint8_t)c) && (parser.buf[0] == 0xA0)) {
                    found[p] = true;
                }
            }
        }
        if (found[0] != found[1]) {
            return found[0] ? 0 : 1;
        }
    }
    return -1;
}

static int probe_ioboard()
{
    frame_parser_t parsers[LINK_NUM];
    memset(parsers, 0, sizeof(parsers));
    uint32_t end = now_ms() + 600;
    while (now_ms() < end) {
        for (int p = 0; p < LINK_NUM; p++) {
            frame_send(p, 0x00, NULL, 0);
        }
        uint32_t until = now_ms() + 30;
        while (now_ms() < until) {
            for (int p = 0; p < LINK_NUM; p++) {
                int c;
                while ((c = link_getc(p)) >= 0) {
                    if (frame_feed(&parsers[p], (uint8_t)c)) {
                        return p;
                    }
                }
            }
        }
    }
    return -1;
}

static void detect_ports()
{
    int s = probe_slider();
    if (s >= 0) {
        sld_port = s;
        iob_port = 1 - s;
        detect_how = "slider answered";
        return;
    }
    int i = probe_ioboard();
    if (i >= 0) {
        iob_port = i;
        sld_port = 1 - i;
        detect_how = "IO board answered";
        return;
    }
    iob_port = ZIOS_DEFAULT_IOB_PORT;
    sld_port = 1 - iob_port;
    detect_how = "no answer, using default";
}

/* ------------------------------------------------------------------ */

static const uint8_t local_gpio[] = ZIOS_LOCAL_BUTTONS;

void zios_init()
{
    for (int i = 0; i < sizeof(local_gpio); i++) {
        gpio_init(local_gpio[i]);
        gpio_set_dir(local_gpio[i], GPIO_IN);
        gpio_pull_up(local_gpio[i]);
    }

    links_init();
    sleep_ms(100); /* let the sub-boards power up */
    detect_ports();
    for (int p = 0; p < LINK_NUM; p++) {
        link_flush_rx(p);
    }

    memset(&iob, 0, sizeof(iob));
    memset(&sld, 0, sizeof(sld));
    iob_restart();

    /* boot-time combos need real button states, so wait for the first poll */
    uint32_t end = now_ms() + 600;
    while (!iob.online && (now_ms() < end)) {
        zios_update();
    }
}

void zios_update()
{
    iob_update();
    sld_update();
}

uint32_t zios_raw_buttons()
{
    uint8_t b1 = iob.input[1];
    if (iob.analog_mode && iob.analog_lamp) {
        b1 &= ~0x04; /* the lit R3 lamp makes R3 read as held */
    }
    uint32_t raw = iob.input[0] | (b1 << 8) | ((iob.input[2] & 0x0f) << 16);
    for (int i = 0; i < sizeof(local_gpio); i++) {
        if (!gpio_get(local_gpio[i])) {
            raw |= ZIOS_BIT(ZIOS_LOCAL0 + i);
        }
    }
    return raw;
}

uint32_t zios_slider_mask()
{
    return sld.mask;
}

uint8_t zios_slider_glow(int pad)
{
    return (pad >= 0 && pad < 32 && sld.online) ? sld.glow[pad] : 0;
}

const uint8_t *zios_slider_values()
{
    return sld.values;
}

/* ------------------------------------------------------------------ */
/* CLI                                                                */
/* ------------------------------------------------------------------ */

static void handle_zios(int argc, char *argv[])
{
    const char *usage = "Usage: zios\n"
                        "       zios reverse <on|off>\n"
                        "       zios settle <1..30>\n"
                        "       zios monitor <on|off>   print button changes and other IO frames\n"
                        "       zios analog <on|off>    IR analog face buttons (saved; stock calibration mode)\n"
                        "       zios glow <on|off|auto|4..255>  slider LEDs brighten with pad reading;\n"
                        "                               a number fixes the reading for full brightness\n"
                        "       zios smooth <0..9>      glow smoothing against flicker (0 = off)\n"
                        "       zios fade <on|off>      face-button LEDs fade with press depth\n"
                        "       zios brook <auto|on|off>  send slides to the Brook PS4 board as presses\n"
                        "                               (auto = only while the Pico has no USB host)\n"
                        "       zios brook swap <on|off>  swap left/right slides for the Brook\n";
    if (argc == 2 && strcmp(argv[0], "monitor") == 0) {
        iob.monitor = (strcmp(argv[1], "on") == 0);
        printf("monitor %s\n", iob.monitor ? "on" : "off");
        return;
    } else if (argc == 2 && strcmp(argv[0], "analog") == 0) {
        bool on = (strcmp(argv[1], "on") == 0);
        iob_set_analog(on);
        diva_cfg->zios.ir_analog = on;
        config_changed();
        printf("IR analog mode %s (saved). Face buttons now use %s.\n", on ? "on" : "off",
               on ? "the Pico's thresholds (see 'trigger', 'calibrate', 'display')"
                  : "the IO board's own digital thresholds");
        return;
    } else if (argc == 2 && strcmp(argv[0], "fade") == 0) {
        if (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0) {
            printf("%s", usage);
            return;
        }
        diva_cfg->zios.button_fade = (strcmp(argv[1], "on") == 0);
        config_changed();
    } else if (argc == 2 && strcmp(argv[0], "brook") == 0) {
        static const char *modes[] = { "off", "on", "auto" };
        int m = -1;
        for (int i = 0; i < 3; i++) {
            if (strcmp(argv[1], modes[i]) == 0) {
                m = i;
            }
        }
        if (m < 0) {
            printf("%s", usage);
            return;
        }
        diva_cfg->zios.brook_slide = m;
        config_changed();
    } else if (argc == 3 && strcmp(argv[0], "brook") == 0 && strcmp(argv[1], "swap") == 0) {
        if (strcmp(argv[2], "on") != 0 && strcmp(argv[2], "off") != 0) {
            printf("%s", usage);
            return;
        }
        diva_cfg->zios.slide_swap = (strcmp(argv[2], "on") == 0);
        config_changed();
    } else if (argc == 2 && strcmp(argv[0], "smooth") == 0) {
        int n = (int)strtol(argv[1], NULL, 10);
        if (n < 0 || n > 9 || argv[1][0] < '0' || argv[1][0] > '9') {
            printf("%s", usage);
            return;
        }
        diva_cfg->zios.glow_smooth = n;
        config_changed();
    } else if (argc == 2 && strcmp(argv[0], "glow") == 0) {
        if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0) {
            diva_cfg->zios.slider_glow = (strcmp(argv[1], "on") == 0);
        } else if (strcmp(argv[1], "auto") == 0) {
            diva_cfg->zios.glow_full = 0;
            memset(sld.peak, 0, sizeof(sld.peak));
        } else {
            int full = (int)strtol(argv[1], NULL, 10);
            if (full < 4 || full > 255) {
                printf("%s", usage);
                return;
            }
            diva_cfg->zios.glow_full = full;
        }
        config_changed();
    } else if (argc == 2 && strcmp(argv[0], "reverse") == 0) {
        diva_cfg->zios.slider_reverse = (strcmp(argv[1], "on") == 0);
        config_changed();
    } else if (argc == 2 && strcmp(argv[0], "settle") == 0) {
        int ms = (int)strtol(argv[1], NULL, 10);
        if (ms < 1 || ms > 30) {
            printf("%s", usage);
            return;
        }
        diva_cfg->zios.settle_ms = ms;
        config_changed();
    } else if (argc != 0) {
        printf("%s", usage);
        return;
    }

    printf("[DIVA Pro boards]\n");
    printf("  Ports: IO board = UART%d, slider = UART%d (%s)\n", iob_port, sld_port, detect_how);
    printf("  IO board: %s, frames %lu, resets %lu, input %02x %02x %02x %02x %02x\n",
           iob.online ? "online" : "OFFLINE", (unsigned long)iob.frames,
           (unsigned long)iob.resets, iob.input[0], iob.input[1], iob.input[2],
           iob.input[3], iob.input[4]);
    printf("  Raw buttons: %06lx\n", (unsigned long)zios_raw_buttons());
    printf("  IR analog mode: %s, R3 lamp workaround %s, live %s at %lu frames/s, frames 10/11/12: %lu/%lu/%lu\n",
           iob.analog_mode ? "on" : "off",
           iob.analog_lamp ? "ON (R3 unusable)" : "off",
           zios_ir_fresh() ? "yes" : "no",
           (unsigned long)zios_ir_rate(), (unsigned long)iob.ana_frames[0],
           (unsigned long)iob.ana_frames[1], (unsigned long)iob.ana_frames[2]);
    for (int t = 0; t < 3; t++) {
        printf("    reply %02x:", 0x10 + t);
        for (int c = 0; c < 16; c++) {
            printf(" %3u", iob.ana[t][c]);
        }
        printf("\n");
    }
    printf("    channels: Triangle=%d Square=%d Cross=%d Circle=%d\n",
           face_channel[0], face_channel[1], face_channel[2], face_channel[3]);
    printf("  Slider: %s, scans %lu, timeouts %lu, settle %d ms, reverse %s\n",
           sld.online ? "online" : "OFFLINE", (unsigned long)sld.scans,
           (unsigned long)sld.timeouts, settle_ms(),
           (diva_cfg && diva_cfg->zios.slider_reverse) ? "on" : "off");
    printf("  Button fade: %s\n", (diva_cfg && diva_cfg->zios.button_fade) ? "on" : "off");
    {
        static const char *modes[] = { "off", "on", "auto" };
        int m = diva_cfg ? diva_cfg->zios.brook_slide : 0;
        printf("  Brook slides: %s, swap %s, now %s (USB host %s), slide dirs %d %d, outputs %02x %02x %02x\n",
               modes[m > 2 ? 0 : m],
               (diva_cfg && diva_cfg->zios.slide_swap) ? "on" : "off",
               brook_forwarding() ? "forwarding" : "not forwarding",
               tud_mounted() ? "connected" : "none",
               slide_dir[0], slide_dir[1],
               iob.outputs[0], iob.outputs[1], iob.outputs[2]);
    }
    printf("  Slider glow: %s, smoothing %d, full brightness at %s",
           (diva_cfg && diva_cfg->zios.slider_glow) ? "on" : "off",
           diva_cfg ? diva_cfg->zios.glow_smooth : 0,
           (diva_cfg && diva_cfg->zios.glow_full) ? "fixed" : "auto");
    if (diva_cfg && diva_cfg->zios.glow_full) {
        printf(" %d\n", diva_cfg->zios.glow_full);
    } else {
        printf(" (per-pad peaks:");
        for (int p = 0; p < 32; p++) {
            printf(" %d", sld.peak[p]);
        }
        printf(")\n");
    }
    printf("  Pads (value, * = touched):\n   ");
    for (int p = 0; p < 32; p++) {
        printf(" %3d%c", sld.values[p], (sld.mask >> p) & 1 ? '*' : ' ');
        if (p % 16 == 15) {
            printf("\n   ");
        }
    }
    printf("\n");
}

void zios_cli_init()
{
    cli_register("zios", handle_zios, "DIVA Pro board status and options.");
}
