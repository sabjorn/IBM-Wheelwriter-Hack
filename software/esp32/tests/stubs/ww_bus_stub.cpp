// Stubs for the bus layer: the sniffer/decoder tests never transmit.
#include <cstdint>
bool ww_bus_send_wait(uint16_t) { return true; }
bool ww_bus_send(uint16_t) { return true; }
bool ww_bus_wait_free(uint32_t, uint32_t) { return true; }
