/* Test tool: keys.c from the command line, for tests/test_keys.py.
 *   keyscli "WORDS" PASSPHRASE NETWORK KIND ACCOUNT BRANCH START COUNT
 * prints the fingerprint, the account key (xpub/tpub) and the addresses. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "keys.h"

void ic_progress(uint16_t step, uint16_t total) { (void)step; (void)total; }

int main(int argc, char **argv)
{
    uint8_t seed[64], f[4], pub[33];
    hdkey m, acct, accpub, b, c;
    uint32_t path[3];
    char s[120];
    int kind, n, branch, count, main_;
    long long start;
    if (argc != 9) return 2;
    kind = !strcmp(argv[4], "tr") ? KIND_TR : KIND_WPKH;
    n = atoi(argv[5]); branch = atoi(argv[6]); start = atoll(argv[7]); count = atoi(argv[8]);
    main_ = network_mainnet(argv[3]);
    bip39_seed(argv[1], argv[2], seed);
    hd_from_seed(seed, &m);
    hd_fingerprint(&m, f);
    printf("fp=%02x%02x%02x%02x\n", f[0], f[1], f[2], f[3]);
    account_path(kind, n, main_, path);
    hd_path(&m, path, 3, &acct);
    hd_public(&acct, &accpub);
    hd_serialize(&accpub, main_, s);
    printf("account=%s\n", s);
    /* addresses from the public account key, as the watch-only wallet does */
    hd_child(&accpub, (uint32_t)branch, &b);
    for (long long i = start; i < start + count; i++) {
        hd_child(&b, (uint32_t)i, &c);
        hd_pub33(&c, pub);
        address_of(kind, pub, main_, s);
        printf("addr%lld=%s\n", i, s);
    }
    /* and one from the private key, as the signer does */
    {
        uint32_t full[5] = { path[0], path[1], path[2], (uint32_t)branch, (uint32_t)start };
        hd_path(&m, full, 5, &c);
        hd_pub33(&c, pub);
        address_of(kind, pub, main_, s);
        printf("signer%lld=%s\n", start, s);
    }
    return 0;
}
