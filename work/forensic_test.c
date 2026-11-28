#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "forensic.h"
#include "gc.h"

static int check_page_and_block_totals(const struct ftl *ftl)
{
    int free_pages = 0;
    int valid_pages = 0;
    int invalid_pages = 0;
    for (int b = 0; b < ftl->num_blocks; b++) {
        const struct block *block = &ftl->blocks[b];
        int block_free = 0;
        int block_valid = 0;
        int block_invalid = 0;
        for (int p = 0; p < ftl->pages_per_block; p++) {
            const struct page *page = &block->pages[p];
            if (page->state == FREE) block_free++;
            else if (page->state == VALID) {
                int physical = b * ftl->pages_per_block + p;
                block_valid++;
                if (page->lba < 0 || page->lba >= ftl->num_lbas ||
                    ftl->l2p[page->lba] != physical ||
                    page->data_token == 0 || ftl_read((struct ftl *)ftl,
                                                       page->lba) != 0) {
                    return -1;
                }
            }
            else if (page->state == INVALID) block_invalid++;
            else return -1;
        }
        if (block_free + block_valid + block_invalid != ftl->pages_per_block ||
            block_valid != block->valid_count ||
            block_invalid != block->invalid_count) return -1;
        free_pages += block_free;
        valid_pages += block_valid;
        invalid_pages += block_invalid;
    }
    (void)valid_pages;
    (void)invalid_pages;
    return free_pages == ftl->free_page_count ? 0 : -1;
}

static int same_state(const struct ftl *a, const struct ftl *b)
{
    if (a->num_blocks != b->num_blocks ||
        a->pages_per_block != b->pages_per_block ||
        a->num_lbas != b->num_lbas ||
        a->free_page_count != b->free_page_count ||
        a->gc_watermark != b->gc_watermark ||
        a->write_block != b->write_block ||
        a->write_page != b->write_page ||
        a->write_clock != b->write_clock ||
        a->next_data_token != b->next_data_token ||
        a->gc_policy != b->gc_policy ||
        a->user_writes != b->user_writes ||
        a->gc_relocation_writes != b->gc_relocation_writes ||
        a->wear_leveling_relocation_writes !=
            b->wear_leveling_relocation_writes ||
        a->flash_writes != b->flash_writes ||
        a->gc_operations != b->gc_operations ||
        a->gc_victim_valid_pages != b->gc_victim_valid_pages ||
        a->gc_eligible_victim_candidates !=
            b->gc_eligible_victim_candidates) return 0;

    for (int lba = 0; lba < a->num_lbas; lba++) {
        if (a->l2p[lba] != b->l2p[lba]) return 0;
    }
    for (int bidx = 0; bidx < a->num_blocks; bidx++) {
        const struct block *ba = &a->blocks[bidx];
        const struct block *bb = &b->blocks[bidx];
        if (ba->valid_count != bb->valid_count ||
            ba->invalid_count != bb->invalid_count ||
            ba->erase_count != bb->erase_count ||
            ba->last_write_time != bb->last_write_time) return 0;
        for (int p = 0; p < a->pages_per_block; p++) {
            const struct page *pa = &ba->pages[p];
            const struct page *pb = &bb->pages[p];
            if (pa->state != pb->state || pa->lba != pb->lba ||
                pa->data_token != pb->data_token) return 0;
        }
    }
    return 1;
}

static int report_contains(const struct forensic_snapshot *snapshot,
                           const char *needle)
{
    FILE *file = tmpfile();
    if (file == NULL) return 0;
    int result = 0;
    if (forensic_report_write(file, snapshot) == 0 &&
        fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length >= 0 && fseek(file, 0, SEEK_SET) == 0) {
            char *text = malloc((size_t)length + 1);
            if (text != NULL &&
                fread(text, 1, (size_t)length, file) == (size_t)length) {
                text[length] = '\0';
                result = strstr(text, needle) != NULL;
            }
            free(text);
        }
    }
    fclose(file);
    return result;
}

static int check_snapshot_totals(const struct forensic_snapshot *snapshot)
{
    size_t free_pages = 0, valid_pages = 0, invalid_pages = 0;
    size_t current = 0, overwritten = 0, recoverable = 0;
    size_t unrecoverable = 0, inconsistent = 0;
    if (snapshot == NULL || snapshot->page_count != snapshot->summary.physical_pages ||
        snapshot->block_count == 0) return -1;
    for (size_t i = 0; i < snapshot->block_count; i++) {
        const struct forensic_block_summary *b = &snapshot->blocks[i];
        size_t block_classes = 0, bc_free = 0, bc_valid = 0, bc_invalid = 0;
        size_t bc_current = 0, bc_overwritten = 0, bc_recoverable = 0;
        size_t bc_unrecoverable = 0, bc_inconsistent = 0;
        if (b->total_pages != b->free_pages + b->valid_pages + b->invalid_pages ||
            b->recoverable_versions > b->invalid_pages ||
            b->block_id != (int)i) return -1;
        for (size_t p = 0; p < snapshot->page_count; p++) {
            const struct forensic_page_record *page = &snapshot->pages[p];
            if (page->block_id != b->block_id) continue;
            block_classes++;
            if (page->state == FREE) { free_pages++; bc_free++; }
            else if (page->state == VALID) { valid_pages++; bc_valid++; }
            else if (page->state == INVALID) { invalid_pages++; bc_invalid++; }
            else return -1;
            if (page->current_version) { current++; bc_current++; }
            if (page->overwritten_version) { overwritten++; bc_overwritten++; }
            if (page->classification == FORENSIC_PAGE_RECOVERABLE ||
                page->classification == FORENSIC_PAGE_OVERWRITTEN_RECOVERABLE) {
                recoverable++; bc_recoverable++;
            }
            if (page->classification == FORENSIC_PAGE_UNRECOVERABLE) { unrecoverable++; bc_unrecoverable++; }
            if (page->classification == FORENSIC_PAGE_INCONSISTENT) { inconsistent++; bc_inconsistent++; }
        }
        if (block_classes != (size_t)b->total_pages || bc_free != (size_t)b->free_pages ||
            bc_valid != (size_t)b->valid_pages || bc_invalid != (size_t)b->invalid_pages ||
            bc_current != (size_t)b->current_versions ||
            bc_overwritten != (size_t)b->overwritten_resident_versions ||
            bc_recoverable != (size_t)b->recoverable_versions ||
            bc_unrecoverable != (size_t)b->unrecoverable_versions ||
            bc_inconsistent != (size_t)b->inconsistent_pages) return -1;
    }
    return free_pages == snapshot->summary.free_pages &&
           valid_pages == snapshot->summary.valid_pages &&
           invalid_pages == snapshot->summary.invalid_pages &&
           current == snapshot->summary.current_versions &&
           overwritten == snapshot->summary.overwritten_resident_versions &&
           recoverable == snapshot->summary.recoverable_versions &&
           unrecoverable == snapshot->summary.unrecoverable_versions &&
           inconsistent == snapshot->summary.inconsistent_pages ? 0 : -1;
}

static int test_resident_timeline_and_recovery_window(void)
{
    struct ftl *ftl = ftl_create(4, 4, 0.5);
    if (ftl == NULL) return 1;
    const int writes[] = {0, 1, 2, 3, 0};
    for (size_t i = 0; i < sizeof(writes) / sizeof(writes[0]); i++) {
        if (ftl_write(ftl, writes[i]) != 0) {
            fputs("write failed while preparing forensic timeline\n", stderr);
            ftl_destroy(ftl);
            return 1;
        }
    }

    struct forensic_snapshot *before = NULL;
    if (forensic_snapshot_create(ftl, NULL, 0, &before) != 0 ||
        before == NULL) {
        fputs("could not create pre-GC forensic snapshot\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }

    int lba_zero_versions = 0;
    uint64_t prior_token = 0;
    uint64_t current_token = 0;
    for (size_t i = 0; i < before->version_count; i++) {
        const struct forensic_version_record *v = &before->versions[i];
        if (v->lba != 0) continue;
        if (lba_zero_versions > 0 && v->data_token <= prior_token) {
            fputs("LBA timeline is not ordered by version token\n", stderr);
            forensic_snapshot_free(before);
            ftl_destroy(ftl);
            return 1;
        }
        lba_zero_versions++;
        prior_token = v->data_token;
        if (v->current_version) current_token = v->data_token;
    }

    const struct forensic_page_record *old_page = &before->pages[0];
    if (before->summary.physical_pages != 16 ||
        before->summary.free_pages != 11 ||
        before->summary.valid_pages != 4 ||
        before->summary.invalid_pages != 1 ||
        before->summary.current_versions != 4 ||
        before->summary.overwritten_resident_versions != 1 ||
        before->summary.recoverable_versions != 1 ||
        before->summary.inconsistent_pages != 0 ||
        before->summary.unrecoverable_versions != 0 ||
        before->summary.consistency_errors != 0 ||
        before->block_count != 4 || before->blocks[0].total_pages != 4 ||
        before->blocks[0].valid_pages != 3 || before->blocks[0].invalid_pages != 1 ||
        before->blocks[0].free_pages != 0 || before->blocks[0].current_versions != 3 ||
        before->blocks[0].overwritten_resident_versions != 1 ||
        before->blocks[0].recoverable_versions != 1 ||
        before->blocks[0].unrecoverable_versions != 0 ||
        before->blocks[0].inconsistent_pages != 0 ||
        before->blocks[1].total_pages != 4 || before->blocks[1].valid_pages != 1 ||
        before->blocks[1].invalid_pages != 0 || before->blocks[1].free_pages != 3 ||
        before->blocks[1].current_versions != 1 ||
        before->blocks[2].total_pages != 4 || before->blocks[2].valid_pages != 0 ||
        before->blocks[2].invalid_pages != 0 || before->blocks[2].free_pages != 4 ||
        before->blocks[3].total_pages != 4 || before->blocks[3].valid_pages != 0 ||
        before->blocks[3].invalid_pages != 0 || before->blocks[3].free_pages != 4 ||
        check_snapshot_totals(before) != 0 ||
        !report_contains(before, "Summary: pages=16 free=11 valid=4 invalid=1; current=4 overwritten_resident=1 recoverable=1 unrecoverable=0 inconsistent=0 consistency_errors=0") ||
        !report_contains(before, "0,0,4,3,1,0,3,1,1,0,0,") ||
        old_page->state != INVALID ||
        old_page->classification != FORENSIC_PAGE_OVERWRITTEN_RECOVERABLE ||
        !old_page->recoverable || !old_page->overwritten_version ||
        lba_zero_versions != 2 || current_token <= old_page->data_token ||
        before->recovery_record_count != 1 ||
        !report_contains(before, "OVERWRITTEN_RECOVERABLE") ||
        !report_contains(before, "LBA 0:")) {
        fputs("pre-GC forensic classifications or report totals incorrect\n",
              stderr);
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }

    const struct recovery_record *records = before->recovery_records;
    size_t record_count = before->recovery_record_count;
    if (ftl_set_gc_watermark(ftl, ftl->free_page_count) != 0) {
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }
    gc_maybe_trigger(ftl, GC_GREEDY);

    struct forensic_snapshot *after = NULL;
    if (forensic_snapshot_create(ftl, records, record_count, &after) != 0 ||
        after == NULL) {
        fputs("could not create post-GC forensic snapshot\n", stderr);
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }
    if (after->summary.prior_free_slots_now != 1 ||
        after->summary.prior_occupied_slots_now != 0 ||
        after->summary.prior_recoverable_versions != 0 ||
        after->prior_record_count != 1 ||
        after->prior_records[0].status != FORENSIC_PRIOR_SLOT_FREE_NOW ||
        after->prior_records[0].reason != RECOVERY_REASON_BLOCK_ERASED ||
        after->pages[0].state != FREE || after->pages[0].data_token != 0 ||
        after->summary.consistency_errors != 0 ||
        after->summary.physical_pages != 16 || after->summary.free_pages != 12 ||
        after->summary.valid_pages != 4 || after->summary.invalid_pages != 0 ||
        after->summary.current_versions != 4 || after->summary.recoverable_versions != 0 ||
        after->summary.inconsistent_pages != 0 || check_snapshot_totals(after) != 0 ||
        !report_contains(after, "Prior records: recoverable=0 slot_free_now=1 slot_occupied_now=0 changed=0 invalid=0") ||
        !report_contains(after, "SLOT_FREE_NOW")) {
        fputs("post-GC erased-version report incorrect\n", stderr);
        forensic_snapshot_free(after);
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }

    /* Reuse the erased physical slot and prove the saved record stays stale. */
    ftl->write_block = 0;
    ftl->write_page = 0;
    if (ftl_write(ftl, 4) != 0 || ftl->blocks[0].pages[0].state != VALID ||
        ftl->blocks[0].pages[0].data_token == old_page->data_token) {
        fputs("reused physical page did not receive a new token\n", stderr);
        forensic_snapshot_free(after);
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }
    struct recovery_result recovery_result;
    if (recovery_attempt(ftl, records, &recovery_result) !=
            RECOVERY_UNRECOVERABLE ||
        recovery_result.reason != RECOVERY_REASON_BLOCK_ERASED ||
        ftl_read(ftl, 4) != 0 || check_page_and_block_totals(ftl) != 0) {
        fputs("stale record identified newer page contents\n", stderr);
        forensic_snapshot_free(after);
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }

    struct forensic_snapshot *reused = NULL;
    if (forensic_snapshot_create(ftl, records, record_count, &reused) != 0 ||
        reused == NULL || reused->summary.prior_free_slots_now != 0 ||
        reused->summary.prior_occupied_slots_now != 1 ||
        reused->prior_records[0].status != FORENSIC_PRIOR_SLOT_OCCUPIED_NOW ||
        reused->pages[0].classification != FORENSIC_PAGE_CURRENT_VALID ||
        reused->pages[0].data_token == old_page->data_token ||
        !report_contains(reused, "Prior records: recoverable=0 slot_free_now=0 slot_occupied_now=1 changed=0 invalid=0") ||
        !report_contains(reused, "SLOT_OCCUPIED_BY_NEWER_CONTENTS")) {
        fputs("reused slot was not distinguished from erased data\n", stderr);
        forensic_snapshot_free(reused);
        forensic_snapshot_free(after);
        forensic_snapshot_free(before);
        ftl_destroy(ftl);
        return 1;
    }

    forensic_snapshot_free(reused);
    forensic_snapshot_free(after);
    forensic_snapshot_free(before);
    ftl_destroy(ftl);
    return 0;
}

static int test_forensic_snapshots_are_read_only(void)
{
    struct ftl *plain = ftl_create(8, 8, 0.5);
    struct ftl *analyzed = ftl_create(8, 8, 0.5);
    if (plain == NULL || analyzed == NULL) {
        ftl_destroy(plain);
        ftl_destroy(analyzed);
        return 1;
    }

    for (int i = 0; i < 500; i++) {
        int lba = (i * 13 + (i / 9) * 3) % plain->num_lbas;
        if (ftl_write(plain, lba) != 0 || ftl_write(analyzed, lba) != 0) {
            fputs("write failed in forensic A/B comparison\n", stderr);
            ftl_destroy(plain);
            ftl_destroy(analyzed);
            return 1;
        }
        if (i % 17 == 16) {
            struct forensic_snapshot *snapshot = NULL;
            if (forensic_snapshot_create(analyzed, NULL, 0, &snapshot) != 0 ||
                snapshot == NULL || snapshot->summary.consistency_errors != 0 ||
                !same_state(plain, analyzed)) {
                fputs("forensic snapshot changed or misreported FTL state\n",
                      stderr);
                forensic_snapshot_free(snapshot);
                ftl_destroy(plain);
                ftl_destroy(analyzed);
                return 1;
            }
            forensic_snapshot_free(snapshot);
        }
    }

    int equal = same_state(plain, analyzed) &&
                check_page_and_block_totals(plain) == 0 &&
                check_page_and_block_totals(analyzed) == 0 &&
                plain->flash_writes == plain->user_writes +
                    plain->gc_relocation_writes +
                    plain->wear_leveling_relocation_writes &&
                analyzed->flash_writes == analyzed->user_writes +
                    analyzed->gc_relocation_writes +
                    analyzed->wear_leveling_relocation_writes;
    ftl_destroy(plain);
    ftl_destroy(analyzed);
    if (!equal) {
        fputs("forensic A/B state, mapping, or WAF comparison failed\n", stderr);
        return 1;
    }
    return 0;
}

int main(void)
{
    if (test_resident_timeline_and_recovery_window() != 0 ||
        test_forensic_snapshots_are_read_only() != 0) return 1;
    puts("Forensic tests passed: page classes, block totals, version timeline,");
    puts("recovery window, erase/reuse detection, and read-only A/B behavior.");
    return 0;
}
