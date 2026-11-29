#include "ww_protocol.h"
#include "ww_bus.h"

// ---------------------------------------------------------------------------
// Printwheel code to ASCII.  A printwheel code is the position of the glyph on
// the daisy wheel: 'a' (code 1) sits at 12 o'clock, and going counter
// clockwise you reach 'n' (2), 'r' (3), 'm' (4), 'c' (5), and so on.  Index
// with code - 1.
//
// On an unmodified Wheelwriter keyboard the non-ASCII keys map as follows:
// the cent key reads as '^', plus-minus as '`', degree as '~', one-half as
// '}', one-quarter as '{', section as '<' and pilcrow as '>'.
// ---------------------------------------------------------------------------
const char ww_printwheel_to_ascii[96] = {
//   a    n    r    m    c    s    d    h    l    f    k    ,    V    _    G    U
    0x61,0x6E,0x72,0x6D,0x63,0x73,0x64,0x68,0x6C,0x66,0x6B,0x2C,0x56,0x2D,0x47,0x55,
//   F    B    Z    H    P    )    R    L    S    N    C    T    D    E    I    A
    0x46,0x42,0x5A,0x48,0x50,0x29,0x52,0x4C,0x53,0x4E,0x43,0x54,0x44,0x45,0x49,0x41,
//   J    O    (    M    .    Y    ,    /    W    9    K    3    X    1    2    0
    0x4A,0x4F,0x28,0x4D,0x3E,0x59,0x3C,0x2F,0x57,0x39,0x4B,0x33,0x58,0x31,0x32,0x30,
//   5    4    6    8    7    *    $    #    %    ^    +    `    @    Q    &    ]
    0x35,0x34,0x36,0x38,0x37,0x2A,0x24,0x23,0x25,0x5E,0x2B,0x60,0x40,0x51,0x26,0x5D,
//   }    \    |    ~    sec  pil  [    {    !    ?    "    '    =    :    -    ;
    0x7D,0x5C,0x7C,0x7E,0x00,0x00,0x5B,0x7B,0x21,0x3F,0x22,0x27,0x3D,0x3A,0x5F,0x3B,
//   x    q    v    z    w    j    .    y    b    g    u    p    i    t    o    e
    0x78,0x71,0x76,0x7A,0x77,0x6A,0x2E,0x79,0x62,0x67,0x75,0x70,0x69,0x74,0x6F,0x65
};

// ---------------------------------------------------------------------------
// ASCII to printwheel code, indexed with c - 0x20.  Zero means the printwheel
// has no such glyph; printing code 0 advances the carrier without striking.
// On non-ASCII printwheels '^' prints as a cent sign, '`' as plus-minus, '~'
// as a degree sign, '}' as one-half, '{' as one-quarter, '<' as a section mark
// and '>' as a pilcrow.
// ---------------------------------------------------------------------------
const char ww_ascii_to_printwheel[96] = {
//   sp   !    "    #    $    %    &    '    (    )    *    +    ,    -    .    /
    0x00,0x49,0x4B,0x38,0x37,0x39,0x3F,0x4C,0x23,0x16,0x36,0x3B,0x0C,0x0E,0x57,0x28,
//   0    1    2    3    4    5    6    7    8    9    :    ;    <    =    >    ?
    0x30,0x2E,0x2F,0x2C,0x32,0x31,0x33,0x35,0x34,0x2A,0x4E,0x50,0x45,0x4D,0x46,0x4A,
//   @    A    B    C    D    E    F    G    H    I    J    K    L    M    N    O
    0x3D,0x20,0x12,0x1B,0x1D,0x1E,0x11,0x0F,0x14,0x1F,0x21,0x2B,0x18,0x24,0x1A,0x22,
//   P    Q    R    S    T    U    V    W    X    Y    Z    [    \    ]    ^    _
    0x15,0x3E,0x17,0x19,0x1C,0x10,0x0D,0x29,0x2D,0x26,0x13,0x41,0x42,0x40,0x3A,0x4F,
//   `    a    b    c    d    e    f    g    h    i    j    k    l    m    n    o
    0x3C,0x01,0x59,0x05,0x07,0x60,0x0A,0x5A,0x08,0x5D,0x56,0x0B,0x09,0x04,0x02,0x5F,
//   p    q    r    s    t    u    v    w    x    y    z    {    |    }    ~   DEL
    0x5C,0x52,0x03,0x06,0x5E,0x5B,0x53,0x55,0x51,0x58,0x54,0x48,0x43,0x47,0x44,0x00
};

// ---------------------------------------------------------------------------
// Known discrepancy: the two tables disagree about printwheel codes 65 (0x41)
// and 71 (0x47), which they have transposed relative to each other.  Printing
// '[' sends code 65, but a keypress reported as code 65 reads back as '}' --
// and vice versa for '}' and code 71.  A printwheel code is a *position* on
// the wheel, not a character, so which is right depends on the wheel fitted:
// these tables come from two different machines (the forward table was
// verified on a Prestige Elite 12P, which has no curly braces at all).
//
// To settle it for your own printwheel, turn on the raw bus monitor and press
// '[' -- the third word of the 0x121,0x003,... sequence is the true code.
//
// Codes 69 and 70 are deliberately one-way: they print the section mark and
// the pilcrow, which have no ASCII equivalent to report back.
// ---------------------------------------------------------------------------

static uint16_t uspace_count = 0;       // microspaces from the left margin
static bool     swallow_lf   = false;   // collapse a CR LF pair into one newline

// What has been printed on the current line, so that DEL knows which glyph to
// strike through the correction tape.  Erasing is the one operation that needs
// to know what is already on the paper.
#define WW_LINE_MAX 256
static char     line_buf[WW_LINE_MAX];
static uint16_t line_len = 0;

static inline void line_push(char c) {
    if (line_len < WW_LINE_MAX) line_buf[line_len++] = c;
}

static inline void line_pop(void) {
    if (line_len) line_len--;
}

void ww_protocol_init(void) {
    uspace_count = 0;
    line_len = 0;
    swallow_lf = false;
    ww_sniffer_reset();
}

uint16_t ww_microspaces(void) { return uspace_count; }
uint16_t ww_column(void)      { return (uint16_t)(uspace_count / WW_USPACES_PER_CHAR + 1); }

// ---------------------------------------------------------------------------
// Send a sequence of words, stopping at the first one that is not
// acknowledged.
// ---------------------------------------------------------------------------
static bool send_seq(const uint16_t *words, uint8_t count) {
    for (uint8_t i = 0; i < count; i++) {
        if (!ww_bus_send_wait(words[i])) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Move the carrier.  `right` picks the direction, `usteps` is the distance in
// microspaces.  The distance is an 11-bit number split across two operands:
// bit 7 of the first carries the direction and its low three bits carry the
// top three bits of the distance.
// ---------------------------------------------------------------------------
static bool move_carrier(bool right, uint16_t usteps) {
    uint16_t words[4] = {
        WW_ATTENTION,
        WW_OP_HORIZONTAL,
        (uint16_t)(((usteps >> 8) & 0x007) | (right ? 0x080 : 0x000)),
        (uint16_t)(usteps & 0x0FF)
    };
    if (!send_seq(words, 4)) return false;

    if (right) {
        uspace_count += usteps;
    } else {
        uspace_count = (usteps > uspace_count) ? 0 : (uint16_t)(uspace_count - usteps);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Move the paper.  Bit 7 set means up (the text moves down the page); the low
// bits are a count of microlines.
// ---------------------------------------------------------------------------
static bool move_paper(bool up, uint8_t ulines) {
    uint16_t words[3] = {
        WW_ATTENTION,
        WW_OP_VERTICAL,
        (uint16_t)((ulines & 0x01F) | (up ? 0x080 : 0x000))
    };
    return send_seq(words, 3);
}

// ---------------------------------------------------------------------------
bool ww_print_char(char c, uint8_t attr) {
    if ((uint8_t)c < 0x20 || (uint8_t)c > 0x7E) return false;

    // Wrap before striking, so the carrier never runs into the right stop.
    if (uspace_count + WW_USPACES_PER_CHAR > WW_RIGHT_STOP) {
        if (!ww_carriage_return()) return false;
        if (!ww_linefeed()) return false;
    }

    uint8_t code = (uint8_t)ww_ascii_to_printwheel[(uint8_t)c - 0x20];

    if (!ww_bus_send_wait(WW_ATTENTION)) return false;
    if (!ww_bus_send_wait(WW_OP_PRINT)) return false;
    if (!ww_bus_send_wait(code)) return false;

    // Underlining: strike the character, advance nothing, strike '_'.
    if ((attr & WW_ATTR_UNDERLINE) && c != ' ') {
        if (!ww_bus_send_wait(0x000)) return false;
        if (!ww_bus_send_wait(WW_ATTENTION)) return false;
        if (!ww_bus_send_wait(WW_OP_PRINT)) return false;
        if (!ww_bus_send_wait((uint8_t)ww_ascii_to_printwheel['_' - 0x20])) return false;
    }

    // Bold: strike again one microspace over, then make up the difference.
    if (attr & WW_ATTR_BOLD) {
        if (!ww_bus_send_wait(0x001)) return false;
        if (!ww_bus_send_wait(WW_ATTENTION)) return false;
        if (!ww_bus_send_wait(WW_OP_PRINT)) return false;
        if (!ww_bus_send_wait(code)) return false;
        if (!ww_bus_send_wait(WW_USPACES_PER_CHAR - 1)) return false;
    } else {
        if (!ww_bus_send_wait(WW_USPACES_PER_CHAR)) return false;
    }

    uspace_count += WW_USPACES_PER_CHAR;
    line_push(c);
    return true;
}

// ---------------------------------------------------------------------------
// Back up one character and strike it again through the correction tape.
// ---------------------------------------------------------------------------
bool ww_erase_char(char c) {
    if ((uint8_t)c < 0x20 || (uint8_t)c > 0x7E) return ww_backspace();
    if (!move_carrier(false, WW_USPACES_PER_CHAR)) return false;

    uint16_t words[4] = {
        WW_ATTENTION,
        WW_OP_CORRECT,
        (uint16_t)(uint8_t)ww_ascii_to_printwheel[(uint8_t)c - 0x20],
        0x000                               // advance nothing after striking
    };
    if (!send_seq(words, 4)) return false;

    // The carrier is left standing on the character just erased, so the next
    // one printed replaces it.  move_carrier() already debited uspace_count.
    line_pop();
    return true;
}

bool ww_space(void) {
    if (!move_carrier(true, WW_USPACES_PER_CHAR)) return false;
    line_push(' ');
    return true;
}

bool ww_backspace(void) {
    if (uspace_count < WW_USPACES_PER_CHAR) return true;
    if (!move_carrier(false, WW_USPACES_PER_CHAR)) return false;
    line_pop();
    return true;
}

bool ww_micro_backspace(void) {
    if (uspace_count == 0) return true;
    return move_carrier(false, 1);
}

bool ww_horizontal_tab(uint8_t spaces) {
    if (spaces == 0) return true;
    if (!move_carrier(true, (uint16_t)spaces * WW_USPACES_PER_CHAR)) return false;
    for (uint8_t i = 0; i < spaces; i++) line_push(' ');
    return true;
}

bool ww_carriage_return(void) {
    if (uspace_count == 0) { line_len = 0; return true; }
    bool ok = move_carrier(false, uspace_count);
    uspace_count = 0;
    line_len = 0;
    return ok;
}

bool ww_linefeed(void)         { return move_paper(true,  WW_ULINES_PER_LINE); }
bool ww_reverse_linefeed(void) { return move_paper(false, WW_ULINES_PER_LINE); }
bool ww_paper_up(void)         { return move_paper(true,  WW_ULINES_PER_LINE / 2); }
bool ww_paper_down(void)       { return move_paper(false, WW_ULINES_PER_LINE / 2); }
bool ww_micro_up(void)         { return move_paper(true,  WW_ULINES_PER_LINE / 8); }
bool ww_micro_down(void)       { return move_paper(false, WW_ULINES_PER_LINE / 8); }

bool ww_spin(void) {
    uint16_t words[2] = { WW_ATTENTION, WW_OP_SPIN };
    return send_seq(words, 2);
}

// ---------------------------------------------------------------------------
bool ww_putc(char c) {
    bool was_cr = swallow_lf;
    swallow_lf = false;

    switch ((uint8_t)c) {
        case '\r':
            swallow_lf = true;
            return ww_carriage_return() && ww_linefeed();

        case '\n':
            if (was_cr) return true;        // second half of a CR LF pair
            return ww_carriage_return() && ww_linefeed();

        case '\t': {
            // Advance to the next eight-column tab stop.
            uint16_t col = ww_column();                 // 1-based
            uint8_t spaces = (uint8_t)(8 - ((col - 1) % 8));
            return ww_horizontal_tab(spaces);
        }

        case '\b':
            return ww_backspace();

        case 0x7F:                                      // DEL: back up and erase
            if (line_len == 0) return ww_backspace();   // nothing known to erase
            return ww_erase_char(line_buf[line_len - 1]);

        case '\a':                                      // BEL: spin the wheel
            return ww_spin();

        case ' ':
            return ww_space();

        default:
            if ((uint8_t)c >= 0x21 && (uint8_t)c <= 0x7E) {
                return ww_print_char(c, WW_ATTR_NONE);
            }
            return true;                                // ignore other controls
    }
}

// ---------------------------------------------------------------------------
// Keystroke decoder.
//
// The Function Board announces each keypress as a short command sequence, so a
// keystroke takes a minimum of three words to identify.  This is fed one
// Function Board word at a time and returns the ASCII character once a
// sequence completes.
// ---------------------------------------------------------------------------
static bool     expect_reply = false;
static uint8_t  keystate     = 0xFF;
static uint16_t last_word    = 0;

void ww_sniffer_reset(void) {
    expect_reply = false;
    keystate = 0xFF;
    last_word = 0;
}

// Control characters produced by Code+key combinations.  The Function Board
// reports the combination as opcode 0x00E followed by a scan code; bit 7 of
// that code is clear on a Wheelwriter 3 and set on a 6, so it is masked off.
static char code_key_to_ascii(uint16_t scan) {
    switch (scan & 0x07F) {
        case 0x002: return 0x11;    // Code+Q -> ^Q
        case 0x004: return 0x01;    // Code+A -> ^A
        case 0x006: return 0x1A;    // Code+Z -> ^Z
        case 0x00A: return 0x17;    // Code+W -> ^W
        case 0x00C: return 0x13;    // Code+S -> ^S
        case 0x00E: return 0x18;    // Code+X -> ^X
        case 0x012: return 0x05;    // Code+E -> ^E
        case 0x014: return 0x04;    // Code+D -> ^D
        case 0x016: return 0x03;    // Code+C -> ^C
        case 0x01A: return 0x12;    // Code+R -> ^R
        case 0x01B: return 0x14;    // Code+T -> ^T
        case 0x01C: return 0x06;    // Code+F -> ^F
        case 0x01D: return 0x07;    // Code+G -> ^G
        case 0x01E: return 0x16;    // Code+V -> ^V
        case 0x01F: return 0x02;    // Code+B -> ^B
        case 0x022: return 0x15;    // Code+U -> ^U
        case 0x023: return 0x19;    // Code+Y -> ^Y
        case 0x024: return 0x0A;    // Code+J -> ^J
        case 0x025: return 0x08;    // Code+H -> ^H
        case 0x026: return 0x0D;    // Code+M -> ^M
        case 0x02A: return 0x09;    // Code+I -> ^I
        case 0x02C: return 0x0B;    // Code+K -> ^K
        case 0x032: return 0x0F;    // Code+O -> ^O
        case 0x034: return 0x0C;    // Code+L -> ^L
        case 0x03A: return 0x10;    // Code+P -> ^P
        case 0x048: return 0x1B;    // Code+Mar Rel -> Escape
        case 0x04F: return WW_KEY_TOGGLE_MODE;  // Code+Erase
        case 0x076: return 0x0E;    // Code+N -> ^N
        default:    return 0;
    }
}

static char decode_function_word(uint16_t word) {
    char result = 0;

    switch (keystate) {
        case 0xFF:                              // waiting for a command to open
            if (word == WW_ATTENTION) keystate = 0xFE;
            break;

        case 0xFE:                              // attention received
            switch (word) {
                case WW_OP_PRINT:      keystate = 0x30; break;
                case WW_OP_VERTICAL:   keystate = 0x50; break;
                case WW_OP_HORIZONTAL: keystate = 0x60; break;
                case WW_OP_CODE_KEY:   keystate = 0xE0; break;
                default:               keystate = 0xFF; break;
            }
            break;

        case 0x30:                              // printwheel code is next
            keystate = 0x31;
            break;

        case 0x31:                              // then the microspace advance
            keystate = 0xFF;
            if (last_word >= 1 && last_word <= 96) {
                result = ww_printwheel_to_ascii[last_word - 1];
                if (result) line_push(result);
            }
            // The typewriter is printing this itself, so track the carrier.
            uspace_count += word;
            break;

        case 0x50:                              // vertical movement
            keystate = 0xFF;
            // A full line up is how the C Rtn key shows up.
            if (((word & 0x1F) == WW_ULINES_PER_LINE) && (word & 0x080)) {
                result = '\r';
                line_len = 0;
            }
            break;

        case 0x60:                              // horizontal movement, direction
            // Bit 7 is the direction; the low three bits are the top of the
            // distance, which the next word completes.
            keystate = (word & 0x080) ? 0x61 : 0x62;
            break;

        case 0x61: {                            // ...to the right
            keystate = 0xFF;
            uint16_t dist = (uint16_t)(((last_word & 0x007) << 8) | word);
            uspace_count += dist;
            if (dist == WW_USPACES_PER_CHAR) {
                result = ' ';
            } else if (dist > WW_USPACES_PER_CHAR && dist < WW_USPACES_PER_CHAR * 10) {
                result = '\t';
            }
            for (uint16_t i = 0; i < dist / WW_USPACES_PER_CHAR; i++) line_push(' ');
            break;
        }

        case 0x62: {                            // ...to the left
            keystate = 0xFF;
            uint16_t dist = (uint16_t)(((last_word & 0x007) << 8) | word);
            if (dist == WW_USPACES_PER_CHAR) result = '\b';

            if (dist >= uspace_count) {         // reached the left margin
                uspace_count = 0;
                line_len = 0;
            } else {
                uspace_count = (uint16_t)(uspace_count - dist);
                for (uint16_t i = 0; i < dist / WW_USPACES_PER_CHAR; i++) line_pop();
            }
            break;
        }

        case 0xE0:                              // Code+key combination
            keystate = 0xFF;
            result = code_key_to_ascii(word);
            break;

        default:
            keystate = 0xFF;
            break;
    }

    last_word = word;
    return result;
}

char ww_sniffer_feed(uint16_t word) {
    // Only the attention word has bit 8 set, so it re-anchors which board is
    // speaking even if we joined the conversation mid-command.
    if (word & 0x100) {
        expect_reply = true;
        return decode_function_word(word);
    }
    if (expect_reply) {
        expect_reply = false;       // this is the other board's acknowledge
        return 0;
    }
    expect_reply = true;
    return decode_function_word(word);
}
