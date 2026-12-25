#include "rhythm_loops.h"

#define EMBED_FLAC(sym, path)                                                                                                                                  \
    __asm__(".section .rodata\n"                                                                                                                               \
            ".balign 8\n"                                                                                                                                      \
            ".globl " #sym "_start\n"                                                                                                                          \
            ".hidden " #sym "_start\n" #sym "_start:\n"                                                                                                        \
            ".incbin \"" path "\"\n"                                                                                                                           \
            ".globl " #sym "_end\n"                                                                                                                            \
            ".hidden " #sym "_end\n" #sym "_end:\n"                                                                                                            \
            ".previous\n");                                                                                                                                    \
    extern const uint8_t sym##_start[];                                                                                                                        \
    extern const uint8_t sym##_end[]

    EMBED_FLAC(ps_loop_tribal, "resources/flacs/99-bpm-4-bars-Psychedelic.flac");
    EMBED_FLAC(ps_loop_space, "resources/flacs/101-bpm-4-bars-drum-loop-slow-spacey-kick-snare-and-hats.flac");
    EMBED_FLAC(ps_loop_jazz, "resources/flacs/108bpm-6-bars-jazz-loop.flac");
    EMBED_FLAC(ps_loop_brushes, "resources/flacs/96-bpm-8-bars-brushes.flac");
    EMBED_FLAC(ps_loop_swing, "resources/flacs/140-bpm-4-bars-swingshift.flac");

    const PsRhythmLoopAsset PS_RHYTHM_LOOPS[PS_RHYTHM_LOOP_COUNT] = {
        {"Tribal",  4, ps_loop_tribal_start,  ps_loop_tribal_end},
        {"Space",   4, ps_loop_space_start,   ps_loop_space_end},
        {"Jazz",    6, ps_loop_jazz_start,    ps_loop_jazz_end},
        {"Swing",   1, ps_loop_swing_start,   ps_loop_swing_end},
        {"Brushes", 8, ps_loop_brushes_start, ps_loop_brushes_end},
    };
