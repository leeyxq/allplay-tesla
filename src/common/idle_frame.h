#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef __linux__
#include <sys/mman.h>
#include <unistd.h>
#endif

// A full frame has been delivered and the view owns its own pixmap. Keep
// the allocation for the next frame, but release only complete, unused
// pages inside the buffer. Preserve the header and both allocator edges.
static inline void carplay_discard_pixels(void *buffer, size_t bytes) {
#if defined(__linux__) && defined(MADV_DONTNEED)
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) return;
    uintptr_t start = (uintptr_t)buffer;
    uintptr_t first = (start + 4 + page - 1) / page * page;
    uintptr_t end = (start + bytes) / page * page;
    if (end > first) (void)madvise((void *)first, end - first, MADV_DONTNEED);
#else
    (void)buffer;
    (void)bytes;
#endif
}
