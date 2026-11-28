#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ftl.h"
#include "gc.h"
#include "workload.h"

#define NUM_BLOCKS 256
#define PAGES_PER_BLOCK 64
#define TOTAL_WRITES 1000000L
#define CHECKPOINT_WRITES 100000L

static const double UTILIZATIONS[] = {0.70, 0.95};
static const unsigned int SEEDS[] = {42U, 43U, 44U, 45U, 46U};
static const int WATERMARKS[] = {64, 128, 256};

struct run_context {
    FILE *event_file;
    FILE *block_file;
    double utilization;
    unsigned int seed;
    int watermark;
    long event_number;
    long failed_attempts;
    long minimum_violations;
    long event_invariant_errors;
    long output_errors;
};

static uint64_t trace_hash(const int *trace, long count)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (long i = 0; i < count; i++) {
        uint32_t value = (uint32_t)trace[i];
        for (int byte = 0; byte < 4; byte++) {
            hash ^= (value >> (byte * 8)) & UINT32_C(0xff);
            hash *= UINT64_C(1099511628211);
        }
    }
    return hash;
}

static int histogram_total(const struct gc_event_observation *event)
{
    if (!event->capture_complete ||
        event->eligible_valid_page_histogram == NULL) {
        return -1;
    }
    int total = 0;
    for (int i = 0; i < event->histogram_length; i++) {
        total += event->eligible_valid_page_histogram[i];
    }
    return total;
}

static void observe_gc_event(const struct gc_event_observation *event,
                             void *opaque)
{
    struct run_context *context = opaque;
    long event_number = ++context->event_number;
    int histogram_count = histogram_total(event);
    int distribution_ok = histogram_count == event->eligible_block_count;
    int victim_total_ok = 1;
    int free_accounting_ok = 1;

    if (event->success) {
        victim_total_ok = event->selected_valid_pages +
                          event->selected_invalid_pages +
                          event->selected_free_pages == PAGES_PER_BLOCK &&
                          event->selected_invalid_pages > 0 &&
                          event->selected_free_pages == 0;
        free_accounting_ok =
            event->free_pages_after == event->free_pages_before -
                event->relocated_valid_pages +
                event->selected_valid_pages +
                event->selected_invalid_pages;
        if (!event->selected_is_minimum ||
            event->selected_valid_pages !=
                event->minimum_eligible_valid_pages) {
            context->minimum_violations++;
        }
    } else {
        context->failed_attempts++;
    }

    if (!distribution_ok || !victim_total_ok || !free_accounting_ok ||
        !event->capture_complete ||
        (event->success && event->relocated_valid_pages !=
                               event->selected_valid_pages)) {
        context->event_invariant_errors++;
    }

    if (fprintf(context->event_file,
                "%.2f,%u,%d,%ld,%ld,%d,%s,%d,%d,%d,\"",
                context->utilization, context->seed, context->watermark,
                event_number, event->host_writes, event->success,
                event->failure_reason == NULL ? "" : event->failure_reason,
                event->free_pages_before, event->free_pages_after,
                event->eligible_block_count) < 0) {
        context->output_errors++;
        return;
    }

    int first = 1;
    if (event->capture_complete &&
        event->eligible_valid_page_histogram != NULL) {
        for (int valid = 0; valid < event->histogram_length; valid++) {
            int frequency = event->eligible_valid_page_histogram[valid];
            if (frequency == 0) continue;
            if (!first && fputc(';', context->event_file) == EOF) {
                context->output_errors++;
                return;
            }
            if (fprintf(context->event_file, "%d:%d", valid, frequency) < 0) {
                context->output_errors++;
                return;
            }
            first = 0;
        }
    } else if (fputs("unavailable", context->event_file) == EOF) {
        context->output_errors++;
        return;
    }

    if (fprintf(context->event_file,
                "\",%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                event->minimum_eligible_valid_pages,
                event->selected_block, event->selected_valid_pages,
                event->selected_invalid_pages, event->selected_free_pages,
                event->selected_is_minimum, event->relocated_valid_pages,
                event->relocated_valid_pages, free_accounting_ok,
                victim_total_ok, distribution_ok) < 0) {
        context->output_errors++;
    }
}

static int write_checkpoint(struct ftl *ftl, const int *written,
                            long host_writes, struct run_context *context,
                            long *mapping_errors, long *state_errors,
                            long *checkpoint_errors)
{
    int global_free = 0;
    int global_valid = 0;
    int global_invalid = 0;
    int errors_before = (int)*state_errors;

    for (int b = 0; b < ftl->num_blocks; b++) {
        struct block *block = &ftl->blocks[b];
        int free_pages = 0;
        int valid_pages = 0;
        int invalid_pages = 0;
        for (int p = 0; p < ftl->pages_per_block; p++) {
            switch (block->pages[p].state) {
            case FREE: free_pages++; break;
            case VALID: valid_pages++; break;
            case INVALID: invalid_pages++; break;
            default: (*state_errors)++; break;
            }
        }
        if (free_pages + valid_pages + invalid_pages != ftl->pages_per_block ||
            valid_pages != block->valid_count ||
            invalid_pages != block->invalid_count) {
            (*state_errors)++;
        }
        global_free += free_pages;
        global_valid += valid_pages;
        global_invalid += invalid_pages;

        if (fprintf(context->block_file,
                    "%.2f,%u,%d,%ld,%d,%d,%d,%d,%d\n",
                    context->utilization, context->seed,
                    context->watermark, host_writes, b,
                    ftl->pages_per_block, valid_pages, invalid_pages,
                    free_pages) < 0) {
            context->output_errors++;
        }
    }

    int total_pages = ftl->num_blocks * ftl->pages_per_block;
    if (global_free + global_valid + global_invalid != total_pages ||
        global_free != ftl->free_page_count) {
        (*checkpoint_errors)++;
    }

    for (int lba = 0; lba < ftl->num_lbas; lba++) {
        if (written[lba] && ftl_read(ftl, lba) != 0) {
            (*mapping_errors)++;
        }
    }

    if ((int)*state_errors != errors_before) {
        (*checkpoint_errors)++;
    }
    return context->output_errors == 0 ? 0 : -1;
}

static int run_configuration(int *workload, int num_lbas, uint64_t hash,
                             double utilization, unsigned int seed,
                             int watermark, FILE *event_file,
                             FILE *block_file, FILE *summary_file)
{
    struct ftl *ftl = ftl_create(NUM_BLOCKS, PAGES_PER_BLOCK, utilization);
    if (ftl == NULL) {
        fprintf(stderr, "FTL creation failed at u=%.2f, watermark=%d.\n",
                utilization, watermark);
        return -1;
    }

    struct run_context context = {
        event_file, block_file, utilization, seed, watermark, 0, 0, 0, 0, 0
    };
    if (ftl_set_gc_watermark(ftl, watermark) != 0) {
        fputs("Could not configure GC watermark.\n", stderr);
        ftl_destroy(ftl);
        return -1;
    }
    ftl_set_gc_policy(ftl, GC_GREEDY);
    ftl_set_gc_event_observer(ftl, observe_gc_event, &context);

    int *written = calloc((size_t)num_lbas, sizeof(*written));
    if (written == NULL) {
        fputs("Could not allocate mapping verification data.\n", stderr);
        ftl_destroy(ftl);
        return -1;
    }

    long mapping_errors = 0;
    long state_errors = 0;
    long checkpoint_errors = 0;
    int execution_error = 0;
    for (long i = 0; i < TOTAL_WRITES; i++) {
        int lba = workload[i];
        if (ftl_write(ftl, lba) != 0) {
            fprintf(stderr,
                    "Write failed at u=%.2f, seed=%u, watermark=%d, "
                    "host write=%ld.\n",
                    utilization, seed, watermark, i + 1);
            execution_error = 1;
            break;
        }
        written[lba] = 1;
        long completed = i + 1;
        if (completed % CHECKPOINT_WRITES == 0 &&
            write_checkpoint(ftl, written, completed, &context,
                             &mapping_errors, &state_errors,
                             &checkpoint_errors) != 0) {
            execution_error = 1;
            break;
        }
    }

    long total_free = 0;
    long total_valid = 0;
    long total_invalid = 0;
    long final_mapping_errors = 0;
    long final_state_errors = 0;
    for (int b = 0; b < ftl->num_blocks; b++) {
        struct block *block = &ftl->blocks[b];
        int free_pages = 0;
        int valid_pages = 0;
        int invalid_pages = 0;
        for (int p = 0; p < ftl->pages_per_block; p++) {
            struct page *page = &block->pages[p];
            if (page->state == FREE) free_pages++;
            else if (page->state == VALID) {
                valid_pages++;
                int physical = b * ftl->pages_per_block + p;
                if (page->lba < 0 || page->lba >= num_lbas ||
                    ftl->l2p[page->lba] != physical) {
                    final_mapping_errors++;
                }
            } else if (page->state == INVALID) invalid_pages++;
            else final_state_errors++;
        }
        if (free_pages + valid_pages + invalid_pages != ftl->pages_per_block ||
            valid_pages != block->valid_count ||
            invalid_pages != block->invalid_count) {
            final_state_errors++;
        }
        total_free += free_pages;
        total_valid += valid_pages;
        total_invalid += invalid_pages;
    }
    for (int lba = 0; lba < num_lbas; lba++) {
        if (written[lba] && ftl_read(ftl, lba) != 0) {
            final_mapping_errors++;
        }
    }

    int accounting_ok = ftl->user_writes == TOTAL_WRITES &&
        ftl->flash_writes == ftl->user_writes +
            ftl->gc_relocation_writes +
            ftl->wear_leveling_relocation_writes &&
        ftl->wear_leveling_relocation_writes == 0 &&
        ftl->gc_victim_valid_pages == ftl->gc_relocation_writes &&
        ftl->gc_operations == context.event_number -
                                  context.failed_attempts;
    int page_totals_ok = total_free + total_valid + total_invalid ==
                             NUM_BLOCKS * PAGES_PER_BLOCK &&
                         total_free == ftl->free_page_count;

    if (fprintf(summary_file,
                "%.2f,%u,%d,%016" PRIx64
                ",%ld,%ld,%ld,%ld,%ld,%ld,%ld,%.8f"
                ",%ld,%ld,%ld,%ld,%ld,%ld,%.6f,%.6f,%ld,%ld,%ld"
                ",%d,%d,%d,%d\n",
                utilization, seed, watermark, hash, ftl->user_writes,
                context.event_number, ftl->gc_operations,
                context.failed_attempts, context.minimum_violations,
                context.event_invariant_errors, ftl->gc_relocation_writes,
                ftl->user_writes == 0 ? 0.0 :
                    (double)ftl->flash_writes / ftl->user_writes,
                ftl->flash_writes, total_free, total_valid, total_invalid,
                ftl->gc_victim_valid_pages,
                ftl->gc_eligible_victim_candidates,
                ftl->gc_operations == 0 ? 0.0 :
                    (double)ftl->gc_victim_valid_pages /
                        ftl->gc_operations,
                ftl->gc_operations == 0 ? 0.0 :
                    (double)ftl->gc_eligible_victim_candidates /
                        ftl->gc_operations,
                mapping_errors + final_mapping_errors,
                state_errors + final_state_errors,
                checkpoint_errors, accounting_ok, page_totals_ok,
                context.output_errors == 0, execution_error == 0) < 0) {
        context.output_errors++;
    }

    int failed = execution_error || context.failed_attempts != 0 ||
        context.minimum_violations != 0 ||
        context.event_invariant_errors != 0 ||
        context.output_errors != 0 || !accounting_ok || !page_totals_ok ||
        mapping_errors + final_mapping_errors != 0 ||
        state_errors + final_state_errors != 0 || checkpoint_errors != 0;

    free(written);
    ftl_destroy(ftl);
    return failed ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <existing-output-directory>\n", argv[0]);
        return 2;
    }

    char event_path[1024];
    char block_path[1024];
    char summary_path[1024];
    if (snprintf(event_path, sizeof(event_path), "%s\\gc-events.csv",
                 argv[1]) >= (int)sizeof(event_path) ||
        snprintf(block_path, sizeof(block_path),
                 "%s\\block-checkpoints.csv", argv[1]) >=
                 (int)sizeof(block_path) ||
        snprintf(summary_path, sizeof(summary_path),
                 "%s\\run-summary.csv", argv[1]) >=
                 (int)sizeof(summary_path)) {
        fputs("Output path is too long.\n", stderr);
        return 2;
    }

    FILE *event_file = fopen(event_path, "w");
    FILE *block_file = fopen(block_path, "w");
    FILE *summary_file = fopen(summary_path, "w");
    if (event_file == NULL || block_file == NULL || summary_file == NULL) {
        perror("Could not open event-screening CSV output");
        if (event_file != NULL) fclose(event_file);
        if (block_file != NULL) fclose(block_file);
        if (summary_file != NULL) fclose(summary_file);
        return 2;
    }

    fputs("utilization,seed,watermark_pages,event_number,host_writes,success,"
          "failure_reason,free_pages_before,free_pages_after,"
          "eligible_block_count,eligible_valid_page_histogram,"
          "minimum_eligible_valid_pages,selected_block_id,"
          "selected_valid_pages,selected_invalid_pages,selected_free_pages,"
          "selected_is_minimum,relocated_valid_pages,relocation_writes_delta,"
          "free_accounting_ok,victim_page_total_ok,distribution_count_ok\n",
          event_file);
    fputs("utilization,seed,watermark_pages,host_writes,block_id,total_pages,"
          "valid_pages,invalid_pages,free_pages\n", block_file);
    fputs("utilization,seed,watermark_pages,trace_hash,user_writes,"
          "gc_trigger_attempts,successful_gc_operations,failed_gc_attempts,"
          "greedy_minimum_violations,event_invariant_errors,"
          "gc_relocation_writes,overall_waf,total_flash_writes,final_free,"
          "final_valid,final_invalid,victim_valid_page_sum,"
          "eligible_candidate_sum,mean_victim_valid_pages,"
          "mean_eligible_candidates,mapping_errors,page_state_errors,"
          "checkpoint_errors,accounting_ok,page_totals_ok,output_ok,"
          "execution_ok\n", summary_file);

    int *workload = NULL;
    int overall_status = 0;
    const size_t utilization_count =
        sizeof(UTILIZATIONS) / sizeof(UTILIZATIONS[0]);
    const size_t seed_count = sizeof(SEEDS) / sizeof(SEEDS[0]);
    const size_t watermark_count =
        sizeof(WATERMARKS) / sizeof(WATERMARKS[0]);

    for (size_t ui = 0; ui < utilization_count; ui++) {
        double utilization = UTILIZATIONS[ui];
        struct ftl *geometry = ftl_create(NUM_BLOCKS, PAGES_PER_BLOCK,
                                          utilization);
        if (geometry == NULL) {
            overall_status = 1;
            break;
        }
        int num_lbas = geometry->num_lbas;
        ftl_destroy(geometry);
        workload = malloc((size_t)TOTAL_WRITES * sizeof(*workload));
        if (workload == NULL) {
            overall_status = 1;
            break;
        }

        for (size_t si = 0; si < seed_count; si++) {
            unsigned int seed = SEEDS[si];
            if (workload_generate(workload, num_lbas, WORKLOAD_UNIFORM,
                                  TOTAL_WRITES, 0.0, 0.0, seed) != 0) {
                fprintf(stderr, "Workload generation failed at u=%.2f.\n",
                        utilization);
                overall_status = 1;
                continue;
            }
            uint64_t hash = trace_hash(workload, TOTAL_WRITES);

            for (size_t wi = 0; wi < watermark_count; wi++) {
                int result = run_configuration(
                    workload, num_lbas, hash, utilization, seed,
                    WATERMARKS[wi], event_file, block_file, summary_file);
                if (result != 0) overall_status = 1;
            }
        }
        free(workload);
        workload = NULL;
    }

    free(workload);
    if (fclose(event_file) != 0 || fclose(block_file) != 0 ||
        fclose(summary_file) != 0) {
        overall_status = 1;
    }

    printf("Event CSV: %s\nBlock checkpoint CSV: %s\nRun summary CSV: %s\n",
           event_path, block_path, summary_path);
    return overall_status;
}
