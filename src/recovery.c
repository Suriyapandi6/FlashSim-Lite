#include <stdlib.h>

#include "recovery.h"

int recovery_scan_invalid(const struct ftl *ftl,
                          struct recovery_record **records,
                          size_t *record_count)
{
    if (records == NULL || record_count == NULL) {
        return -1;
    }
    *records = NULL;
    *record_count = 0;

    if (ftl == NULL || ftl->blocks == NULL || ftl->num_blocks <= 0 ||
        ftl->pages_per_block <= 0) {
        return -1;
    }

    size_t count = 0;
    for (int b = 0; b < ftl->num_blocks; b++) {
        if (ftl->blocks[b].pages == NULL) {
            return -1;
        }
        for (int p = 0; p < ftl->pages_per_block; p++) {
            if (ftl->blocks[b].pages[p].state == INVALID) {
                count++;
            }
        }
    }

    if (count == 0) {
        return 0;
    }
    if (count > SIZE_MAX / sizeof(**records)) {
        return -1;
    }

    struct recovery_record *found =
        malloc(count * sizeof(*found));
    if (found == NULL) {
        return -1;
    }

    size_t index = 0;
    for (int b = 0; b < ftl->num_blocks; b++) {
        for (int p = 0; p < ftl->pages_per_block; p++) {
            const struct page *page = &ftl->blocks[b].pages[p];
            if (page->state != INVALID) {
                continue;
            }
            found[index].physical_page = b * ftl->pages_per_block + p;
            found[index].lba = page->lba;
            found[index].data_token = page->data_token;
            found[index].block_erase_count = ftl->blocks[b].erase_count;
            index++;
        }
    }

    *records = found;
    *record_count = count;
    return 0;
}

void recovery_records_free(struct recovery_record *records)
{
    free(records);
}

enum recovery_outcome recovery_attempt(
    const struct ftl *ftl, const struct recovery_record *record,
    struct recovery_result *result)
{
    if (result == NULL) {
        return RECOVERY_INVALID_RECORD;
    }
    result->outcome = RECOVERY_INVALID_RECORD;
    result->reason = RECOVERY_REASON_PAGE_CHANGED;
    result->overwritten = 0;
    result->data_token = 0;

    if (ftl == NULL || record == NULL || ftl->blocks == NULL ||
        ftl->l2p == NULL || ftl->num_blocks <= 0 ||
        ftl->pages_per_block <= 0 || ftl->num_lbas <= 0) {
        return result->outcome;
    }

    int total_pages = ftl->num_blocks * ftl->pages_per_block;
    if (record->physical_page < 0 || record->physical_page >= total_pages ||
        record->lba < 0 || record->lba >= ftl->num_lbas ||
        record->block_erase_count < 0) {
        return result->outcome;
    }

    int block_index = record->physical_page / ftl->pages_per_block;
    int page_index = record->physical_page % ftl->pages_per_block;
    const struct block *block = &ftl->blocks[block_index];
    if (block->pages == NULL) {
        return result->outcome;
    }

    if (block->erase_count != record->block_erase_count) {
        result->outcome = RECOVERY_UNRECOVERABLE;
        result->reason = RECOVERY_REASON_BLOCK_ERASED;
        return result->outcome;
    }

    const struct page *page = &block->pages[page_index];
    if (page->state != INVALID || page->lba != record->lba ||
        page->data_token != record->data_token) {
        result->outcome = RECOVERY_UNRECOVERABLE;
        result->reason = RECOVERY_REASON_PAGE_CHANGED;
        return result->outcome;
    }
    if (record->data_token == 0) {
        result->outcome = RECOVERY_UNRECOVERABLE;
        result->reason = RECOVERY_REASON_NO_DATA_TOKEN;
        return result->outcome;
    }

    int current_page = ftl->l2p[record->lba];
    if (current_page == record->physical_page || current_page < -1 ||
        current_page >= total_pages) {
        result->outcome = RECOVERY_INVALID_RECORD;
        result->reason = RECOVERY_REASON_MAPPING_INCONSISTENT;
        return result->outcome;
    }

    if (current_page >= 0) {
        const struct page *current =
            &ftl->blocks[current_page / ftl->pages_per_block]
                 .pages[current_page % ftl->pages_per_block];
        if (current->state != VALID || current->lba != record->lba ||
            current->data_token <= record->data_token) {
            result->outcome = RECOVERY_INVALID_RECORD;
            result->reason = RECOVERY_REASON_MAPPING_INCONSISTENT;
            return result->outcome;
        }
        result->overwritten = 1;
    }

    result->outcome = RECOVERY_RECOVERED;
    result->reason = RECOVERY_REASON_NONE;
    result->data_token = record->data_token;
    return result->outcome;
}

const char *recovery_outcome_name(enum recovery_outcome outcome)
{
    switch (outcome) {
    case RECOVERY_RECOVERED: return "recovered";
    case RECOVERY_UNRECOVERABLE: return "unrecoverable";
    case RECOVERY_INVALID_RECORD: return "invalid_record";
    default: return "unknown";
    }
}

const char *recovery_reason_name(enum recovery_reason reason)
{
    switch (reason) {
    case RECOVERY_REASON_NONE: return "none";
    case RECOVERY_REASON_BLOCK_ERASED: return "block_erased";
    case RECOVERY_REASON_PAGE_CHANGED: return "page_changed_or_reused";
    case RECOVERY_REASON_NO_DATA_TOKEN: return "no_data_token";
    case RECOVERY_REASON_MAPPING_INCONSISTENT: return "mapping_inconsistent";
    default: return "unknown";
    }
}
