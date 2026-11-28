
#include <stdlib.h>
#include <limits.h>

#include "ftl.h"
#include "gc.h"

/*
 * Find the next available physical page.
 * Searches from the current write pointer and wraps around.
 */
static int find_free_page(struct ftl *ftl)
{
    int total_pages =
        ftl->num_blocks * ftl->pages_per_block;

    int index =
        ftl->write_block * ftl->pages_per_block
        + ftl->write_page;

    for (int i = 0; i < total_pages; i++) {

        int block_index =
            index / ftl->pages_per_block;

        int page_index =
            index % ftl->pages_per_block;

        if (ftl->blocks[block_index]
                .pages[page_index].state == FREE) {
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
 * Create and initialize the Flash Translation Layer.
 */
struct ftl *ftl_create(
    int num_blocks,
    int pages_per_block,
    double u)
{
    if (num_blocks <= 0 ||
        pages_per_block <= 0 ||
        u <= 0.0 ||
        u > 1.0) {
        return NULL;
    }

    if (num_blocks > INT_MAX / pages_per_block) {
        return NULL;
    }

    int total_pages = num_blocks * pages_per_block;
    int num_lbas = (int)(total_pages * u);

    if (num_lbas <= 0) {
        return NULL;
    }

    struct ftl *ftl = calloc(1, sizeof(struct ftl));

    if (ftl == NULL) {
        return NULL;
    }

    ftl->num_blocks = num_blocks;
    ftl->pages_per_block = pages_per_block;
    ftl->num_lbas = num_lbas;
    ftl->next_data_token = 1;

    ftl->free_page_count = total_pages;
    ftl->gc_watermark = pages_per_block;

    ftl->write_block = 0;
    ftl->write_page = 0;
    ftl->write_clock = 0;
    ftl->gc_policy = GC_GREEDY;

    ftl->user_writes = 0;
    ftl->gc_relocation_writes = 0;
    ftl->wear_leveling_relocation_writes = 0;
    ftl->flash_writes = 0;

    ftl->blocks = calloc(
        num_blocks,
        sizeof(struct block)
    );

    ftl->l2p = malloc(
        (size_t)num_lbas * sizeof(int)
    );

    if (ftl->blocks == NULL || ftl->l2p == NULL) {
        ftl_destroy(ftl);
        return NULL;
    }

    for (int i = 0; i < num_blocks; i++) {

        ftl->blocks[i].pages = calloc(
            pages_per_block,
            sizeof(struct page)
        );

        if (ftl->blocks[i].pages == NULL) {
            ftl_destroy(ftl);
            return NULL;
        }

        ftl->blocks[i].valid_count = 0;
        ftl->blocks[i].invalid_count = 0;
        ftl->blocks[i].erase_count = 0;
        ftl->blocks[i].last_write_time = 0;

        for (int j = 0; j < pages_per_block; j++) {

            ftl->blocks[i].pages[j].state = FREE;
            ftl->blocks[i].pages[j].lba = -1;
        }
    }

    for (int i = 0; i < num_lbas; i++) {
        ftl->l2p[i] = -1;
    }

    return ftl;
}

/*
 * Release all FTL memory.
 */
void ftl_destroy(struct ftl *ftl)
{
    if (ftl == NULL) {
        return;
    }

    if (ftl->blocks != NULL) {

        for (int i = 0; i < ftl->num_blocks; i++) {
            free(ftl->blocks[i].pages);
        }
    }

    free(ftl->blocks);
    free(ftl->l2p);
    free(ftl);
}

/*
 * Perform a user write using out-of-place updating.
 */
int ftl_write(struct ftl *ftl, int lba)
{
    if (ftl == NULL ||
        lba < 0 ||
        lba >= ftl->num_lbas) {
        return -1;
    }

    /* Find a free page before changing the old mapping. */
    int physical_page = find_free_page(ftl);

    if (physical_page == -1) {
        return -1;
    }

    if (ftl->next_data_token == 0) {
        return -1;
    }

    int new_block =
        physical_page / ftl->pages_per_block;

    int new_page =
        physical_page % ftl->pages_per_block;

    /* Invalidate the old physical page if this LBA was written before. */
    int old_location = ftl->l2p[lba];

    if (old_location != -1) {

        int old_block =
            old_location / ftl->pages_per_block;

        int old_page =
            old_location % ftl->pages_per_block;

        struct page *old =
            &ftl->blocks[old_block].pages[old_page];

        if (old->state != VALID || old->lba != lba) {
            return -1;
        }

        old->state = INVALID;

        ftl->blocks[old_block].valid_count--;
        ftl->blocks[old_block].invalid_count++;
    }

    /* Write the new physical page. */
    struct page *target =
        &ftl->blocks[new_block].pages[new_page];

    target->state = VALID;
    target->lba = lba;
    target->data_token = ftl->next_data_token++;

    ftl->blocks[new_block].valid_count++;

    /* Update the logical-to-physical mapping. */
    ftl->l2p[lba] = physical_page;

    /* Update physical and logical write counters. */
    ftl->free_page_count--;

    ftl->user_writes++;
    ftl->flash_writes++;
    ftl->write_clock++;
    ftl->blocks[new_block].last_write_time = ftl->write_clock;

    /* Advance the write pointer. */
    int total_pages =
        ftl->num_blocks * ftl->pages_per_block;

    int next_index = physical_page + 1;

    if (next_index >= total_pages) {
        next_index = 0;
    }

    ftl->write_block =
        next_index / ftl->pages_per_block;

    ftl->write_page =
        next_index % ftl->pages_per_block;

    /* Trigger Greedy Garbage Collection when free space is low. */
    gc_maybe_trigger(ftl, ftl->gc_policy);

    return 0;
}

/*
 * Read an LBA using the logical-to-physical mapping.
 */
int ftl_read(struct ftl *ftl, int lba)
{
    if (ftl == NULL ||
        lba < 0 ||
        lba >= ftl->num_lbas) {
        return -1;
    }

    int physical_page = ftl->l2p[lba];

    if (physical_page == -1) {
        return -1;
    }

    int block_index =
        physical_page / ftl->pages_per_block;

    int page_index =
        physical_page % ftl->pages_per_block;

    struct page *page =
        &ftl->blocks[block_index].pages[page_index];

    if (page->state != VALID || page->lba != lba) {
        return -1;
    }

    return 0;
}

void ftl_set_gc_policy(struct ftl *ftl, enum gc_policy policy)
{
    if (ftl == NULL ||
        (policy != GC_GREEDY && policy != GC_COST_BENEFIT)) {
        return;
    }

    ftl->gc_policy = policy;
}

int ftl_set_gc_watermark(struct ftl *ftl, int free_pages)
{
    if (ftl == NULL || free_pages <= 0 ||
        free_pages > ftl->num_blocks * ftl->pages_per_block) {
        return -1;
    }

    ftl->gc_watermark = free_pages;
    return 0;
}

void ftl_set_gc_event_observer(struct ftl *ftl,
                               gc_event_observer observer,
                               void *context)
{
    if (ftl == NULL) {
        return;
    }

    ftl->gc_observer = observer;
    ftl->gc_observer_context = context;
}
