#!/usr/bin/env python3
"""src/keys.c (through build/keyscli) against embit, the library the
Cardputer app uses: fingerprints, account keys (xpub/tpub) and addresses
for BIP84 and BIP86, mainnet and test networks, several accounts, both
branches, random seeds and passphrases; plus the published test vectors.

    python3 tests/test_keys.py      (the Cardputer's Python env: embit)
"""
import random
import subprocess
import sys
from pathlib import Path

from embit import bip32, bip39, script
from embit.networks import NETWORKS

CLI = str(Path(__file__).resolve().parent.parent / "build" / "keyscli")
passed = failed = 0


def check(name, ok, info=""):
    global passed, failed
    if ok:
        passed += 1
    else:
        failed += 1
        print(f"  FAIL {name} {info}")


def c(words, pp, net, kind, acct, branch, start, count):
    out = subprocess.run([CLI, words, pp, net, kind, str(acct), str(branch), str(start), str(count)],
                         capture_output=True, text=True, check=True).stdout
    return dict(line.split("=", 1) for line in out.splitlines())


def ref(words, pp, net, kind, acct, branch, start, count):
    n = NETWORKS["main" if net == "bitcoin" else ("signet" if net == "signet" else "test")]
    root = bip32.HDKey.from_seed(bip39.mnemonic_to_seed(words, pp))
    coin = 0 if net == "bitcoin" else 1
    acc = root.derive(f"m/{86 if kind == 'tr' else 84}h/{coin}h/{acct}h")
    out = {"fp": root.my_fingerprint.hex(), "account": acc.to_public().to_string(version=n["xpub"])}
    for i in range(start, start + count):
        k = acc.derive([branch, i])
        sc = script.p2tr(k) if kind == "tr" else script.p2wpkh(k)
        out[f"addr{i}"] = sc.address(n)
    out[f"signer{start}"] = out[f"addr{start}"]
    return out


def main():
    abandon = "abandon " * 11 + "about"
    v = c(abandon, "", "bitcoin", "wpkh", 0, 0, 0, 1)
    check("BIP84 vector address", v["addr0"] == "bc1qcr8te4kr609gcawutmrza0j4xv80jy8z306fyu")
    check("BIP84 vector xpub", v["account"].startswith("xpub6CatWdiZiodmUeTDp8LT5or8nmbKNcuyvz7WyksVFkKB4RHwCD3Xyuv"))
    v = c(abandon, "", "bitcoin", "tr", 0, 0, 0, 1)
    check("BIP86 vector address", v["addr0"] == "bc1p5cyxnuxmeuwuvkwfem96lqzszd02n6xdcjrs20cac6yqjjwudpxqkedrcr")
    v = c(abandon, "", "bitcoin", "tr", 0, 1, 0, 1)
    check("BIP86 vector change", v["addr0"] == "bc1p3qkhfews2uk44qtvauqyr2ttdsw7svhkl9nkm9s9c3x4ax5h60wqwruhk7")

    rnd = random.Random(81)
    cases = 0
    for t in range(40):
        ent = bytes(rnd.randrange(256) for _ in range(rnd.choice([16, 24, 32])))
        words = bip39.mnemonic_from_bytes(ent)
        pp = rnd.choice(["", "", "TREZOR", "a b c", 'q"\\x'])
        net = rnd.choice(["bitcoin", "testnet", "signet"])
        kind = rnd.choice(["wpkh", "tr"])
        acct = rnd.choice([0, 0, 1, 7, 999])
        branch = rnd.choice([0, 1])
        start = rnd.choice([0, 5, 1000, 2 ** 31 - 3])
        got, want = c(words, pp, net, kind, acct, branch, start, 3), ref(words, pp, net, kind, acct, branch, start, 3)
        check(f"case {t} {net} {kind}:{acct}/{branch}/{start}", got == want, (got, want))
        cases += 1
    print(f"{passed}/{passed + failed} passed ({cases} random seeds)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
