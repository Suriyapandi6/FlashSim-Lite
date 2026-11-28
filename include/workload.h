#ifndef FLASHSIM_WORKLOAD_H
#define FLASHSIM_WORKLOAD_H

#include "ftl.h"

enum workload_type { WORKLOAD_UNIFORM, WORKLOAD_HOTCOLD };

/*
 * Fills lbas with num_writes generated logical addresses in [0, num_lbas).
 * A fixed seed reproduces the same sequence. For HOTCOLD, the hot region is
 * the first hot_region_fraction of the LBA space and receives hot_fraction
 * of writes. Returns 0 on success, -1 for invalid arguments.
 */
int workload_generate(int *lbas, int num_lbas, enum workload_type type,
                      long num_writes, double hot_fraction,
                      double hot_region_fraction, unsigned int seed);

#endif
