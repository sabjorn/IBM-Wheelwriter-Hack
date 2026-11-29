// ---------------------------------------------------------------------------
// ww_codec -- the Wheelwriter bus framing, with no hardware in it.
//
// On the wire a word is 1 start bit (low), 9 data bits (LSB first) and 1 stop
// bit (high), at 187500 baud, idling high.
//
// Transmit side: ww_codec_slot_ticks() gives the length of each of the 11 bit
// slots in a frame.  They are differences between exact edge times rather than
// a single rounded per-bit constant, so the rounding error stays under one
// tick and never accumulates across the frame.
//
// Receive side: feed it the runs of constant level that a capture peripheral
// records -- ww_codec_run(level, ticks) -- and pull assembled words back out
// with ww_codec_pop().  Timing is expressed in ticks of WW_CODEC_TICK_HZ so
// this file stays independent of any particular timer or capture unit, which
// is what a non-RMT bit-bang port would reuse.
// ---------------------------------------------------------------------------

#ifndef WW_CODEC_H
#define WW_CODEC_H

#include <stdint.h>
#include <stdbool.h>

#define WW_BAUD             187500UL
#define WW_FRAME_SLOTS      11          // start + 9 data + stop

// Tick rate that ww_codec_slot_ticks() and ww_codec_run() are denominated in.
// 40 MHz gives 213.333 ticks per bit.
#define WW_CODEC_TICK_HZ    40000000UL

// ---------------------------------------------------------------------------
// Length in ticks of bit slot `slot` (0 = start bit, 1..9 = data bits LSB
// first, 10 = stop bit) of a frame.
// ---------------------------------------------------------------------------
uint32_t ww_codec_slot_ticks(uint32_t slot);

// ---------------------------------------------------------------------------
// How many bit times a run of `ticks` represents, rounded to nearest.  Returns
// 0 for runs shorter than half a bit, which are noise.
// ---------------------------------------------------------------------------
uint32_t ww_codec_ticks_to_bits(uint32_t ticks);

// ---------------------------------------------------------------------------
// Decoder.  ww_codec_reset() also resyncs frame assembly, which is what you
// want at the start of each capture: a capture starts where the bus left the
// idle state, so the first run is a start bit.
// ---------------------------------------------------------------------------
void ww_codec_reset(void);

// Feed one run of constant level, in bus polarity (1 = idle/high).
void ww_codec_run(uint8_t level, uint32_t ticks);

// Feed one bit, in bus polarity.  ww_codec_run() is built on this.
void ww_codec_bit(uint8_t bit);

// Resync frame assembly without discarding words already decoded.
void ww_codec_resync(void);

// Pull the next assembled 9-bit word.  Returns false when none is ready.
bool ww_codec_pop(uint16_t *word);

// Discard both the pending frame and every word not yet popped.
void ww_codec_flush(void);

// Frames dropped because the stop bit was not high.  Stays at zero on a
// healthy bus; a steadily climbing count means wrong polarity or bad timing.
uint32_t ww_codec_framing_errors(void);

#endif // WW_CODEC_H
