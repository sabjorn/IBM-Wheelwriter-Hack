// Minimal Arduino shim so the framing and command layers can be exercised on
// the host.  micros() is a fake clock that creeps forward 1 us per call, so
// that timeout loops terminate; tests needing a specific elapsed time add to
// fake_micros directly.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

extern uint32_t fake_micros;
static inline uint32_t micros() { return fake_micros++; }
static inline void delayMicroseconds(uint32_t us) { fake_micros += us; }
