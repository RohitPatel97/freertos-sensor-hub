#include "sensor_hub/tx_queue.h"
#undef NDEBUG
#include <assert.h>
#include <string.h>

int main(void) {
    HubTxQueue q = {0};
    for (int pass = 0; pass < 10; ++pass) {
        assert(!hub_tx_head(&q));
        for (unsigned n = 0; n < HUB_TX_SLOTS; n++) {
            HubTxFrame *tail = hub_tx_tail(&q);
            assert(tail);
            memset(tail->bytes, n, sizeof(tail->bytes));
            q.count++;
        }
        assert(!hub_tx_tail(&q));
        assert(hub_tx_head(&q)->bytes[0] == 0U);
        hub_tx_pop(&q);
        HubTxFrame *reserved = hub_tx_tail(&q);
        hub_tx_pop(&q); /* Simulate a completion while the producer copies. */
        assert(reserved == hub_tx_tail(&q));
        reserved->bytes[0] = 3U;
        q.count++;
        assert(hub_tx_head(&q)->bytes[0] == 2U);
        hub_tx_pop(&q);
        assert(hub_tx_head(&q)->bytes[0] == 3U);
        hub_tx_pop(&q);
    }
    return 0;
}
