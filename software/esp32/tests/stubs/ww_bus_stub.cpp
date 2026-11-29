// Stubs for the bus layer.  The decoder and arbitration tests never put a word
// on a real wire; stub_arb_mode lets a test choose which arbitration strategy
// ww_protocol sees.
#include "../../esp32_teletype/ww_bus.h"

uint32_t fake_micros = 0;

ww_arb_mode_t stub_arb_mode = WW_ARB_PROTOCOL;
ww_arb_mode_t ww_bus_arbitration(void) { return stub_arb_mode; }

bool ww_bus_send_wait(uint16_t) { return true; }
bool ww_bus_send(uint16_t) { return true; }
bool ww_bus_wait_free(uint32_t, uint32_t) { return true; }
bool ww_bus_recv(uint16_t *) { return false; }   // no traffic unless injected
void ww_bus_rx_flush(void) {}
