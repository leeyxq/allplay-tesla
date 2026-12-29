#pragma once
#include <stdbool.h>

// Only count failures that lose the receiver. A viewer-only replacement
// must always stay fast so a live projection can keep its audio and input.
typedef struct {
    long long older, newer;
    unsigned count;
} RestartWindow;

static inline bool restart_cooldown(RestartWindow *window, long long now) {
    bool burst = window->count >= 2 && now - window->older < 300000;
    window->older = window->newer;
    window->newer = now;
    if (window->count < 2) ++window->count;
    return burst;
}
