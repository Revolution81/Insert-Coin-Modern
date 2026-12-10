/* Insert Coin GB/GBC Edition - entropy collection. See entropy.h. */
#include "entropy.h"

const char IC_RANKS[13] = { 'A','2','3','4','5','6','7','8','9','T','J','Q','K' };
const char IC_SUITS[4]  = { 'c','d','h','s' };

#define MBITS_DIE  2584u
#define MBITS_COIN 1000u

/* floor(1000 * log2(52 - k)) for the k-th card drawn from a deck. Counting
 * as if cards are never replaced is the safe (lower) estimate either way. */
static const uint16_t CARD_MBITS[52] = {
    5700, 5672, 5643, 5614, 5584, 5554, 5523, 5491, 5459, 5426, 5392, 5357, 5321,
    5285, 5247, 5209, 5169, 5129, 5087, 5044, 5000, 4954, 4906, 4857, 4807, 4754,
    4700, 4643, 4584, 4523, 4459, 4392, 4321, 4247, 4169, 4087, 4000, 3906, 3807,
    3700, 3584, 3459, 3321, 3169, 3000, 2807, 2584, 2321, 2000, 1584, 1000, 0
};

void ent_init(ic_entropy *e)
{
    ic_wipe(e, sizeof(*e));
    sha256_init(&e->mash);
}

static uint8_t push(ic_entropy *e, char ch)
{
    if (e->len >= IC_MAX_INPUT) return 0;
    e->s[e->len++] = ch;
    e->s[e->len] = 0;
    return 1;
}

uint8_t ent_add_die(ic_entropy *e, uint8_t value)
{
    if (value < 1 || value > 6) return 0;
    if (!push(e, (char)('0' + value))) return 0;
    e->mbits += MBITS_DIE;
    return 1;
}

uint8_t ent_add_coin(ic_entropy *e, uint8_t heads)
{
    if (!push(e, heads ? 'H' : 'T')) return 0;
    e->mbits += MBITS_COIN;
    return 1;
}

uint8_t ent_add_card(ic_entropy *e, uint8_t rank, uint8_t suit)
{
    if (rank > 12 || suit > 3) return 0;
    if ((uint16_t)(e->len + 2u) > IC_MAX_INPUT) return 0;
    push(e, IC_RANKS[rank]);
    push(e, IC_SUITS[suit]);
    e->mbits += CARD_MBITS[e->cards % 52];
    e->cards++;
    return 1;
}

void ent_add_mash(ic_entropy *e, const uint8_t *sample, uint8_t n)
{
    sha256_update(&e->mash, sample, n);
    e->mash_count++;
}

uint8_t ent_undo(ic_entropy *e)
{
    char last;
    if (e->len == 0) return 0;
    last = e->s[e->len - 1];
    if (last >= 'a' && last <= 'z') {          /* card: rank + lowercase suit */
        e->cards--;
        e->mbits -= CARD_MBITS[e->cards % 52];
        e->len -= 2;
    } else if (last == 'H' || last == 'T') {   /* coin */
        e->mbits -= MBITS_COIN;
        e->len -= 1;
    } else {                                   /* die */
        e->mbits -= MBITS_DIE;
        e->len -= 1;
    }
    e->s[e->len] = 0;
    return 1;
}

uint8_t ent_ready(const ic_entropy *e, uint8_t words)
{
    return e->mbits >= (words == 24 ? IC_MBITS_24 : IC_MBITS_12);
}

void ent_derive(ic_entropy *e, uint8_t words, uint8_t out[32])
{
    uint8_t buf[64];
    (void)words;  /* caller uses out[0..15] for 12 words, out[0..31] for 24 */

    sha256((const uint8_t *)e->s, e->len, out);
    if (e->mash_count) {
        uint8_t i;
        for (i = 0; i < 32; i++) buf[i] = out[i];
        sha256_final(&e->mash, buf + 32);
        sha256(buf, 64, out);
        sha256_init(&e->mash);
        e->mash_count = 0;
    }
    ic_wipe(buf, sizeof(buf));
}

void ent_wipe(ic_entropy *e)
{
    ic_wipe(e, sizeof(*e));
}
