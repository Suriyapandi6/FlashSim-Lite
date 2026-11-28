
#include <stddef.h>
#include <math.h>
#include <stdlib.h>
#include "gc.h"

/*
 * Find a free physical page outside the victim block.
 */
static int find_gc_destination(struct ftl *ftl, int victim_block)
{
    int total_pages =
        ftl->num_blocks * ftl->pages_per_block;

    int index =
        ftl->write_block * ftl->pages_per_block
        + ftl->write_page;

    for (int i = 0; i < total_pages; i++) {

        int block_index = index / ftl->pages_per_block;
        int page_index = index % ftl->pages_per_block;

        if (block_index != victim_block &&
            ftl->blocks[block_index].pages[page_index].state == FREE) {
            return index;
        }

        index++;

        if (index >= total_pages) {
            index = 0;
        }
    }

    return -1;
}

/*
 * Select a full victim block using Greedy or Cost-Benefit scoring.
 * Cost-Benefit uses age * (1 - utilization) / (2 * utilization), where
 * utilization is the valid-page fraction and age is measured in simulated
 * physical page writes since that block's most recent page write.
 */
int gc_select_victim(struct ftl *ftl, enum gc_policy policy)
{
    if (ftl == NULL ||
        (policy != GC_GREEDY && policy != GC_COST_BENEFIT)) {
        return -1;
    }

    int victim = -1;
    int minimum_valid = ftl->pages_per_block + 1;
    double best_score = -1.0;

    for (int i = 0; i < ftl->num_blocks; i++) {

        struct block *block = &ftl->blocks[i];

        if (block->invalid_count <= 0 ||
            block->valid_count + block->invalid_count
                != ftl->pages_per_block) {
            continue;
        }

        if (block->valid_count > ftl->free_page_count) {
            continue;
        }

        if (policy == GC_GREEDY) {
            if (block->valid_count < minimum_valid) {
                minimum_valid = block->valid_count;
                victim = i;
            }
        } else {
            double utilization =
                (double)block->valid_count / ftl->pages_per_block;
            long age_ticks = ftl->write_clock - block->last_write_time;
            /* An empty eligible block costs no relocation, so prefer it. */
            double score = utilization == 0.0
                         ? INFINITY
                         : (double)age_ticks * (1.0 - utilization)
                           / (2.0 * utilization);

            if (score > best_score) {
                best_score = score;
                victim = i;
            }
        }
    }

    return victim;
}

/*
 * Relocate valid pages from the victim block.
 * GC copies increase flash_writes, not user_writes.
 */
static void gc_relocate_block_counted(struct ftl *ftl, int victim_block,
                                      int wear_leveling)
{
    if (ftl == NULL ||
        victim_block < 0 ||
        victim_block >= ftl->num_blocks) {
        return;
    }

    struct block *victim = &ftl->blocks[victim_block];

    /*
     * Preflight the relocation so GC never starts moving data unless there
     * are enough free destination pages outside the victim. This avoids
     * leaving a partially relocated victim if the free-page accounting or
     * block state is inconsistent.
     */
    int free_destinations = 0;
    int observed_valid = 0;
    int observed_invalid = 0;

    for (int b = 0; b < ftl->num_blocks; b++) {
        for (int p = 0; p < ftl->pages_per_block; p++) {
            struct page *page = &ftl->blocks[b].pages[p];

            if (b == victim_block) {
                if (page->state == VALID) {
                    int physical = b * ftl->pages_per_block + p;

                    if (page->lba < 0 || page->lba >= ftl->num_lbas ||
                        ftl->l2p[page->lba] != physical) {
                        return;
                    }
                    observed_valid++;
                } else if (page->state == INVALID) {
                    observed_invalid++;
                } else if (page->state != FREE) {
                    return;
                }
            } else if (page->state == FREE) {
                free_destinations++;
            }
        }
    }

    if (observed_valid != victim->valid_count ||
        observed_invalid != victim->invalid_count ||
        observed_valid + observed_invalid != ftl->pages_per_block ||
        free_destinations < observed_valid) {
        return;
    }

    for (int i = 0; i < ftl->pages_per_block; i++) {

        struct page *source = &victim->pages[i];

        if (source->state != VALID) {
            continue;
        }

        int lba = source->lba;

        int source_index =
            victim_block * ftl->pages_per_block + i;

        if (lba < 0 || lba >= ftl->num_lbas ||
            ftl->l2p[lba] != source_index) {
            return;
        }

        int destination =
            find_gc_destination(ftl, victim_block);

        if (destination == -1) {
            return;
        }

        int dest_block =
            destination / ftl->pages_per_block;

        int dest_page =
            destination % ftl->pages_per_block;

        struct page *target =
            &ftl->blocks[dest_block].pages[dest_page];

        target->state = VALID;
        target->lba = lba;
        target->data_token = source->data_token;

        ftl->blocks[dest_block].valid_count++;

        ftl->l2p[lba] = destination;

        source->state = INVALID;

        victim->valid_count--;
        victim->invalid_count++;

        ftl->flash_writes++;
        if (wear_leveling) {
            ftl->wear_leveling_relocation_writes++;
        } else {
            ftl->gc_relocation_writes++;
        }
        ftl->free_page_count--;
        ftl->write_clock++;
        ftl->blocks[dest_block].last_write_time = ftl->write_clock;

        int total_pages =
            ftl->num_blocks * ftl->pages_per_block;

        int next = destination + 1;

        if (next >= total_pages) {
            next = 0;
        }

        ftl->write_block =
            next / ftl->pages_per_block;

        ftl->write_page =
            next % ftl->pages_per_block;
    }
}

void gc_relocate_block(struct ftl *ftl, int victim_block)
{
    gc_relocate_block_counted(ftl, victim_block, 0);
}

void gc_relocate_block_for_wear_leveling(struct ftl *ftl, int victim_block)
{
    gc_relocate_block_counted(ftl, victim_block, 1);
}

/*
 * Erase the victim block after all valid pages are relocated.
 */
void gc_erase_block(struct ftl *ftl, int victim_block)
{
    if (ftl == NULL ||
        victim_block < 0 ||
        victim_block >= ftl->num_blocks) {
        return;
    }

    struct block *block = &ftl->blocks[victim_block];

    if (block->valid_count != 0 || block->invalid_count < 0 ||
        block->valid_count + block->invalid_count
            != ftl->pages_per_block) {
        return;
    }

    int newly_free = 0;

    for (int i = 0; i < ftl->pages_per_block; i++) {

        struct page *page = &block->pages[i];

        if (page->state != FREE) {
            newly_free++;
        }

        page->state = FREE;
        page->lba = -1;
        page->data_token = 0;
    }

    block->valid_count = 0;
    block->invalid_count = 0;
    block->erase_count++;

    ftl->free_page_count += newly_free;
}

/*
 * Trigger GC when free pages reach one block's capacity.
 */
void gc_maybe_trigger(struct ftl *ftl, enum gc_policy policy)
{
    if (ftl == NULL) {
        return;
    }

    if (ftl->free_page_count > ftl->gc_watermark) {
        return;
    }

    long eligible_victims = 0;
    int *valid_page_histogram = NULL;
    int capture_complete = 1;
    if (ftl->gc_observer != NULL) {
        valid_page_histogram = calloc(
            (size_t)ftl->pages_per_block, sizeof(*valid_page_histogram));
        if (valid_page_histogram == NULL) {
            capture_complete = 0;
        }
    }

    for (int i = 0; i < ftl->num_blocks; i++) {
        struct block *block = &ftl->blocks[i];
        if (block->invalid_count > 0 &&
            block->valid_count + block->invalid_count
                == ftl->pages_per_block &&
            block->valid_count <= ftl->free_page_count) {
            eligible_victims++;
            if (valid_page_histogram != NULL) {
                if (block->valid_count < 0 ||
                    block->valid_count >= ftl->pages_per_block) {
                    capture_complete = 0;
                } else {
                    valid_page_histogram[block->valid_count]++;
                }
            }
        }
    }

    int victim = gc_select_victim(ftl, policy);

    if (victim == -1) {
        if (ftl->gc_observer != NULL) {
            struct gc_event_observation event = {0};
            event.host_writes = ftl->user_writes;
            event.watermark = ftl->gc_watermark;
            event.free_pages_before = ftl->free_page_count;
            event.free_pages_after = ftl->free_page_count;
            event.eligible_block_count = (int)eligible_victims;
            event.eligible_valid_page_histogram = valid_page_histogram;
            event.histogram_length = valid_page_histogram == NULL
                                   ? 0 : ftl->pages_per_block;
            event.capture_complete = capture_complete;
            event.selected_block = -1;
            event.selected_valid_pages = -1;
            event.selected_invalid_pages = -1;
            event.selected_free_pages = -1;
            event.minimum_eligible_valid_pages = -1;
            event.failure_reason = "no_eligible_victim";
            ftl->gc_observer(&event, ftl->gc_observer_context);
        }
        free(valid_page_histogram);
        return;
    }

    int previous_erases = ftl->blocks[victim].erase_count;
    int victim_valid_pages = ftl->blocks[victim].valid_count;
    int victim_invalid_pages = ftl->blocks[victim].invalid_count;
    int victim_free_pages = 0;
    for (int p = 0; p < ftl->pages_per_block; p++) {
        if (ftl->blocks[victim].pages[p].state == FREE) {
            victim_free_pages++;
        }
    }
    int minimum_eligible_valid_pages = -1;
    if (valid_page_histogram != NULL) {
        for (int v = 0; v < ftl->pages_per_block; v++) {
            if (valid_page_histogram[v] > 0) {
                minimum_eligible_valid_pages = v;
                break;
            }
        }
    }
    if (ftl->gc_observer != NULL &&
        minimum_eligible_valid_pages == -1 && eligible_victims > 0) {
        /* Preserve a useful diagnostic if histogram allocation failed. */
        minimum_eligible_valid_pages = victim_valid_pages;
        for (int i = 0; i < ftl->num_blocks; i++) {
            struct block *block = &ftl->blocks[i];
            if (block->invalid_count > 0 &&
                block->valid_count + block->invalid_count
                    == ftl->pages_per_block &&
                block->valid_count <= ftl->free_page_count &&
                block->valid_count < minimum_eligible_valid_pages) {
                minimum_eligible_valid_pages = block->valid_count;
            }
        }
    }
    int free_pages_before = ftl->free_page_count;
    long previous_gc_writes = ftl->gc_relocation_writes;
    gc_relocate_block(ftl, victim);
    gc_erase_block(ftl, victim);
    int success = ftl->blocks[victim].erase_count == previous_erases + 1;
    if (success) {
        ftl->gc_operations++;
        ftl->gc_victim_valid_pages += victim_valid_pages;
        ftl->gc_eligible_victim_candidates += eligible_victims;
    }

    if (ftl->gc_observer != NULL) {
        struct gc_event_observation event = {0};
        event.host_writes = ftl->user_writes;
        event.watermark = ftl->gc_watermark;
        event.free_pages_before = free_pages_before;
        event.free_pages_after = ftl->free_page_count;
        event.eligible_block_count = (int)eligible_victims;
        event.eligible_valid_page_histogram = valid_page_histogram;
        event.histogram_length = valid_page_histogram == NULL
                               ? 0 : ftl->pages_per_block;
        event.capture_complete = capture_complete;
        event.selected_block = victim;
        event.selected_valid_pages = victim_valid_pages;
        event.selected_invalid_pages = victim_invalid_pages;
        event.selected_free_pages = victim_free_pages;
        event.minimum_eligible_valid_pages =
            minimum_eligible_valid_pages;
        event.selected_is_minimum =
            victim_valid_pages == minimum_eligible_valid_pages;
        event.relocated_valid_pages =
            (int)(ftl->gc_relocation_writes - previous_gc_writes);
        event.success = success;
        event.failure_reason = success ? "" : "relocation_or_erase_failed";
        ftl->gc_observer(&event, ftl->gc_observer_context);
    }
    free(valid_page_histogram);
}
