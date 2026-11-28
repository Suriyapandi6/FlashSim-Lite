#include <stdio.h>
#include <stdlib.h>

#include "gc.h"

static int expect_victim(const char *name, struct ftl *ftl,
                         enum gc_policy policy, int expected)
{
    int actual = gc_select_victim(ftl, policy);

    if (actual != expected) {
        fprintf(stderr, "%s: expected victim %d, got %d\n",
                name, expected, actual);
        return 1;
    }
    return 0;
}

int main(void)
{
    struct block blocks[3] = {0};
    struct ftl ftl = {0};
    int failures = 0;

    ftl.blocks = blocks;
    ftl.num_blocks = 3;
    ftl.pages_per_block = 4;
    ftl.free_page_count = 4;
    ftl.write_clock = 100;

    /* Two eligible blocks; the empty one requires no relocation. */
    blocks[0].valid_count = 0;
    blocks[0].invalid_count = 4;
    blocks[0].last_write_time = 100;
    blocks[1].valid_count = 1;
    blocks[1].invalid_count = 3;
    blocks[1].last_write_time = 0;
    failures += expect_victim("zero valid pages", &ftl,
                              GC_COST_BENEFIT, 0);

    /* Fully valid blocks are ineligible; select the partial block. */
    blocks[0].valid_count = 4;
    blocks[0].invalid_count = 0;
    blocks[1].valid_count = 2;
    blocks[1].invalid_count = 2;
    blocks[1].last_write_time = 0;
    blocks[2].valid_count = 3;
    blocks[2].invalid_count = 1;
    blocks[2].last_write_time = 99;
    failures += expect_victim("fully valid block excluded", &ftl,
                              GC_COST_BENEFIT, 1);

    /* Scores: block 1 = 50; block 2 = 1/6. */
    failures += expect_victim("age and utilization score", &ftl,
                              GC_COST_BENEFIT, 1);

    /* Greedy remains based only on the smallest valid-page count. */
    failures += expect_victim("Greedy behavior preserved", &ftl,
                              GC_GREEDY, 1);

    if (failures != 0) {
        return EXIT_FAILURE;
    }

    puts("gc_select_victim tests passed");
    return EXIT_SUCCESS;
}
