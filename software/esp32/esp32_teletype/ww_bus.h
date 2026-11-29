// ---------------------------------------------------------------------------
// ww_bus -- ESP32 physical layer for the IBM Wheelwriter serial bus.
//
// The bus is a single open-collector wire carrying an Intel 8051 "mode 2/3"
// 9-bit asynchronous serial stream:
//
//     187500 baud (11.975 MHz / 64), 5.333 us per bit
//     1 start bit (low), 9 data bits (LSB first), 1 stop bit (high)
//     idle high; any device may pull it low
//
// Bit 8 (the 8051 "address" bit) is set only on the attention word 0x121 that
// opens every command, so frames are self-delimiting: 0x1xx starts a command,
// 0x0xx is an opcode, an operand, or a reply.
//
// Transmit goes out through the inverting MOSFET on the existing shield, so the
// ESP32 pin is driven high to pull the bus low.  Receive taps the bus directly,
// so the receive pin follows the bus (set WW_RX_INVERTED if your level shifter
// inverts it).
//
// Transmit uses the RMT peripheral to clock out one 11-bit frame as a buffer of
// precisely timed levels; receive uses a second RMT channel in capture mode and
// hands the recorded edge timings to ww_codec to be turned back into words.
// ---------------------------------------------------------------------------

#ifndef WW_BUS_H
#define WW_BUS_H

#include <Arduino.h>
#include "driver/rmt.h"
#include "ww_codec.h"

// --- wiring ----------------------------------------------------------------
// TX drives the gate of the MOSFET that pulls the bus low.
// RX reads the bus line itself.
#define WW_TX_PIN           GPIO_NUM_23
#define WW_RX_PIN           GPIO_NUM_5

// Set to 1 if the receive path inverts the bus (e.g. a transistor level
// shifter rather than a plain divider).  0 means the pin follows the bus.
#define WW_RX_INVERTED      0

// --- RMT resources ---------------------------------------------------------
// TX takes memory blocks 0-1, RX takes 4-7.  Keep them from overlapping: a
// channel with mem_block_num = N consumes the blocks of the N channels
// starting at its own.
#define WW_TX_CHANNEL       RMT_CHANNEL_0
#define WW_TX_MEM_BLOCKS    2
#define WW_RX_CHANNEL       RMT_CHANNEL_4
#define WW_RX_MEM_BLOCKS    4

// 80 MHz / 2 = 40 MHz, 25 ns per tick, 213.333 ticks per bit -- which is the
// tick rate ww_codec.h works in, so the two must agree.
#define WW_RMT_CLK_DIV      2
#if (80000000UL / WW_RMT_CLK_DIV) != WW_CODEC_TICK_HZ
#error "WW_RMT_CLK_DIV and WW_CODEC_TICK_HZ disagree about the tick rate"
#endif

// --- timing knobs ----------------------------------------------------------
// How long the bus must be continuously idle before we consider it ours.
#define WW_BUS_FREE_US          16      // ~3 bit times
// How long to wait for the bus to free up before giving up on a word.
#define WW_BUS_FREE_TIMEOUT_US  50000UL
// How long to wait for the other board's acknowledge.  Generous, because a
// carriage return or line feed is acknowledged by a board that is also driving
// a motor.
#define WW_ACK_TIMEOUT_US       2000000UL
// Extra settling time after each acknowledged word.  The reference STC
// implementation needs none -- flow control comes entirely from the
// acknowledge -- but raise this if characters go missing at speed.
#define WW_POST_WORD_DELAY_US   0

// ---------------------------------------------------------------------------
// Set up both RMT channels and start capturing.  Call once from setup().
// ---------------------------------------------------------------------------
void ww_bus_init(void);

// ---------------------------------------------------------------------------
// Current state of the bus, in bus polarity (true = idle/released high).
// ---------------------------------------------------------------------------
bool ww_bus_is_high(void);

// ---------------------------------------------------------------------------
// Wait until the bus has been continuously high for idle_us.  Returns false if
// timeout_us elapsed first, which means another device is holding the bus.
// ---------------------------------------------------------------------------
bool ww_bus_wait_free(uint32_t idle_us, uint32_t timeout_us);

// ---------------------------------------------------------------------------
// Wait for the acknowledge pulse: the bus is pulled low by the other board and
// then released.  Returns false on timeout.
// ---------------------------------------------------------------------------
bool ww_bus_wait_ack(uint32_t timeout_us);

// ---------------------------------------------------------------------------
// Send one 9-bit word (bits 0-8 of `word`).  Waits for the bus to be free
// first.  ww_bus_send_wait() additionally waits for the acknowledge, and is
// what command sequences should use -- the acknowledge is the bus's flow
// control.  Both return false if arbitration or the acknowledge timed out.
// ---------------------------------------------------------------------------
bool ww_bus_send(uint16_t word);
bool ww_bus_send_wait(uint16_t word);

// ---------------------------------------------------------------------------
// Pull the next received 9-bit word out of the capture stream.  Non-blocking:
// returns false when nothing is available.  This returns every word seen on
// the wire, including the other board's replies and the echo of anything we
// transmitted ourselves -- ww_sniffer_feed() in ww_protocol.h sorts those out.
// ---------------------------------------------------------------------------
bool ww_bus_recv(uint16_t *word);

// ---------------------------------------------------------------------------
// Discard everything captured so far and resync the frame decoder.  Call this
// after transmitting, so our own echo and the replies to it are not mistaken
// for traffic from the keyboard.
// ---------------------------------------------------------------------------
void ww_bus_rx_flush(void);

// ---------------------------------------------------------------------------
// Count of frames dropped because the stop bit was not high.  Should stay at
// zero on a healthy bus; useful for checking wiring and polarity.
// ---------------------------------------------------------------------------
uint32_t ww_bus_framing_errors(void);

// A port to a part without an RMT peripheral needs to replace only this file
// and its implementation; ww_codec and ww_protocol carry no hardware in them.

#endif // WW_BUS_H
