/*
 * DIVA Pro serial links: two interrupt-driven UARTs.
 */
#ifndef LINKS_H
#define LINKS_H

#include <stdint.h>
#include <stdbool.h>

#define LINK_NUM 2

void links_init();
int link_getc(int port);   /* -1 if nothing received */
void link_write(int port, const uint8_t *data, unsigned len);
void link_flush_rx(int port);
bool link_tx_idle(int port);

#endif
