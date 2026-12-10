/* Insert Coin GB/GBC Edition - QR codes on the Game Boy screen. */
#ifndef IC_QR_H
#define IC_QR_H
#include <stdint.h>
#include "ic.h"

/* Encode text (in RAM). ecc: 0 = L, 1 = M. Returns QR size in modules, 0 on error. */
uint8_t qr_encode(const char *text, uint8_t ecc) IC_BANKED;

/* Draw the last QR with 2x2 modules per 8x8 tile (4 px modules) using the 16
 * pattern tiles starting at tile `first`. Needs size + 4 <= 2 * tiles_wide.
 * Map area: tiles (x0, y0) .. (x0 + n - 1, y0 + n - 1), n = (size + 5) / 2. */
void qr_draw_patterns(uint8_t x0, uint8_t y0, uint8_t first) IC_BANKED;

/* Draw the last QR as a bitmap with `scale` px modules into `tw` x `tw` tiles
 * starting at tile index `first`, and map them at (x0, y0). */
void qr_draw_bitmap(uint8_t x0, uint8_t y0, uint8_t first, uint8_t tw, uint8_t scale) IC_BANKED;

void qr_wipe(void) IC_BANKED;

/* GBA: the last QR's size and modules (same bank as the caller there) */
uint8_t qr_size(void);
uint8_t qr_module(uint8_t x, uint8_t y);
#endif
