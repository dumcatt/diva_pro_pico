/*
 * Diva Controller Board Definitions
 * WHowe <github.com/whowechina>
 */

#if defined BOARD_DIVA_PICO

#define I2C_PORT i2c1
#define I2C_SDA 14
#define I2C_SCL 15
#define I2C_FREQ 433*1000

#define RGB_PIN 2
#define RGB_ORDER GRB // or RGB

#define RGB_BUTTON_MAP { 3, 2, 1, 0, 4 }
#define BUTTON_DEF { 12, 11, 10, 9, 1, 0, 13 } // Main * 4, R1, R2, L1

/* A0, A1, A2, ... */
#define HALL_KEY_MUX_ADDRS { 19, 20 }
#define HALL_KEY_MUX_MAP { 3, 2, 1, 0 }
#define HALL_KEY_MUX_EN 18
#define HALL_KEY_ADC_CHN 0

#elif defined BOARD_DIVA_PRO
/*
 * ZhouSensor DIVA Pro with its main board replaced by a Pico.
 * The button (IO) board and the 32-pad slider board talk 921600 8N1 serial;
 * which port is which is detected at boot. See PROTOCOLS.md.
 */
#define ZIOS_PORT0_UART uart0  /* stock connector C: PA2 TX / PA3 RX */
#define ZIOS_PORT0_TX 0
#define ZIOS_PORT0_RX 1
#define ZIOS_PORT1_UART uart1  /* stock connector B: PB10 TX / PB11 RX */
#define ZIOS_PORT1_TX 4
#define ZIOS_PORT1_RX 5
#define ZIOS_BAUD 921600
#define ZIOS_DEFAULT_IOB_PORT 0 /* used only if auto-detect fails */

#define RGB_SLIDER_PIN 2   /* stock PA1, 32 x WS2812 */
#define RGB_BUTTON_PIN 3   /* stock PB7, 4 x WS2812 */
#define RGB_BUTTON_NUM 4
#define RGB_ORDER GRB
/* LED chain order is Triangle, Square, Cross, Circle; index 4 (start) does not exist */
#define RGB_BUTTON_MAP { 0, 1, 2, 3, -1 }

/* Optional: the stock main board's three local buttons (stock PB4/PB5/PB6) */
#define ZIOS_LOCAL_BUTTONS { 6, 7, 8 }

#else

#endif
