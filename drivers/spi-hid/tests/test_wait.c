/* SPDX-License-Identifier: MIT */
/* wsh_wait_min_us: the minimum plus a 10 % margin, rounded up, with a 1 us floor; zero stays zero; saturates. */
#include <stdio.h>

#include "test_core_util.h"
#include "wsh_core.h"

int main(void)
{
    CHECK(wsh_wait_min_us(0) == 0);
    CHECK(wsh_wait_min_us(1) == 2);              /* 10 % rounds up to 1 us */
    CHECK(wsh_wait_min_us(3) == 4);
    CHECK(wsh_wait_min_us(10) == 11);
    CHECK(wsh_wait_min_us(11) == 13);            /* 1.1 rounds up to 2 */
    CHECK(wsh_wait_min_us(65) == 72);            /* 6.5 rounds up to 7 */
    CHECK(wsh_wait_min_us(200) == 220);
    CHECK(wsh_wait_min_us(5000) == 5500);
    CHECK(wsh_wait_min_us(250000) == 275000);
    CHECK(wsh_wait_min_us(0xFFFFFFFFu) == 0xFFFFFFFFu);
    CHECK(wsh_wait_min_us(0xFFFFFFF0u) == 0xFFFFFFFFu);
    CHECK(wsh_wait_min_us(0xF0000000u) == 0xFFFFFFFFu);
    printf("test_wait: ok\n");
    return 0;
}
