#include "idle_frame.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    size_t n = 1920 * 1080 * 4 + 4;
    unsigned char *p = malloc(n + 256);
    assert(p);
    const size_t offsets[] = {1, 17, 112};
    for (unsigned i = 0; i < sizeof offsets / sizeof *offsets; ++i) {
        size_t offset = offsets[i];
        memset(p, 0x5a, n + 256);
        carplay_discard_pixels(p + offset, n);
        for (size_t k = 0; k < offset + 4; ++k) assert(p[k] == 0x5a);
        for (size_t k = offset + n; k < n + 256; ++k) assert(p[k] == 0x5a);
        memset(p + offset, 0xc3, n);
        assert(p[offset + n / 2] == 0xc3);
    }
    free(p);
}
