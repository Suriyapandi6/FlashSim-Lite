#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "ftl.h"
#include "workload.h"
#include "wear_leveling.h"

#define NUM_BLOCKS 256
#define PAGES_PER_BLOCK 64
#define OVER_PROVISIONING 0.85
#define TOTAL_WRITES 1000000L
#define THEORY_WARMUP_WRITES 250000L
#define THEORY_INTERVAL_WRITES 100000L
#define THEORY_INTERVAL_COUNT (TOTAL_WRITES / THEORY_INTERVAL_WRITES)

/* Edit these lists to change the reproducible evaluation matrix. */
static const unsigned int RANDOM_SEEDS[] = {42U, 43U, 44U};
static const double REQUESTED_UTILIZATIONS[] = {
    0.70, 0.75, 0.80, 0.85, 0.90, 0.95
};
static const int GC_WATERMARKS[] = {64, 128, 256};

struct workload_config {
    const char *name;
    enum workload_type type;
    double hot_write_probability;
    double hot_region_fraction;
};

static const struct workload_config WORKLOAD_CONFIGS[] = {
    {"Uniform", WORKLOAD_UNIFORM, 0.0, 0.0},
    {"Hot/cold 80% writes / 20% region", WORKLOAD_HOTCOLD, 0.8, 0.2},
    {"Hot/cold 80% writes / 10% region", WORKLOAD_HOTCOLD, 0.8, 0.1},
    {"Hot/cold 90% writes / 20% region", WORKLOAD_HOTCOLD, 0.9, 0.2}
};

struct interval_result {
    long user_writes;
    long gc_relocation_writes;
    long wear_leveling_relocation_writes;
    long flash_writes;
    long gc_operations;
    long gc_victim_valid_pages;
    long gc_eligible_victim_candidates;
    int free_pages;
    int valid_pages;
    int invalid_pages;
};

struct run_result {
    long user_writes;
    long gc_relocation_writes;
    long wear_leveling_relocation_writes;
    long flash_writes;
    long erases;
    long gc_operations;
    long gc_victim_valid_pages;
    long gc_eligible_victim_candidates;
    double waf;
    double wear_before_min;
    double wear_before_max;
    double wear_before_sd;
    double wear_after_min;
    double wear_after_max;
    double wear_after_sd;
    long wear_leveling_operations;
    double post_warmup_waf;
    int interval_count;
    struct interval_result intervals[THEORY_INTERVAL_COUNT];
};

static void calculate_wear_summary(const int *counts, int count,
                                   double *minimum, double *maximum,
                                   double *standard_deviation)
{
    long sum = 0;
    *minimum = counts[0];
    *maximum = counts[0];
    for (int i = 0; i < count; i++) {
        if (counts[i] < *minimum) *minimum = counts[i];
        if (counts[i] > *maximum) *maximum = counts[i];
        sum += counts[i];
    }

    double mean = (double)sum / count;
    double squared_difference_sum = 0.0;
    for (int i = 0; i < count; i++) {
        double difference = counts[i] - mean;
        squared_difference_sum += difference * difference;
    }
    *standard_deviation = sqrt(squared_difference_sum / count);
}

static int run_policy(enum gc_policy policy, const char *name,
                      double utilization, const int *workload,
                      int enable_wear_leveling, long warmup_writes,
                      int gc_watermark,
                      struct run_result *result)
{
    result->wear_leveling_operations = 0;
    result->interval_count = 0;
    struct ftl *ftl = ftl_create(
        NUM_BLOCKS, PAGES_PER_BLOCK, utilization);
    if (ftl == NULL) {
        fprintf(stderr, "%s: FTL initialization failed.\n", name);
        return -1;
    }

    if (ftl_set_gc_watermark(ftl, gc_watermark) != 0) {
        fprintf(stderr, "%s: invalid GC watermark %d.\n",
                name, gc_watermark);
        ftl_destroy(ftl);
        return -1;
    }

    ftl_set_gc_policy(ftl, policy);
    int *written = calloc((size_t)ftl->num_lbas, sizeof(*written));
    int *wear_before = malloc((size_t)ftl->num_blocks * sizeof(*wear_before));
    int *wear_after = malloc((size_t)ftl->num_blocks * sizeof(*wear_after));
    if (written == NULL || wear_before == NULL || wear_after == NULL) {
        fprintf(stderr, "%s: could not allocate verification data.\n", name);
        free(written);
        free(wear_before);
        free(wear_after);
        ftl_destroy(ftl);
        return -1;
    }

    long warmup_flash_writes = warmup_writes == 0 ? 0 : -1;
    for (long i = 0; i < TOTAL_WRITES; i++) {
        int lba = workload[i];
        if (ftl_write(ftl, lba) != 0) {
            fprintf(stderr, "%s: write failed at operation %ld.\n", name, i + 1);
            free(written);
            free(wear_before);
            free(wear_after);
            ftl_destroy(ftl);
            return -1;
        }
        written[lba] = 1;

        long completed_writes = i + 1;
        if (warmup_writes > 0 && completed_writes == warmup_writes) {
            warmup_flash_writes = ftl->flash_writes;
        }
        if (completed_writes == WEAR_LEVELING_START_WRITE) {
            wear_leveling_erase_histogram(ftl, wear_before);
        }
        if (enable_wear_leveling &&
            completed_writes > WEAR_LEVELING_START_WRITE &&
            (completed_writes - WEAR_LEVELING_START_WRITE)
                % WEAR_LEVELING_INTERVAL == 0) {
            int leveled = wear_leveling_run(ftl);
            if (leveled < 0) {
                fprintf(stderr, "%s: wear leveling failed at write %ld.\n",
                        name, completed_writes);
                free(written);
                free(wear_before);
                free(wear_after);
                ftl_destroy(ftl);
                return -1;
            }
            result->wear_leveling_operations += leveled;
        }

        if (warmup_writes == THEORY_WARMUP_WRITES &&
            completed_writes % THEORY_INTERVAL_WRITES == 0 &&
            result->interval_count < THEORY_INTERVAL_COUNT) {
            struct interval_result *interval =
                &result->intervals[result->interval_count++];
            interval->user_writes = ftl->user_writes;
            interval->gc_relocation_writes = ftl->gc_relocation_writes;
            interval->wear_leveling_relocation_writes =
                ftl->wear_leveling_relocation_writes;
            interval->flash_writes = ftl->flash_writes;
            interval->gc_operations = ftl->gc_operations;
            interval->gc_victim_valid_pages = ftl->gc_victim_valid_pages;
            interval->gc_eligible_victim_candidates =
                ftl->gc_eligible_victim_candidates;
            interval->free_pages = 0;
            interval->valid_pages = 0;
            interval->invalid_pages = 0;

            for (int b = 0; b < ftl->num_blocks; b++) {
                struct block *block = &ftl->blocks[b];
                for (int p = 0; p < ftl->pages_per_block; p++) {
                    switch (block->pages[p].state) {
                    case FREE:
                        interval->free_pages++;
                        break;
                    case VALID:
                        interval->valid_pages++;
                        break;
                    case INVALID:
                        interval->invalid_pages++;
                        break;
                    }
                }
            }
        }
    }

    int errors = 0;
    int free_pages = 0;
    int mapping_errors = 0;
    long erases = 0;

    for (int b = 0; b < ftl->num_blocks; b++) {
        struct block *block = &ftl->blocks[b];
        int valid = 0;
        int invalid = 0;

        erases += block->erase_count;
        for (int p = 0; p < ftl->pages_per_block; p++) {
            struct page *page = &block->pages[p];
            int physical = b * ftl->pages_per_block + p;

            if (page->state == FREE) {
                free_pages++;
            } else if (page->state == VALID) {
                valid++;
                if (page->lba < 0 || page->lba >= ftl->num_lbas ||
                    ftl->l2p[page->lba] != physical) {
                    mapping_errors++;
                }
            } else if (page->state == INVALID) {
                invalid++;
            } else {
                errors++;
            }
        }

        if (valid != block->valid_count || invalid != block->invalid_count) {
            errors++;
        }
    }

    for (int lba = 0; lba < ftl->num_lbas; lba++) {
        if (written[lba] && ftl_read(ftl, lba) != 0) {
            mapping_errors++;
        }
    }

    if (ftl->user_writes != TOTAL_WRITES ||
        ftl->flash_writes != ftl->user_writes +
            ftl->gc_relocation_writes +
            ftl->wear_leveling_relocation_writes ||
        ftl->gc_victim_valid_pages != ftl->gc_relocation_writes ||
        (!enable_wear_leveling && ftl->gc_operations != erases) ||
        free_pages != ftl->free_page_count || mapping_errors != 0 ||
        errors != 0 || erases == 0) {
        fprintf(stderr,
                "%s: validation failed (mapping=%d, accounting=%d, "
                "free=%d/%d, erases=%ld).\n",
                name, mapping_errors, errors, free_pages,
                ftl->free_page_count, erases);
        free(written);
        free(wear_before);
        free(wear_after);
        ftl_destroy(ftl);
        return -1;
    }

    result->user_writes = ftl->user_writes;
    result->gc_relocation_writes = ftl->gc_relocation_writes;
    result->wear_leveling_relocation_writes =
        ftl->wear_leveling_relocation_writes;
    result->flash_writes = ftl->flash_writes;
    result->erases = erases;
    result->gc_operations = ftl->gc_operations;
    result->gc_victim_valid_pages = ftl->gc_victim_valid_pages;
    result->gc_eligible_victim_candidates =
        ftl->gc_eligible_victim_candidates;
    result->waf = (double)ftl->flash_writes / ftl->user_writes;
    if (warmup_flash_writes >= 0 && warmup_writes < ftl->user_writes) {
        result->post_warmup_waf =
            (double)(ftl->flash_writes - warmup_flash_writes) /
            (ftl->user_writes - warmup_writes);
    } else {
        result->post_warmup_waf = 0.0;
    }

    wear_leveling_erase_histogram(ftl, wear_after);
    calculate_wear_summary(wear_before, ftl->num_blocks,
                           &result->wear_before_min,
                           &result->wear_before_max,
                           &result->wear_before_sd);
    calculate_wear_summary(wear_after, ftl->num_blocks,
                           &result->wear_after_min,
                           &result->wear_after_max,
                           &result->wear_after_sd);

    free(written);
    free(wear_before);
    free(wear_after);
    ftl_destroy(ftl);
    return 0;
}

static int evaluate_configuration(const struct workload_config *config,
                                  int num_lbas, int *workload)
{
    const size_t seed_count = sizeof(RANDOM_SEEDS) / sizeof(RANDOM_SEEDS[0]);
    double greedy_waf_sum = 0.0;
    double cost_benefit_waf_sum = 0.0;
    double greedy_wl_waf_sum = 0.0;
    long greedy_flash_sum = 0;
    long cost_benefit_flash_sum = 0;
    long greedy_wl_flash_sum = 0;
    long greedy_erase_sum = 0;
    long cost_benefit_erase_sum = 0;
    long greedy_wl_erase_sum = 0;

    printf("\n%s (%ld writes, %d LBAs)\n", config->name,
           TOTAL_WRITES, num_lbas);
    puts("seed   Greedy flash/erase/WAF   Cost-Benefit flash/erase/WAF   Greedy+WL flash/erase/WAF   deltas CB / WL");

    for (size_t i = 0; i < seed_count; i++) {
        unsigned int seed = RANDOM_SEEDS[i];
        struct run_result greedy;
        struct run_result cost_benefit;
        struct run_result greedy_wl;

        if (workload_generate(workload, num_lbas, config->type, TOTAL_WRITES,
                              config->hot_write_probability,
                              config->hot_region_fraction, seed) != 0) {
            fprintf(stderr, "%s: workload generation failed for seed %u.\n",
                    config->name, seed);
            return 1;
        }

        /* Both policies receive this same generated array for this seed. */
        if (run_policy(GC_GREEDY, "Greedy", OVER_PROVISIONING,
                       workload, 0, -1, PAGES_PER_BLOCK, &greedy) != 0 ||
            run_policy(GC_COST_BENEFIT, "Cost-Benefit", OVER_PROVISIONING,
                       workload, 0, -1, PAGES_PER_BLOCK,
                       &cost_benefit) != 0 ||
            run_policy(GC_GREEDY, "Greedy+WL", OVER_PROVISIONING,
                       workload, 1, -1, PAGES_PER_BLOCK, &greedy_wl) != 0) {
            return 1;
        }

        printf("%4u   %ld/%ld/%.4f   %ld/%ld/%.4f   %ld/%ld/%.4f   %+.4f / %+.4f\n",
               seed, greedy.flash_writes, greedy.erases, greedy.waf,
               cost_benefit.flash_writes, cost_benefit.erases,
               cost_benefit.waf, greedy_wl.flash_writes,
               greedy_wl.erases, greedy_wl.waf,
               cost_benefit.waf - greedy.waf, greedy_wl.waf - greedy.waf);
        printf("     wear SD at %ld writes G/CB/G+WL %.2f/%.2f/%.2f; final G/CB/G+WL %.2f/%.2f/%.2f; WL operations %ld\n",
               WEAR_LEVELING_START_WRITE, greedy.wear_before_sd,
               cost_benefit.wear_before_sd, greedy_wl.wear_before_sd,
               greedy.wear_after_sd, cost_benefit.wear_after_sd,
               greedy_wl.wear_after_sd,
               greedy_wl.wear_leveling_operations);
        printf("     writes user/GC/WL/total: Greedy %ld/%ld/%ld/%ld; CB %ld/%ld/%ld/%ld; Greedy+WL %ld/%ld/%ld/%ld\n",
               greedy.user_writes, greedy.gc_relocation_writes,
               greedy.wear_leveling_relocation_writes, greedy.flash_writes,
               cost_benefit.user_writes, cost_benefit.gc_relocation_writes,
               cost_benefit.wear_leveling_relocation_writes,
               cost_benefit.flash_writes,
               greedy_wl.user_writes, greedy_wl.gc_relocation_writes,
               greedy_wl.wear_leveling_relocation_writes,
               greedy_wl.flash_writes);

        greedy_waf_sum += greedy.waf;
        cost_benefit_waf_sum += cost_benefit.waf;
        greedy_wl_waf_sum += greedy_wl.waf;
        greedy_flash_sum += greedy.flash_writes;
        cost_benefit_flash_sum += cost_benefit.flash_writes;
        greedy_wl_flash_sum += greedy_wl.flash_writes;
        greedy_erase_sum += greedy.erases;
        cost_benefit_erase_sum += cost_benefit.erases;
        greedy_wl_erase_sum += greedy_wl.erases;
    }

    double greedy_waf_average = greedy_waf_sum / seed_count;
    double cost_benefit_waf_average = cost_benefit_waf_sum / seed_count;
    printf("Average WAF: Greedy %.4f, Cost-Benefit %.4f, Greedy+WL %.4f\n",
           greedy_waf_average, cost_benefit_waf_average,
           greedy_wl_waf_sum / seed_count);
    printf("Average WAF delta vs Greedy: Cost-Benefit %+.4f, Greedy+WL %+.4f\n",
           cost_benefit_waf_average - greedy_waf_average,
           greedy_wl_waf_sum / seed_count - greedy_waf_average);
    printf("Average flash writes: Greedy %.1f, Cost-Benefit %.1f, Greedy+WL %.1f\n",
           (double)greedy_flash_sum / seed_count,
           (double)cost_benefit_flash_sum / seed_count,
           (double)greedy_wl_flash_sum / seed_count);
    printf("Average block erasures: Greedy %.1f, Cost-Benefit %.1f, Greedy+WL %.1f\n",
           (double)greedy_erase_sum / seed_count,
           (double)cost_benefit_erase_sum / seed_count,
           (double)greedy_wl_erase_sum / seed_count);
    printf("Wear-leveling cadence: start %ld, every %ld host writes, minimum age %ld ticks\n",
           WEAR_LEVELING_START_WRITE, WEAR_LEVELING_INTERVAL,
           WEAR_LEVELING_MIN_AGE);
    return 0;
}

static int run_theoretical_waf_sweep(void)
{
    const size_t seed_count = sizeof(RANDOM_SEEDS) / sizeof(RANDOM_SEEDS[0]);
    const size_t utilization_count =
        sizeof(REQUESTED_UTILIZATIONS) / sizeof(REQUESTED_UTILIZATIONS[0]);
    const size_t watermark_count =
        sizeof(GC_WATERMARKS) / sizeof(GC_WATERMARKS[0]);
    int total_pages = NUM_BLOCKS * PAGES_PER_BLOCK;

    puts("\nControlled GC watermark sweep (uniform random, Greedy GC only)");
    printf("%ld writes per run, %ld warm-up writes, seeds:",
           TOTAL_WRITES, THEORY_WARMUP_WRITES);
    for (size_t i = 0; i < seed_count; i++) {
        printf(" %u", RANDOM_SEEDS[i]);
    }
    putchar('\n');

    for (size_t u_index = 0; u_index < utilization_count; u_index++) {
        double requested_u = REQUESTED_UTILIZATIONS[u_index];
        struct ftl *geometry = ftl_create(
            NUM_BLOCKS, PAGES_PER_BLOCK, requested_u);
        if (geometry == NULL) {
            fprintf(stderr, "Could not create geometry for u=%.2f.\n",
                    requested_u);
            return 1;
        }

        int num_lbas = geometry->num_lbas;
        double actual_u = (double)num_lbas / total_pages;
        double theoretical_waf = 1.0 / (2.0 * (1.0 - actual_u));
        ftl_destroy(geometry);

        int *workload = malloc((size_t)TOTAL_WRITES * sizeof(*workload));
        if (workload == NULL) {
            fprintf(stderr, "Could not allocate sweep workload.\n");
            return 1;
        }

        double full_waf_sums[3] = {0.0, 0.0, 0.0};
        double post_warmup_waf_sums[3] = {0.0, 0.0, 0.0};
        double interval_waf_sums[3][THEORY_INTERVAL_COUNT] = {{0.0}};
        long gc_operations_sums[3] = {0, 0, 0};
        long gc_relocation_sums[3] = {0, 0, 0};
        printf("\nrequested u=%.2f, actual u=%.9f, logical pages=%d, "
               "theoretical WAF=%.6f\n",
               requested_u, actual_u, num_lbas, theoretical_waf);

        for (size_t seed_index = 0; seed_index < seed_count; seed_index++) {
            unsigned int seed = RANDOM_SEEDS[seed_index];
            if (workload_generate(workload, num_lbas, WORKLOAD_UNIFORM,
                                  TOTAL_WRITES, 0.0, 0.0, seed) != 0) {
                fprintf(stderr,
                        "Uniform workload generation failed at u=%.2f, seed %u.\n",
                        requested_u, seed);
                free(workload);
                return 1;
            }

            /* Reuse this exact trace for all three reserve configurations. */
            for (size_t watermark_index = 0;
                 watermark_index < watermark_count; watermark_index++) {
                int watermark = GC_WATERMARKS[watermark_index];
                struct run_result result;
                if (run_policy(GC_GREEDY, "Reserve sweep", requested_u,
                               workload, 0, THEORY_WARMUP_WRITES,
                               watermark, &result) != 0) {
                    free(workload);
                    return 1;
                }

                if (result.wear_leveling_relocation_writes != 0 ||
                    result.flash_writes != result.user_writes +
                        result.gc_relocation_writes +
                        result.wear_leveling_relocation_writes ||
                    result.gc_victim_valid_pages !=
                        result.gc_relocation_writes ||
                    result.gc_operations != result.erases ||
                    result.interval_count != THEORY_INTERVAL_COUNT) {
                    fprintf(stderr,
                            "Accounting/interval validation failed at "
                            "u=%.2f, seed %u, watermark %d.\n",
                            requested_u, seed, watermark);
                    free(workload);
                    return 1;
                }

                size_t wi = watermark_index;
                full_waf_sums[wi] += result.waf;
                post_warmup_waf_sums[wi] += result.post_warmup_waf;
                gc_operations_sums[wi] += result.gc_operations;
                gc_relocation_sums[wi] += result.gc_relocation_writes;

                long previous_user = 0;
                long previous_gc = 0;
                long previous_wl = 0;
                long previous_flash = 0;
                long previous_operations = 0;
                long previous_victim_pages = 0;
                long previous_eligible = 0;
                printf("\nseed %u, watermark %d pages: overall WAF %.6f "
                       "(theory error %+.3f%%), post-warm-up WAF %.6f, "
                       "GC operations %ld, GC relocation writes %ld\n",
                       seed, watermark, result.waf,
                       100.0 * (result.waf - theoretical_waf) /
                           theoretical_waf,
                       result.post_warmup_waf, result.gc_operations,
                       result.gc_relocation_writes);
                puts("checkpoint cumulative(user/GC/WL/flash) WAF | "
                     "interval(user/GC/WL/flash) WAF | GC ops | "
                     "victim valid pages/op | eligible blocks/GC | "
                     "free/valid/invalid");

                for (int interval_index = 0;
                     interval_index < result.interval_count;
                     interval_index++) {
                    const struct interval_result *interval =
                        &result.intervals[interval_index];
                    long interval_operations =
                        interval->gc_operations - previous_operations;
                    long interval_victim_pages =
                        interval->gc_victim_valid_pages -
                        previous_victim_pages;
                    long interval_eligible =
                        interval->gc_eligible_victim_candidates -
                        previous_eligible;
                    double cumulative_waf =
                        (double)interval->flash_writes /
                        interval->user_writes;
                    double interval_waf =
                        (double)(interval->flash_writes - previous_flash) /
                        (interval->user_writes - previous_user);
                    double mean_victim_pages = interval_operations == 0
                        ? 0.0
                        : (double)interval_victim_pages / interval_operations;
                    double mean_eligible = interval_operations == 0
                        ? 0.0
                        : (double)interval_eligible / interval_operations;

                    printf("%7ld %ld/%ld/%ld/%ld %.5f | "
                           "%ld/%ld/%ld/%ld %.5f | %ld | %.3f | %.3f | "
                           "%d/%d/%d\n",
                           interval->user_writes,
                           interval->user_writes,
                           interval->gc_relocation_writes,
                           interval->wear_leveling_relocation_writes,
                           interval->flash_writes, cumulative_waf,
                           interval->user_writes - previous_user,
                           interval->gc_relocation_writes - previous_gc,
                           interval->wear_leveling_relocation_writes -
                               previous_wl,
                           interval->flash_writes - previous_flash,
                           interval_waf, interval_operations,
                           mean_victim_pages, mean_eligible,
                           interval->free_pages, interval->valid_pages,
                           interval->invalid_pages);

                    interval_waf_sums[wi][interval_index] += interval_waf;
                    previous_user = interval->user_writes;
                    previous_gc = interval->gc_relocation_writes;
                    previous_wl = interval->wear_leveling_relocation_writes;
                    previous_flash = interval->flash_writes;
                    previous_operations = interval->gc_operations;
                    previous_victim_pages =
                        interval->gc_victim_valid_pages;
                    previous_eligible =
                        interval->gc_eligible_victim_candidates;
                }
            }
            free(workload);

            /* Allocate a fresh trace buffer for the next utilization only. */
            if (seed_index + 1 < seed_count) {
                workload = malloc((size_t)TOTAL_WRITES * sizeof(*workload));
                if (workload == NULL) {
                    fprintf(stderr, "Could not allocate sweep workload.\n");
                    return 1;
                }
            }
        }

        puts("\nMean by reserve size (same seeds/traces); interval WAF means:");
        for (size_t wi = 0; wi < watermark_count; wi++) {
            double mean_full = full_waf_sums[wi] / seed_count;
            double mean_post = post_warmup_waf_sums[wi] / seed_count;
            double baseline = full_waf_sums[0] / seed_count;
            double baseline_post = post_warmup_waf_sums[0] / seed_count;
            printf("%3d pages: overall %.6f (%+.6f vs 64; %+.3f%% theory), "
                   "post-warm-up %.6f (%+.6f vs 64); GC ops %.1f, "
                   "GC relocation writes %.1f\n",
                   GC_WATERMARKS[wi], mean_full, mean_full - baseline,
                   100.0 * (mean_full - theoretical_waf) / theoretical_waf,
                   mean_post, mean_post - baseline_post,
                   (double)gc_operations_sums[wi] / seed_count,
                   (double)gc_relocation_sums[wi] / seed_count);
            printf("     mean interval WAF:");
            for (int interval_index = 0;
                 interval_index < THEORY_INTERVAL_COUNT; interval_index++) {
                printf(" %.5f",
                       interval_waf_sums[wi][interval_index] / seed_count);
            }
            putchar('\n');
        }
        if (u_index + 1 < utilization_count) {
            workload = malloc((size_t)TOTAL_WRITES * sizeof(*workload));
            if (workload == NULL) {
                fprintf(stderr, "Could not allocate sweep workload.\n");
                return 1;
            }
        }
    }

    return 0;
}

int main(void)
{
    struct ftl *geometry = ftl_create(
        NUM_BLOCKS, PAGES_PER_BLOCK, OVER_PROVISIONING);
    if (geometry == NULL) {
        fprintf(stderr, "FTL initialization failed.\n");
        return 1;
    }

    int num_lbas = geometry->num_lbas;
    ftl_destroy(geometry);

    int *workload = malloc((size_t)TOTAL_WRITES * sizeof(*workload));
    if (workload == NULL) {
        fprintf(stderr, "Could not allocate workload sequence.\n");
        return 1;
    }

    const size_t seed_count = sizeof(RANDOM_SEEDS) / sizeof(RANDOM_SEEDS[0]);
    const size_t config_count =
        sizeof(WORKLOAD_CONFIGS) / sizeof(WORKLOAD_CONFIGS[0]);
    printf("FlashSim-Lite: Greedy vs Cost-Benefit GC evaluation\n");
    printf("%zu seeds, %ld writes per run, utilization %.0f%%\n",
           seed_count, TOTAL_WRITES, OVER_PROVISIONING * 100.0);

    int status = 0;
    for (size_t i = 0; i < config_count; i++) {
        if (evaluate_configuration(&WORKLOAD_CONFIGS[i], num_lbas,
                                   workload) != 0) {
            status = 1;
            break;
        }
    }

    free(workload);
    if (status == 0) {
        status = run_theoretical_waf_sweep();
    }
    return status;
}
