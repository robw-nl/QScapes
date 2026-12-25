#ifndef PS_RHYTHM_LOOPS_H
#define PS_RHYTHM_LOOPS_H

#include <stddef.h>
#include <stdint.h>

#define PS_RHYTHM_LOOP_COUNT 5

typedef struct {
    const char *label;
    int bars;
    const uint8_t *start;
    const uint8_t *end;
} PsRhythmLoopAsset;

extern const PsRhythmLoopAsset PS_RHYTHM_LOOPS[PS_RHYTHM_LOOP_COUNT];

static inline size_t ps_rhythm_loop_size(const PsRhythmLoopAsset *asset) {
    return (size_t)(asset->end - asset->start);
}

#endif
