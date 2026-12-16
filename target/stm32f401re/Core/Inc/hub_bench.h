#ifndef HUB_BENCH_H
#define HUB_BENCH_H
#include <stdint.h>

/* Fixed debugger snapshot. Record the first 10 seconds without printf overhead. */
typedef struct {
    uint32_t intervals, jitter_us[999], acquisition_misses, raw_peak, raw_drops;
    uint32_t transfers, uart_busy_us[100], latency_us[100], tx_peak, tx_drops;
    uint32_t telemetry_cycles, timer_overruns;
} HubBench;
extern volatile HubBench hub_bench;
#endif
