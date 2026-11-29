// Minimal Arduino shim so the protocol/bus logic can be exercised on the host.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
static inline uint32_t micros() { return 0; }
static inline void delayMicroseconds(uint32_t) {}
