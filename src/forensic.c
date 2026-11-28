#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>

#include "forensic.h"

static int is_newer_l2p_version(const struct ftl *ftl, int physical_page,
                                int lba, uint64_t data_token)
{
    if (lba < 0 || lba >= ftl->num_lbas) return 0;
    int current_page = ftl->l2p[lba];
    if (current_page < 0 || current_page >=
            ftl->num_blocks * ftl->pages_per_block ||
        current_page == physical_page) return 0;

    const struct page *current =
        &ftl->blocks[current_page / ftl->pages_per_block]
             .pages[current_page % ftl->pages_per_block];
    return current->state == VALID && current->lba == lba &&
           current->data_token > data_token;
}

static int compare_versions(const void *left, const void *right)
{
    const struct forensic_version_record *a = left;
    const struct forensic_version_record *b = right;
    if (a->lba != b->lba) return (a->lba > b->lba) - (a->lba < b->lba);
    if (a->data_token != b->data_token) {
        return (a->data_token > b->data_token) -
               (a->data_token < b->data_token);
    }
    return (a->physical_page > b->physical_page) -
           (a->physical_page < b->physical_page);
}

static void *allocate_array(size_t count, size_t item_size)
{
    if (count == 0 || count > SIZE_MAX / item_size) return NULL;
    return calloc(count, item_size);
}

static void account_prior_record(struct forensic_snapshot *snapshot,
                                 size_t index,
                                 const struct recovery_record *record,
                                 const struct ftl *ftl)
{
    struct forensic_prior_record *prior = &snapshot->prior_records[index];
    prior->record = *record;
    prior->overwritten_version = is_newer_l2p_version(
        ftl, record->physical_page, record->lba, record->data_token);

    struct recovery_result result;
    enum recovery_outcome outcome = recovery_attempt(ftl, record, &result);
    prior->reason = result.reason;
    if (outcome == RECOVERY_RECOVERED) {
        prior->status = FORENSIC_PRIOR_RECOVERABLE;
        snapshot->summary.prior_recoverable_versions++;
    } else if (outcome == RECOVERY_UNRECOVERABLE &&
               result.reason == RECOVERY_REASON_BLOCK_ERASED) {
        int physical = record->physical_page;
        const struct page *current_page =
            &ftl->blocks[physical / ftl->pages_per_block]
                 .pages[physical % ftl->pages_per_block];
        if (current_page->state == FREE && current_page->data_token == 0) {
            prior->status = FORENSIC_PRIOR_SLOT_FREE_NOW;
            snapshot->summary.prior_free_slots_now++;
        } else {
            prior->status = FORENSIC_PRIOR_SLOT_OCCUPIED_NOW;
            snapshot->summary.prior_occupied_slots_now++;
        }
    } else if (outcome == RECOVERY_UNRECOVERABLE) {
        prior->status = FORENSIC_PRIOR_CHANGED;
        snapshot->summary.prior_changed_versions++;
    } else {
        prior->status = FORENSIC_PRIOR_INVALID_RECORD;
        snapshot->summary.prior_invalid_records++;
    }
}

int forensic_snapshot_create(const struct ftl *ftl,
                             const struct recovery_record *prior_records,
                             size_t prior_record_count,
                             struct forensic_snapshot **snapshot_out)
{
    if (snapshot_out == NULL) return -1;
    *snapshot_out = NULL;
    if (ftl == NULL || ftl->blocks == NULL || ftl->l2p == NULL ||
        ftl->num_blocks <= 0 || ftl->pages_per_block <= 0 ||
        ftl->num_lbas <= 0 ||
        ftl->num_blocks > INT_MAX / ftl->pages_per_block ||
        (prior_record_count > 0 && prior_records == NULL)) return -1;

    size_t page_count = (size_t)ftl->num_blocks *
                        (size_t)ftl->pages_per_block;
    struct forensic_snapshot *snapshot = calloc(1, sizeof(*snapshot));
    if (snapshot == NULL) return -1;
    snapshot->page_count = page_count;
    snapshot->block_count = (size_t)ftl->num_blocks;
    snapshot->prior_record_count = prior_record_count;

    snapshot->pages = allocate_array(page_count, sizeof(*snapshot->pages));
    snapshot->blocks = allocate_array(snapshot->block_count,
                                      sizeof(*snapshot->blocks));
    snapshot->versions = allocate_array(page_count,
                                        sizeof(*snapshot->versions));
    snapshot->prior_records = allocate_array(
        prior_record_count, sizeof(*snapshot->prior_records));
    if (snapshot->pages == NULL || snapshot->blocks == NULL ||
        snapshot->versions == NULL ||
        (prior_record_count > 0 && snapshot->prior_records == NULL)) {
        forensic_snapshot_free(snapshot);
        return -1;
    }

    if (recovery_scan_invalid(ftl, &snapshot->recovery_records,
                              &snapshot->recovery_record_count) != 0) {
        forensic_snapshot_free(snapshot);
        return -1;
    }

    snapshot->summary.physical_pages = page_count;
    size_t invalid_index = 0;
    for (int b = 0; b < ftl->num_blocks; b++) {
        const struct block *block = &ftl->blocks[b];
        if (block->pages == NULL) {
            forensic_snapshot_free(snapshot);
            return -1;
        }

        struct forensic_block_summary *block_summary =
            &snapshot->blocks[b];
        block_summary->block_id = b;
        block_summary->erase_count = block->erase_count;
        block_summary->total_pages = ftl->pages_per_block;

        for (int p = 0; p < ftl->pages_per_block; p++) {
            int physical = b * ftl->pages_per_block + p;
            const struct page *page = &block->pages[p];
            struct forensic_page_record *record =
                &snapshot->pages[physical];
            record->physical_page = physical;
            record->block_id = b;
            record->page_offset = p;
            record->lba = page->lba;
            record->state = page->state;
            record->data_token = page->data_token;
            record->block_erase_count = block->erase_count;

            if (page->state == FREE) {
                record->classification = FORENSIC_PAGE_FREE;
                snapshot->summary.free_pages++;
                block_summary->free_pages++;
                if (page->lba != -1 || page->data_token != 0) {
                    record->classification = FORENSIC_PAGE_INCONSISTENT;
                }
            } else if (page->state == VALID) {
                snapshot->summary.valid_pages++;
                block_summary->valid_pages++;
                int mapping_matches = page->lba >= 0 &&
                    page->lba < ftl->num_lbas &&
                    ftl->l2p[page->lba] == physical &&
                    page->data_token != 0;
                if (mapping_matches) {
                    record->classification = FORENSIC_PAGE_CURRENT_VALID;
                    record->current_version = 1;
                    snapshot->summary.current_versions++;
                    block_summary->current_versions++;
                } else {
                    record->classification = FORENSIC_PAGE_INCONSISTENT;
                }
            } else if (page->state == INVALID) {
                snapshot->summary.invalid_pages++;
                block_summary->invalid_pages++;
                if (invalid_index >= snapshot->recovery_record_count ||
                    snapshot->recovery_records[invalid_index].physical_page !=
                        physical) {
                    record->classification = FORENSIC_PAGE_INCONSISTENT;
                } else {
                    const struct recovery_record *recovery_record =
                        &snapshot->recovery_records[invalid_index];
                    struct recovery_result recovery_result;
                    enum recovery_outcome outcome = recovery_attempt(
                        ftl, recovery_record, &recovery_result);
                    record->overwritten_version = is_newer_l2p_version(
                        ftl, physical, page->lba, page->data_token);
                    if (record->overwritten_version) {
                        snapshot->summary.overwritten_resident_versions++;
                        block_summary->overwritten_resident_versions++;
                    }
                    if (outcome == RECOVERY_RECOVERED) {
                        record->recoverable = 1;
                        record->overwritten_version =
                            recovery_result.overwritten;
                        if (record->overwritten_version) {
                            record->classification =
                                FORENSIC_PAGE_OVERWRITTEN_RECOVERABLE;
                        } else {
                            record->classification =
                                FORENSIC_PAGE_RECOVERABLE;
                        }
                        snapshot->summary.recoverable_versions++;
                        block_summary->recoverable_versions++;
                    } else if (outcome == RECOVERY_UNRECOVERABLE &&
                               recovery_result.reason ==
                                   RECOVERY_REASON_NO_DATA_TOKEN) {
                        record->classification =
                            FORENSIC_PAGE_UNRECOVERABLE;
                        snapshot->summary.unrecoverable_versions++;
                        block_summary->unrecoverable_versions++;
                    } else {
                        record->classification = FORENSIC_PAGE_INCONSISTENT;
                    }
                }
                invalid_index++;
            } else {
                record->classification = FORENSIC_PAGE_INCONSISTENT;
            }

            if (record->classification == FORENSIC_PAGE_INCONSISTENT) {
                snapshot->summary.inconsistent_pages++;
                snapshot->summary.consistency_errors++;
                block_summary->inconsistent_pages++;
            }

            if (page->state != FREE && page->data_token != 0 &&
                page->lba >= 0 && page->lba < ftl->num_lbas) {
                struct forensic_version_record *version =
                    &snapshot->versions[snapshot->version_count++];
                version->lba = page->lba;
                version->data_token = page->data_token;
                version->physical_page = physical;
                version->state = page->state;
                version->current_version = record->current_version;
                version->overwritten_version =
                    record->overwritten_version;
                version->recoverable = record->recoverable;
                if (block_summary->minimum_resident_token == 0 ||
                    page->data_token <
                        block_summary->minimum_resident_token) {
                    block_summary->minimum_resident_token =
                        page->data_token;
                }
                if (page->data_token >
                    block_summary->maximum_resident_token) {
                    block_summary->maximum_resident_token =
                        page->data_token;
                }
            }
        }

        if (block_summary->free_pages + block_summary->valid_pages +
                block_summary->invalid_pages != block_summary->total_pages ||
            block_summary->valid_pages != block->valid_count ||
            block_summary->invalid_pages != block->invalid_count) {
            snapshot->summary.consistency_errors++;
        }
    }

    if (invalid_index != snapshot->recovery_record_count ||
        snapshot->summary.free_pages + snapshot->summary.valid_pages +
            snapshot->summary.invalid_pages != page_count ||
        snapshot->summary.free_pages != (size_t)ftl->free_page_count) {
        snapshot->summary.consistency_errors++;
    }

    for (int lba = 0; lba < ftl->num_lbas; lba++) {
        int physical = ftl->l2p[lba];
        if (physical == -1) continue;
        if (physical < 0 || physical >= (int)page_count) {
            snapshot->summary.consistency_errors++;
            continue;
        }
        const struct page *page =
            &ftl->blocks[physical / ftl->pages_per_block]
                 .pages[physical % ftl->pages_per_block];
        if (page->state != VALID || page->lba != lba ||
            page->data_token == 0) {
            snapshot->summary.consistency_errors++;
        }
    }

    snapshot->summary.prior_invalid_records = 0;
    for (size_t i = 0; i < prior_record_count; i++) {
        account_prior_record(snapshot, i, &prior_records[i], ftl);
    }

    if (snapshot->version_count > 1) {
        qsort(snapshot->versions, snapshot->version_count,
              sizeof(*snapshot->versions), compare_versions);
    }

    *snapshot_out = snapshot;
    return 0;
}

void forensic_snapshot_free(struct forensic_snapshot *snapshot)
{
    if (snapshot == NULL) return;
    recovery_records_free(snapshot->recovery_records);
    free(snapshot->prior_records);
    free(snapshot->versions);
    free(snapshot->blocks);
    free(snapshot->pages);
    free(snapshot);
}

const char *forensic_page_class_name(enum forensic_page_class page_class)
{
    switch (page_class) {
    case FORENSIC_PAGE_FREE: return "FREE";
    case FORENSIC_PAGE_CURRENT_VALID: return "CURRENT_VALID";
    case FORENSIC_PAGE_OVERWRITTEN_RECOVERABLE:
        return "OVERWRITTEN_RECOVERABLE";
    case FORENSIC_PAGE_RECOVERABLE: return "RECOVERABLE";
    case FORENSIC_PAGE_UNRECOVERABLE: return "UNRECOVERABLE";
    case FORENSIC_PAGE_INCONSISTENT: return "INCONSISTENT";
    default: return "UNKNOWN";
    }
}

const char *forensic_prior_status_name(enum forensic_prior_status status)
{
    switch (status) {
    case FORENSIC_PRIOR_RECOVERABLE: return "STILL_RECOVERABLE";
    case FORENSIC_PRIOR_SLOT_FREE_NOW: return "SLOT_FREE_NOW";
    case FORENSIC_PRIOR_SLOT_OCCUPIED_NOW:
        return "SLOT_OCCUPIED_BY_NEWER_CONTENTS";
    case FORENSIC_PRIOR_CHANGED: return "CHANGED";
    case FORENSIC_PRIOR_INVALID_RECORD: return "INVALID_RECORD";
    default: return "UNKNOWN";
    }
}

static const char *page_state_name(enum page_state state)
{
    switch (state) {
    case FREE: return "FREE";
    case VALID: return "VALID";
    case INVALID: return "INVALID";
    default: return "UNKNOWN";
    }
}

int forensic_report_write(FILE *output,
                          const struct forensic_snapshot *snapshot)
{
    if (output == NULL || snapshot == NULL) return -1;

#define REPORT_PRINT(...) do { if (fprintf(output, __VA_ARGS__) < 0) return -1; } while (0)
    REPORT_PRINT("FlashSim-Lite Advanced Forensic Snapshot\n");
    REPORT_PRINT("Tokens are simulated version identifiers, not payload bytes.\n\n");
    REPORT_PRINT("Summary: pages=%zu free=%zu valid=%zu invalid=%zu; "
                 "current=%zu overwritten_resident=%zu recoverable=%zu "
                 "unrecoverable=%zu inconsistent=%zu consistency_errors=%zu\n",
                 snapshot->summary.physical_pages,
                 snapshot->summary.free_pages,
                 snapshot->summary.valid_pages,
                 snapshot->summary.invalid_pages,
                 snapshot->summary.current_versions,
                 snapshot->summary.overwritten_resident_versions,
                 snapshot->summary.recoverable_versions,
                 snapshot->summary.unrecoverable_versions,
                 snapshot->summary.inconsistent_pages,
                 snapshot->summary.consistency_errors);
    REPORT_PRINT("Prior records: recoverable=%zu slot_free_now=%zu "
                 "slot_occupied_now=%zu changed=%zu invalid=%zu\n\n",
                 snapshot->summary.prior_recoverable_versions,
                 snapshot->summary.prior_free_slots_now,
                 snapshot->summary.prior_occupied_slots_now,
                 snapshot->summary.prior_changed_versions,
                 snapshot->summary.prior_invalid_records);

    REPORT_PRINT("Block summaries\n");
    REPORT_PRINT("block,erase_count,total,valid,invalid,free,current,"
                 "overwritten_resident,recoverable,unrecoverable,"
                 "inconsistent,min_token,max_token\n");
    for (size_t i = 0; i < snapshot->block_count; i++) {
        const struct forensic_block_summary *b = &snapshot->blocks[i];
        REPORT_PRINT("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,",
                     b->block_id, b->erase_count, b->total_pages,
                     b->valid_pages, b->invalid_pages, b->free_pages,
                     b->current_versions, b->overwritten_resident_versions,
                     b->recoverable_versions, b->unrecoverable_versions,
                     b->inconsistent_pages);
        if (b->minimum_resident_token == 0) REPORT_PRINT("-,");
        else REPORT_PRINT("%" PRIu64 ",", b->minimum_resident_token);
        if (b->maximum_resident_token == 0) REPORT_PRINT("-\n");
        else REPORT_PRINT("%" PRIu64 "\n", b->maximum_resident_token);
    }

    REPORT_PRINT("\nPage classifications\n");
    REPORT_PRINT("physical,block,page,lba,state,token,erase_count,"
                 "classification,current,overwritten,recoverable\n");
    for (size_t i = 0; i < snapshot->page_count; i++) {
        const struct forensic_page_record *p = &snapshot->pages[i];
        REPORT_PRINT("%d,%d,%d,%d,%s,", p->physical_page, p->block_id,
                     p->page_offset, p->lba, page_state_name(p->state));
        if (p->data_token == 0) REPORT_PRINT("-,");
        else REPORT_PRINT("%" PRIu64 ",", p->data_token);
        REPORT_PRINT("%d,%s,%d,%d,%d\n", p->block_erase_count,
                     forensic_page_class_name(p->classification),
                     p->current_version, p->overwritten_version,
                     p->recoverable);
    }

    REPORT_PRINT("\nResident version timelines (ordered by LBA and token)\n");
    int previous_lba = -1;
    for (size_t i = 0; i < snapshot->version_count; i++) {
        const struct forensic_version_record *v = &snapshot->versions[i];
        if (v->lba != previous_lba) {
            if (previous_lba != -1) REPORT_PRINT("\n");
            REPORT_PRINT("LBA %d:", v->lba);
            previous_lba = v->lba;
        }
        REPORT_PRINT(" token=%" PRIu64 "@page=%d[%s%s%s%s]",
                     v->data_token, v->physical_page,
                     page_state_name(v->state),
                     v->current_version ? ";CURRENT" : "",
                     v->overwritten_version ? ";OVERWRITTEN" : "",
                     v->recoverable ? ";RECOVERABLE" : "");
    }
    if (snapshot->version_count > 0) REPORT_PRINT("\n");

    REPORT_PRINT("\nPrior recovery records\n");
    REPORT_PRINT("physical,lba,token,captured_erase_count,status,reason,"
                 "overwritten\n");
    for (size_t i = 0; i < snapshot->prior_record_count; i++) {
        const struct forensic_prior_record *p = &snapshot->prior_records[i];
        REPORT_PRINT("%d,%d,%" PRIu64 ",%d,%s,%s,%d\n",
                     p->record.physical_page, p->record.lba,
                     p->record.data_token, p->record.block_erase_count,
                     forensic_prior_status_name(p->status),
                     recovery_reason_name(p->reason),
                     p->overwritten_version);
    }
#undef REPORT_PRINT
    return ferror(output) ? -1 : 0;
}
