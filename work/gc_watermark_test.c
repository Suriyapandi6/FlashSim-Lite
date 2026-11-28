#include <stdio.h>

#include "ftl.h"
#include "gc.h"

int main(void)
{
    struct ftl *ftl = ftl_create(4, 4, 0.5);
    if (ftl == NULL) {
        fputs("FTL initialization failed\n", stderr);
        return 1;
    }

    if (ftl->gc_watermark != 4) {
        fputs("default watermark is not one block\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }

    struct block *victim = &ftl->blocks[0];
    victim->pages[0].state = VALID;
    victim->pages[0].lba = 0;
    victim->pages[1].state = INVALID;
    victim->pages[1].lba = 1;
    victim->pages[2].state = INVALID;
    victim->pages[2].lba = 2;
    victim->pages[3].state = INVALID;
    victim->pages[3].lba = 3;
    victim->valid_count = 1;
    victim->invalid_count = 3;
    ftl->l2p[0] = 0;
    ftl->free_page_count = 12;

    if (ftl_set_gc_watermark(ftl, 0) == 0 ||
        ftl_set_gc_watermark(ftl, 17) == 0 ||
        ftl_set_gc_watermark(ftl, 11) != 0) {
        fputs("watermark validation failed\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }

    gc_maybe_trigger(ftl, GC_GREEDY);
    if (ftl->gc_operations != 0 || ftl->free_page_count != 12) {
        fputs("GC ran above the configured watermark\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }

    if (ftl_set_gc_watermark(ftl, 12) != 0) {
        fputs("could not set watermark\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }
    gc_maybe_trigger(ftl, GC_GREEDY);

    if (ftl->gc_operations != 1 ||
        ftl->gc_victim_valid_pages != 1 ||
        ftl->gc_eligible_victim_candidates != 1 ||
        ftl->gc_relocation_writes != 1 ||
        ftl->free_page_count != 15 ||
        victim->erase_count != 1 ||
        victim->valid_count != 0 || victim->invalid_count != 0 ||
        ftl_read(ftl, 0) != 0) {
        fputs("GC did not preserve mapping/accounting at the watermark\n",
              stderr);
        ftl_destroy(ftl);
        return 1;
    }

    ftl_destroy(ftl);
    puts("GC watermark tests passed");
    return 0;
}
