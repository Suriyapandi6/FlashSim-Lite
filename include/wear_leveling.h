#ifndef FLASHSIM_WEAR_LEVELING_H
#define FLASHSIM_WEAR_LEVELING_H

#include "ftl.h"

/* Evaluation controls; adjust these to change the wear-leveling cadence. */
#define WEAR_LEVELING_INTERVAL 10000L
#define WEAR_LEVELING_MIN_AGE 2000L
#define WEAR_LEVELING_START_WRITE 250000L

/*
 * Force-relocates valid data out of long-untouched, low-erase-count blocks
 * so they fold back into the write rotation instead of GC ignoring them.
 */
/* Returns 1 if a block was leveled, 0 if none was eligible, or -1 on error. */
int wear_leveling_run(struct ftl *ftl);

/* Fills out[num_blocks] with per-block erase counts for histogram output. */
void wear_leveling_erase_histogram(struct ftl *ftl, int *out);

#endif
