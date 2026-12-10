/* Test tool: psbt.c from the command line, for tests/test_psbt.py.
 *   psbtcli "WORDS" PASSPHRASE NETWORK IN_FILE [OUT_FILE]
 * prints what the confirm screen would show; with OUT_FILE, signs and
 * writes the signed PSBT (binary) there. "error=..." when refused. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "keys.h"
#include "psbt.h"

void ic_progress(uint16_t step, uint16_t total) { (void)step; (void)total; }

static const char *KIND[] = { "send", "change", "self" };

int main(int argc, char **argv)
{
    uint8_t seed[64], *data, *out;
    hdkey root;
    FILE *f;
    long n;
    size_t ol;
    char err[160] = "";
    psbt *p;
    psbt_summary *s;
    int mainnet;
    if (argc < 5) return 2;
    mainnet = network_mainnet(argv[3]);
    bip39_seed(argv[1], argv[2], seed);
    hd_from_seed(seed, &root);
    f = fopen(argv[4], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    data = malloc(n + 1);
    if (fread(data, 1, n, f) != (size_t)n) return 2;
    fclose(f);
    p = psbt_parse(data, (size_t)n, err, sizeof(err));
    if (!p) { printf("error=%s\n", err); return 0; }
    if (!psbt_describe(p, &root, mainnet, &s, err, sizeof(err))) { printf("error=%s\n", err); psbt_free(p); return 0; }
    printf("inputs=%d\nwallet=%s:%d\ntotal_in=%lld\nspend=%lld\nfee=%lld\nfee_rate=%g\n", s->nin,
           s->acct_kind == KIND_TR ? "tr" : "wpkh", s->acct_n, (long long)s->total_in,
           (long long)s->spend, (long long)s->fee, s->fee_rate);
    for (int i = 0; i < s->nout; i++)
        printf("out=%s %lld %s\n", s->outs[i].addr, (long long)s->outs[i].sats, KIND[s->outs[i].kind]);
    for (int i = 0; i < s->nwarn; i++) printf("warning=%s\n", s->warnings[i]);
    if (argc > 5) {
        int k = psbt_sign(p, &root, err, sizeof(err));
        printf("signed=%d\n", k);
        if (err[0]) printf("error=%s\n", err);
        out = psbt_serialize(p, &ol);
        f = fopen(argv[5], "wb");
        fwrite(out, 1, ol, f);
        fclose(f);
        free(out);
    }
    psbt_free(p);
    return 0;
}
