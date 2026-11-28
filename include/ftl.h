#ifndef FLASHSIM_FTL_H
#define FLASHSIM_FTL_H

#include <stdint.h>

enum page_state { FREE, VALID, INVALID };
enum gc_policy { GC_GREEDY, GC_COST_BENEFIT };

struct gc_event_observation {
    long host_writes;
    int watermark;
    int free_pages_before;
    int free_pages_after;
    int eligible_block_count;
    const int *eligible_valid_page_histogram;
    int histogram_length;
    int capture_complete;
    int selected_block;
    int selected_valid_pages;
    int selected_invalid_pages;
    int selected_free_pages;
    int minimum_eligible_valid_pages;
    int selected_is_minimum;
    int relocated_valid_pages;
    int success;
    const char *failure_reason;
};

typedef void (*gc_event_observer)(
    const struct gc_event_observation *event, void *context);

struct page {
    enum page_state state;
    int lba; /* logical block address held by this page, -1 if FREE */
    uint64_t data_token; /* simulated write-version identity; zero means no data */
};

struct block {
    struct page *pages; /* array of PAGES_PER_BLOCK */
    int valid_count;
    int invalid_count;
    int erase_count;
    long last_write_time; /* simulator write-clock value of the latest page write */
};

struct ftl {
    struct block *blocks; /* array of NUM_BLOCKS (includes over-provisioned blocks) */
    int *l2p;              /* l2p[lba] = physical page index, or -1 if never written */
    int num_blocks;
    int pages_per_block;
    int num_lbas;
    uint64_t next_data_token; /* unique token assigned to the next host write */

    int free_page_count;
    int gc_watermark; /* free-page threshold that triggers garbage collection */
    int write_block;  /* index of block currently being written (log-structured head) */
    int write_page;    /* next free page offset within write_block */
    long write_clock;  /* advances on host writes and GC relocation writes */
    enum gc_policy gc_policy;

    long user_writes;
    long gc_relocation_writes;
    long wear_leveling_relocation_writes;
    long flash_writes; /* sum of user and relocation writes -- WAF numerator */
    long gc_operations;
    long gc_victim_valid_pages;
    long gc_eligible_victim_candidates;
    gc_event_observer gc_observer;
    void *gc_observer_context;
};

struct ftl *ftl_create(int num_blocks, int pages_per_block, double u);
void ftl_destroy(struct ftl *ftl);

/* Out-of-place write path. Returns 0 on success, -1 on failure. */
int ftl_write(struct ftl *ftl, int lba);

/* Resolves an lba to its current data via l2p. Returns 0 on success, -1 if never written. */
int ftl_read(struct ftl *ftl, int lba);

/* Selects the Garbage Collection policy used by subsequent writes. */
void ftl_set_gc_policy(struct ftl *ftl, enum gc_policy policy);

/* Sets the free-page threshold for GC. The default is one block. */
int ftl_set_gc_watermark(struct ftl *ftl, int free_pages);

/* Installs an optional observer for each GC trigger attempt. */
void ftl_set_gc_event_observer(struct ftl *ftl,
                               gc_event_observer observer,
                               void *context);

#endif
