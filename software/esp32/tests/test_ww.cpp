// Exercises the real ww_codec and ww_protocol sources on the host:
//  1. round-trip: TX slot timings -> runs -> decoder -> same word back
//  2. real oscilloscope captures -> decoder -> sniffer -> expected character
#include "../esp32_teletype/ww_codec.h"
#include "../esp32_teletype/ww_protocol.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { \
    printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

// ---------------------------------------------------------------------------
// Build the on-the-wire runs for one word exactly the way ww_bus.cpp does,
// then feed them back through the decoder.
// ---------------------------------------------------------------------------
static void emit_word_runs(uint16_t word, std::vector<std::pair<uint8_t,uint32_t>> &runs) {
    uint8_t  levels[WW_FRAME_SLOTS];
    uint32_t durs[WW_FRAME_SLOTS];

    levels[0] = 0;                                      // start bit, bus low
    durs[0]   = ww_codec_slot_ticks(0);
    for (int i = 0; i < 9; i++) {
        levels[1 + i] = (word >> i) & 1u;               // data, LSB first
        durs[1 + i]   = ww_codec_slot_ticks(1 + i);
    }
    levels[10] = 1;                                     // stop bit, bus high
    durs[10]   = ww_codec_slot_ticks(10);

    // Coalesce equal adjacent levels, which is what a capture unit records.
    for (int i = 0; i < WW_FRAME_SLOTS; i++) {
        if (!runs.empty() && runs.back().first == levels[i]) runs.back().second += durs[i];
        else runs.push_back({levels[i], durs[i]});
    }
}

static void test_roundtrip(void) {
    printf("round-trip of all 512 words through slot timings and the decoder\n");
    for (uint16_t w = 0; w < 512; w++) {
        std::vector<std::pair<uint8_t,uint32_t>> runs;
        emit_word_runs(w, runs);
        runs.push_back({1, 6000});                      // trailing idle

        ww_codec_reset();
        for (auto &r : runs) ww_codec_run(r.first, r.second);

        uint16_t got = 0xFFFF;
        bool have = ww_codec_pop(&got);
        CHECK(have && got == w, "word 0x%03X decoded as 0x%03X (have=%d)", w, got, (int)have);
    }
    printf("  frame slot ticks:");
    for (int i = 0; i < WW_FRAME_SLOTS; i++) printf(" %u", ww_codec_slot_ticks(i));
    uint32_t total = 0;
    for (int i = 0; i < WW_FRAME_SLOTS; i++) total += ww_codec_slot_ticks(i);
    printf("\n  frame total %u ticks = %.3f us (ideal %.3f)\n",
           total, total * 1e6 / WW_CODEC_TICK_HZ, WW_FRAME_SLOTS * 1e6 / (double)WW_BAUD);
    CHECK(ww_codec_framing_errors() == 0, "framing errors during round-trip");
}

// ---------------------------------------------------------------------------
// Back-to-back words with no idle between them.
// ---------------------------------------------------------------------------
static void test_back_to_back(void) {
    printf("back-to-back frames with no inter-word idle\n");
    const uint16_t seq[] = {0x121, 0x000, 0x003, 0x001, 0x00A, 0x1FF, 0x000};
    std::vector<std::pair<uint8_t,uint32_t>> runs;
    for (uint16_t w : seq) emit_word_runs(w, runs);
    runs.push_back({1, 6000});

    ww_codec_reset();
    for (auto &r : runs) ww_codec_run(r.first, r.second);

    for (uint16_t want : seq) {
        uint16_t got = 0xFFFF;
        bool have = ww_codec_pop(&got);
        CHECK(have && got == want, "expected 0x%03X, got 0x%03X (have=%d)", want, got, (int)have);
    }
    uint16_t extra;
    CHECK(!ww_codec_pop(&extra), "decoder produced an extra word 0x%03X", extra);
    CHECK(ww_codec_framing_errors() == 0, "framing errors on back-to-back frames");
}

// ---------------------------------------------------------------------------
// A real Siglent capture: threshold it, run-length encode it at the codec's
// tick rate, and push it through the decoder and the keystroke sniffer.
// ---------------------------------------------------------------------------
static void test_capture(const char *path, char expect_char, const char *label) {
    printf("capture %s (%s)\n", path, label);
    FILE *f = fopen(path, "r");
    if (!f) { printf("  SKIP: cannot open\n"); return; }

    char line[256];
    double sample_interval = 0;
    for (int i = 0; i < 11 && fgets(line, sizeof line, f); i++) {
        if (!strncmp(line, "Sample Interval", 15)) {
            const char *colon = strchr(line, ':');
            if (colon) sample_interval = atof(colon + 1);
        }
    }
    fgets(line, sizeof line, f);                        // "Second,Volt"
    CHECK(sample_interval > 0, "no sample interval in header");
    if (sample_interval <= 0) { fclose(f); return; }

    // Run-length encode the thresholded signal, converting sample counts into
    // codec ticks.
    ww_codec_reset();
    ww_sniffer_reset();
    std::string decoded;
    std::vector<uint16_t> words;

    int cur = -1;
    long run = 0;
    double ticks_per_sample = sample_interval * WW_CODEC_TICK_HZ;

    auto flush_run = [&](void) {
        if (cur < 0 || run == 0) return;
        ww_codec_run((uint8_t)cur, (uint32_t)(run * ticks_per_sample + 0.5));
        uint16_t w;
        while (ww_codec_pop(&w)) {
            words.push_back(w);
            char c = ww_sniffer_feed(w);
            if (c) decoded.push_back(c);
        }
    };

    while (fgets(line, sizeof line, f)) {
        const char *comma = strchr(line, ',');
        if (!comma) continue;
        int level = atof(comma + 1) > 2.0 ? 1 : 0;
        if (level == cur) { run++; continue; }
        flush_run();
        cur = level;
        run = 1;
    }
    flush_run();
    fclose(f);

    printf("  %zu words:", words.size());
    for (uint16_t w : words) printf(" %03X", w);
    printf("\n  framing errors: %u\n", ww_codec_framing_errors());
    printf("  decoded: \"%s\"\n", decoded.c_str());

    CHECK(ww_codec_framing_errors() == 0, "framing errors decoding a real capture");
    CHECK(decoded.find(expect_char) != std::string::npos,
          "expected to decode '%c', got \"%s\"", expect_char, decoded.c_str());
}

// ---------------------------------------------------------------------------
// The two translation tables must agree with each other.
// ---------------------------------------------------------------------------
static void test_tables(void) {
    printf("printwheel translation tables\n");

    // Codes 65 and 71 are transposed between the two upstream tables; which
    // one is right depends on the printwheel, so the round-trip is allowed to
    // break there.  See the note above the tables in ww_protocol.cpp.
    auto known_ambiguous = [](uint8_t code) { return code == 65 || code == 71; };

    int ambiguous = 0, oneway = 0, checked = 0;
    for (int c = 0x20; c <= 0x7E; c++) {
        uint8_t code = (uint8_t)ww_ascii_to_printwheel[c - 0x20];
        if (code == 0) continue;                        // not on this printwheel
        CHECK(code >= 1 && code <= 96, "'%c' maps to out-of-range code %u", c, code);

        char back = ww_printwheel_to_ascii[code - 1];
        if (back == 0) { oneway++; continue; }          // glyph with no ASCII name
        if (known_ambiguous(code)) { ambiguous++; continue; }
        checked++;
        CHECK(back == (char)c, "'%c' -> code %u -> '%c' (round-trip broken)", c, code, back);
    }
    printf("  %d codes round-trip, %d one-way, %d known ambiguous\n",
           checked, oneway, ambiguous);
    CHECK(ambiguous == 2, "expected exactly 2 known-ambiguous codes, found %d", ambiguous);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    char a[512], b[512];
    snprintf(a, sizeof a, "%s/a.csv", dir);
    snprintf(b, sizeof b, "%s/b.csv", dir);

    test_roundtrip();
    test_back_to_back();
    test_tables();
    test_capture(a, 'a', "the letter a typed on the keyboard");
    test_capture(b, 'b', "the letter b typed on the keyboard");

    printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
