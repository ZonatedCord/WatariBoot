/* SPDX-License-Identifier: MIT */
/*
 * Private to the core and descriptor sources. Volatile byte loops: the freestanding build
 * has no memset or memcpy, and the compiler must not invent calls to them.
 */
#ifndef WSH_CORE_MEM_H
#define WSH_CORE_MEM_H

#include <stdint.h>

static inline void wsh_zero(void *p, uint32_t n)
{
    volatile uint8_t *b = p;
    for (uint32_t i = 0; i < n; i++)
        b[i] = 0;
}

static inline void wsh_copy(void *to, const void *from, uint32_t n)
{
    volatile uint8_t *t = to;
    const uint8_t *f = from;
    for (uint32_t i = 0; i < n; i++)
        t[i] = f[i];
}

#endif
