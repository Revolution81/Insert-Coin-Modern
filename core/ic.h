/* Insert Coin GB/GBC Edition - shared definitions.
 * On the Game Boy (SDCC) crypto modules live in switchable ROM banks and
 * their public functions are BANKED. On a PC the macro is empty. */
#ifndef IC_IC_H
#define IC_IC_H

#include <stdint.h>

#ifdef __SDCC
#include <gbdk/platform.h>
#define IC_BANKED BANKED
#else
#define IC_BANKED
#endif

/* util.c (always in the fixed bank) */
void ic_wipe(void *p, uint16_t len);
void ic_copy(void *dst, const void *src, uint16_t len);

/* Progress during long work: step counts up to `total`.
 * The ROM draws a bar; the PC build does nothing. */
void ic_progress(uint16_t step, uint16_t total);

#endif
