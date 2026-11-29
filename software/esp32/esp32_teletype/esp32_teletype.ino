// ---------------------------------------------------------------------------
// IBM Wheelwriter teletype, ESP32 edition.
//
// The ESP32 taps the Wheelwriter's expansion-port bus: it listens to the
// commands the Function Board sends when keys are pressed, turns them back
// into ASCII and forwards them to the host over USB serial; and it turns ASCII
// coming back from the host into print commands on the same bus.  The result
// behaves like a teletype -- the typewriter is both the keyboard and the
// printer, and the host sees an ordinary serial TTY.
//
// Because we are tapped onto the bus rather than interposed in it, the
// typewriter still prints what you type all by itself.  Local echo is
// therefore free, and the host must not echo back what it receives or every
// character will be struck twice.
//
// Control keys from the host:
//      ^]  toggle the raw bus monitor (dump every 9-bit word as hex)
//      ^\  switch bus arbitration between "timed" and "protocol"
//      ^_  print a status line
//
// See README.md in this directory for the bus protocol and the wiring.
// ---------------------------------------------------------------------------

#include "ww_bus.h"
#include "ww_protocol.h"

#define HOST_BAUD       115200

#define KEY_MONITOR     0x1D        // ^]
#define KEY_ARB         0x1C        // ^backslash
#define KEY_STATUS      0x1F        // ^_

// Printing a character takes several acknowledged words, and a carriage return
// waits on the carrier motor.  Bound how long one pass through loop() will
// spend printing so that keystrokes are still drained promptly.
#define TX_BUDGET_US    50000UL

static bool monitor_mode = false;

// ---------------------------------------------------------------------------
static void dump_word(uint16_t word) {
    if (monitor_mode) Serial.printf("[%03X]", word);
}

static void status(void) {
    Serial.printf("\r\n# arbitration %s | monitor %s | framing errors %u"
                  " | bus waits %u, timeouts %u | column %u\r\n",
                  ww_bus_arbitration_name(),
                  monitor_mode ? "on" : "off",
                  (unsigned)ww_bus_framing_errors(),
                  (unsigned)ww_arb_waits(),
                  (unsigned)ww_arb_timeouts(),
                  (unsigned)ww_column());
}

// ---------------------------------------------------------------------------
void setup() {
    Serial.begin(HOST_BAUD);
    ww_bus_init();
    ww_protocol_init();
    ww_set_word_monitor(dump_word);

    Serial.println();
    Serial.println("# Wheelwriter teletype ready.");
    Serial.printf("# bus %lu baud, 9 data bits; read on GPIO%d, driven on GPIO%d\r\n",
                  WW_BAUD, (int)WW_RX_PIN, (int)WW_TX_PIN);
    Serial.println("# ^] bus monitor   ^\\ arbitration mode   ^_ status");
    status();
}

// ---------------------------------------------------------------------------
// Hand decoded keystrokes to the host.
// ---------------------------------------------------------------------------
static void poll_bus(void) {
    ww_pump();

    char c;
    while (ww_getkey(&c)) {
        if ((uint8_t)c == WW_KEY_TOGGLE_MODE) {         // Code+Erase
            monitor_mode = !monitor_mode;
            status();
        } else if (c == '\r') {
            Serial.print("\r\n");                       // C Rtn reads as newline
        } else {
            Serial.write((uint8_t)c);
        }
    }
}

// ---------------------------------------------------------------------------
// Print whatever the host has sent, for as long as the time budget allows.
// ---------------------------------------------------------------------------
static void poll_host(void) {
    uint32_t start = micros();

    while (Serial.available() > 0) {
        int ch = Serial.read();
        if (ch < 0) break;

        switch (ch) {
            case KEY_MONITOR:
                monitor_mode = !monitor_mode;
                status();
                continue;

            case KEY_ARB:
                ww_bus_set_arbitration(
                    ww_bus_arbitration() == WW_ARB_PROTOCOL ? WW_ARB_TIMED
                                                            : WW_ARB_PROTOCOL);
                ww_arb_reset_stats();
                status();
                continue;

            case KEY_STATUS:
                status();
                continue;
        }

        if (!ww_putc((char)ch)) {
            Serial.printf("\r\n# bus unavailable printing 0x%02X\r\n", ch);
            // Stop here rather than spending the timeout again on every
            // character still buffered.
            break;
        }

        if (micros() - start >= TX_BUDGET_US) break;
    }
}

// ---------------------------------------------------------------------------
void loop() {
    poll_bus();
    poll_host();
}
