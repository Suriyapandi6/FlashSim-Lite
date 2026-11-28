#ifndef FLASHSIM_GC_H
#define FLASHSIM_GC_H

#include "ftl.h"

/* Checks free_page_count against watermark and runs GC if needed. */
void gc_maybe_trigger(struct ftl *ftl, enum gc_policy policy);

/* Picks a victim block index per policy. Returns -1 if none eligible. */
int gc_select_victim(struct ftl *ftl, enum gc_policy policy);

/* Copies all VALID pages out of victim block via ftl_write's write path. */
void gc_relocate_block(struct ftl *ftl, int victim_block);

/* Same relocation path, with copies accounted as wear-leveling writes. */
void gc_relocate_block_for_wear_leveling(struct ftl *ftl, int victim_block);

/* Erases victim block: all pages FREE, erase_count++, valid/invalid_count = 0. */
void gc_erase_block(struct ftl *ftl, int victim_block);

#endif
