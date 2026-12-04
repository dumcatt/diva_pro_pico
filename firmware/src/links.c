/*
 * DIVA Pro serial links: two interrupt-driven UARTs at 921600 8N1.
 * The RX FIFO is only 32 bytes deep, and LED refreshes block the main loop
 * for about 1 ms, so received bytes are moved to ring buffers by interrupt.
 */

#include "links.h"

#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/uart.h"

#include "board_defs.h"

#define RX_SIZE 512

typedef struct {
    uart_inst_t *uart;
    volatile uint8_t rx[RX_SIZE];
    volatile uint16_t head;
    volatile uint16_t tail;
} link_t;

static link_t links[LINK_NUM];

static void link_isr(link_t *l)
{
    while (uart_is_readable(l->uart)) {
        uint8_t c = (uint8_t)uart_get_hw(l->uart)->dr;
        uint16_t next = (l->head + 1) % RX_SIZE;
        if (next != l->tail) {
            l->rx[l->head] = c;
            l->head = next;
        }
    }
}

static void isr0() { link_isr(&links[0]); }
static void isr1() { link_isr(&links[1]); }

static void link_setup(int idx, uart_inst_t *uart, uint tx, uint rx)
{
    links[idx].uart = uart;
    links[idx].head = links[idx].tail = 0;

    uart_init(uart, ZIOS_BAUD);
    uart_set_format(uart, 8, 1, UART_PARITY_NONE);
    uart_set_hw_flow(uart, false, false);
    uart_set_fifo_enabled(uart, true);
    gpio_set_function(tx, GPIO_FUNC_UART);
    gpio_set_function(rx, GPIO_FUNC_UART);
    gpio_pull_up(rx); /* stock pulls RX up too */

    int irq = (uart == uart0) ? UART0_IRQ : UART1_IRQ;
    irq_set_exclusive_handler(irq, idx == 0 ? isr0 : isr1);
    irq_set_enabled(irq, true);
    uart_set_irq_enables(uart, true, false);
}

void links_init()
{
    link_setup(0, ZIOS_PORT0_UART, ZIOS_PORT0_TX, ZIOS_PORT0_RX);
    link_setup(1, ZIOS_PORT1_UART, ZIOS_PORT1_TX, ZIOS_PORT1_RX);
}

int link_getc(int port)
{
    link_t *l = &links[port];
    if (l->tail == l->head) {
        return -1;
    }
    uint8_t c = l->rx[l->tail];
    l->tail = (l->tail + 1) % RX_SIZE;
    return c;
}

void link_write(int port, const uint8_t *data, unsigned len)
{
    uart_write_blocking(links[port].uart, data, len);
}

void link_flush_rx(int port)
{
    links[port].tail = links[port].head;
}

bool link_tx_idle(int port)
{
    return !(uart_get_hw(links[port].uart)->fr & UART_UARTFR_BUSY_BITS);
}
