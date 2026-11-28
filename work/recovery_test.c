#include <stdio.h>
#include <stdlib.h>

#include "ftl.h"
#include "gc.h"
#include "recovery.h"

static int check_physical_state(struct ftl *ftl)
{
    int free_pages = 0;
    int valid_pages = 0;
    int invalid_pages = 0;

    for (int b = 0; b < ftl->num_blocks; b++) {
        struct block *block = &ftl->blocks[b];
        int block_free = 0;
        int block_valid = 0;
        int block_invalid = 0;
        for (int p = 0; p < ftl->pages_per_block; p++) {
            struct page *page = &block->pages[p];
            if (page->state == FREE) {
                block_free++;
                if (page->data_token != 0 || page->lba != -1) return -1;
            } else if (page->state == VALID) {
                int physical = b * ftl->pages_per_block + p;
                block_valid++;
                if (page->data_token == 0 || page->lba < 0 ||
                    page->lba >= ftl->num_lbas ||
                    ftl->l2p[page->lba] != physical ||
                    ftl_read(ftl, page->lba) != 0) return -1;
            } else if (page->state == INVALID) {
                block_invalid++;
                if (page->data_token == 0 || page->lba < 0 ||
                    page->lba >= ftl->num_lbas) return -1;
            } else {
                return -1;
            }
        }
        if (block_free + block_valid + block_invalid != ftl->pages_per_block ||
            block_valid != block->valid_count ||
            block_invalid != block->invalid_count) return -1;
        free_pages += block_free;
        valid_pages += block_valid;
        invalid_pages += block_invalid;
    }

    if (free_pages != ftl->free_page_count ||
        free_pages + valid_pages + invalid_pages !=
            ftl->num_blocks * ftl->pages_per_block) return -1;
    return 0;
}

static int test_recovery_before_and_after_gc(void)
{
    struct ftl *ftl = ftl_create(4, 4, 0.5);
    if (ftl == NULL) return 1;

    const int writes[] = {0, 1, 2, 3, 0};
    for (size_t i = 0; i < sizeof(writes) / sizeof(writes[0]); i++) {
        if (ftl_write(ftl, writes[i]) != 0) {
            fputs("host write failed in recovery scenario\n", stderr);
            ftl_destroy(ftl);
            return 1;
        }
    }

    struct recovery_record *records = NULL;
    size_t count = 0;
    if (recovery_scan_invalid(ftl, &records, &count) != 0 || count != 1 ||
        records[0].physical_page != 0 || records[0].lba != 0 ||
        records[0].data_token == 0) {
        fputs("invalidated page was not captured correctly\n", stderr);
        recovery_records_free(records);
        ftl_destroy(ftl);
        return 1;
    }

    uint64_t old_token = records[0].data_token;
    struct recovery_result result;
    if (recovery_attempt(ftl, &records[0], &result) != RECOVERY_RECOVERED ||
        !result.overwritten || result.data_token != old_token ||
        result.reason != RECOVERY_REASON_NONE) {
        fputs("overwritten data was not recoverable before erase\n", stderr);
        recovery_records_free(records);
        ftl_destroy(ftl);
        return 1;
    }

    int current_physical = ftl->l2p[0];
    uint64_t current_token = ftl->blocks[
        current_physical / ftl->pages_per_block]
        .pages[current_physical % ftl->pages_per_block].data_token;
    if (current_token <= old_token || ftl_read(ftl, 0) != 0 ||
        check_physical_state(ftl) != 0) {
        fputs("current mapping or page state was incorrect before GC\n", stderr);
        recovery_records_free(records);
        ftl_destroy(ftl);
        return 1;
    }

    int watermark = ftl->free_page_count;
    if (ftl_set_gc_watermark(ftl, watermark) != 0) {
        recovery_records_free(records);
        ftl_destroy(ftl);
        return 1;
    }
    gc_maybe_trigger(ftl, GC_GREEDY);

    if (recovery_attempt(ftl, &records[0], &result) !=
            RECOVERY_UNRECOVERABLE ||
        result.reason != RECOVERY_REASON_BLOCK_ERASED ||
        ftl->blocks[0].erase_count != records[0].block_erase_count + 1 ||
        ftl->blocks[0].pages[0].state != FREE ||
        ftl->blocks[0].pages[0].data_token != 0 ||
        ftl->blocks[0].pages[0].lba != -1) {
        fputs("recovery record did not become unrecoverable after erase\n",
              stderr);
        recovery_records_free(records);
        ftl_destroy(ftl);
        return 1;
    }

    for (int lba = 0; lba < 4; lba++) {
        if (ftl_read(ftl, lba) != 0) {
            fputs("GC lost a current logical mapping\n", stderr);
            recovery_records_free(records);
            ftl_destroy(ftl);
            return 1;
        }
    }
    if (ftl->user_writes != 5 || ftl->gc_operations != 1 ||
        ftl->gc_relocation_writes != 3 || ftl->flash_writes != 8 ||
        ftl->flash_writes != ftl->user_writes +
                                 ftl->gc_relocation_writes ||
        check_physical_state(ftl) != 0) {
        fputs("write accounting, relocation, or page state changed\n", stderr);
        recovery_records_free(records);
        ftl_destroy(ftl);
        return 1;
    }

    recovery_records_free(records);
    ftl_destroy(ftl);
    return 0;
}

static int same_ftl_state(const struct ftl *a, const struct ftl *b)
{
    if (a->num_blocks != b->num_blocks ||
        a->pages_per_block != b->pages_per_block ||
        a->num_lbas != b->num_lbas ||
        a->free_page_count != b->free_page_count ||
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
    for (int block = 0; block < a->num_blocks; block++) {
        const struct block *ba = &a->blocks[block];
        const struct block *bb = &b->blocks[block];
        if (ba->valid_count != bb->valid_count ||
            ba->invalid_count != bb->invalid_count ||
            ba->erase_count != bb->erase_count) return 0;
        for (int page = 0; page < a->pages_per_block; page++) {
            const struct page *pa = &ba->pages[page];
            const struct page *pb = &bb->pages[page];
            if (pa->state != pb->state || pa->lba != pb->lba ||
                pa->data_token != pb->data_token) return 0;
        }
    }
    return 1;
}

static int test_optional_recovery_does_not_change_ftl(void)
{
    struct ftl *normal = ftl_create(8, 8, 0.5);
    struct ftl *observed = ftl_create(8, 8, 0.5);
    if (normal == NULL || observed == NULL) {
        ftl_destroy(normal);
        ftl_destroy(observed);
        return 1;
    }

    for (int i = 0; i < 400; i++) {
        int lba = (i * 13 + (i / 9) * 3) % normal->num_lbas;
        if (ftl_write(normal, lba) != 0 || ftl_write(observed, lba) != 0) {
            fputs("write failed in optional-recovery comparison\n", stderr);
            ftl_destroy(normal);
            ftl_destroy(observed);
            return 1;
        }
        if (i % 13 == 12) {
            struct recovery_record *records = NULL;
            size_t count = 0;
            if (recovery_scan_invalid(observed, &records, &count) != 0) {
                fputs("optional recovery scan failed\n", stderr);
                recovery_records_free(records);
                ftl_destroy(normal);
                ftl_destroy(observed);
                return 1;
            }
            for (size_t j = 0; j < count; j++) {
                struct recovery_result result;
                (void)recovery_attempt(observed, &records[j], &result);
            }
            recovery_records_free(records);
        }
    }

    int equal = same_ftl_state(normal, observed) &&
                check_physical_state(normal) == 0 &&
                check_physical_state(observed) == 0 &&
                normal->flash_writes == normal->user_writes +
                    normal->gc_relocation_writes +
                    normal->wear_leveling_relocation_writes &&
                observed->flash_writes == observed->user_writes +
                    observed->gc_relocation_writes +
                    observed->wear_leveling_relocation_writes;
    ftl_destroy(normal);
    ftl_destroy(observed);
    if (!equal) {
        fputs("optional recovery calls changed normal FTL results\n", stderr);
        return 1;
    }
    return 0;
}

int main(void)
{
    if (test_recovery_before_and_after_gc() != 0 ||
        test_optional_recovery_does_not_change_ftl() != 0) {
        return 1;
    }
    puts("Basic deleted-data recovery tests passed");
    puts("Demonstrated: overwritten version recovered before erase;");
    puts("             same record unrecoverable after GC block erase.");
    puts("Verified: recovery calls leave normal mappings, page states, and WAF unchanged.");
    return 0;
}
