#!/usr/bin/env python3
"""Online mode on the PC simulator against a fake Electrum server
(tests/fake_electrum.py), which checks every signature broadcast to it.

Covers: going online (MODE), syncing (balance, pending, history, coins,
block times), the online cap (receive only at first, set after the PIN,
refused above it), NEW PAYMENT (address checks, SATS/BTC/MAX, fee choices,
change, the signer's CONFIRM SEND, SENT!), RBF (BUMP FEE, CANCEL TX),
Vault mode's outbox (signed, saved, sent at the next sync), merging coins,
Taproot accounts, the server setting, TLS (self-signed at home, a checked
certificate otherwise) and what a dead server looks like.

    CARDPUTER=/path/to/Insert-Coin python3 tests/test_online.py
"""
import json
import os
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
os.environ["IC_SIM_NET"] = "1"
import test_switch as T  # noqa: E402
import fake_electrum as F  # noqa: E402
from embit import bip32, bip39, script, ec  # noqa: E402
from embit.networks import NETWORKS  # noqa: E402

check = T.check
ROOT = bip32.HDKey.from_seed(bip39.mnemonic_to_seed(" ".join(T.ABANDON)))
SIG = NETWORKS["signet"]
PAYEE = script.p2wpkh(ec.PrivateKey(b"\x07" * 32).get_public_key())
PAYEE_ADDR = PAYEE.address(SIG)


def spk(b, i, kind="wpkh", acct=0):
    k = ROOT.derive(f"m/{86 if kind == 'tr' else 84}h/1h/{acct}h/{b}/{i}")
    return (script.p2tr(k) if kind == "tr" else script.p2wpkh(k)).data


def wallet(chain, online=True, server=None):
    data = tempfile.mkdtemp(prefix="icsim-")
    T.pv.Vault(data).create("1111", " ".join(T.ABANDON), "signet", passphrase="")
    srv = None
    if server is None:
        srv, port, _ = F.serve(chain)
        server = f"tcp://127.0.0.1:{port}"
    json.dump({"network": "signet", "auto_lock_s": 0, "online": online, "server": server},
              open(os.path.join(data, "settings.json"), "w"))
    s = T.session(data)
    s.press("A")
    s.press("A")
    T.enter_pin(s, "1111")
    s.srv = srv
    return s


def home(s):
    """back to the home screen from anywhere (B empties a text field, then leaves it)"""
    for _ in range(80):
        if s.has("RECEIVE") and s.has("HISTORY") and s.has("SETUP"):
            break
        s.press("B" if s.has("SPACE") else "PLUS", 1)
    s.cmd("frames 2")
    return s.screen


def joined(s):
    return " ".join(s.texts())


def set_cap(s, sats):
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "LIMITS")
    T.menu(s, "ONLINE CAP")
    T.enter_pin(s, "1111")
    T.type_text(s, str(sats))
    s.press("PLUS")
    ok = s.has("ONLINE CAP") and ("a day while online" in joined(s) or "only receive" in joined(s))
    s.press("A")
    home(s)
    return ok


def pay(s, addr, amount, unit_presses=0, fee="NORMAL"):
    T.menu(s, "SEND")
    T.menu(s, "NEW PAYMENT")
    T.type_text(s, addr)
    s.press("PLUS")
    if s.has("SEND TO"):
        return s.texts()
    for _ in range(unit_presses):
        s.press("ZR", 1)
    if amount:
        T.type_text(s, amount)
    s.press("PLUS")
    if not s.has("FEE"):
        return s.texts()
    s.cmd("frames 6")
    T.menu(s, fee)
    return s.texts()


def test_sync_and_reads():
    print("sync: balance, pending, history, coins")
    chain = F.Chain()
    chain.fund(spk(0, 0), 50000, 199990)
    chain.fund(spk(0, 1), 30000, 199995)
    chain.fund(spk(0, 2), 7000, 0)
    s = wallet(chain)
    check("balance after unlocking (synced)", s.has("0.00087000") and s.has("87,000 sats"), s.texts())
    check("pending shown", s.has("+7,000 PENDING"), s.texts())
    check("net line", s.has("SYNCED JUST NOW  BLOCK 200,000"), s.texts())
    check("status bar ONLINE", s.has("ONLINE"))
    T.menu(s, "RECEIVE")
    want = script.Script(spk(0, 3)).address(SIG)
    check("RECEIVE moved past the used addresses", T.addr_on_screen(s) == want, (T.addr_on_screen(s), want))
    home(s)
    T.menu(s, "HISTORY")
    rows = [t for x, y, t in s.screen if t.startswith("+")]
    check("history: pending first, then newest", rows == ["+7,000", "+30,000", "+50,000"], rows)
    check("pending marked", s.has("PENDING"))
    T.menu(s, "+50,000")
    check("transaction detail", s.has("TRANSACTION") and s.has("11 CONF") and s.has("(shown in UTC)"), s.texts())
    check("no BUMP FEE on a payment received", not s.has("BUMP FEE"))
    home(s)
    T.menu(s, "COINS")
    rows = [t for x, y, t in s.screen if t.strip().replace(",", "").isdigit()]
    check("coins, biggest first", [r.strip() for r in rows] == ["50,000", "30,000", "7,000"], s.texts())
    check("pending coin marked", s.has("PENDING tb1qgk.." ) or any("PENDING" in t for t in s.texts()), s.texts())
    home(s)
    s.close()


def test_cap_and_payment():
    print("online cap, NEW PAYMENT, SENT!")
    chain = F.Chain()
    chain.fund(spk(0, 0), 50000, 199990)
    chain.fund(spk(0, 1), 30000, 199995)
    s = wallet(chain)
    t = pay(s, "tb1qwrong", "")
    check("a typo in the address", "Typo? The address checksum is wrong" in t, t)
    home(s)
    main_addr = script.p2wpkh(ec.PrivateKey(b"\x07" * 32).get_public_key()).address(NETWORKS["main"])
    t = pay(s, main_addr, "")
    check("a mainnet address on signet", "Mainnet address; wallet is on signet" in t, t)
    home(s)
    t = pay(s, PAYEE_ADDR, "90000")
    check("more than you have", "More than you have" in t, t)
    home(s)
    t = pay(s, PAYEE_ADDR, "20000")
    check("the signer's CONFIRM SEND", s.has("CONFIRM SEND") and s.has("0.00020000 BTC") and s.has("SIGNER"), t)
    check("cap 0: receive only, YES greyed", s.has("--") and any("OVER ONLINE CAP" in x for x in s.texts()), t)
    s.press("DOWN")
    s.press("A")
    check("can't sign over the cap", s.has("CONFIRM SEND"), s.texts())
    home(s)
    check("set the cap (PIN first)", set_cap(s, 60000))
    t = pay(s, PAYEE_ADDR, "20000")
    fee_line = [x for x in s.texts() if "sat/vB" in x]
    # NORMAL = 5 sat/vB from the server, on the Cardputer's size estimate
    # (outputs at 43 vB); the signer shows the real rate
    check("fee NORMAL: 5 sat/vB x the estimated size", fee_line == ["5.9 sat/vB 823"], fee_line)
    s.press("DOWN")
    s.press("A")
    check("SENT!", s.has("SENT!") and s.has("QUEST DONE"), s.texts())
    tx = chain.broadcasts[-1]
    outs = {o.script_pubkey.data: o.value for o in tx.vout}
    check("the server got it, signatures valid", outs.get(PAYEE.data) == 20000, outs)
    change = [v for k, v in outs.items() if k == spk(1, 0)]
    fee = 50000 - sum(outs.values())
    check("change to the first change address, fee 823", change == [50000 - 20000 - 823] and fee == 823, (change, fee))
    check("RBF signalled, anti fee-sniping locktime", all(i.sequence == 0xFFFFFFFD for i in tx.vin) and tx.locktime == 200000)
    s.press("A")
    check("home: balance less payment and fee", s.has(f"{80000 - 20000 - fee:,} sats"), s.texts())
    T.menu(s, "HISTORY")
    check("payment pending in history", s.has(f"-{20000 + fee:,}"), s.texts())
    T.menu(s, f"-{20000 + fee:,}")
    check("BUMP FEE offered", s.has("BUMP FEE") and s.has("CANCEL TX"), s.texts())
    T.menu(s, "BUMP FEE")
    check("bump choices", s.has("MINIMUM") and s.has("FAST"), s.texts())
    T.menu(s, "FAST")
    check("REPLACE TX on the signer", s.has("REPLACE TX"), s.texts())
    s.press("DOWN")
    s.press("A")
    check("replacement sent", s.has("SENT!"), s.texts())
    tx2 = chain.broadcasts[-1]
    fee2 = 50000 - sum(o.value for o in tx2.vout)
    check("same payment, higher fee, the old one gone", any(o.script_pubkey.data == PAYEE.data and o.value == 20000
                                                            for o in tx2.vout) and fee2 > fee
          and tx.txid().hex() not in chain.txs, (fee, fee2))
    s.press("A")
    T.menu(s, "HISTORY")
    rows = [t for x, y, t in s.screen if t.startswith("-")]
    check("history shows only the replacement", rows == [f"-{20000 + fee2:,}"], rows)
    home(s)
    # the cap counted the replacement once
    t = pay(s, PAYEE_ADDR, "39000")
    check("over what's left of the cap", s.has("--"), t)
    home(s)
    s.close()


def test_max_btc_and_fee_from_amount():
    print("MAX, BTC units, fee from the amount")
    chain = F.Chain()
    chain.fund(spk(0, 0), 50000, 199990)
    s = wallet(chain)
    set_cap(s, 100000)
    pay(s, PAYEE_ADDR, "", unit_presses=2, fee="SLOW")
    check("MAX: everything minus the fee", s.has("CONFIRM SEND") and s.has("TOTAL") and s.has("0.00050000 BTC"), s.texts())
    home(s)
    pay(s, PAYEE_ADDR, "0.0003", unit_presses=1)
    check("BTC: 0.0003 = 30,000 sats", s.has("0.00030000 BTC"), s.texts())
    home(s)
    pay(s, PAYEE_ADDR, "50000")
    check("fee from amount offered", s.has("FEE FROM AMOUNT?"), s.texts())
    T.menu(s, "YES")
    check("then the signer: all 50,000 sats leave", s.has("0.00050000 BTC"), s.texts())
    home(s)
    s.close()


def test_vault_outbox_and_mode():
    print("Vault mode: outbox; MODE screen")
    chain = F.Chain()
    chain.fund(spk(0, 0), 50000, 199990)
    s = wallet(chain)
    T.menu(s, "MODE")
    check("CHOOSE MODE", s.has("CHOOSE MODE") and s.has("Hot wallet"), s.texts())
    s.press("LEFT")
    s.press("A")
    check("VAULT MODE message", s.has("VAULT MODE") and s.has(getattr(T, "RADIO_HINT", "Airplane Mode")), s.texts())
    s.press("A")
    check("status bar VAULT, net line", s.has("VAULT") and s.has("VAULT MODE - WI-FI IS ON"), s.texts())
    pay(s, PAYEE_ADDR, "10000")
    check("cap applies: the console is online", s.has("--"), s.texts())
    home(s)
    os.environ["IC_SIM_NET"] = "0"            # Airplane Mode
    s.close()
    s = T.session(s.data)
    s.press("A")
    s.press("A")
    T.enter_pin(s, "1111")
    check("no network: VAULT MODE - NO NETWORK", s.has("VAULT MODE - NO NETWORK"), s.texts())
    check("balance from the cache", s.has("50,000 sats"), s.texts())
    pay(s, PAYEE_ADDR, "10000")
    check("no cap offline", s.has("YES"), s.texts())
    s.press("DOWN")
    s.press("A")
    check("SAVED TO OUTBOX with the tx QR", s.has("SAVED TO OUTBOX") and "Sends itself when you go Online." in joined(s), s.texts())
    q = T.qr_text(s)
    check("the QR is the signed tx (BBQr T)", q.startswith("B$2T0100"), q[:12])
    s.press("A")
    check("home: 1 SIGNED TX WAITING", s.has("1 SIGNED TX WAITING TO BROADCAST"), s.texts())
    os.environ["IC_SIM_NET"] = "1"
    s.close()
    s = T.session(s.data)
    s.press("A")
    s.press("A")
    T.enter_pin(s, "1111")
    T.menu(s, "MODE")
    s.press("RIGHT")
    s.press("A")
    check("GO ONLINE? with the cap", s.has("GO ONLINE?") and "Cap is 0: receive only. Set it in SETUP." in joined(s), s.texts())
    T.menu(s, "YES")
    check("online: synced, outbox sent", s.has("SYNCED JUST NOW") and not s.has("WAITING TO BROADCAST")
          and len(chain.broadcasts) == 1, (s.texts(), len(chain.broadcasts)))
    s.close()


def test_merge_and_taproot():
    print("merge coins; Taproot account")
    chain = F.Chain()
    chain.fund(spk(0, 0), 20000, 199990)
    chain.fund(spk(0, 1), 20000, 199991)
    chain.fund(spk(0, 2), 20000, 199992)
    chain.fund(spk(0, 0, "tr", 0), 40000, 199993)
    s = wallet(chain)
    set_cap(s, 100000)
    T.menu(s, "COINS")
    s.press("Y")
    check("merge all: fee menu, cheapest first", s.has("MERGE FEE") and s.has("Merge 3 coins (60,000 sats)."), s.texts())
    T.menu(s, "SLOW")
    check("MERGE COINS?", s.has("MERGE COINS?") and s.has("3 coins, 60,000 sats,"), s.texts())
    T.menu(s, "YES")
    check("the signer: MOVE TO SELF", s.has("MOVE TO SELF"), s.texts())
    s.press("DOWN")
    s.press("A")
    tx = chain.broadcasts[-1]
    check("merged into one coin at a change address", s.has("SENT!") and len(tx.vin) == 3 and len(tx.vout) == 1
          and tx.vout[0].script_pubkey.data == spk(1, 0), s.texts())
    s.press("A")
    T.menu(s, "HISTORY")
    T.menu(s, [t for x, y, t in s.screen if t.startswith("-")][0])
    check("labelled Consolidation", s.has('"Consolidation"'), s.texts())
    home(s)
    s.press("X")
    T.menu(s, "NEW ACCOUNT")
    T.menu(s, "SPENDING")
    home(s)
    s.press("MINUS")
    check("Taproot account synced", s.has("40,000 sats"), s.texts())
    set_cap(s, 100000)
    pay(s, PAYEE_ADDR, "15000")
    check("TAPROOT #0 on the signer", s.has("TAPROOT #0"), s.texts())
    s.press("DOWN")
    s.press("A")
    tx = chain.broadcasts[-1]
    check("Taproot payment: Schnorr signature valid, change to tr change",
          s.has("SENT!") and any(o.script_pubkey.data == spk(1, 0, "tr", 0) for o in tx.vout), s.texts())
    s.close()


def test_server_and_tls():
    print("server setting, TLS, a dead server")
    chain = F.Chain()
    chain.fund(spk(0, 0), 12345, 199990)
    srv, port, certs = F.serve(chain, tls=True)
    s = wallet(chain, server=f"ssl://localhost:{port}")
    check("TLS to a home server (self-signed: not checked)", s.has("12,345 sats") and s.has("SYNCED"), s.texts())
    s.close()
    os.environ["IC_TLS_VERIFY"] = "1"
    s = wallet(chain, server=f"ssl://localhost:{port}")
    check("checked: an unknown CA is refused", s.has("NET ERROR: LOCALHOST'S CERTIFICATE ISN'"), s.texts())
    s.close()
    os.environ["IC_CA_FILE"] = certs["ca"]
    s = wallet(chain, server=f"ssl://localhost:{port}")
    check("checked: a trusted CA and the right name", s.has("12,345 sats") and s.has("SYNCED"), s.texts())
    s.close()
    del os.environ["IC_TLS_VERIFY"]
    del os.environ["IC_CA_FILE"]
    s = wallet(chain, server="tcp://127.0.0.1:1")
    check("a dead server: NET ERROR on the home screen", s.has("NET ERROR: CAN'T REACH 127.0.0.1"), s.texts())
    s.press("MINUS")
    check("- SYNC says why", s.has("NET ERROR") and s.has("Can't reach 127.0.0.1"), s.texts())
    s.press("A")
    T.menu(s, "SETUP")
    T.menu(s, "NETWORK")
    check("NETWORK: SERVER YOURS", s.has("SERVER") and s.has("YOURS") and s.has("tcp://127.0.0.1:1"), s.texts())
    T.menu(s, "SERVER")
    for _ in range(len("tcp://127.0.0.1:1")):
        s.press("B", 1)
    T.type_text(s, f"127.0.0.1:{s_port(chain)}:t")
    s.press("PLUS")
    check("server saved in Electrum's style", s.has("NETWORK") and s.has(f"tcp://127.0.0.1:{_ports[-1]}"), s.texts())
    T.menu(s, "SYNC NOW")
    s.press("PLUS")
    check("synced from the new server", s.has("12,345 sats") and s.has("SYNCED"), s.texts())
    s.close()


def test_local_names():
    print(".local names (multicast DNS, as umbrel.local)")
    chain = F.Chain()
    chain.fund(spk(0, 0), 4242, 199990)
    srv, port, _ = F.serve(chain)
    mport, asked = F.mdns_responder({"umbrel.local": "127.0.0.1"})
    os.environ["IC_MDNS_ADDR"] = f"127.0.0.1:{mport}"
    try:
        s = wallet(chain, server=f"tcp://umbrel.local:{port}")
        check("umbrel.local found on the network: synced", s.has("4,242 sats") and s.has("SYNCED")
              and "umbrel.local" in asked, (s.texts(), asked))
        s.close()
        s = wallet(chain, server=f"tcp://UMBREL.local:{port}")
        check("the name in capitals too", s.has("4,242 sats"), s.texts())
        s.close()
        s = wallet(chain, server=f"tcp://start9.local:{port}")
        check("nobody answers: says so", s.has("NET ERROR: CAN'T FIND START9.LOCAL: N"), s.texts())
        s.press("MINUS")
        check("- SYNC: try its IP address", "try its IP address" in joined(s), s.texts())
        s.close()
        s = wallet(chain, server="tcp://umbrel.local:1")
        s.press("MINUS")
        check("found, wrong port: says which", "found umbrel.local at 127.0.0.1, but port 1" in joined(s).replace("Found", "found"), s.texts())
        s.close()
    finally:
        del os.environ["IC_MDNS_ADDR"]


_ports = []


def s_port(chain):
    srv, port, _ = F.serve(chain)
    _ports.append(port)
    return port


if __name__ == "__main__":
    for t in (test_sync_and_reads, test_cap_and_payment, test_max_btc_and_fee_from_amount,
              test_vault_outbox_and_mode, test_merge_and_taproot, test_server_and_tls, test_local_names):
        try:
            t()
        except AssertionError as e:
            T.failed += 1
            print(f"  FAIL {t.__name__}: {e}")
    print(f"{T.passed}/{T.passed + T.failed} passed")
    sys.exit(1 if T.failed else 0)
