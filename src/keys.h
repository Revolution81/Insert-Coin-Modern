/* Insert Coin - Switch Edition: keys and addresses (BIP32, BIP84, BIP86),
 * on libsecp256k1, for every network: bitcoin (bc1q / bc1p, xpub) and
 * testnet or signet (tb1q / tb1p, tpub).
 *
 * The signer derives private keys from the seed; the watch-only wallet
 * derives addresses from an account's public key alone, as the Cardputer's
 * app does from its descriptors. */
#ifndef IC_KEYS_H
#define IC_KEYS_H
#include <stdint.h>

#define HARD 0x80000000u

typedef struct {
    uint8_t key[33];          /* private: 0x00 + 32 bytes; public: compressed point */
    uint8_t chain[32];
    uint8_t depth, priv;
    uint8_t parent_fp[4];
    uint32_t child;
} hdkey;

enum { KIND_WPKH, KIND_TR };               /* "wpkh:N" BIP84, "tr:N" BIP86 */

void keys_init(void);                      /* once: the secp256k1 context */
void *keys_ctx(void);                      /* that context (secp256k1_context *) */
int  hd_from_seed(const uint8_t seed[64], hdkey *out);
int  hd_child(const hdkey *k, uint32_t i, hdkey *out);
int  hd_path(const hdkey *k, const uint32_t *path, int n, hdkey *out);
int  hd_public(const hdkey *k, hdkey *out);              /* xprv -> xpub */
int  hd_pub33(const hdkey *k, uint8_t out[33]);
void hd_fingerprint(const hdkey *k, uint8_t out[4]);     /* of this key */
/* xpub/tpub (or xprv/tprv) text */
int  hd_serialize(const hdkey *k, int mainnet, char *out);
void hd_wipe(hdkey *k);

/* BIP39 words + passphrase -> 64-byte seed */
void bip39_seed(const char *mnemonic, const char *passphrase, uint8_t out[64]);

/* the account path m/purpose'/coin'/n' */
void account_path(int kind, int n, int mainnet, uint32_t path[3]);
/* an address from a public key: P2WPKH (wpkh) or BIP86 key-path P2TR (tr) */
int  address_of(int kind, const uint8_t pub33[33], int mainnet, char *out);
/* bech32 (v0) / bech32m (v1+) */
int  segwit_encode(const char *hrp, int version, const uint8_t *prog, int len, char *out);

int  network_mainnet(const char *network);
#include <stddef.h>
void keys_h160(const uint8_t *in, size_t len, uint8_t out[20]);
int  keys_tr_output(const uint8_t pub33[33], uint8_t qx[32]);      /* BIP86 output key */  /* "bitcoin" -> 1 */

#endif
