#include "ww_codec.h"

// 40000000 / 187500 = 213.3333 ticks per bit.

#define WW_WORDQ_SIZE   32              // must be a power of two

static uint16_t wordq[WW_WORDQ_SIZE];
static uint8_t  wordq_head = 0;
static uint8_t  wordq_tail = 0;

static bool     in_frame    = false;    // a start bit has been seen
static uint16_t frame_shift = 0;
static uint8_t  frame_bits  = 0;
static uint32_t framing_errors = 0;

// ---------------------------------------------------------------------------
static inline uint32_t slot_edge_ticks(uint32_t slot) {
    return (uint32_t)(((uint64_t)(slot + 1) * WW_CODEC_TICK_HZ + WW_BAUD / 2) / WW_BAUD);
}

uint32_t ww_codec_slot_ticks(uint32_t slot) {
    return slot_edge_ticks(slot) - (slot ? slot_edge_ticks(slot - 1) : 0);
}

uint32_t ww_codec_ticks_to_bits(uint32_t ticks) {
    // ticks / 213.3333 == 3 * ticks / 640, rounded to nearest.
    return (3 * ticks + 320) / 640;
}

// ---------------------------------------------------------------------------
static inline void wordq_push(uint16_t w) {
    uint8_t next = (uint8_t)((wordq_head + 1) & (WW_WORDQ_SIZE - 1));
    if (next == wordq_tail) return;             // full; drop rather than wrap
    wordq[wordq_head] = w;
    wordq_head = next;
}

void ww_codec_resync(void) {
    in_frame = false;
    frame_shift = 0;
    frame_bits = 0;
}

void ww_codec_reset(void) {
    ww_codec_resync();
    wordq_head = wordq_tail = 0;
    framing_errors = 0;
}

void ww_codec_flush(void) {
    ww_codec_resync();
    wordq_head = wordq_tail = 0;
}

uint32_t ww_codec_framing_errors(void) {
    return framing_errors;
}

// ---------------------------------------------------------------------------
void ww_codec_bit(uint8_t bit) {
    if (!in_frame) {
        if (bit == 0) {                         // start bit
            in_frame = true;
            frame_shift = 0;
            frame_bits = 0;
        }
        return;                                 // high while idle
    }

    if (frame_bits < 9) {
        if (bit) frame_shift |= (uint16_t)(1u << frame_bits);
        frame_bits++;
        return;
    }

    // Stop bit.
    if (bit) {
        wordq_push(frame_shift);
    } else {
        // Desynced.  Every word on this bus is followed by at least a few
        // microseconds of idle, so dropping back to the hunt state resyncs us
        // on the next gap.
        framing_errors++;
    }
    in_frame = false;
}

void ww_codec_run(uint8_t level, uint32_t ticks) {
    if (ticks == 0) return;

    uint32_t n = ww_codec_ticks_to_bits(ticks);
    // An idle run is as long as the capture timeout allows; there is no point
    // shifting in more than one frame's worth of stop/idle bits.
    if (level && n > WW_FRAME_SLOTS) n = WW_FRAME_SLOTS;

    while (n--) ww_codec_bit(level ? 1 : 0);
}

bool ww_codec_pop(uint16_t *word) {
    if (wordq_head == wordq_tail) return false;
    *word = wordq[wordq_tail];
    wordq_tail = (uint8_t)((wordq_tail + 1) & (WW_WORDQ_SIZE - 1));
    return true;
}
