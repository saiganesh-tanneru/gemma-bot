#pragma once

#include <stdint.h>

/* Debounce for AXP2101 isVbusIn()/isCharging(). At least 100 ms.
 * The serial hook bypasses this on purpose; see the firmware README. */

#define GEMMA_CHARGE_DEBOUNCE_MS 100u

typedef struct {
    int stable;
    int candidate;
    uint32_t hold_ms;
} gemma_charge_db_t;

void gemma_charge_db_init(gemma_charge_db_t *d, int initial);
int gemma_charge_db_apply(gemma_charge_db_t *d, int sample, uint32_t dt_ms);
