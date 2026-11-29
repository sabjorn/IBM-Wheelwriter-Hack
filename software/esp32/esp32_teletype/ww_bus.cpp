#include "ww_bus.h"
#include "ww_codec.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"

// One frame plus a short gap, two bit slots per rmt_item32_t.
#define WW_TOTAL_SLOTS      (WW_FRAME_SLOTS + 1)
#define WW_TX_ITEMS         (WW_TOTAL_SLOTS / 2)
#define WW_TX_GAP_TICKS     640             // ~16 us, about three bit times

static rmt_item32_t    tx_items[WW_TX_ITEMS];
static RingbufHandle_t rx_ringbuf = NULL;
static ww_arb_mode_t   arb_mode   = WW_ARB_DEFAULT;

void ww_bus_set_arbitration(ww_arb_mode_t mode) { arb_mode = mode; }
ww_arb_mode_t ww_bus_arbitration(void)          { return arb_mode; }
const char *ww_bus_arbitration_name(void) {
    return arb_mode == WW_ARB_PROTOCOL ? "protocol" : "timed";
}

// ---------------------------------------------------------------------------
void ww_bus_init(void) {
    ww_codec_reset();

    rmt_config_t tx = {};
    tx.channel                  = WW_TX_CHANNEL;
    tx.gpio_num                 = WW_TX_PIN;
    tx.clk_div                  = WW_RMT_CLK_DIV;
    tx.mem_block_num            = WW_TX_MEM_BLOCKS;
    tx.rmt_mode                 = RMT_MODE_TX;
    tx.tx_config.loop_en        = false;
    tx.tx_config.carrier_en     = false;
    tx.tx_config.idle_output_en = true;
    // Holding the pin low keeps the MOSFET off, which lets the bus idle high.
    tx.tx_config.idle_level     = RMT_IDLE_LEVEL_LOW;
    ESP_ERROR_CHECK(rmt_config(&tx));
    ESP_ERROR_CHECK(rmt_driver_install(WW_TX_CHANNEL, 0, 0));

    rmt_config_t rx = {};
    rx.channel                       = WW_RX_CHANNEL;
    rx.gpio_num                      = WW_RX_PIN;
    rx.clk_div                       = WW_RMT_CLK_DIV;
    rx.mem_block_num                 = WW_RX_MEM_BLOCKS;
    rx.rmt_mode                      = RMT_MODE_RX;
    // End a capture after 150 us without an edge.  This has to exceed the
    // longest run the bus ever holds, which is the all-zeros acknowledge: a
    // start bit plus nine zero data bits is ten low bit times, 53.3 us.
    rx.rx_config.idle_threshold      = 6000;
    // Drop edges closer together than 1 us; a bit is 5.3 us.
    rx.rx_config.filter_en           = true;
    rx.rx_config.filter_ticks_thresh = 40;
    ESP_ERROR_CHECK(rmt_config(&rx));
    ESP_ERROR_CHECK(rmt_driver_install(WW_RX_CHANNEL, 4096, 0));
    ESP_ERROR_CHECK(rmt_get_ringbuf_handle(WW_RX_CHANNEL, &rx_ringbuf));
    ESP_ERROR_CHECK(rmt_rx_start(WW_RX_CHANNEL, true));

    // The capture channel reads the pin through the GPIO matrix, which does
    // not stop the pin from also being read directly.  Arbitration and the
    // acknowledge handshake poll it that way.
    gpio_set_direction(WW_RX_PIN, GPIO_MODE_INPUT);
}

// ---------------------------------------------------------------------------
bool ww_bus_is_high(void) {
    int level = gpio_get_level(WW_RX_PIN);
#if WW_RX_INVERTED
    level = !level;
#endif
    return level != 0;
}

uint32_t ww_bus_framing_errors(void) {
    return ww_codec_framing_errors();
}

// ---------------------------------------------------------------------------
// Feed one captured run to the codec, converting pin polarity to bus polarity.
// ---------------------------------------------------------------------------
static inline void feed_run(uint8_t level, uint32_t ticks) {
#if WW_RX_INVERTED
    level = level ? 0 : 1;
#endif
    ww_codec_run(level, ticks);
}

// ---------------------------------------------------------------------------
// Move everything the capture channel has produced into the codec.  Each chunk
// the peripheral hands us begins where the bus left the idle state, so it is a
// reliable place to resync frame assembly.
// ---------------------------------------------------------------------------
static void rx_drain(void) {
    size_t rx_size = 0;
    rmt_item32_t *items;

    while ((items = (rmt_item32_t *)xRingbufferReceive(rx_ringbuf, &rx_size, 0)) != NULL) {
        size_t count = rx_size / sizeof(rmt_item32_t);

        ww_codec_resync();
        for (size_t i = 0; i < count; i++) {
            feed_run(items[i].level0, items[i].duration0);
            if (items[i].duration0 == 0) break;         // end-of-capture marker
            feed_run(items[i].level1, items[i].duration1);
            if (items[i].duration1 == 0) break;
        }
        vRingbufferReturnItem(rx_ringbuf, (void *)items);
    }
}

// ---------------------------------------------------------------------------
bool ww_bus_wait_free(uint32_t idle_us, uint32_t timeout_us) {
    uint32_t start = micros();
    uint32_t high_since = start;

    for (;;) {
        uint32_t now = micros();
        if (!ww_bus_is_high()) {
            high_since = now;                           // somebody is talking
            if (now - start >= timeout_us) return false;
        } else if (now - high_since >= idle_us) {
            return true;
        } else if (now - start >= timeout_us) {
            return false;
        }
    }
}

// ---------------------------------------------------------------------------
bool ww_bus_wait_ack(uint32_t timeout_us) {
    uint32_t start = micros();

    // The other board pulls the bus low for the start bit of its reply...
    while (ww_bus_is_high()) {
        if (micros() - start >= timeout_us) return false;
    }
    // ...and releases it once the reply is complete.
    start = micros();
    while (!ww_bus_is_high()) {
        if (micros() - start >= timeout_us) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Build the bit slots for one frame.  These are pin levels, so they are
// inverted relative to the bus: driving the pin high turns the MOSFET on,
// which pulls the bus low.
// ---------------------------------------------------------------------------
static void build_frame(uint16_t word) {
    uint8_t  levels[WW_TOTAL_SLOTS];
    uint32_t durations[WW_TOTAL_SLOTS];

    levels[0]    = 1;                               // start bit: bus pulled low
    durations[0] = ww_codec_slot_ticks(0);

    for (uint8_t i = 0; i < 9; i++) {               // 9 data bits, LSB first
        uint8_t bus_bit = (uint8_t)((word >> i) & 1u);
        levels[1 + i]    = bus_bit ? 0 : 1;
        durations[1 + i] = ww_codec_slot_ticks(1 + i);
    }

    levels[10]    = 0;                              // stop bit: bus released
    durations[10] = ww_codec_slot_ticks(10);

    levels[11]    = 0;                              // inter-word gap
    durations[11] = WW_TX_GAP_TICKS;

    for (uint8_t i = 0; i < WW_TX_ITEMS; i++) {
        tx_items[i].level0    = levels[2 * i];
        tx_items[i].duration0 = durations[2 * i];
        tx_items[i].level1    = levels[2 * i + 1];
        tx_items[i].duration1 = durations[2 * i + 1];
    }
}

// ---------------------------------------------------------------------------
bool ww_bus_send(uint16_t word) {
    if (!ww_bus_wait_free(WW_BUS_FREE_US, WW_BUS_FREE_TIMEOUT_US)) return false;

    build_frame(word);
    return rmt_write_items(WW_TX_CHANNEL, tx_items, WW_TX_ITEMS, true) == ESP_OK;
}

bool ww_bus_send_wait(uint16_t word) {
    if (!ww_bus_send(word)) return false;
    if (!ww_bus_wait_ack(WW_ACK_TIMEOUT_US)) return false;
#if WW_POST_WORD_DELAY_US > 0
    delayMicroseconds(WW_POST_WORD_DELAY_US);
#endif
    return true;
}

// ---------------------------------------------------------------------------
bool ww_bus_recv(uint16_t *word) {
    if (ww_codec_pop(word)) return true;
    rx_drain();
    return ww_codec_pop(word);
}

// ---------------------------------------------------------------------------
void ww_bus_rx_flush(void) {
    size_t rx_size = 0;
    void *items;
    while ((items = xRingbufferReceive(rx_ringbuf, &rx_size, 0)) != NULL) {
        vRingbufferReturnItem(rx_ringbuf, items);
    }
    ww_codec_flush();
}
