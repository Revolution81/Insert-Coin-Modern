/* Insert Coin GB/GBC Edition - BIP39 mnemonic encoding (English). */
#ifndef IC_BIP39_H
#define IC_BIP39_H

#include <stdint.h>

/* entropy: 16 bytes (12 words) or 32 bytes (24 words).
 * Writes `words` 11-bit word numbers (0..2047) to idx. */
void bip39_indices(const uint8_t *entropy, uint8_t words, uint16_t *idx);

/* Copies word number i (0..2047) into out, zero terminated (9 bytes). */
void bip39_word(uint16_t i, char *out);

/* Words starting with prefix[0..n): indexes lo .. hi-1 (hi == lo: none). */
void bip39_range(const char *prefix, uint8_t n, uint16_t *lo, uint16_t *hi);

/* The same, searching only lo0..hi0-1. */
void bip39_range_in(const char *prefix, uint8_t n, uint16_t lo0, uint16_t hi0,
                    uint16_t *lo, uint16_t *hi);

/* Which letters can follow prefix[0..n) among words lo..hi-1. prefix needs
 * room for n + 1 characters. */
void bip39_next_letters(char *prefix, uint8_t n, uint16_t lo, uint16_t hi, uint8_t *valid);

/* 1 if the words' BIP39 checksum is right. */
uint8_t bip39_check(const uint16_t *idx, uint8_t words);

#endif
