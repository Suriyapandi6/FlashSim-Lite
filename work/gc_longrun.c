#include <stdio.h>
#include <stdlib.h>
#include "ftl.h"
#define NUM_BLOCKS 256
#define PAGES_PER_BLOCK 64
#define OVER_PROVISIONING 0.85
#define TOTAL_WRITES 1000000
int main(void) {
    struct ftl *ftl = ftl_create(NUM_BLOCKS, PAGES_PER_BLOCK, OVER_PROVISIONING);
    if (!ftl) return 2;
    srand(42);
    for (long i = 0; i < TOTAL_WRITES; ++i) {
        int lba = rand() % ftl->num_lbas;
        if (ftl_write(ftl, lba) != 0) {
            fprintf(stderr, "write failed at %ld\n", i + 1);
            ftl_destroy(ftl);
            return 1;
        }
    }
    long erases = 0;
    for (int i = 0; i < ftl->num_blocks; ++i) erases += ftl->blocks[i].erase_count;
    printf("writes=%ld flash=%ld gc_copies=%ld erases=%ld free=%d waf=%.4f\n",
           ftl->user_writes, ftl->flash_writes,
           ftl->flash_writes - ftl->user_writes, erases,
           ftl->free_page_count,
           (double)ftl->flash_writes / ftl->user_writes);
    int bad = 0;
    for (int lba = 0; lba < ftl->num_lbas; ++lba) {
        if (ftl->l2p[lba] >= 0 && ftl_read(ftl, lba) != 0) ++bad;
    }
    printf("mapping_errors=%d\n", bad);
    ftl_destroy(ftl);
    return bad ? 1 : 0;
}
