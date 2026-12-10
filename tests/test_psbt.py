"""PSBT checks: src/psbt.c (through build/psbtcli) against embit, the
Cardputer's library. PSBTs are built here the way Sparrow builds them from
the watch-only export; the Switch reads, checks and signs them; embit
checks every signature against its own sighash, and the ECDSA ones must be
byte-identical to embit's own (both RFC6979).

    python3 tests/test_psbt.py      (with the Cardputer's Python: embit)
"""
import base64
import hashlib
import os
import subprocess
import sys
import tempfile

from embit import bip32, bip39, ec
from embit.networks import NETWORKS
from embit.psbt import PSBT, DerivationPath
from embit.script import p2wpkh, p2tr, p2pkh, p2sh, Script
from embit.transaction import Transaction, TransactionInput, TransactionOutput

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLI = os.path.join(ROOT, "build", "psbtcli")
WORDS = "abandon " * 11 + "about"
OTHER = "zoo " * 11 + "wrong"
H = 0x80000000
fails = 0
count = 0


def check(name, cond, detail=""):
    global fails, count
    count += 1
    if cond:
        print(f"ok   {name}")
    else:
        fails += 1
        print(f"FAIL {name} {detail}")


def root_of(words, passphrase=""):
    return bip32.HDKey.from_seed(bip39.mnemonic_to_seed(words, passphrase))


def run(psbt_bytes, network="signet", words=WORDS, passphrase="", sign=True, form="bin"):
    with tempfile.TemporaryDirectory() as d:
        src, dst = os.path.join(d, "in.psbt"), os.path.join(d, "out.psbt")
        data = {"bin": psbt_bytes, "b64": base64.b64encode(psbt_bytes) + b"\n",
                "hex": psbt_bytes.hex().encode()}[form]
        open(src, "wb").write(data)
        args = [CLI, words, passphrase, network, src] + ([dst] if sign else [])
        out = subprocess.run(args, capture_output=True, text=True, check=True).stdout
        res = {"outs": [], "warnings": []}
        for line in out.splitlines():
            k, v = line.split("=", 1)
            if k == "out":
                a, s, kind = v.split(" ")
                res["outs"].append((a, int(s), kind))
            elif k == "warning":
                res["warnings"].append(v)
            else:
                res[k] = v
        if sign and os.path.exists(dst):
            res["psbt"] = open(dst, "rb").read()
        return res


def fake_tx(outputs, seed=b"x"):
    """a previous transaction paying outputs [(script, sats)]"""
    txid = hashlib.sha256(seed).digest()
    return Transaction(vin=[TransactionInput(txid, 0)],
                       vout=[TransactionOutput(v, s) for s, v in outputs])


def key(root, kind, acct, branch, idx, coin=1):
    purpose = 84 if kind == "wpkh" else 86
    path = [purpose + H, coin + H, acct + H, branch, idx]
    return root.derive(path), path


def script_of(kind, k):
    return p2wpkh(k.get_public_key()) if kind == "wpkh" else p2tr(k.get_public_key())


def build(ins, outs, root=None, coin=1, nwu=True, wu=True, deriv_root=None):
    """ins: [(kind, acct, branch, idx, sats)]; outs: [(script or (kind, acct,
    branch, idx), sats)]. Returns the PSBT with derivations as Sparrow
    writes them."""
    root = root or root_of(WORDS)
    droot = deriv_root or root
    fp = droot.my_fingerprint
    prevs = []
    for n, (kind, acct, branch, idx, sats) in enumerate(ins):
        k, _ = key(root, kind, acct, branch, idx, coin)
        prevs.append(fake_tx([(script_of(kind, k), sats)], seed=bytes([n]) * 4))
    vin = [TransactionInput(p.txid(), 0, sequence=0xfffffffd) for p in prevs]
    vout = []
    for o, sats in outs:
        if isinstance(o, tuple):
            k, _ = key(root, o[0], o[1], o[2], o[3], coin)
            vout.append(TransactionOutput(sats, script_of(o[0], k)))
        else:
            vout.append(TransactionOutput(sats, o))
    tx = Transaction(vin=vin, vout=vout, locktime=200000)
    p = PSBT(tx)
    for n, (kind, acct, branch, idx, sats) in enumerate(ins):
        k, path = key(droot, kind, acct, branch, idx, coin)
        if nwu:
            p.inputs[n].non_witness_utxo = prevs[n]
        if wu:
            p.inputs[n].witness_utxo = prevs[n].vout[0]
        if kind == "wpkh":
            p.inputs[n].bip32_derivations[k.get_public_key()] = DerivationPath(fp, path)
        else:
            p.inputs[n].taproot_bip32_derivations[k.get_public_key()] = ([], DerivationPath(fp, path))
    for n, (o, sats) in enumerate(outs):
        if isinstance(o, tuple):
            k, path = key(droot, o[0], o[1], o[2], o[3], coin)
            if o[0] == "wpkh":
                p.outputs[n].bip32_derivations[k.get_public_key()] = DerivationPath(fp, path)
            else:
                p.outputs[n].taproot_bip32_derivations[k.get_public_key()] = ([], DerivationPath(fp, path))
    return p


def addr(script, net="signet"):
    return script.address(NETWORKS[net])


EXT = p2wpkh(ec.PrivateKey(hashlib.sha256(b"payee").digest()).get_public_key())
EXT_TR = p2tr(ec.PrivateKey(hashlib.sha256(b"payee tr").digest()).get_public_key())


def verify_signed(p_unsigned, signed_bytes, label):
    """every input signed, valid against embit's sighash; ECDSA identical to embit's"""
    s = PSBT.parse(signed_bytes)
    ref = PSBT.parse(p_unsigned.serialize())
    ref.sign_with(root_of(WORDS))
    spks = [inp.witness_utxo.script_pubkey if inp.witness_utxo else
            inp.non_witness_utxo.vout[s.tx.vin[i].vout].script_pubkey for i, inp in enumerate(s.inputs)]
    vals = [inp.witness_utxo.value if inp.witness_utxo else
            inp.non_witness_utxo.vout[s.tx.vin[i].vout].value for i, inp in enumerate(s.inputs)]
    ok = True
    for i, inp in enumerate(s.inputs):
        if spks[i].script_type() == "p2wpkh":
            if len(inp.partial_sigs) != 1:
                ok = False
                continue
            pub, sig = list(inp.partial_sigs.items())[0]
            h = s.tx.sighash_segwit(i, p2pkh(pub), vals[i], 1)
            ok &= sig[-1] == 1 and pub.verify(ec.Signature.parse(sig[:-1]), h)
            ok &= dict(ref.inputs[i].partial_sigs) == dict(inp.partial_sigs)
        else:
            sig = inp.unknown.get(b"\x13")        # PSBT_IN_TAP_KEY_SIG (embit keeps it raw)
            if sig is None:
                ok = False
                continue
            ht = sig[64] if len(sig) == 65 else 0
            h = s.tx.sighash_taproot(i, spks, vals, ht)
            out_key = ec.PublicKey.from_xonly(spks[i].data[2:34])
            ok &= out_key.schnorr_verify(ec.SchnorrSig.parse(sig[:64]), h)
    check(f"{label}: signatures valid", ok)
    # everything else came through untouched
    a, b = PSBT.parse(signed_bytes), PSBT.parse(p_unsigned.serialize())
    for x in (a, b):
        for inp in x.inputs:
            inp.partial_sigs.clear()
            inp.unknown.pop(b"\x13", None)
    check(f"{label}: other fields unchanged", a.serialize() == b.serialize())


def main():
    if not os.path.exists(CLI):
        subprocess.run(["make", "-C", ROOT, "build/psbtcli"], check=True)

    # 1. Native SegWit: two coins, a payment and change, as Sparrow makes it
    p = build([("wpkh", 0, 0, 0, 60000), ("wpkh", 0, 1, 3, 50000)],
              [(EXT, 70000), (("wpkh", 0, 1, 4), 39000)])
    r = run(p.serialize())
    check("segwit: read", r.get("wallet") == "wpkh:0", r)
    check("segwit: amounts", (r.get("total_in"), r.get("spend"), r.get("fee")) ==
          ("110000", "70000", "1000"), r)
    vb = 10.5 + 2 * 68 + 2 * (9 + 22)
    check("segwit: fee rate", float(r["fee_rate"]) == round(1000 / vb, 1), r["fee_rate"])
    check("segwit: outputs", r["outs"] == [(addr(EXT), 70000, "send"),
                                          (addr(script_of("wpkh", key(root_of(WORDS), "wpkh", 0, 1, 4)[0])),
                                           39000, "change")], r["outs"])
    check("segwit: no warnings", r["warnings"] == [], r["warnings"])
    check("segwit: signed both", r.get("signed") == "2", r)
    verify_signed(p, r["psbt"], "segwit")
    for form in ("b64", "hex"):
        r2 = run(p.serialize(), form=form)
        check(f"segwit: {form} text read and signed the same", r2.get("psbt") == r["psbt"])

    # 2. Taproot (BIP86 key path), witness_utxo only, to a Taproot payee
    p = build([("tr", 0, 0, 1, 80000), ("tr", 0, 0, 2, 20000)],
              [(EXT_TR, 60000), (("tr", 0, 1, 0), 39500)], nwu=False)
    r = run(p.serialize())
    check("taproot: read", r.get("wallet") == "tr:0" and r.get("fee") == "500", r)
    check("taproot: outputs", [o[2] for o in r["outs"]] == ["send", "change"], r["outs"])
    check("taproot: signed both", r.get("signed") == "2", r)
    verify_signed(p, r["psbt"], "taproot")

    # 3. Taproot with SIGHASH_ALL asked for explicitly: 65-byte signature
    p = build([("tr", 0, 0, 1, 80000)], [(EXT, 79000)], nwu=False)
    p.inputs[0].sighash_type = 1
    r = run(p.serialize())
    s = PSBT.parse(r["psbt"])
    check("taproot SIGHASH_ALL: 65 bytes", len(s.inputs[0].unknown[b"\x13"]) == 65)
    verify_signed(p, r["psbt"], "taproot SIGHASH_ALL")

    # 4. another account: SPENDING (tr:1) and change into it
    p = build([("tr", 1, 0, 0, 30000)], [(EXT, 20000), (("tr", 1, 1, 0), 9800)], nwu=False)
    r = run(p.serialize())
    check("account tr:1", r.get("wallet") == "tr:1" and r["outs"][1][2] == "change", r)
    verify_signed(p, r["psbt"], "account tr:1")

    # 5. change into a different account counts as a send
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 20000), (("wpkh", 1, 1, 0), 9800)])
    r = run(p.serialize())
    check("other account's address is a send", [o[2] for o in r["outs"]] == ["send", "send"]
          and r.get("spend") == "29800", r)

    # 6. sending to yourself (receive branch): self, nothing spent
    p = build([("wpkh", 0, 0, 0, 30000), ("wpkh", 0, 0, 1, 30000)], [(("wpkh", 0, 0, 5), 59000)])
    r = run(p.serialize())
    check("move to self", r["outs"][0][2] == "self" and r.get("spend") == "0", r)

    # 7. mainnet
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)], coin=0)
    r = run(p.serialize(), network="bitcoin")
    check("mainnet: bc1 address", r["outs"][0][0] == addr(EXT, "main") and r.get("signed") == "1", r)
    verify_signed(p, r["psbt"], "mainnet")
    r = run(p.serialize(), network="signet", sign=False)
    check("mainnet PSBT on signet: refused", r.get("error") == "input 0 is not from this wallet", r)

    # 8. passphrase: a different wallet
    r = run(build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)]).serialize(), passphrase="x", sign=False)
    check("other passphrase: refused", r.get("error") == "input 0 is not from this wallet", r)

    # 9. warnings: high fee, fee over 10%, far change
    p = build([("wpkh", 0, 0, 0, 100000)], [(EXT, 50000), (("wpkh", 0, 1, 20000), 20000)])
    r = run(p.serialize(), sign=False)
    check("warnings", r["warnings"] == ["Change goes to address #20000: your wallet may not show it",
                                        f"High fee: {30000 / (10.5 + 68 + 62):.0f} sat/vB",
                                        "Fee is over 10% of the amount sent"], r["warnings"])

    # 10. refusals, with the Cardputer's words
    def refused(name, p, want, **kw):
        r = run(p.serialize() if hasattr(p, "serialize") else p, sign=False, **kw)
        check(f"refused: {name}", r.get("error") == want, r.get("error"))

    refused("segwit without previous tx", build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)], nwu=False),
            "input 0 is missing its previous transaction, needed to check the fee")
    refused("no coin", build([("tr", 0, 0, 0, 30000)], [(EXT, 29000)], nwu=False, wu=False),
            "input 0 is missing the coin it spends")
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)])
    p.inputs[0].witness_utxo = TransactionOutput(3000000, p.inputs[0].witness_utxo.script_pubkey)
    refused("lying amount", p, "input 0: the coin's amount doesn't match its transaction")
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)])
    p.inputs[0].non_witness_utxo = fake_tx([(EXT, 30000)], seed=b"other")
    refused("wrong previous tx", p, "input 0: its previous transaction doesn't match")
    refused("fee negative", build([("wpkh", 0, 0, 0, 30000)], [(EXT, 31000)]), "fee is zero or negative")
    refused("absurd fee", build([("wpkh", 0, 0, 0, 3000000)], [(EXT, 1000)]),
            f"fee rate {2999000 / (10.5 + 68 + 31):.0f} sat/vB is absurd; refusing")
    refused("foreign coin", build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)], root=root_of(OTHER),
                                  deriv_root=root_of(OTHER)), "input 0 is not from this wallet")
    refused("two accounts", build([("wpkh", 0, 0, 0, 30000), ("wpkh", 1, 0, 0, 30000)], [(EXT, 59000)]),
            "inputs come from different wallets")
    refused("segwit and taproot", build([("wpkh", 0, 0, 0, 30000), ("tr", 0, 0, 0, 30000)], [(EXT, 59000)]),
            "inputs come from different wallets")
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)])
    p.inputs[0].sighash_type = 3
    refused("SIGHASH_SINGLE", p, "input 0 asks for an unusual signature type; refusing")
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)])
    p.inputs[0].witness_script = Script(b"\x51")
    refused("extra script", p, "input 0 has scripts this wallet didn't make")
    p = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)])
    k, path = key(root_of(WORDS), "wpkh", 0, 0, 0)
    p.inputs[0].bip32_derivations = {k.get_public_key(): DerivationPath(root_of(WORDS).my_fingerprint,
                                                                         path[:4] + [1])}
    refused("key path that doesn't give the script", p, "input 0 is not from this wallet")
    refused("not a PSBT", b"hello there", "not a PSBT")
    refused("cut short", build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)]).serialize()[:-5],
            "unreadable PSBT: input 0")
    raw = build([("wpkh", 0, 0, 0, 30000)], [(EXT, 29000)]).serialize()
    v2 = raw[:5] + bytes([1, 0xfb, 4, 2, 0, 0, 0]) + raw[5:]
    refused("PSBT v2", v2, "PSBT version 2 isn't supported yet")

    # 11. legacy and P2SH payees show their addresses
    pk = ec.PrivateKey(hashlib.sha256(b"legacy").digest()).get_public_key()
    p = build([("wpkh", 0, 0, 0, 90000)], [(p2pkh(pk), 30000), (p2sh(p2wpkh(pk)), 30000),
                                           (Script(b"\x6a\x04test"), 0)])
    r = run(p.serialize(), sign=False)
    check("legacy addresses", [o[0] for o in r["outs"]] == [addr(p2pkh(pk)), addr(p2sh(p2wpkh(pk))),
                                                         "(non-standard)"], r["outs"])

    print(f"\n{count - fails}/{count} passed")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
