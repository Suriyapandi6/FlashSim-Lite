#ifndef FLASHSIM_FORENSIC_H
#define FLASHSIM_FORENSIC_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "ftl.h"
#include "recovery.h"

enum forensic_page_class {
    FORENSIC_PAGE_FREE,
    FORENSIC_PAGE_CURRENT_VALID,
    FORENSIC_PAGE_OVERWRITTEN_RECOVERABLE,
    FORENSIC_PAGE_RECOVERABLE,
    FORENSIC_PAGE_UNRECOVERABLE,
    FORENSIC_PAGE_INCONSISTENT
};

enum forensic_prior_status {
    FORENSIC_PRIOR_RECOVERABLE,
    FORENSIC_PRIOR_SLOT_FREE_NOW,
    FORENSIC_PRIOR_SLOT_OCCUPIED_NOW,
    FORENSIC_PRIOR_CHANGED,
    FORENSIC_PRIOR_INVALID_RECORD
};

struct forensic_page_record {
    int physical_page;
    int block_id;
    int page_offset;
    int lba;
    enum page_state state;
    uint64_t data_token;
    int block_erase_count;
    enum forensic_page_class classification;
    int current_version;
    int overwritten_version;
    int recoverable;
};

struct forensic_block_summary {
    int block_id;
    int erase_count;
    int total_pages;
    int valid_pages;
    int invalid_pages;
    int free_pages;
    int current_versions;
    int overwritten_resident_versions;
    int recoverable_versions;
    int unrecoverable_versions;
    int inconsistent_pages;
    uint64_t minimum_resident_token;
    uint64_t maximum_resident_token;
};

struct forensic_version_record {
    int lba;
    uint64_t data_token;
    int physical_page;
    enum page_state state;
    int current_version;
    int overwritten_version;
    int recoverable;
};

struct forensic_prior_record {
    struct recovery_record record;
    enum forensic_prior_status status;
    enum recovery_reason reason;
    int overwritten_version;
};

struct forensic_summary {
    size_t physical_pages;
    size_t free_pages;
    size_t valid_pages;
    size_t invalid_pages;
    size_t current_versions;
    size_t overwritten_resident_versions;
    size_t recoverable_versions;
    size_t unrecoverable_versions;
    size_t inconsistent_pages;
    size_t prior_recoverable_versions;
    size_t prior_free_slots_now;
    size_t prior_occupied_slots_now;
    size_t prior_changed_versions;
    size_t prior_invalid_records;
    size_t consistency_errors;
};

struct forensic_snapshot {
    struct forensic_summary summary;
    struct forensic_page_record *pages;
    size_t page_count;
    struct forensic_block_summary *blocks;
    size_t block_count;
    struct forensic_version_record *versions;
    size_t version_count;
    struct recovery_record *recovery_records;
    size_t recovery_record_count;
    struct forensic_prior_record *prior_records;
    size_t prior_record_count;
};

/*
 * Takes a read-only point-in-time snapshot. The caller must ensure the FTL is
 * not being mutated concurrently; the simulator's FTL operations are
 * synchronous and single-threaded. Optional prior records are checked
 * against the current state to identify versions erased or changed since the
 * earlier snapshot. Pass NULL and zero when no earlier snapshot is supplied.
 */
int forensic_snapshot_create(const struct ftl *ftl,
                             const struct recovery_record *prior_records,
                             size_t prior_record_count,
                             struct forensic_snapshot **snapshot_out);
void forensic_snapshot_free(struct forensic_snapshot *snapshot);

/* Writes page classifications, block summaries, LBA timelines and prior
 * recovery-record outcomes. Tokens are identifiers, not payload contents. */
int forensic_report_write(FILE *output,
                          const struct forensic_snapshot *snapshot);

const char *forensic_page_class_name(enum forensic_page_class page_class);
const char *forensic_prior_status_name(enum forensic_prior_status status);

#endif
