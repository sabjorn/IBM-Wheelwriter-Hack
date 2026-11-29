// ---------------------------------------------------------------------------
// ww_protocol -- command layer on top of the Wheelwriter 9-bit bus.
//
// Every command is a sequence of 9-bit words, each acknowledged by the
// receiving board before the next is sent:
//
//     0x121           attention; the only word with bit 8 set
//     opcode          0x003 print, 0x004 print on correction tape,
//                     0x005 move paper, 0x006 move carrier, 0x007 spin wheel,
//                     0x00E code-key combination
//     operands        opcode dependent
//
// Horizontal position is tracked in microspaces (1/120") because a carriage
// return is expressed as "move the carrier this many microspaces to the left",
// so the distance from the left margin has to be known.
// ---------------------------------------------------------------------------

#ifndef WW_PROTOCOL_H
#define WW_PROTOCOL_H

#include <Arduino.h>

#define WW_ATTENTION        0x121

#define WW_OP_PRINT         0x003
#define WW_OP_CORRECT       0x004
#define WW_OP_VERTICAL      0x005
#define WW_OP_HORIZONTAL    0x006
#define WW_OP_SPIN          0x007
#define WW_OP_CODE_KEY      0x00E

// Microspaces per character: 12 for 10 cpi, 10 for 12 cpi and proportional,
// 8 for 15 cpi.  Microlines per line: 16 except 12 for 15 cpi.
#define WW_USPACES_PER_CHAR 10
#define WW_ULINES_PER_LINE  16

// The carrier stops this many microspaces from the left margin.
#define WW_RIGHT_STOP       1450

// Attributes for ww_print_char().
#define WW_ATTR_NONE        0x00
#define WW_ATTR_BOLD        0x01
#define WW_ATTR_UNDERLINE   0x02

void ww_protocol_init(void);

// --- printing --------------------------------------------------------------
// Each of these drives the bus and blocks until the typewriter acknowledges.
// They return false if the bus could not be acquired or a word went
// unacknowledged, which means the sequence may have been left half-sent.
bool ww_print_char(char c, uint8_t attr);
bool ww_erase_char(char c);
bool ww_space(void);
bool ww_backspace(void);
bool ww_micro_backspace(void);
bool ww_horizontal_tab(uint8_t spaces);
bool ww_carriage_return(void);
bool ww_linefeed(void);
bool ww_reverse_linefeed(void);
bool ww_paper_up(void);
bool ww_paper_down(void);
bool ww_micro_up(void);
bool ww_micro_down(void);
bool ww_spin(void);

// Interpret one character the way a teletype would: printable characters are
// printed, and CR, LF, BS, HT and DEL move the carrier or the paper.  A CR
// immediately followed by an LF is treated as a single newline.  Wraps to a
// new line at the right stop.
bool ww_putc(char c);

// --- position --------------------------------------------------------------
uint16_t ww_microspaces(void);      // distance of the carrier from the left margin
uint16_t ww_column(void);           // 1-based column

// --- reading ---------------------------------------------------------------
// Feed every word that ww_bus_recv() produces to this function, in order.  It
// separates the Function Board's commands from the Printer Board's replies and
// decodes keystrokes, returning the ASCII character for a completed keypress
// and 0 for the words in between.
//
// The Function Board and the Printer Board strictly alternate: every word the
// keyboard sends is answered by one reply.  The attention word 0x121 is the
// only word with bit 8 set, so it re-anchors that alternation on every command
// and the decoder cannot stay out of step.
//
// Code-key combinations come back as the matching control character, so Code+C
// reads as 0x03.  Code+Erase returns WW_KEY_TOGGLE_MODE.
char ww_sniffer_feed(uint16_t word);
void ww_sniffer_reset(void);

// --- the receive pump ------------------------------------------------------
// Drain the bus, run every word through the sniffer and queue the keystrokes
// it yields.  Call it often from the main loop; the WW_ARB_PROTOCOL
// arbitration wait also calls it, so the decoder's idea of what is on the bus
// stays current even while a print is blocked waiting for the bus.
void ww_pump(void);

// Pop the next decoded keystroke.  Non-blocking.
bool ww_getkey(char *c);

// Raw-word callback, for the bus monitor.  Called from ww_pump() for every
// word seen on the wire, ours included.  Pass NULL to disable.
void ww_set_word_monitor(void (*fn)(uint16_t word));

// --- arbitration -----------------------------------------------------------
// True while a command is in flight on the bus.  This is the state-based
// answer to "is the bus in use": not the line level, which goes back to idle
// high between the words of a command, but where the receive decoder has got
// to in the sequence it is reading.  WW_ARB_PROTOCOL gates transmission on it.
//
// For an opcode the decoder does not recognise there is no sequence length to
// count down, so the bus is additionally presumed busy for WW_INTERFRAME_US
// after the last word seen.  That guard is longer than the longest idle gap
// measured inside a command (112 us) and shorter than the shortest gap
// measured between commands (123 us) -- those two ranges nearly touch, which
// is exactly why a timer alone cannot do this job.
#define WW_INTERFRAME_US    150

bool ww_sniffer_busy(void);

// Counters for comparing the two arbitration modes on real hardware.
uint32_t ww_arb_waits(void);        // times a print had to wait for the bus
uint32_t ww_arb_timeouts(void);     // times it gave up waiting
void     ww_arb_reset_stats(void);

#define WW_KEY_TOGGLE_MODE  0xF0

// Printwheel code to ASCII, and back.  Printwheel codes are positions on the
// daisy wheel, 1-96, so index with code - 1; the ASCII table is indexed with
// c - 0x20.
extern const char ww_printwheel_to_ascii[96];
extern const char ww_ascii_to_printwheel[96];

#endif // WW_PROTOCOL_H
