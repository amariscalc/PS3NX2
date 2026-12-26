// SPDX-License-Identifier: MIT
#include "platform_probe.h"
#include <assert.h>

int main(void) {
    for (int i = 0; i < 3; ++i) {
        PlatformProbe p = platform_probe_run();
        if (i == 0) platform_probe_print(stdout, &p);
        assert(p.heap_bytes == 4u * 1024u * 1024u);
        assert(p.thread_create_error == 0);
        assert(p.thread_join_error == 0);
        assert(platform_probe_ok(&p));
    }
    // A non-lock-free atomic implementation is informative, not a basic failure.
    PlatformProbe failure = platform_probe_run();
    failure.atomic64_lock_free = 0;
    assert(platform_probe_ok(&failure));
    failure.thread_ok = 0;
    assert(!platform_probe_ok(&failure));
    puts("PASS: repeated platform probes and status reporting");
    return 0;
}
