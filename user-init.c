/* RAM-only process 1: no libc, dyld, Apple user space or device drivers. */
#include "../../xnuloader/thor_boot.h"

static long
call(long number, long a, long b, long c, long d, long e)
{
    register long x16 __asm__("x16") = number;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    __asm__ volatile ("svc #0x80\n cneg x0, x0, cs"
        : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3), "+r" (x4), "+r" (x16)
        : : "memory", "cc");
    return x0;
}

static long
sleep_one(void)
{
    long tv[2] = {1, 0};
    return call(93, 0, 0, 0, 0, (long)tv);
}

void
start(void)
{
    static const char marker[] = THOR_USER_MARKER, alive[] = THOR_USER_ALIVE_MARKER, longrun[] = THOR_USER_LONG_MARKER;
    long fd = -1;
    if (call(20, 0, 0, 0, 0, 0) == 1 && call(24, 0, 0, 0, 0, 0) == 0)
        fd = call(5, (long)"/dev/console", 2, 0, 0, 0);
    if (fd >= 0 && sleep_one() == 0)
        (void)call(4, fd, (long)marker, sizeof(marker) - 1, 0, 0);
    /* 100 one-second waits: markers at 20 s and 90 s prove the timer kept waking process 1. */
    for (long second = 1; fd >= 0 && second <= 100; second++)
        if (sleep_one() != 0) break;
        else if (second == 20) (void)call(4, fd, (long)alive, sizeof(alive) - 1, 0, 0);
        else if (second == 90) (void)call(4, fd, (long)longrun, sizeof(longrun) - 1, 0, 0);
    /* Process 1 stays alive; the fixed kernel timer returns to UEFI for the test. */
    for (;;) (void)sleep_one();
}
