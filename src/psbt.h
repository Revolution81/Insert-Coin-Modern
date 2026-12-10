/* Insert Coin - Switch Edition: PSBTs (BIP174 version 0), read, checked,
 * signed and written back, after core/signer.py describe() and sign().
 *
 * Single-sig only (the Switch has no multisig yet): every input must be one
 * of this seed's own BIP84 (wpkh) or BIP86 key-path (tr) account keys, the
 * key path re-derived here and the script compared. Outputs are change
 * (branch 1 of the same account), self (branch 0) or a send. SegWit v0
 * inputs need their whole previous transaction (the 2020 fee attack);
 * Taproot ones commit to every amount, so the coin alone is enough.
 *
 * Signing: BIP143 ECDSA for wpkh, BIP341 key-path Schnorr for tr, with
 * SIGHASH_ALL / DEFAULT only. Every other PSBT field passes through. */
#ifndef IC_PSBT_H
#define IC_PSBT_H
#include <stddef.h>
#include <stdint.h>
#include "keys.h"

#define PSBT_MAX_IO    500        /* inputs and outputs, as core/signer.py */
#define PSBT_MAX_BYTES (2u << 20)
#define PSBT_FAR_INDEX 10000
#define PSBT_WARN_RATE 200
#define PSBT_HARD_RATE 5000

enum { OUT_SEND, OUT_CHANGE, OUT_SELF };

typedef struct {
    char addr[96];
    int64_t sats;
    int kind;                    /* OUT_* */
} psbt_outsum;

/* what the confirm screen shows: all of it from the signer's own reading */
typedef struct {
    int nin, nout;
    psbt_outsum *outs;           /* nout of them */
    int64_t total_in, spend, fee;
    double fee_rate;             /* sat/vB, one decimal */
    char warnings[4][72];
    int nwarn;
    int acct_kind, acct_n;       /* the account the coins come from */
    uint8_t digest[32];          /* SHA256 of the unsigned transaction */
    /* the online cap (signer.c fills these in) */
    int online, cap_ok, replaces_signed;
    int64_t cap, cap_spent, cap_cost;
    /* the spending policy: the first reason it refuses, and 2FA */
    char blocked[100];
    int needs_code;
} psbt_summary;

typedef struct psbt psbt;

/* binary, base64 or hex text. NULL and err set if it can't be read */
psbt *psbt_parse(const uint8_t *data, size_t len, char *err, size_t errcap);
void  psbt_free(psbt *p);
/* check it against the seed (root: the master private key). 1 ok; else 0
 * and err says why. The summary is kept inside p until psbt_free. */
int   psbt_describe(psbt *p, const hdkey *root, int mainnet, psbt_summary **out,
                    char *err, size_t errcap);
/* sign every input (after describe); returns how many were signed */
int   psbt_sign(psbt *p, const hdkey *root, char *err, size_t errcap);
/* the PSBT, binary (malloc'd) */
uint8_t *psbt_serialize(const psbt *p, size_t *len);
/* base64 of any bytes (malloc'd text) */
char *psbt_base64(const uint8_t *data, size_t len);

/* the coins a PSBT spends (txid in internal byte order) */
int   psbt_inputs(const psbt *p);
void  psbt_outpoint(const psbt *p, int i, uint8_t txid[32], uint32_t *vout);
/* the finished transaction from a signed PSBT (single-sig: one signature
 * per input); malloc'd, txid in internal order. NULL and err if not ready */
uint8_t *psbt_finalize(const psbt *p, size_t *len, uint8_t txid[32], char *err, size_t errcap);

/* any transaction, read: outputs point into raw */
typedef struct { uint8_t txid[32]; uint32_t vout, seq; } tx_in;
typedef struct { int64_t value; const uint8_t *spk; size_t spk_len; } tx_out;
typedef struct {
    uint32_t version, locktime;
    int nin, nout;
    tx_in *in;
    tx_out *out;
    uint8_t txid[32];           /* internal order */
} tx_view;
int  tx_view_parse(const uint8_t *raw, size_t len, tx_view *v);
void tx_view_free(tx_view *v);
/* txid as people write it (byte-reversed hex) and back */
void txid_hex(const uint8_t txid[32], char out[65]);
int  txid_from_hex(const char *hex, uint8_t txid[32]);

/* an address for an output script (bech32/bech32m/base58), "" if none */
void script_address(const uint8_t *spk, size_t len, int mainnet, char *out);

#endif
