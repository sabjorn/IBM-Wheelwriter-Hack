// Host stub: just enough of driver/rmt.h for ww_bus.h to parse.
#pragma once
#include <cstdint>
typedef enum { RMT_CHANNEL_0, RMT_CHANNEL_1, RMT_CHANNEL_2, RMT_CHANNEL_3,
               RMT_CHANNEL_4, RMT_CHANNEL_5, RMT_CHANNEL_6, RMT_CHANNEL_7 } rmt_channel_t;
typedef enum { GPIO_NUM_5 = 5, GPIO_NUM_23 = 23 } gpio_num_t;
