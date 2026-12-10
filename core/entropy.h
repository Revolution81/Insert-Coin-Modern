/* Insert Coin GB/GBC Edition - entropy collection.
 *
 * Every physical input is recorded as plain ASCII, in the order entered:
 *   die roll   '1'..'6'
 *   coin flip  'H' (heads) or 'T' (tails)
 *   card       rank "A23456789TJQK" + suit "cdhs"  (e.g. "Ts" = ten of spades)
 * Card suits are lowercase, so the string can always be read back without
 * ambiguity ("2h" is a card, "2H" is a die then a coin).
 *
 * Seed entropy:
 *   E = SHA-256(input string)
 *   if button mashing was used:  E = SHA-256(E || SHA-256(mash samples))
 * 12 words use the first 16 bytes of E, 24 words use all 32.
 *
 * Without mashing anyone can check the result on another computer:
 *   printf '%s' "<your inputs>" | sha256sum   -> entropy hex -> BIP39 words
 * For dice-only 24-word seeds this is the same recipe Coldcard uses.
 *
 * Bits are counted conservatively, in thousandths of a bit:
 *   die 2.584, coin 1.000, card log2(cards left in a 52-card deck).
 * Button mashing counts as zero: it can only add to, never replace,
 * a physical source. */
#ifndef IC_ENTROPY_H
#define IC_ENTROPY_H

#include <stdint.h>
#include "sha256.h"

#define IC_MAX_INPUT   600u
#define IC_MBITS_12    128000UL
#define IC_MBITS_24    256000UL

typedef struct {
    char       s[IC_MAX_INPUT + 1];
    uint16_t   len;
    uint16_t   cards;        /* cards entered so far        */
    uint32_t   mbits;        /* entropy counted, milli-bits */
    uint16_t   mash_count;   /* button-mash samples taken   */
    sha256_ctx mash;         /* running hash of mash samples */
} ic_entropy;

void    ent_init(ic_entropy *e);
uint8_t ent_add_die(ic_entropy *e, uint8_t value);           /* 1..6           */
uint8_t ent_add_coin(ic_entropy *e, uint8_t heads);          /* 1 = H, 0 = T   */
uint8_t ent_add_card(ic_entropy *e, uint8_t rank, uint8_t suit); /* 0..12, 0..3 */
void    ent_add_mash(ic_entropy *e, const uint8_t *sample, uint8_t n);
uint8_t ent_undo(ic_entropy *e);                             /* 1 if removed   */
uint8_t ent_ready(const ic_entropy *e, uint8_t words);
/* Writes 16 (12 words) or 32 (24 words) bytes of entropy to out. */
void    ent_derive(ic_entropy *e, uint8_t words, uint8_t out[32]);
void    ent_wipe(ic_entropy *e);

extern const char IC_RANKS[13];
extern const char IC_SUITS[4];

#endif
