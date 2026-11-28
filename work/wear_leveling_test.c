#include <stdio.h>
#include <stdlib.h>

#include "wear_leveling.h"

static void set_page(struct ftl *ftl, int block_index, int page_index,
                     enum page_state state, int lba)
{
    struct block *block = &ftl->blocks[block_index];
    block->pages[page_index].state = state;
    block->pages[page_index].lba = lba;
    if (state == VALID) {
        block->valid_count++;
        ftl->l2p[lba] = block_index * ftl->pages_per_block + page_index;
    } else if (state == INVALID) {
        block->invalid_count++;
    }
}

int main(void)
{
    struct ftl *ftl = ftl_create(4, 4, 0.5);
    if (ftl == NULL) {
        fprintf(stderr, "FTL initialization failed\n");
        return EXIT_FAILURE;
    }

    /* An old, under-erased full block with two live and two invalid pages. */
    set_page(ftl, 0, 0, VALID, 0);
    set_page(ftl, 0, 1, VALID, 1);
    set_page(ftl, 0, 2, INVALID, -1);
    set_page(ftl, 0, 3, INVALID, -1);
    ftl->blocks[0].last_write_time = 0;

    /* The maximum erase count makes block 0 eligible for leveling. */
    for (int p = 0; p < 4; p++) {
        set_page(ftl, 1, p, VALID, p + 2);
    }
    ftl->blocks[1].erase_count = 3;
    ftl->blocks[1].last_write_time = 0;

    /* A second eligible block verifies preference for the lower count. */
    set_page(ftl, 2, 0, VALID, 6);
    set_page(ftl, 2, 1, VALID, 7);
    set_page(ftl, 2, 2, INVALID, -1);
    set_page(ftl, 2, 3, INVALID, -1);
    ftl->blocks[2].erase_count = 1;
    ftl->blocks[2].last_write_time = 0;

    ftl->free_page_count = 4;
    ftl->write_clock = WEAR_LEVELING_MIN_AGE + 1;

    int before[4];
    int after[4];
    wear_leveling_erase_histogram(ftl, before);
    if (before[0] != 0 || before[1] != 3 || before[2] != 1 || before[3] != 0) {
        fprintf(stderr, "initial erase histogram incorrect\n");
        ftl_destroy(ftl);
        return EXIT_FAILURE;
    }

    if (wear_leveling_run(ftl) != 1) {
        fprintf(stderr, "expected one block to be leveled\n");
        ftl_destroy(ftl);
        return EXIT_FAILURE;
    }

    wear_leveling_erase_histogram(ftl, after);
    if (after[0] != 1 || after[1] != 3 || after[2] != 1 || after[3] != 0 ||
        ftl->blocks[0].valid_count != 0 ||
        ftl->blocks[0].invalid_count != 0 || ftl->free_page_count != 6 ||
        ftl->flash_writes != 2 || ftl->user_writes != 0 ||
        ftl->gc_relocation_writes != 0 ||
        ftl->wear_leveling_relocation_writes != 2) {
        fprintf(stderr, "erase, relocation, or accounting result incorrect\n");
        ftl_destroy(ftl);
        return EXIT_FAILURE;
    }

    for (int lba = 0; lba < 8; lba++) {
        if (ftl_read(ftl, lba) != 0) {
            fprintf(stderr, "L2P mapping lost for LBA %d\n", lba);
            ftl_destroy(ftl);
            return EXIT_FAILURE;
        }
    }
    for (int p = 0; p < 4; p++) {
        if (ftl->blocks[0].pages[p].state != FREE ||
            ftl->blocks[0].pages[p].lba != -1) {
            fprintf(stderr, "leveled block was not fully erased\n");
            ftl_destroy(ftl);
            return EXIT_FAILURE;
        }
    }

    if (wear_leveling_run(ftl) != 1) {
        fprintf(stderr, "expected the next-lowest-wear block to be leveled\n");
        ftl_destroy(ftl);
        return EXIT_FAILURE;
    }

    wear_leveling_erase_histogram(ftl, after);
    if (after[0] != 1 || after[1] != 3 || after[2] != 2 || after[3] != 0 ||
        ftl->blocks[2].valid_count != 0 ||
        ftl->blocks[2].invalid_count != 0 || ftl->free_page_count != 8 ||
        ftl->flash_writes != 4 ||
        ftl->wear_leveling_relocation_writes != 4 ||
        ftl->gc_relocation_writes != 0) {
        fprintf(stderr, "second block selection or accounting incorrect\n");
        ftl_destroy(ftl);
        return EXIT_FAILURE;
    }

    if (wear_leveling_run(ftl) != 0) {
        fprintf(stderr, "unexpected third leveling operation\n");
        ftl_destroy(ftl);
        return EXIT_FAILURE;
    }

    puts("wear-leveling tests passed");
    ftl_destroy(ftl);
    return EXIT_SUCCESS;
}
