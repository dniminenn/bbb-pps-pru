// SPDX-License-Identifier: MIT-0
// UART4 (P9_11 in, P9_13 out), where the GPS receiver is. Polled, 8N1.
#pragma once
#include <stdint.h>

/* 0, or a negative step number. */
int uart_init(uint32_t baud);
/* 1 with a received byte, 0 when the FIFO (64 bytes) is empty. */
int uart_rx(uint8_t* c);
/* Queue up to 64 bytes for sending; dropped if earlier ones are still going. */
void uart_tx(const uint8_t* p, int n);
/* bytes lost to a full FIFO, and framing or parity errors */
extern uint32_t uart_overruns, uart_errors;
