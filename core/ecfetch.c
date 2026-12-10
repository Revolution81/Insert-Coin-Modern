/* Insert Coin GB/GBC Edition - read one precomputed generator multiple.
 * On the Game Boy this lives in the fixed bank: it maps the table's bank in,
 * copies 64 bytes to RAM, and maps the caller's bank back. */
#include "ec.h"

extern const uint8_t ECT0[], ECT1[], ECT2[], ECT3[];

#ifdef __SDCC
BANKREF_EXTERN(ectable_0)
BANKREF_EXTERN(ectable_1)
BANKREF_EXTERN(ectable_2)
BANKREF_EXTERN(ectable_3)
#endif

void ec_table_fetch(uint8_t window, uint8_t m, uint8_t *out)
{
    const uint8_t *src;
    uint16_t off = ((uint16_t)(window & 15u) * 15u + (uint16_t)(m - 1u)) * 64u;
#ifdef __SDCC
    uint8_t bank, save = CURRENT_BANK;
    switch (window >> 4) {
    case 0:  src = ECT0; bank = BANK(ectable_0); break;
    case 1:  src = ECT1; bank = BANK(ectable_1); break;
    case 2:  src = ECT2; bank = BANK(ectable_2); break;
    default: src = ECT3; bank = BANK(ectable_3); break;
    }
    SWITCH_ROM(bank);
    ic_copy(out, src + off, 64);
    SWITCH_ROM(save);
#else
    switch (window >> 4) {
    case 0:  src = ECT0; break;
    case 1:  src = ECT1; break;
    case 2:  src = ECT2; break;
    default: src = ECT3; break;
    }
    ic_copy(out, src + off, 64);
#endif
}
