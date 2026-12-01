#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ftl.h"
#include "workload.h"
#include "wear_leveling.h"

#define NUM_BLOCKS 256
#define PAGES_PER_BLOCK 64
#define UTILIZATION 0.85
#define TOTAL_WRITES 1000000L
#define FIRST_CHECKPOINT 250000L
#define OUTPUT_PATH "outputs/wear-distribution/wear_distribution.csv"

struct workload_config {
    const char *name;
    enum workload_type type;
    double hot_write_probability;
    double hot_region_fraction;
};

static const unsigned int seeds[] = {42U, 43U, 44U};
static const struct workload_config workloads[] = {
    {"Uniform", WORKLOAD_UNIFORM, 0.0, 0.0},
    {"Hot/cold 80% writes / 20% region", WORKLOAD_HOTCOLD, 0.8, 0.2},
    {"Hot/cold 80% writes / 10% region", WORKLOAD_HOTCOLD, 0.8, 0.1},
    {"Hot/cold 90% writes / 20% region", WORKLOAD_HOTCOLD, 0.9, 0.2}
};

static int write_snapshot(FILE *csv, struct ftl *ftl,
                          const char *workload_name, unsigned int seed,
                          const char *policy_name, long checkpoint,
                          long wear_leveling_operations)
{
    int *counts = NULL;
    unsigned char *seen = NULL;
    long total_erases = 0;
    int minimum = 0;
    int maximum = 0;
    long sum = 0;
    double mean;
    double squared_difference_sum = 0.0;
    int status = -1;

    if (ftl == NULL || ftl->num_blocks != NUM_BLOCKS ||
        ftl->user_writes != checkpoint) {
        fprintf(stderr, "Snapshot state mismatch at %ld writes.\n", checkpoint);
        return -1;
    }

    counts = malloc((size_t)ftl->num_blocks * sizeof(*counts));
    seen = calloc((size_t)ftl->num_blocks, sizeof(*seen));
    if (counts == NULL || seen == NULL) {
        fprintf(stderr, "Could not allocate erase-count validation arrays.\n");
        goto cleanup;
    }

    wear_leveling_erase_histogram(ftl, counts);
    for (int block_id = 0; block_id < ftl->num_blocks; block_id++) {
        if (seen[block_id] != 0 || counts[block_id] < 0) {
            fprintf(stderr, "Invalid or duplicate block %d at checkpoint %ld.\n",
                    block_id, checkpoint);
            goto cleanup;
        }
        seen[block_id] = 1;
        total_erases += counts[block_id];
        sum += counts[block_id];
        if (block_id == 0 || counts[block_id] < minimum)
            minimum = counts[block_id];
        if (block_id == 0 || counts[block_id] > maximum)
            maximum = counts[block_id];
    }
    for (int block_id = 0; block_id < ftl->num_blocks; block_id++) {
        if (seen[block_id] != 1) {
            fprintf(stderr, "Missing block %d at checkpoint %ld.\n",
                    block_id, checkpoint);
            goto cleanup;
        }
    }

    if (ftl->flash_writes != ftl->user_writes +
            ftl->gc_relocation_writes +
            ftl->wear_leveling_relocation_writes ||
        total_erases != ftl->gc_operations + wear_leveling_operations ||
        (strcmp(policy_name, "Greedy") == 0 &&
         (wear_leveling_operations != 0 ||
          ftl->wear_leveling_relocation_writes != 0))) {
        fprintf(stderr,
                "Counter reconciliation failed for %s seed %u at %ld writes "
                "(block erases=%ld, GC=%ld, WL=%ld).\n",
                policy_name, seed, checkpoint, total_erases,
                ftl->gc_operations, wear_leveling_operations);
        goto cleanup;
    }

    mean = (double)sum / ftl->num_blocks;
    for (int block_id = 0; block_id < ftl->num_blocks; block_id++) {
        double difference = counts[block_id] - mean;
        squared_difference_sum += difference * difference;
    }

    for (int block_id = 0; block_id < ftl->num_blocks; block_id++) {
        if (fprintf(csv, "\"%s\",%u,\"%s\",%ld,%d,%d\n",
                    workload_name, seed, policy_name, checkpoint,
                    block_id, counts[block_id]) < 0) {
            perror("Could not write erase-distribution CSV row");
            goto cleanup;
        }
    }
    if (fflush(csv) != 0) {
        perror("Could not flush erase-distribution CSV");
        goto cleanup;
    }

    printf("CAPTURE,%s,%u,%s,%ld blocks=%d erases=%ld gc=%ld wl=%ld "
           "min=%d max=%d mean=%.6f sd=%.6f waf=%.6f\n",
           workload_name, seed, policy_name, checkpoint, ftl->num_blocks,
           total_erases, ftl->gc_operations, wear_leveling_operations,
           minimum, maximum, mean,
           sqrt(squared_difference_sum / ftl->num_blocks),
           (double)ftl->flash_writes / ftl->user_writes);
    status = 0;

cleanup:
    free(counts);
    free(seen);
    return status;
}

static int run_policy(FILE *csv, const int *trace, int num_lbas,
                      const char *workload_name, unsigned int seed,
                      int enable_wear_leveling)
{
    const char *policy_name = enable_wear_leveling ? "Greedy+WL" : "Greedy";
    struct ftl *ftl = ftl_create(NUM_BLOCKS, PAGES_PER_BLOCK, UTILIZATION);
    long wear_leveling_operations = 0;
    int status = -1;

    if (ftl == NULL) {
        fprintf(stderr, "%s: FTL initialization failed.\n", policy_name);
        return -1;
    }
    if (ftl_set_gc_watermark(ftl, PAGES_PER_BLOCK) != 0) {
        fprintf(stderr, "%s: could not set matching GC watermark.\n",
                policy_name);
        goto cleanup;
    }
    ftl_set_gc_policy(ftl, GC_GREEDY);

    for (long index = 0; index < TOTAL_WRITES; index++) {
        long completed = index + 1;
        if (ftl_write(ftl, trace[index]) != 0) {
            fprintf(stderr, "%s seed %u: host write failed at %ld.\n",
                    policy_name, seed, completed);
            goto cleanup;
        }

        if (enable_wear_leveling && completed > WEAR_LEVELING_START_WRITE &&
            (completed - WEAR_LEVELING_START_WRITE) %
                WEAR_LEVELING_INTERVAL == 0) {
            int leveled = wear_leveling_run(ftl);
            if (leveled < 0) {
                fprintf(stderr, "%s seed %u: wear leveling failed at %ld.\n",
                        policy_name, seed, completed);
                goto cleanup;
            }
            wear_leveling_operations += leveled;
        }

        if (completed == FIRST_CHECKPOINT || completed == TOTAL_WRITES) {
            if (write_snapshot(csv, ftl, workload_name, seed, policy_name,
                               completed, wear_leveling_operations) != 0)
                goto cleanup;
        }
    }

    if (ftl->user_writes != TOTAL_WRITES ||
        ftl->gc_victim_valid_pages != ftl->gc_relocation_writes) {
        fprintf(stderr, "%s seed %u: final FTL accounting validation failed.\n",
                policy_name, seed);
        goto cleanup;
    }
    status = 0;

cleanup:
    ftl_destroy(ftl);
    (void)num_lbas;
    return status;
}

int main(void)
{
    FILE *csv = NULL;
    struct ftl *geometry = NULL;
    int *trace = NULL;
    int status = EXIT_FAILURE;
    int num_lbas;

    geometry = ftl_create(NUM_BLOCKS, PAGES_PER_BLOCK, UTILIZATION);
    if (geometry == NULL) {
        fprintf(stderr, "Could not initialize simulator geometry.\n");
        goto cleanup;
    }
    num_lbas = geometry->num_lbas;
    ftl_destroy(geometry);
    geometry = NULL;

    trace = malloc((size_t)TOTAL_WRITES * sizeof(*trace));
    if (trace == NULL) {
        fprintf(stderr, "Could not allocate workload trace.\n");
        goto cleanup;
    }

    csv = fopen(OUTPUT_PATH, "wx");
    if (csv == NULL) {
        perror("Could not create new wear-distribution CSV (refusing overwrite)");
        goto cleanup;
    }
    if (fprintf(csv, "workload,seed,policy,checkpoint_writes,block_id,erase_count\n") < 0) {
        perror("Could not write CSV header");
        goto cleanup;
    }

    printf("Capturing four matched workloads, seeds 42/43/44, "
           "Greedy and Greedy+WL; %ld writes, checkpoints %ld and %ld.\n",
           TOTAL_WRITES, FIRST_CHECKPOINT, TOTAL_WRITES);
    for (size_t workload_index = 0;
         workload_index < sizeof(workloads) / sizeof(workloads[0]);
         workload_index++) {
        const struct workload_config *config = &workloads[workload_index];
        for (size_t seed_index = 0;
             seed_index < sizeof(seeds) / sizeof(seeds[0]); seed_index++) {
            unsigned int seed = seeds[seed_index];
            if (workload_generate(trace, num_lbas, config->type, TOTAL_WRITES,
                                  config->hot_write_probability,
                                  config->hot_region_fraction, seed) != 0) {
                fprintf(stderr, "Workload generation failed for %s seed %u.\n",
                        config->name, seed);
                goto cleanup;
            }
            if (run_policy(csv, trace, num_lbas, config->name, seed, 0) != 0 ||
                run_policy(csv, trace, num_lbas, config->name, seed, 1) != 0)
                goto cleanup;
        }
    }

    status = EXIT_SUCCESS;

cleanup:
    free(trace);
    if (geometry != NULL)
        ftl_destroy(geometry);
    if (csv != NULL && fclose(csv) != 0) {
        perror("Could not close wear-distribution CSV");
        status = EXIT_FAILURE;
    }
    if (status == EXIT_SUCCESS)
        puts("Capture complete.");
    else
        fputs("Capture failed; inspect the new output before using it.\n", stderr);
    return status;
}