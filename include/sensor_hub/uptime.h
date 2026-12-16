#ifndef SENSOR_HUB_UPTIME_H
#define SENSOR_HUB_UPTIME_H

#include <stdint.h>

/* One owner, initialized to zero at boot. Observe the 1 kHz tick at least
 * once per 2^32 ms. Unsigned subtraction handles a wrap between samples. */
static inline uint64_t hub_extend_tick_ms(uint64_t previous_ms, uint32_t tick) {
    const uint32_t elapsed = tick - (uint32_t)previous_ms;
    return previous_ms + elapsed;
}

#endif
