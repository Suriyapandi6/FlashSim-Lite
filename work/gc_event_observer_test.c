#include <stdio.h>

#include "ftl.h"
#include "gc.h"

struct observed_event {
    int calls;
    struct gc_event_observation event;
    int histogram[4];
};

static void observe(const struct gc_event_observation *event, void *opaque)
{
    struct observed_event *observed = opaque;
    observed->calls++;
    observed->event = *event;
    if (event->eligible_valid_page_histogram != NULL &&
        event->histogram_length == 4) {
        for (int i = 0; i < 4; i++) {
            observed->histogram[i] =
                event->eligible_valid_page_histogram[i];
        }
        observed->event.eligible_valid_page_histogram = observed->histogram;
    }
}

int main(void)
{
    struct ftl *ftl = ftl_create(4, 4, 0.5);
    if (ftl == NULL) {
        fputs("FTL initialization failed\n", stderr);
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
    struct block *second_candidate = &ftl->blocks[1];
    second_candidate->pages[0].state = VALID;
    second_candidate->pages[0].lba = 4;
    second_candidate->pages[1].state = VALID;
    second_candidate->pages[1].lba = 5;
    second_candidate->pages[2].state = INVALID;
    second_candidate->pages[2].lba = 6;
    second_candidate->pages[3].state = INVALID;
    second_candidate->pages[3].lba = 7;
    second_candidate->valid_count = 2;
    second_candidate->invalid_count = 2;
    ftl->l2p[4] = 4;
    ftl->l2p[5] = 5;
    ftl->free_page_count = 8;
    if (ftl_set_gc_watermark(ftl, 8) != 0) {
        fputs("Could not set watermark\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }

    struct observed_event observed = {0};
    ftl_set_gc_event_observer(ftl, observe, &observed);
    gc_maybe_trigger(ftl, GC_GREEDY);

    const struct gc_event_observation *event = &observed.event;
    if (observed.calls != 1 || !event->capture_complete || !event->success ||
        event->host_writes != 0 || event->watermark != 8 ||
        event->free_pages_before != 8 || event->free_pages_after != 11 ||
        event->eligible_block_count != 2 ||
        event->minimum_eligible_valid_pages != 1 ||
        event->selected_block != 0 || event->selected_valid_pages != 1 ||
        event->selected_invalid_pages != 3 || event->selected_free_pages != 0 ||
        !event->selected_is_minimum || event->relocated_valid_pages != 1 ||
        observed.histogram[0] != 0 || observed.histogram[1] != 1 ||
        observed.histogram[2] != 1 || observed.histogram[3] != 0 ||
        ftl->gc_operations != 1 || ftl->gc_relocation_writes != 1 ||
        ftl->gc_eligible_victim_candidates != 2 ||
        ftl_read(ftl, 0) != 0 || ftl_read(ftl, 4) != 0 ||
        ftl_read(ftl, 5) != 0) {
        fputs("GC event observation was inconsistent\n", stderr);
        ftl_destroy(ftl);
        return 1;
    }

    ftl_destroy(ftl);
    puts("GC event observer tests passed");
    return 0;
}
