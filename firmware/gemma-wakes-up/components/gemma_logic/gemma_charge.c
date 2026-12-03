#include "gemma_charge.h"

void gemma_charge_db_init(gemma_charge_db_t *d, int initial)
{
    d->stable = initial ? 1 : 0;
    d->candidate = d->stable;
    d->hold_ms = 0;
}

int gemma_charge_db_apply(gemma_charge_db_t *d, int sample, uint32_t dt_ms)
{
    sample = sample ? 1 : 0;
    if (sample == d->stable) {
        d->candidate = sample;
        d->hold_ms = 0;
        return d->stable;
    }
    if (sample != d->candidate) {
        d->candidate = sample;
        d->hold_ms = 0;
    }
    d->hold_ms += dt_ms;
    if (d->hold_ms >= GEMMA_CHARGE_DEBOUNCE_MS) {
        d->stable = d->candidate;
        d->hold_ms = 0;
    }
    return d->stable;
}
