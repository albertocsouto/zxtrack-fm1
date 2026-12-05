/* Freestanding helpers for the core: no libc on the FM-1 module side. */
#ifndef ZXUTIL_H
#define ZXUTIL_H
#include <stdint.h>
static inline void zx_zero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    while (n--) *b++ = 0;
}
#endif
