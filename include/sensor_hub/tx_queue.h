#ifndef HUB_TX_QUEUE_H
#define HUB_TX_QUEUE_H
#include <stddef.h>
#include <stdint.h>
#include "sensor_hub/config.h"

/* Single producer reserves a free tail, copies outside the critical section,
 * then publishes. The consumer may retire the head during that copy. */
#define HUB_TX_SLOTS 3U
typedef struct {
    uint8_t bytes[HUB_TELEMETRY_BUFFER_SIZE];
    uint16_t length;
    uint32_t submitted;
} HubTxFrame;
typedef struct {
    HubTxFrame slots[HUB_TX_SLOTS];
    volatile unsigned head, count;
} HubTxQueue;

static inline HubTxFrame *hub_tx_tail(HubTxQueue *q) {
    return q->count == HUB_TX_SLOTS ? NULL :
        &q->slots[(q->head + q->count) % HUB_TX_SLOTS];
}
static inline HubTxFrame *hub_tx_head(HubTxQueue *q) {
    return q->count ? &q->slots[q->head] : NULL;
}
static inline void hub_tx_pop(HubTxQueue *q) {
    if (q->count) {
        q->head = (q->head + 1U) % HUB_TX_SLOTS;
        q->count--;
    }
}
#endif
