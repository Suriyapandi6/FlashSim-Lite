/*
 * FlashSim-Lite live telemetry runner (standalone, additive entry point).
 *
 * Build from the project root, excluding src/main.c:
 *   cc -std=c11 -Wall -Wextra -Wno-unused-parameter -Iinclude \
 *      dashboard/live_simulator_v2.c src/ftl.c src/gc.c src/workload.c \
 *      -o dashboard/live_simulator_v2
 *
 * Example:
 *   dashboard/live_simulator_v2 --writes 100000 --snapshot-interval 10000 \
 *      --policy greedy --watermark 64 --workload uniform --seed 42
 *
 * JSONL session files are created exclusively under dashboard/live-data/.
 * This program does not use the GC event observer; snapshots read the public
 * FTL and block counters at intervals and do not alter simulator behavior.
 */

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_directory(path) _mkdir(path)
#define process_id() _getpid()
#define directory_mode(mode) (((mode) & _S_IFDIR) != 0)
#else
#include <sys/types.h>
#include <unistd.h>
#define make_directory(path) mkdir((path), 0777)
#define process_id() getpid()
#define directory_mode(mode) S_ISDIR(mode)
#endif

#include "ftl.h"
#include "workload.h"

#define NUM_BLOCKS 256
#define PAGES_PER_BLOCK 64
#define DEFAULT_UTILIZATION 0.85
#define DEFAULT_WRITES 100000L
#define DEFAULT_SNAPSHOT_INTERVAL 10000L
#define DEFAULT_WATERMARK PAGES_PER_BLOCK
#define LIVE_DIRECTORY "dashboard/live-data"
#define SESSION_PATH_CAPACITY 512
#define SESSION_ID_CAPACITY 96

struct run_config {
    long writes;
    long snapshot_interval;
    int watermark;
    unsigned int seed;
    double utilization;
    enum gc_policy policy;
    enum workload_type workload;
    double hot_fraction;
    double hot_region_fraction;
};

static void print_usage(const char *program)
{
    printf(
        "FlashSim-Lite live telemetry runner\n"
        "Usage: %s [options]\n\n"
        "Options:\n"
        "  --writes N                 Requested host writes (default: %ld)\n"
        "  --snapshot-interval N      Writes between snapshots (default: %ld)\n"
        "  --policy greedy|cost-benefit\n"
        "                             GC policy (default: greedy)\n"
        "  --watermark PAGES          GC free-page watermark (default: %d)\n"
        "  --workload uniform|hotcold Workload type (default: uniform)\n"
        "  --seed N                   Workload seed (default: 42)\n"
        "  --utilization FRACTION     SSD utilization 0..1 (default: %.2f)\n"
        "  --hot-fraction FRACTION   Hot/cold hot-write fraction (default: 0.8)\n"
        "  --hot-region FRACTION     Hot/cold LBA-region fraction (default: 0.2)\n"
        "  --help                     Show this help\n\n"
        "Run from the project root. Output is a unique JSONL session file in "
        LIVE_DIRECTORY ".\n",
        program, DEFAULT_WRITES, DEFAULT_SNAPSHOT_INTERVAL,
        DEFAULT_WATERMARK, DEFAULT_UTILIZATION);
}

static int parse_long_value(const char *text, long minimum, long *value)
{
    char *end = NULL;
    errno = 0;
    long parsed = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed < minimum) {
        return -1;
    }
    *value = parsed;
    return 0;
}

static int parse_unsigned_value(const char *text, unsigned int *value)
{
    char *end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed > UINT_MAX) {
        return -1;
    }
    *value = (unsigned int)parsed;
    return 0;
}

static int parse_double_value(const char *text, double *value)
{
    char *end = NULL;
    errno = 0;
    double parsed = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0') {
        return -1;
    }
    *value = parsed;
    return 0;
}

static int parse_options(int argc, char **argv, struct run_config *config)
{
    config->writes = DEFAULT_WRITES;
    config->snapshot_interval = DEFAULT_SNAPSHOT_INTERVAL;
    config->watermark = DEFAULT_WATERMARK;
    config->seed = 42U;
    config->utilization = DEFAULT_UTILIZATION;
    config->policy = GC_GREEDY;
    config->workload = WORKLOAD_UNIFORM;
    config->hot_fraction = 0.8;
    config->hot_region_fraction = 0.2;

    for (int i = 1; i < argc; i++) {
        const char *option = argv[i];
        if (strcmp(option, "--help") == 0) {
            print_usage(argv[0]);
            return 1;
        }
        if (i + 1 >= argc) {
            fprintf(stderr, "Missing value for %s.\n", option);
            return -1;
        }
        const char *value = argv[++i];

        if (strcmp(option, "--writes") == 0) {
            if (parse_long_value(value, 1, &config->writes) != 0) return -1;
        } else if (strcmp(option, "--snapshot-interval") == 0) {
            if (parse_long_value(value, 1, &config->snapshot_interval) != 0) return -1;
        } else if (strcmp(option, "--watermark") == 0) {
            long parsed = 0;
            if (parse_long_value(value, 1, &parsed) != 0 || parsed > INT_MAX) return -1;
            config->watermark = (int)parsed;
        } else if (strcmp(option, "--seed") == 0) {
            if (parse_unsigned_value(value, &config->seed) != 0) return -1;
        } else if (strcmp(option, "--utilization") == 0) {
            if (parse_double_value(value, &config->utilization) != 0 ||
                !(config->utilization > 0.0 && config->utilization <= 1.0)) return -1;
        } else if (strcmp(option, "--hot-fraction") == 0) {
            if (parse_double_value(value, &config->hot_fraction) != 0 ||
                !(config->hot_fraction >= 0.0 && config->hot_fraction <= 1.0)) return -1;
        } else if (strcmp(option, "--hot-region") == 0) {
            if (parse_double_value(value, &config->hot_region_fraction) != 0 ||
                !(config->hot_region_fraction > 0.0 && config->hot_region_fraction <= 1.0)) return -1;
        } else if (strcmp(option, "--policy") == 0) {
            if (strcmp(value, "greedy") == 0) {
                config->policy = GC_GREEDY;
            } else if (strcmp(value, "cost-benefit") == 0) {
                config->policy = GC_COST_BENEFIT;
            } else {
                fprintf(stderr, "Unknown GC policy: %s\n", value);
                return -1;
            }
        } else if (strcmp(option, "--workload") == 0) {
            if (strcmp(value, "uniform") == 0) {
                config->workload = WORKLOAD_UNIFORM;
            } else if (strcmp(value, "hotcold") == 0) {
                config->workload = WORKLOAD_HOTCOLD;
            } else {
                fprintf(stderr, "Unknown workload type: %s\n", value);
                return -1;
            }
        } else {
            fprintf(stderr, "Unknown option: %s\n", option);
            return -1;
        }
    }

    if ((uintmax_t)config->writes > (uintmax_t)SIZE_MAX / sizeof(int)) {
        fprintf(stderr, "Requested workload is too large to allocate safely.\n");
        return -1;
    }
    return 0;
}

static const char *policy_name(enum gc_policy policy)
{
    return policy == GC_COST_BENEFIT ? "cost-benefit" : "greedy";
}

static const char *workload_name(enum workload_type workload)
{
    return workload == WORKLOAD_HOTCOLD ? "hotcold" : "uniform";
}

static int ensure_live_directory(void)
{
    if (make_directory(LIVE_DIRECTORY) == 0 || errno == EEXIST) {
        struct stat info;
        if (stat(LIVE_DIRECTORY, &info) == 0 && directory_mode(info.st_mode)) {
            return 0;
        }
    }
    return -1;
}

static FILE *open_unique_session(char *session_id, size_t session_id_size,
                                 char *path, size_t path_size)
{
    time_t now = time(NULL);
    long pid = (long)process_id();

    for (unsigned int attempt = 0; attempt < 1000U; attempt++) {
        int id_length = snprintf(session_id, session_id_size,
                                 "live-%lld-%ld-%u",
                                 (long long)now, pid, attempt);
        if (id_length < 0 || (size_t)id_length >= session_id_size) {
            errno = ENAMETOOLONG;
            return NULL;
        }
        int path_length = snprintf(path, path_size, "%s/%s.jsonl",
                                   LIVE_DIRECTORY, session_id);
        if (path_length < 0 || (size_t)path_length >= path_size) {
            errno = ENAMETOOLONG;
            return NULL;
        }

        errno = 0;
        FILE *file = fopen(path, "wx"); /* exclusive create: never overwrite */
        if (file != NULL) return file;
        if (errno != EEXIST) return NULL;
    }
    errno = EEXIST;
    return NULL;
}

static double wall_seconds(void)
{
    struct timespec now;
    if (timespec_get(&now, TIME_UTC) != TIME_UTC) return -1.0;
    return (double)now.tv_sec + (double)now.tv_nsec / 1000000000.0;
}

static int utc_timestamp(char *buffer, size_t buffer_size)
{
    time_t now = time(NULL);
    struct tm *utc = gmtime(&now);
    if (utc == NULL) return -1;
    return strftime(buffer, buffer_size, "%Y-%m-%dT%H:%M:%SZ", utc) > 0 ? 0 : -1;
}

static int emit_record(FILE *output, const char *session_id,
                       unsigned long long sequence, const char *record_type,
                       const char *status, const struct run_config *config,
                       const struct ftl *ftl, double elapsed_seconds)
{
    char timestamp[32];
    if (utc_timestamp(timestamp, sizeof(timestamp)) != 0) return -1;

    long long valid_pages = 0;
    long long invalid_pages = 0;
    long long total_erases = 0;
    for (int block = 0; block < ftl->num_blocks; block++) {
        valid_pages += ftl->blocks[block].valid_count;
        invalid_pages += ftl->blocks[block].invalid_count;
        total_erases += ftl->blocks[block].erase_count;
    }

    double waf = ftl->user_writes > 0
        ? (double)ftl->flash_writes / (double)ftl->user_writes
        : 0.0;
    double progress = 100.0 * (double)ftl->user_writes / (double)config->writes;
    if (progress > 100.0) progress = 100.0;

    if (fprintf(output,
                "{\"schema_version\":1,\"session_id\":\"%s\","
                "\"sequence\":%llu,\"timestamp_utc\":\"%s\","
                "\"record_type\":\"%s\",\"status\":\"%s\","
                "\"config\":{\"num_blocks\":%d,\"pages_per_block\":%d,"
                "\"utilization\":%.6f,\"gc_policy\":\"%s\","
                "\"gc_watermark\":%d,\"workload_type\":\"%s\","
                "\"wear_leveling_enabled\":false,"
                "\"seed\":%u,\"snapshot_interval\":%ld,"
                "\"hot_fraction\":%.6f,\"hot_region_fraction\":%.6f},"
                "\"host_writes_completed\":%ld,\"requested_host_writes\":%ld,"
                "\"flash_writes\":%ld,\"gc_relocation_writes\":%ld,"
                "\"wear_leveling_relocation_writes\":%ld,\"waf\":%.8f,"
                "\"gc_operations\":%ld,\"free_pages\":%d,"
                "\"valid_pages\":%lld,\"invalid_pages\":%lld,"
                "\"total_block_erasures\":%lld,"
                "\"block_erase_counts_by_block_id\":[",
                session_id, sequence, timestamp, record_type, status,
                NUM_BLOCKS, PAGES_PER_BLOCK, config->utilization,
                policy_name(config->policy), config->watermark,
                workload_name(config->workload), config->seed,
                config->snapshot_interval, config->hot_fraction,
                config->hot_region_fraction, ftl->user_writes, config->writes,
                ftl->flash_writes, ftl->gc_relocation_writes,
                ftl->wear_leveling_relocation_writes, waf, ftl->gc_operations,
                ftl->free_page_count, valid_pages, invalid_pages, total_erases) < 0) {
        return -1;
    }

    for (int block = 0; block < ftl->num_blocks; block++) {
        if (fprintf(output, "%s%d", block == 0 ? "" : ",",
                    ftl->blocks[block].erase_count) < 0) {
            return -1;
        }
    }

    if (elapsed_seconds < 0.0) {
        if (fputs("],\"progress_percent\":", output) == EOF ||
            fprintf(output, "%.4f,\"elapsed_seconds\":null}\n", progress) < 0) {
            return -1;
        }
    } else if (fprintf(output,
                       "],\"progress_percent\":%.4f,"
                       "\"elapsed_seconds\":%.3f}\n",
                       progress, elapsed_seconds) < 0) {
        return -1;
    }
    return fflush(output) == 0 ? 0 : -1;
}

int main(int argc, char **argv)
{
    struct run_config config;
    int option_result = parse_options(argc, argv, &config);
    if (option_result > 0) return 0;
    if (option_result < 0) {
        print_usage(argv[0]);
        return 2;
    }

    struct ftl *ftl = NULL;
    int *workload = NULL;
    FILE *output = NULL;
    char session_id[SESSION_ID_CAPACITY] = {0};
    char session_path[SESSION_PATH_CAPACITY] = {0};
    unsigned long long sequence = 0;
    int exit_status = 1;
    int final_record_written = 0;
    const char *final_status = "failed";
    double start_seconds = -1.0;

    ftl = ftl_create(NUM_BLOCKS, PAGES_PER_BLOCK, config.utilization);
    if (ftl == NULL) {
        fprintf(stderr, "Could not initialize FTL geometry.\n");
        goto cleanup;
    }
    if (ftl_set_gc_watermark(ftl, config.watermark) != 0) {
        fprintf(stderr, "Invalid GC watermark %d for this geometry.\n", config.watermark);
        goto cleanup;
    }
    ftl_set_gc_policy(ftl, config.policy);

    workload = malloc((size_t)config.writes * sizeof(*workload));
    if (workload == NULL) {
        fprintf(stderr, "Could not allocate workload trace.\n");
        goto cleanup;
    }
    if (workload_generate(workload, ftl->num_lbas, config.workload,
                          config.writes, config.hot_fraction,
                          config.hot_region_fraction, config.seed) != 0) {
        fprintf(stderr, "Could not generate the requested workload.\n");
        goto cleanup;
    }

    if (ensure_live_directory() != 0) {
        perror("Could not create or access " LIVE_DIRECTORY);
        goto cleanup;
    }
    output = open_unique_session(session_id, sizeof(session_id),
                                 session_path, sizeof(session_path));
    if (output == NULL) {
        perror("Could not create a unique live session file");
        goto cleanup;
    }
    printf("Writing live telemetry to %s\n", session_path);
    start_seconds = wall_seconds();

    for (long i = 0; i < config.writes; i++) {
        if (ftl_write(ftl, workload[i]) != 0) {
            fprintf(stderr, "Simulator write failed at host write %ld.\n", i + 1);
            final_status = "failed";
            goto emit_final;
        }

        long completed = i + 1;
        if (completed % config.snapshot_interval == 0) {
            double now_seconds = wall_seconds();
            double elapsed = start_seconds >= 0.0 && now_seconds >= start_seconds
                ? now_seconds - start_seconds : -1.0;
            if (emit_record(output, session_id, sequence++, "snapshot", "running",
                            &config, ftl, elapsed) != 0) {
                perror("Could not write live telemetry snapshot");
                final_status = "failed";
                goto cleanup;
            }
        }
    }

    final_status = "complete";
    exit_status = 0;

emit_final:
    if (output != NULL) {
        double now_seconds = wall_seconds();
        double elapsed = start_seconds >= 0.0 && now_seconds >= start_seconds
            ? now_seconds - start_seconds : -1.0;
        if (emit_record(output, session_id, sequence, "final", final_status,
                        &config, ftl, elapsed) == 0) {
            final_record_written = 1;
        } else {
            perror("Could not write final telemetry status");
            exit_status = 1;
        }
    }

cleanup:
    if (output != NULL) {
        if (fclose(output) != 0) {
            perror("Could not close live session file");
            exit_status = 1;
        }
        if (!final_record_written) exit_status = 1;
    }
    free(workload);
    ftl_destroy(ftl);

    if (session_path[0] != '\0') {
        printf("Session %s ended with status %s.\n", session_id, final_status);
    }
    return exit_status;
}
