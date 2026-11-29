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
// See README.md in this directory for the bus protocol and the wiring.
// ---------------------------------------------------------------------------

#include "ww_bus.h"
#include "ww_protocol.h"

#define HOST_BAUD       115200

// Printing a character takes four acknowledged words, and a carriage return
// waits on the carrier motor.  Bound how long one pass through loop() will
// spend printing so that keystrokes are still drained promptly.
#define TX_BUDGET_US    50000UL

// Set true to also dump every raw bus word as hex, which is what you want when
// checking wiring or decoding a command that is not understood yet.
static bool monitor_mode = false;

// ---------------------------------------------------------------------------
void setup() {
    Serial.begin(HOST_BAUD);
    ww_bus_init();
    ww_protocol_init();

    Serial.println();
    Serial.println("# Wheelwriter teletype ready.");
    Serial.printf("# bus %lu baud, 9 data bits; read on GPIO%d, driven on GPIO%d\r\n",
                  WW_BAUD, (int)WW_RX_PIN, (int)WW_TX_PIN);
    Serial.println("# Send ^] (or press Code+Erase) to toggle the raw bus monitor.");
}

// ---------------------------------------------------------------------------
// Drain everything the bus has produced, decode keystrokes and hand them to
// the host.
// ---------------------------------------------------------------------------
static void poll_bus(void) {
    uint16_t word;

    while (ww_bus_recv(&word)) {
        if (monitor_mode) {
            Serial.printf("[%03X]", word);
        }

        char c = ww_sniffer_feed(word);
        if (c == 0) continue;

        if ((uint8_t)c == WW_KEY_TOGGLE_MODE) {     // Code+Erase
            monitor_mode = !monitor_mode;
            Serial.printf("\r\n# monitor %s, framing errors %u\r\n",
                          monitor_mode ? "on" : "off",
                          (unsigned)ww_bus_framing_errors());
            continue;
        }

        if (c == '\r') {
            Serial.print("\r\n");                   // C Rtn reads as a newline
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
        int ch = Serial.peek();
        if (ch < 0) break;

        if (ch == 0x1D) {                           // ^] toggles the monitor
            Serial.read();
            monitor_mode = !monitor_mode;
            Serial.printf("\r\n# monitor %s, framing errors %u\r\n",
                          monitor_mode ? "on" : "off",
                          (unsigned)ww_bus_framing_errors());
            continue;
        }

        Serial.read();
        bool ok = ww_putc((char)ch);

        // Our own transmissions and the replies to them come back through the
        // capture channel.  Drop them so they are not decoded as keystrokes.
        ww_bus_rx_flush();
        ww_sniffer_reset();

        if (!ok) {
            Serial.printf("\r\n# bus timeout printing 0x%02X\r\n", ch);
            // The sequence may have been left half-sent; let the bus settle,
            // and stop here rather than spending the acknowledge timeout again
            // on every character still buffered.
            ww_bus_wait_free(WW_BUS_FREE_US, WW_BUS_FREE_TIMEOUT_US);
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
