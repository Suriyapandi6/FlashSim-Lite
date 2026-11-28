#include <stddef.h>

#include "workload.h"

/* Small local PRNG so generation is reproducible and does not alter rand(). */
static unsigned int next_random(unsigned int *state)
{
    unsigned int x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

/* Rejection sampling avoids the modulo bias of random_value % bound. */
static unsigned int random_below(unsigned int *state, unsigned int bound)
{
    unsigned int threshold = (unsigned int)(-bound) % bound;
    unsigned int value;

    do {
        value = next_random(state);
    } while (value < threshold);

    return value % bound;
}

int workload_generate(int *lbas, int num_lbas, enum workload_type type,
                      long num_writes, double hot_fraction,
                      double hot_region_fraction, unsigned int seed)
{
    if (lbas == NULL || num_lbas <= 0 || num_writes < 0 ||
        (type != WORKLOAD_UNIFORM && type != WORKLOAD_HOTCOLD)) {
        return -1;
    }

    if (type == WORKLOAD_HOTCOLD &&
        (num_lbas < 2 || hot_fraction < 0.0 || hot_fraction > 1.0 ||
         hot_region_fraction <= 0.0 || hot_region_fraction >= 1.0)) {
        return -1;
    }

    unsigned int state = seed;
    /* xorshift32 has a zero fixed point; map that seed to a fixed nonzero one. */
    if (state == 0) {
        state = 0x6D2B79F5U;
    }

    int hot_lbas = 0;
    if (type == WORKLOAD_HOTCOLD) {
        hot_lbas = (int)(num_lbas * hot_region_fraction);
        if (hot_lbas < 1) {
            hot_lbas = 1;
        } else if (hot_lbas >= num_lbas) {
            hot_lbas = num_lbas - 1;
        }
    }

    for (long i = 0; i < num_writes; i++) {
        if (type == WORKLOAD_UNIFORM) {
            lbas[i] = (int)random_below(&state, (unsigned int)num_lbas);
        } else {
            double selection = (double)next_random(&state) / 4294967296.0;
            if (selection < hot_fraction) {
                lbas[i] = (int)random_below(&state, (unsigned int)hot_lbas);
            } else {
                int cold_lbas = num_lbas - hot_lbas;
                lbas[i] = hot_lbas +
                    (int)random_below(&state, (unsigned int)cold_lbas);
            }
        }
    }

    return 0;
}
