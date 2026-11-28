#include <stddef.h>

#include "wear_leveling.h"

#include "gc.h"

static int block_is_consistent(const struct ftl *ftl, int block_index)
{
    const struct block *block = &ftl->blocks[block_index];
    int valid = 0;
    int invalid = 0;

    for (int page_index = 0; page_index < ftl->pages_per_block;
         page_index++) {
        const struct page *page = &block->pages[page_index];
        if (page->state == VALID) {
            int physical = block_index * ftl->pages_per_block + page_index;
            if (page->lba < 0 || page->lba >= ftl->num_lbas ||
                ftl->l2p[page->lba] != physical) {
                return 0;
            }
            valid++;
        } else if (page->state == INVALID) {
            invalid++;
        } else {
            return 0;
        }
    }

    return valid == block->valid_count &&
           invalid == block->invalid_count &&
           valid + invalid == ftl->pages_per_block;
}

int wear_leveling_run(struct ftl *ftl)
{
    if (ftl == NULL || ftl->blocks == NULL || ftl->l2p == NULL ||
        ftl->num_blocks <= 0 || ftl->pages_per_block <= 0) {
        return -1;
    }

    int maximum_erase_count = 0;
    for (int i = 0; i < ftl->num_blocks; i++) {
        if (ftl->blocks[i].erase_count < 0) {
            return -1;
        }
        if (ftl->blocks[i].erase_count > maximum_erase_count) {
            maximum_erase_count = ftl->blocks[i].erase_count;
        }
    }

    int candidate = -1;
    int minimum_candidate_erase_count = maximum_erase_count;
    long greatest_candidate_age = -1;

    for (int i = 0; i < ftl->num_blocks; i++) {
        struct block *block = &ftl->blocks[i];
        long age = ftl->write_clock - block->last_write_time;

        /* Only closed/full blocks can be safely cycled by the GC helpers. */
        if (block->erase_count >= maximum_erase_count ||
            block->valid_count <= 0 ||
            block->valid_count + block->invalid_count
                != ftl->pages_per_block ||
            age < WEAR_LEVELING_MIN_AGE ||
            block->valid_count > ftl->free_page_count ||
            !block_is_consistent(ftl, i)) {
            continue;
        }

        if (candidate == -1 ||
            block->erase_count < minimum_candidate_erase_count ||
            (block->erase_count == minimum_candidate_erase_count &&
             age > greatest_candidate_age)) {
            candidate = i;
            minimum_candidate_erase_count = block->erase_count;
            greatest_candidate_age = age;
        }
    }

    if (candidate == -1) {
        return 0;
    }

    struct block *victim = &ftl->blocks[candidate];
    int previous_erase_count = victim->erase_count;
    gc_relocate_block_for_wear_leveling(ftl, candidate);

    if (victim->valid_count != 0 ||
        victim->invalid_count != ftl->pages_per_block) {
        return -1;
    }

    int first_physical = candidate * ftl->pages_per_block;
    int past_physical = first_physical + ftl->pages_per_block;
    for (int lba = 0; lba < ftl->num_lbas; lba++) {
        if (ftl->l2p[lba] >= first_physical &&
            ftl->l2p[lba] < past_physical) {
            return -1;
        }
    }

    gc_erase_block(ftl, candidate);
    if (victim->erase_count != previous_erase_count + 1 ||
        victim->valid_count != 0 || victim->invalid_count != 0) {
        return -1;
    }

    for (int page_index = 0; page_index < ftl->pages_per_block;
         page_index++) {
        if (victim->pages[page_index].state != FREE ||
            victim->pages[page_index].lba != -1) {
            return -1;
        }
    }

    return 1;
}

void wear_leveling_erase_histogram(struct ftl *ftl, int *out)
{
    if (ftl == NULL || ftl->blocks == NULL || out == NULL ||
        ftl->num_blocks <= 0) {
        return;
    }

    for (int i = 0; i < ftl->num_blocks; i++) {
        out[i] = ftl->blocks[i].erase_count;
    }
}
