#include "../src/supervisor/restart_window.h"
#include <assert.h>

int main(void) {
    RestartWindow window = {0};
    assert(!restart_cooldown(&window, 0));
    assert(!restart_cooldown(&window, 1000));
    assert(restart_cooldown(&window, 299999));
    assert(!restart_cooldown(&window, 301000));
    assert(restart_cooldown(&window, 302000));
    assert(!restart_cooldown(&window, 700000));
    assert(!restart_cooldown(&window, 701000));
    assert(restart_cooldown(&window, 702000));
}
