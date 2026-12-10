#!/usr/bin/env python3
"""The Switch vault (src/vault.c, through build/vaultcli) against the
Cardputer's own core/vault.py: files made by either must open in the other,
with every PIN kind (duress, wipe, game), passphrases, try counting and wiping.

Run with the Cardputer's Python environment (argon2-cffi, cryptography):
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_vault.py
Argon2 is made cheap for the test (1 pass, 1 MiB) on both sides.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CP = Path(os.environ.get("CARDPUTER", ROOT.parent / "cardputer"))
os.environ["CZ_ARGON_T"] = "1"
os.environ["CZ_ARGON_M_KIB"] = "1024"
os.environ["IC_ARGON_T"] = "1"
os.environ["IC_ARGON_M_KIB"] = "1024"
sys.path.insert(0, str(CP))
from core import vault as pv  # noqa: E402

CLI = str(ROOT / "build" / "vaultcli")
WORDS = "abandon " * 11 + "about"
DECOY = "legal winner thank year wave sausage worth useful legal winner thank yellow"
passed = failed = 0


def check(name, ok, info=""):
    global passed, failed
    if ok:
        passed += 1
        print(f"  ok   {name}")
    else:
        failed += 1
        print(f"  FAIL {name} {info}")


def c(d, *args):
    out = subprocess.run([CLI, d, *args], capture_output=True, text=True).stdout
    return dict(line.split("=", 1) for line in out.splitlines() if "=" in line)


def py_open(d, pin, login=False):
    try:
        u = pv.Vault(d).unlock(pin, login=login)
        return ("OK", u)
    except pv.WrongPin as e:
        return ("WRONG", e.tries_left)
    except pv.WipePinUsed:
        return ("WIPE_PIN", None)
    except pv.GamePinUsed as e:
        return ("GAME_WIPED" if e.wiped else "GAME", None)
    except pv.Wiped:
        return ("WIPED", None)


def fresh():
    return tempfile.mkdtemp(prefix="icvault-")


def main():
    print("C makes, Python opens")
    d = fresh()
    check("create", c(d, "create", "1234", "signet", WORDS, "")["result"] == "OK")
    r, u = py_open(d, "1234")
    check("the Cardputer opens a Switch vault", r == "OK" and u.mnemonic == WORDS and u.passphrase == "", (r,))
    check("header readable", pv.Vault(d).info()["network"] == "signet")
    r, left = py_open(d, "0000")
    check("wrong PIN counted the same", r == "WRONG" and left == 9, (r, left))

    d = fresh()
    pp = 'p"ss \\ word!'
    c(d, "create", "pin-with spaces", "bitcoin", WORDS, pp)
    r, u = py_open(d, "pin-with spaces")
    check("passphrase with quotes and backslash", r == "OK" and u.passphrase == pp, (r,))
    d = fresh()
    c(d, "create", "1234", "testnet", WORDS, "-")
    r, u = py_open(d, "1234")
    check("passphrase not stored (asked every unlock)", r == "OK" and u.passphrase is None)
    check("pp_stored false", pv.Vault(d).info()["passphrase_stored"] is False)

    print("Python makes, C opens")
    d = fresh()
    pv.Vault(d).create("4321", WORDS, "signet", passphrase="hunter2")
    o = c(d, "unlock", "4321")
    check("the Switch opens a Cardputer vault", o.get("result") == "OK" and o.get("m") == WORDS and o.get("pp") == "hunter2", o)
    o = c(d, "unlock", "1111")
    check("wrong PIN", o.get("result") == "WRONG" and o.get("tries_left") == "9", o)
    check("and the Cardputer sees the same count", pv.Vault(d).info()["tries_left"] == 9)
    c(d, "unlock", "4321")
    check("a right PIN resets the count", pv.Vault(d).info()["tries_left"] == 10)

    print("duress")
    d = fresh()
    pv.Vault(d).create("1234", WORDS, "signet", passphrase="")
    pv.Vault(d).set_duress("1234", "5555", DECOY)
    o = c(d, "unlock", "5555")
    check("Cardputer duress PIN opens the decoy on the Switch", o.get("m") == DECOY and o.get("decoy") == "1", o)
    o = c(d, "unlock", "1234")
    check("the real PIN still opens the real seed", o.get("m") == WORDS and o.get("duress") == "1", o)
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    check("set duress (erase real)", c(d, "duress", "1234", "5555", DECOY, "erase")["result"] == "OK")
    r, u = py_open(d, "5555")
    check("the Cardputer opens the Switch's decoy", r == "OK" and u.decoy and u.mnemonic == DECOY)
    r, _ = py_open(d, "1234")
    check("...which erased the real seed", r == "WRONG", r)
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    c(d, "duress", "1234", "5555", DECOY)
    c(d, "unlock", "5555")
    o = c(d, "unlock", "1234")
    check("duress without erase keeps the real seed", o.get("m") == WORDS, o)
    check("clear duress", c(d, "clearduress", "1234")["result"] == "OK")
    check("the duress PIN no longer opens anything", c(d, "unlock", "5555")["result"] == "WRONG")
    check("duress PIN can't be your PIN", c(d, "duress", "1234", "1234", DECOY)["result"] == "BAD_PIN")

    print("wipe PIN")
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    check("set", c(d, "wipepin", "1234", "0000")["result"] == "OK")
    r, _ = py_open(d, "0000")
    check("the Cardputer honours the Switch's wipe PIN", r == "WIPE_PIN" and not pv.Vault(d).exists(), r)
    d = fresh()
    pv.Vault(d).create("1234", WORDS, "signet", passphrase="")
    pv.Vault(d).set_wipe_pin("1234", "0000")
    check("and the Switch honours the Cardputer's", c(d, "unlock", "0000")["result"] == "WIPE_PIN")
    check("gone", not pv.Vault(d).exists())
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    c(d, "wipepin", "1234", "0000")
    check("cleared", c(d, "clearwipepin", "1234")["result"] == "OK" and c(d, "unlock", "0000")["result"] == "WRONG")

    print("game PIN")
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    check("set", c(d, "gamepin", "1234", "7777", "game")["result"] == "OK")
    r, _ = py_open(d, "7777", login=True)
    check("the Cardputer opens the game", r == "GAME", r)
    check("not counted as a wrong try", pv.Vault(d).info()["tries_left"] == 10)
    check("at other prompts it's just wrong", c(d, "unlock", "7777")["result"] == "WRONG")
    d = fresh()
    pv.Vault(d).create("1234", WORDS, "signet", passphrase="")
    pv.Vault(d).set_game_pin("1234", "7777", "game+wipe")
    check("Cardputer game+wipe on the Switch", c(d, "unlock", "7777", "login")["result"] == "GAME_WIPED")
    check("erased", not pv.Vault(d).exists())
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    c(d, "wipepin", "1234", "0000")
    check("a PIN can't be both wipe and game", c(d, "gamepin", "1234", "0000", "game")["result"] == "IN_USE")
    c(d, "gamepin", "1234", "7777", "game")
    o = c(d, "unlock", "1234")
    check("flags kept through other changes", o.get("wipe") == "1" and o.get("game") == "game", o)

    print("change PIN, tries")
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    check("change", c(d, "changepin", "1234", "98765")["result"] == "OK")
    r, u = py_open(d, "98765")
    check("the Cardputer opens with the new PIN", r == "OK" and u.mnemonic == WORDS)
    check("not the old one", c(d, "unlock", "1234")["result"] == "WRONG")
    d = fresh()
    c(d, "create", "1234", "signet", WORDS, "")
    for i in range(9):
        c(d, "unlock", "0000")
    o = c(d, "unlock", "0000")
    check("ten wrong PINs erase the vault", o["result"] == "WIPED" and not os.path.exists(d + "/seed.vault"), o)
    check("too short", c(fresh(), "create", "123", "signet", WORDS, "")["result"] == "BAD_PIN")

    print(f"{passed}/{passed + failed} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
