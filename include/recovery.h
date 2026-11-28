#ifndef FLASHSIM_RECOVERY_H
#define FLASHSIM_RECOVERY_H

#include <stddef.h>
#include <stdint.h>

#include "ftl.h"

enum recovery_outcome {
    RECOVERY_RECOVERED,
    RECOVERY_UNRECOVERABLE,
    RECOVERY_INVALID_RECORD
};

enum recovery_reason {
    RECOVERY_REASON_NONE,
    RECOVERY_REASON_BLOCK_ERASED,
    RECOVERY_REASON_PAGE_CHANGED,
    RECOVERY_REASON_NO_DATA_TOKEN,
    RECOVERY_REASON_MAPPING_INCONSISTENT
};

/* Snapshot identity for one invalidated physical page. */
struct recovery_record {
    int physical_page;
    int lba;
    uint64_t data_token;
    int block_erase_count;
};

struct recovery_result {
    enum recovery_outcome outcome;
    enum recovery_reason reason;
    int overwritten;
    uint64_t data_token;
};

/*
 * Captures all currently INVALID pages. The caller owns *records and must
 * release it with recovery_records_free().
 */
int recovery_scan_invalid(const struct ftl *ftl,
                          struct recovery_record **records,
                          size_t *record_count);
void recovery_records_free(struct recovery_record *records);

/*
 * Attempts to recover the version identified by record. A successful result
 * returns its token; overwritten is set when L2P resolves to a newer version.
 * The operation is read-only and does not alter FTL state.
 */
enum recovery_outcome recovery_attempt(
    const struct ftl *ftl, const struct recovery_record *record,
    struct recovery_result *result);

const char *recovery_outcome_name(enum recovery_outcome outcome);
const char *recovery_reason_name(enum recovery_reason reason);

#endif
