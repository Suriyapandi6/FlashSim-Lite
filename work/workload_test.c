#include <stdio.h>
#include <stdlib.h>

#include "workload.h"

#define WRITES 100000
#define LBAS 1000

static int same_sequence(const int *a, const int *b, long count)
{
    for (long i = 0; i < count; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

int main(void)
{
    int *first = malloc(WRITES * sizeof(*first));
    int *second = malloc(WRITES * sizeof(*second));
    if (first == NULL || second == NULL) {
        free(first);
        free(second);
        return EXIT_FAILURE;
    }

    if (workload_generate(first, LBAS, WORKLOAD_UNIFORM, WRITES,
                          0.0, 0.0, 12345U) != 0 ||
        workload_generate(second, LBAS, WORKLOAD_UNIFORM, WRITES,
                          0.0, 0.0, 12345U) != 0 ||
        !same_sequence(first, second, WRITES)) {
        fprintf(stderr, "uniform generation/reproducibility failed\n");
        free(first);
        free(second);
        return EXIT_FAILURE;
    }
    for (int i = 0; i < WRITES; i++) {
        if (first[i] < 0 || first[i] >= LBAS) {
            fprintf(stderr, "uniform LBA out of range at %d\n", i);
            free(first);
            free(second);
            return EXIT_FAILURE;
        }
    }

    if (workload_generate(first, LBAS, WORKLOAD_HOTCOLD, WRITES,
                          0.8, 0.2, 6789U) != 0 ||
        workload_generate(second, LBAS, WORKLOAD_HOTCOLD, WRITES,
                          0.8, 0.2, 6789U) != 0 ||
        !same_sequence(first, second, WRITES)) {
        fprintf(stderr, "hot/cold generation/reproducibility failed\n");
        free(first);
        free(second);
        return EXIT_FAILURE;
    }

    int hot_writes = 0;
    for (int i = 0; i < WRITES; i++) {
        if (first[i] < 0 || first[i] >= LBAS) {
            fprintf(stderr, "hot/cold LBA out of range at %d\n", i);
            free(first);
            free(second);
            return EXIT_FAILURE;
        }
        if (first[i] < 200) {
            hot_writes++;
        }
    }
    double hot_share = (double)hot_writes / WRITES;
    if (hot_share < 0.79 || hot_share > 0.81) {
        fprintf(stderr, "hot-write share outside tolerance: %.4f\n", hot_share);
        free(first);
        free(second);
        return EXIT_FAILURE;
    }

    if (workload_generate(first, LBAS, WORKLOAD_HOTCOLD, 1,
                          0.5, 1.0, 1U) == 0) {
        fprintf(stderr, "invalid hot-region fraction was accepted\n");
        free(first);
        free(second);
        return EXIT_FAILURE;
    }

    puts("workload tests passed (hot share 0.8)");
    free(first);
    free(second);
    return EXIT_SUCCESS;
}
