#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ftl.h"

#define NUM_BLOCKS 256
#define PAGES_PER_BLOCK 64
#define OVER_PROVISIONING 0.85
#define TOTAL_WRITES 1000000
#define GC_WATERMARK 64

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <seed> <Greedy|Cost-Benefit> <csv>\n", argv[0]);
        return 1;
    }

    char *end;
    unsigned int seed = (unsigned int)strtoul(argv[1], &end, 10);
    if (*end != '\0') return 1;

    enum gc_policy policy;
    const char *name = argv[2];

    if (strcmp(name, "Greedy") == 0)
        policy = GC_GREEDY;
    else if (strcmp(name, "Cost-Benefit") == 0)
        policy = GC_COST_BENEFIT;
    else {
        fprintf(stderr, "Unknown policy: %s\n", name);
        return 1;
    }

    struct ftl *ftl = ftl_create(
        NUM_BLOCKS, PAGES_PER_BLOCK, OVER_PROVISIONING
    );

    if (!ftl) {
        fprintf(stderr, "FTL creation failed\n");
        return 1;
    }

    if (ftl_set_gc_watermark(ftl, GC_WATERMARK) != 0) {
        fprintf(stderr, "Watermark configuration failed\n");
        ftl_destroy(ftl);
        return 1;
    }

    ftl_set_gc_policy(ftl, policy);

    /* Generate the workload before running the simulator.
       This guarantees both policies receive identical LBAs. */
    int *trace = malloc(sizeof(int) * TOTAL_WRITES);

    if (!trace) {
        fprintf(stderr, "Trace allocation failed\n");
        ftl_destroy(ftl);
        return 1;
    }

    srand(seed);

    for (long i = 0; i < TOTAL_WRITES; ++i)
        trace[i] = rand() % ftl->num_lbas;

    for (long i = 0; i < TOTAL_WRITES; ++i) {
        if (ftl_write(ftl, trace[i]) != 0) {
            fprintf(stderr, "%s seed %u: write failed at %ld\n",
                    name, seed, i + 1);
            free(trace);
            ftl_destroy(ftl);
            return 1;
        }
    }

    free(trace);

    long erases = 0;
    for (int i = 0; i < ftl->num_blocks; ++i)
        erases += ftl->blocks[i].erase_count;

    int mapping_errors = 0;

    for (int lba = 0; lba < ftl->num_lbas; ++lba) {
        if (ftl->l2p[lba] >= 0 && ftl_read(ftl, lba) != 0)
            mapping_errors++;
    }

    double waf = ftl->user_writes > 0
        ? (double)ftl->flash_writes / ftl->user_writes : 0.0;

    printf("\nSeed: %u | Policy: %s\n", seed, name);
    printf("Host writes: %ld\n", ftl->user_writes);
    printf("Flash writes: %ld\n", ftl->flash_writes);
    printf("GC relocation writes: %ld\n", ftl->gc_relocation_writes);
    printf("GC operations: %ld\n", ftl->gc_operations);
    printf("Block erases: %ld\n", erases);
    printf("WAF: %.6f\n", waf);
    printf("Mapping errors: %d\n", mapping_errors);

    FILE *csv = fopen(argv[3], "a");

    if (!csv) {
        perror("Cannot open CSV");
        ftl_destroy(ftl);
        return 1;
    }

    fprintf(csv, "%u,%s,%ld,%ld,%ld,%ld,%ld,%ld,%.6f,%d\n",
            seed, name, ftl->user_writes, ftl->flash_writes,
            ftl->gc_relocation_writes, ftl->gc_operations,
            erases, ftl->wear_leveling_relocation_writes,
            waf, mapping_errors);

    fclose(csv);
    ftl_destroy(ftl);

    return (mapping_errors != 0 ||
            ftl == NULL) ? 1 : 0;
}
