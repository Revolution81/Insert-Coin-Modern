/* Insert Coin GB/GBC Edition - small helpers kept in the fixed ROM bank,
 * callable from any bank. */
#include "ic.h"

void ic_wipe(void *p, uint16_t len)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (len--) *v++ = 0;
}

void ic_copy(void *dst, const void *src, uint16_t len)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (len--) *d++ = *s++;
}
