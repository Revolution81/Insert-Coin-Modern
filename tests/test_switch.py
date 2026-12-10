#!/usr/bin/env python3
"""Play-through test for the Switch edition on the PC simulator.

Checked against the Cardputer Zero app's own code wherever possible:
  - pixels: the canvas equals the Cardputer's drawing of the same screen
    (tests/cp_reference.py), for either half of the blink;
  - seeds: words from dice, coins and cards equal core/seed.py's
    new_mnemonic given the same "hardware" random bytes; DICE ONLY equals
    dice_only_mnemonic;
  - the vault: what the app writes opens with core/vault.py, and a vault
    the Cardputer made opens in the app;
  - fingerprints: embit's, from the words.
Plus the keyboard by touch and controller, lock/unlock, wrong PINs and the
10-tries wipe, the wipe and duress PINs, changing the PIN, showing the
words, wiping the device, passphrases asked at every unlock.

Run with the Cardputer's Python environment (Pillow, embit, argon2-cffi):
    make sim
    python3 tests/cp_reference.py /path/to/Insert-Coin build/ref
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_switch.py
"""
import os
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from harness import Sim, ROOT  # noqa: E402

CP = Path(os.environ.get("CARDPUTER", ROOT.parent / "cardputer"))
os.environ["CZ_ARGON_T"] = "1"
os.environ["CZ_ARGON_M_KIB"] = "1024"
sys.path.insert(0, str(CP))
from core import seed as seedlib  # noqa: E402
from core import vault as pv  # noqa: E402
from embit import bip32, bip39  # noqa: E402

REF = ROOT / "build" / "ref"
KBD_HIDES = True                             # the 3DS: always up, on the bottom screen
RNG_LINE = "Mixed in: SWITCH RNG"          # test_3ds.py: the 3DS adds its camera
ABANDON = ["abandon"] * 11 + ["about"]
passed = failed = 0


def check(name, ok, info=""):
    global passed, failed
    if ok:
        passed += 1
        print(f"  ok   {name}")
    else:
        failed += 1
        print(f"  FAIL {name} {info}")


def fingerprint(words, pp=""):
    return bip32.HDKey.from_seed(bip39.mnemonic_to_seed(" ".join(words), pp)).my_fingerprint.hex()


def session(data=None):
    """a simulator with its own data folder and a cheap Argon2"""
    data = data or tempfile.mkdtemp(prefix="icsim-")
    os.environ.update(IC_DATA=data, IC_ARGON_T="1", IC_ARGON_M_KIB="1024", IC_SIM_RNG_LOG="1")
    s = Sim()
    s.data = data
    s.cmd("frames 2")
    return s


# ---------------------------------------------------------------- screen helpers

def canvas(s):
    with tempfile.NamedTemporaryFile(suffix=".ppm", delete=False) as f:
        path = f.name
    s.cmd(f"canvas {path}")
    im = Image.open(path).convert("RGB")
    Path(path).unlink()
    return im


def same_as(s, *refs, mask=()):
    """mask: boxes (x0, y0, x1, y1) left out, where the Switch says other key names"""
    im = canvas(s)
    best = None
    for r in refs:
        ref = Image.open(REF / r).convert("RGB")
        for box in mask:
            im.paste((0, 0, 0), box)
            ref.paste((0, 0, 0), box)
        box = ImageChops.difference(im, ref).getbbox()
        if box is None:
            return True, r
        best = best or (r, box)
    return False, f"differs from {best[0]} in {best[1]}"


def tap_canvas(s, x, y, frames=2):
    return s.tap(x * 4 + 2, 20 + y * 4 + 2, frames)


def tap_text(s, text, miny=0, maxy=999):
    for x, y, t in s.screen:
        if t == text and miny <= y <= maxy:
            return tap_canvas(s, x + 3, y + 3)
    raise AssertionError(f"no '{text}' on screen: {s.texts()}")


def menu(s, label):
    """open a menu row: a tap selects it, a tap on the selected row opens it
    (a row below the visible ones: scroll down to it first)"""
    for _ in range(12):
        if any(r[2] == label for r in s.screen):
            break
        s.press("DOWN")
    before = [r for r in s.screen if r[2] == label]
    tap_text(s, label)
    if before and before[0] in s.screen:          # still there, same place: it was only selected
        tap_text(s, label)
    return s.screen


def keys(s):
    return [t for x, y, t in s.screen if y >= 84]


def type_text(s, text):
    """type on the on-screen keyboard, by touch"""
    s.cmd("frames 6")                              # let it finish sliding up
    for ch in text:
        if ch == " ":
            s.press("Y", 1)
            continue
        for page in (None, "ABC", "#+="):
            if page:
                tap_text(s, page, 84)
            if ch in keys(s):
                tap_text(s, ch, 84)
                break
            if page:
                tap_text(s, "abc", 84)
        while "ABC" not in keys(s) or "#+=" not in keys(s):
            tap_text(s, "abc", 84)


def enter_pin(s, pin):
    s.cmd("frames 6")                              # the keyboard slides up
    type_text(s, pin)
    s.press("PLUS")


def read_words(s):
    """the WRITE DOWN pages: returns the words, leaves the screen"""
    words = {}
    for _ in range(8):
        texts = s.screen
        page = [t for t in s.texts() if t.startswith(("WRITE DOWN", "YOUR WORDS"))]
        if not page:
            break
        for i, (x, y, t) in enumerate(texts[:-1]):
            if t.strip().isdigit() and texts[i + 1][2].isalpha():
                words[int(t)] = texts[i + 1][2].lower()
        s.press("A")
    return [words[k] for k in sorted(words)]


def type_words(s, words):
    s.cmd("frames 6")
    for w in words:
        type_text(s, w)
        s.press("Y", 1)


def quiz(s, words):
    positions = []
    for _ in range(3):
        head = [t for t in s.texts() if t.startswith("WORD #")][0]
        p = int(head[6:])
        positions.append(p)
        type_text(s, words[p - 1])
        s.press("Y", 1)
    return positions


def finish_setup(s, pin="1234", passphrase=None, ask=False):
    """PASSPHRASE? -> SET PIN twice -> READY! -> home"""
    check("passphrase question", s.has("NO PASSPHRASE"))
    if passphrase is None:
        menu(s, "NO PASSPHRASE")
    else:
        menu(s, "ADD PASSPHRASE")
        s.cmd("frames 6")
        type_text(s, passphrase)
        s.press("PLUS")
        type_text(s, passphrase)
        s.press("PLUS")
        check("keep passphrase?", s.has("ASK EVERY UNLOCK"))
        menu(s, "ASK EVERY UNLOCK" if ask else "STORE ENCRYPTED")
    check("set PIN", s.has("NEW PIN"))
    enter_pin(s, pin)
    check("repeat PIN", s.has("REPEAT PIN"))
    enter_pin(s, pin)
    s.cmd("frames 2")
    check("READY!", s.has("LEVEL UP") and s.has("Your wallet is set up."), s.texts())
    fp = [t for t in s.texts() if t.startswith("Fingerprint ")]
    s.press("A")
    check("home screen", s.has("SETUP") and s.has("VAULT MODE - NO NETWORK"))
    return fp[0].split()[1] if fp else ""


def to_welcome(s):
    s.press("A")
    check("welcome", s.has("CREATE NEW WALLET"))


def vault_words(data, pin):
    return pv.Vault(data).unlock(pin).mnemonic.split()


# ---------------------------------------------------------------- tests

def test_pixels():
    print("the Cardputer's pixels")
    s = session()
    ok, info = same_as(s, *[f"title_f{f}_s{k}.png" for f in (0, 1) for k in range(16)])
    check("title screen", ok, info)
    for n in (5, 9, 30):
        s.cmd(f"frames {n}")
        check(f"title, coin turning (+{n} frames)",
              *same_as(s, *[f"title_f{f}_s{k}.png" for f in (0, 1) for k in range(16)]))
    s.press("A")
    check("welcome screen", *same_as(s, "welcome_sel0_f0.png", "welcome_sel0_f1.png"))
    s.press("DOWN")
    check("welcome, 2nd row", *same_as(s, "welcome_sel1_f0.png", "welcome_sel1_f1.png"))
    s.press("DOWN")
    check("welcome, 3rd row", *same_as(s, "welcome_sel2_f0.png", "welcome_sel2_f1.png"))
    s.close()


def test_menus_and_keyboard():
    print("menus and the keyboard")
    s = session()
    to_welcome(s)
    s.press("UP")
    check("UP wraps to NETWORK", s.has("< SIGNET >"))
    s.press("RIGHT")
    check("RIGHT changes the network in place", s.has("< BITCOIN >"))
    s.press("RIGHT")
    s.press("RIGHT")
    s.press("B")
    check("B can't leave the welcome screen", s.has("WELCOME"))
    menu(s, "CREATE NEW WALLET")
    check("NEW WALLET (the signer's screen)", s.has("NEW WALLET") and s.has("SIGNER") and s.has(RNG_LINE))
    menu(s, "ADD DICE ROLLS")
    s.cmd("frames 6")
    check("keyboard up on DICE ROLLS", (s.has("HIDE") or not KBD_HIDES) and s.has("SPACE"))
    s.press("RIGHT")                              # shows the highlight (on q)
    s.press("UP")                                 # up to the digits
    s.press("A")
    check("controller: d-pad + A types", s.has("1 rolls = 3 bits"), s.texts())
    tap_text(s, "q", 84)
    check("letters refused (dice: 1-6 only)", s.has("1 rolls = 3 bits"))
    tap_text(s, "6", 84)
    s.press("B")
    check("B erases", s.has("1 rolls = 3 bits"))
    if KBD_HIDES:
        s.press("MINUS")
        s.cmd("frames 8")
        check("- hides the keyboard", not s.has("SPACE") and s.has("KEYBOARD"))
        check("...and the hints come back", s.has("DONE"))
        tap_text(s, "KEYBOARD")
        s.cmd("frames 8")
        check("its tab brings it back", s.has("SPACE"))
    else:
        check("the hints show with the keyboard below", s.has("DONE") and s.has("SPACE"))
    s.press("B")
    s.press("B")
    check("B on an empty field goes back", s.has("NEW WALLET"))
    s.close()


def test_create_with_sources():
    print("new wallet: dice, coins and cards on top of the Switch's RNG")
    s = session()
    to_welcome(s)
    menu(s, "CREATE NEW WALLET")
    dice = "3615242361524236152423615242"
    menu(s, "ADD DICE ROLLS")
    s.cmd("frames 6")
    type_text(s, dice)
    s.press("PLUS")
    check("dice added", s.has("72 BITS"), s.texts())
    menu(s, "ADD COIN FLIPS")
    s.cmd("frames 6")
    type_text(s, "HTthHHTT")
    s.press("PLUS")
    menu(s, "ADD CARD SHUFFLE")
    s.cmd("frames 6")
    type_text(s, "as 7h 10d kc")
    check("cards counted", s.has("4 cards = 23 bits"), s.texts())
    s.press("PLUS")
    check("three sources", s.has("You added 3 sources: 103 bits"), s.texts())
    s.rng.clear()
    menu(s, "12 WORDS")
    rng = next(r for r in s.rng if len(r) == 32)
    words = read_words(s)
    seedlib.os.urandom = lambda n: rng[:n]
    want = seedlib.new_mnemonic(12, seedlib.dice_entropy(dice), b"", b"",
                                {"coin flips": b"HTTHHHTT", "card shuffle": b"AS 7H TD KC"}).split()
    check("words = the Cardputer's new_mnemonic with the same sources", words == want, (words, want))
    check("backup check", s.has("CHECK BACKUP"))
    quiz(s, words)
    fp = finish_setup(s, "4826")
    check("fingerprint (embit)", fp == fingerprint(words), fp)
    check("the vault opens on the Cardputer, same words", vault_words(s.data, "4826") == words)
    check("network signet", pv.Vault(s.data).info()["network"] == "signet")
    s.close()


def test_dice_only_and_quiz_miss():
    print("DICE ONLY, 18 words, and a wrong backup check")
    s = session()
    to_welcome(s)
    menu(s, "CREATE NEW WALLET")
    s.press("UP")                                  # DICE ONLY is last: UP wraps to it
    check("DICE ONLY (scrolled into view)", s.has("< ADVANCED >") or s.has("DICE ONLY"))
    s.press("A")
    s.press("A")
    menu(s, "18 WORDS")
    s.cmd("frames 6")
    rolls = "".join(str(i % 6 + 1) for i in range(76))
    type_text(s, rolls[:10])
    s.press("PLUS")
    check("too few rolls refused", s.has("need at least 75 rolls"), s.texts())
    type_text(s, rolls[10:])
    s.press("PLUS")
    words = read_words(s)
    check("18 words = dice_only_mnemonic", words == seedlib.dice_only_mnemonic(rolls, 18).split())
    head = [t for t in s.texts() if t.startswith("WORD #")][0]
    for _ in range(3):
        type_text(s, "zoo")
        s.press("Y", 1)
    check("a wrong word: NOT QUITE", s.has("NOT QUITE"))
    s.press("A")
    check("back to the words", any(t.startswith("WRITE DOWN") for t in s.texts()))
    read_words(s)
    quiz(s, words)
    fp = finish_setup(s, "9999")
    check("18-word fingerprint", fp == fingerprint(words))
    s.close()


def test_mashing():
    print("button mashing")
    s = session()
    to_welcome(s)
    menu(s, "CREATE NEW WALLET")
    menu(s, "ADD BUTTON MASHING")
    for k in ["A", "B", "X", "Y", "UP", "L", "ZR", "A"]:
        s.press(k, 1)
    tap_canvas(s, 50, 60, 1)
    check("9 presses, 18 bits", s.has("9 PRESSES  18 BITS"), s.texts())
    s.press("PLUS")
    check("added", s.has("18 BITS") and s.has("You added 1 source: 18 bits"), s.texts())
    s.close()


def test_restore_lock_unlock():
    print("restore, lock, unlock, restart")
    s = session()
    to_welcome(s)
    menu(s, "RESTORE FROM WORDS")
    menu(s, "12 WORDS")
    s.cmd("frames 6")
    type_text(s, "aban")
    check("suggestions", s.has("abandon"))
    s.press("ZR")
    check("ZR takes the first match", s.has("WORD #2"))
    for w in ABANDON[1:11]:
        type_text(s, w[:4])
        s.press("Y", 1)
    type_text(s, "abo")
    tap_text(s, "about", 50, 72)                  # a tap on a suggestion
    fp = finish_setup(s, "1357")
    check("test vector fingerprint 73c5da0a", fp == "73c5da0a", fp)
    check("on the home screen", s.has("SIGNET  FP 73c5da0a"))
    s.press("Y")
    check("Y locks", s.has("LOCKED") and s.has("A TO UNLOCK"))
    s.press("A")
    check("PIN screen with tries", s.has("ENTER PIN"))
    enter_pin(s, "0000")
    check("wrong PIN: a heart less", s.has("Wrong PIN. 9 tries left"), s.texts())
    s.press("MINUS")
    s.cmd("frames 6")
    check("hearts under the keyboard-less layout", s.has("TRIES"))
    s.press("MINUS")
    enter_pin(s, "1357")
    check("unlocked", s.has("SIGNET  FP 73c5da0a"))
    s.close()
    s = session(s.data)
    s.press("A")
    check("a restart finds the vault: straight to the PIN", s.has("ENTER PIN"), s.texts())
    s.press("B")
    check("B: the LOCKED screen under it", s.has("A TO UNLOCK"), s.texts())
    s.press("A")
    enter_pin(s, "1357")
    check("and unlocks", s.has("FP 73c5da0a"))
    check("the Cardputer opens it too", vault_words(s.data, "1357") == ABANDON)
    s.close()


def test_passphrase_asked():
    print("a passphrase asked at every unlock")
    s = session()
    to_welcome(s)
    menu(s, "RESTORE FROM WORDS")
    menu(s, "12 WORDS")
    type_words(s, [w[:4] for w in ABANDON[:11]] + ["about"])
    fp = finish_setup(s, "2468", passphrase="Tr3zor !", ask=True)
    check("fingerprint with the passphrase", fp == fingerprint(ABANDON, "Tr3zor !"), fp)
    check("not stored", pv.Vault(s.data).info()["passphrase_stored"] is False)
    s.press("Y")
    s.press("A")
    enter_pin(s, "2468")
    check("asked after the PIN", s.has("Passphrase (empty = none):"))
    s.cmd("frames 6")
    type_text(s, "Tr3zor !")
    s.press("PLUS")
    check("same wallet", s.has("FP " + fingerprint(ABANDON, "Tr3zor !")))
    s.close()


def test_cardputer_vault():
    print("a vault made on the Cardputer")
    data = tempfile.mkdtemp(prefix="icsim-")
    pv.Vault(data).create("8642", " ".join(ABANDON), "testnet", passphrase="")
    s = session(data)
    s.press("A")
    s.press("A")
    enter_pin(s, "8642")
    check("opens in the Switch app", s.has("TESTNET  FP 73c5da0a"), s.texts())
    s.close()


def setup_menu(s, *path):
    menu(s, "SETUP")
    check("SETUP", s.has("SECURITY") and s.has("ABOUT"))
    for p in path:
        menu(s, p)


def new_restored(pin):
    data = tempfile.mkdtemp(prefix="icsim-")
    pv.Vault(data).create(pin, " ".join(ABANDON), "signet", passphrase="")
    s = session(data)
    s.press("A")
    s.press("A")
    enter_pin(s, pin)
    return s


def test_pins():
    print("SETUP: change PIN, wipe PIN, duress PIN, show words, wipe device")
    s = new_restored("1111")
    setup_menu(s, "SECURITY", "PINS", "CHANGE PIN")
    enter_pin(s, "1111")
    check("new PIN asked", s.has("NEW PIN"))
    enter_pin(s, "2222")
    enter_pin(s, "2222")
    check("PIN changed", s.has("PIN changed."))
    check("the Cardputer agrees", vault_words(s.data, "2222") == ABANDON)
    s.press("A")
    menu(s, "DURESS PIN")
    menu(s, "SET / CHANGE")
    enter_pin(s, "2222")
    enter_pin(s, "5555")
    enter_pin(s, "5555")
    menu(s, "OPEN DECOY ONLY")
    check("duress PIN on", s.has("DURESS PIN ON"))
    s.press("A")
    s.press("PLUS")                                # HOME
    s.press("Y")
    s.press("A")
    enter_pin(s, "5555")
    decoy_fp = [t for t in s.texts() if "FP " in t]
    check("the duress PIN opens a different wallet", decoy_fp and "73c5da0a" not in decoy_fp[0], decoy_fp)
    s.press("Y")
    s.press("A")
    enter_pin(s, "2222")
    check("the real PIN still opens the real one", s.has("SIGNET  FP 73c5da0a"))
    setup_menu(s, "BACKUP", "SHOW SEED WORDS")
    enter_pin(s, "2222")
    check("words after the PIN", read_words(s) == ABANDON)
    s.press("PLUS")
    setup_menu(s, "SECURITY", "PINS", "WIPE PIN")
    menu(s, "SET / CHANGE")
    enter_pin(s, "2222")
    enter_pin(s, "0000")
    enter_pin(s, "0000")
    check("wipe PIN on", s.has("WIPE PIN ON"))
    s.press("A")
    s.press("PLUS")
    s.press("Y")
    s.press("A")
    enter_pin(s, "0000")
    check("the wipe PIN: back to the title, like new", s.has("PRESS A") or s.has("RUNNING BITCOIN..."), s.texts())
    check("the vault is gone", not pv.Vault(s.data).exists())
    s.press("A")
    check("first start again", s.has("CREATE NEW WALLET"))
    s.close()

    s = new_restored("1111")
    setup_menu(s)
    menu(s, "WIPE DEVICE")
    tap_text(s, "YES")
    tap_text(s, "YES")
    enter_pin(s, "1111")
    check("WIPE DEVICE erases it", not pv.Vault(s.data).exists())
    s.close()


def test_ten_wrong():
    print("ten wrong PINs")
    s = new_restored("1111")
    s.press("Y")
    s.press("A")
    for i in range(9):
        enter_pin(s, "0000")
        while s.has("+0000"):
            s.press("B")
    check("one try left", s.has("Wrong PIN. 1 tries left"), s.texts())
    enter_pin(s, "0000")
    check("WIPED", s.has("WIPED") and s.has("The seed was erased."), s.texts())
    check("gone", not pv.Vault(s.data).exists())
    s.close()


def test_auto_lock():
    print("auto lock")
    s = new_restored("1111")
    s.cmd("frames 6900")
    check("still open after 1 min 55 s", s.has("FP 73c5da0a"))
    s.cmd("frames 400")
    check("locked after 2 minutes alone", s.has("A TO UNLOCK"))
    s.press("A")
    enter_pin(s, "1111")
    setup_menu(s, "SECURITY")
    tap_text(s, "AUTO LOCK")
    check("AUTO LOCK 2 MIN", s.has("< 2 MIN >"))
    for want in ("5 MIN", "15 MIN", "OFF"):
        s.press("RIGHT")
        check(f"-> {want}", s.has(f"< {want} >"))
    s.press("PLUS")
    s.cmd("frames 9000")
    check("OFF: stays open", s.has("FP 73c5da0a"))
    s.close()


QR_BOX = (17, 27, 104, 114)           # the QR's modules (versions 2 and 3)


def recv_mask(s):
    """the QR's modules (a different but equally valid mask pattern) and the
    two hint lines with the Switch's key names"""
    return [QR_BOX, (118, 124, 300, 148)]


def qr_text(s):
    """decode the QR on the screen, as a phone would (from the 4x picture)"""
    import zxingcpp
    with tempfile.NamedTemporaryFile(suffix=".ppm", delete=False) as f:
        path = f.name
    s.cmd(f"snap {path}")
    im = Image.open(path).convert("L")
    Path(path).unlink()
    found = zxingcpp.read_barcodes(im)
    return found[0].text if found else ""


def addr_on_screen(s):
    """the address groups on RECEIVE / CHECK ADDRESS"""
    return "".join(t for x, y, t in s.screen if 38 <= y <= 94 and x > 100 and len(t) <= 4 and t.isalnum())


def ref_addr(words, net, kind, acct, i, branch=0, pp=""):
    from embit import script
    from embit.networks import NETWORKS
    root = bip32.HDKey.from_seed(bip39.mnemonic_to_seed(" ".join(words), pp))
    coin = 0 if net == "bitcoin" else 1
    k = root.derive(f"m/{86 if kind == 'tr' else 84}h/{coin}h/{acct}h/{branch}/{i}")
    sc = script.p2tr(k) if kind == "tr" else script.p2wpkh(k)
    return sc.address(NETWORKS["main" if net == "bitcoin" else ("signet" if net == "signet" else "test")])


def test_receive():
    print("RECEIVE, labels, CHECK ADDRESS")
    s = new_restored("1111")
    menu(s, "RECEIVE")
    want = ref_addr(ABANDON, "signet", "wpkh", 0, 0)
    check("address #0 (embit)", addr_on_screen(s) == want and s.has("ADDR #0"), addr_on_screen(s))
    check("RECEIVE matches the Cardputer (bar the key names and QR mask)",
          *same_as(s, "receive_seg0.png", mask=recv_mask(s)))
    check("its QR scans as the address", qr_text(s) == want.upper(), qr_text(s))
    s.press("X")
    check("X: a new address", s.has("ADDR #1") and addr_on_screen(s) == ref_addr(ABANDON, "signet", "wpkh", 0, 1))
    s.press("Y")
    s.cmd("frames 6")
    type_text(s, "Alice")
    s.press("PLUS")
    check("Y: a label", s.has("Alice"))
    s.press("MINUS")
    check("-: the signer's CHECK ADDRESS", s.has("Derived by the signer") and s.has("SIGNER"))
    check("same address", addr_on_screen(s) == ref_addr(ABANDON, "signet", "wpkh", 0, 1))
    s.press("A")
    check("back, no MISMATCH", s.has("ADDR #1") and not s.has("MISMATCH!"))
    for _ in range(25):
        s.press("X", 1)
    check("NEW stops 20 ahead", s.has("HOLD ON") and s.has("too many unused addresses; use one"), s.texts())
    s.press("A")
    check("at #19", s.has("ADDR #19"))
    dat = [f for f in os.listdir(s.data) if f.startswith("app-")]
    raw = open(os.path.join(s.data, dat[0]), "rb").read() if dat else b""
    check("app data saved, encrypted", dat and b"Alice" not in raw and b"tb1q" not in raw and raw[:5] == b"ICAD1", dat)
    s.press("B")
    s.press("Y")
    s.press("A")
    enter_pin(s, "1111")
    menu(s, "RECEIVE")
    check("after a lock: same address", s.has("ADDR #19"))
    s.close()
    s = session(s.data)
    s.press("A")
    s.press("A")
    enter_pin(s, "1111")
    menu(s, "RECEIVE")
    check("after a restart too", s.has("ADDR #19"))
    s.press("L")                               # (not a RECEIVE key: ignored)
    s.close()


def test_receive_pixels_label():
    print("RECEIVE with a label, Taproot, against the Cardputer")
    s = new_restored("1111")
    s.press("X")
    menu(s, "NEW ACCOUNT")
    menu(s, "SPENDING")
    check("Spending (Taproot) open", s.has("SPENDING  TAPROOT  FP 73c5da0a"), s.texts())
    menu(s, "RECEIVE")
    for _ in range(3):
        s.press("X", 1)
    s.press("Y")
    s.cmd("frames 6")
    type_text(s, "Alice")
    s.press("PLUS")
    tr3 = ref_addr(ABANDON, "signet", "tr", 0, 3)
    check("Taproot address #3 (embit)", addr_on_screen(s) == tr3, addr_on_screen(s))
    check("matches the Cardputer (bar the key names and QR mask)",
          *same_as(s, "receive_tr3.png", mask=recv_mask(s)))
    check("its QR scans as the address", qr_text(s) == tr3.upper(), qr_text(s))
    s.press("MINUS")
    check("CHECK ADDRESS for Taproot", addr_on_screen(s) == tr3)
    s.close()
    s = new_restored("1111")
    menu(s, "RECEIVE")
    s.press("MINUS")
    check("CHECK ADDRESS matches the Cardputer's signer screen (bar A/OK and QR mask)",
          *same_as(s, "check_seg0.png", mask=[QR_BOX, (118, 138, 200, 148)]))
    check("its QR scans", qr_text(s) == ref_addr(ABANDON, "signet", "wpkh", 0, 0).upper())
    s.close()


def test_wallets():
    print("WALLETS: accounts")
    s = new_restored("1111")
    s.press("X")
    check("WALLETS: MAIN in use", s.has("MAIN") and s.has("SEGWIT · IN USE") and s.has("NEW ACCOUNT"))
    menu(s, "NEW ACCOUNT")
    menu(s, "CUSTOM SEGWIT")
    s.cmd("frames 6")
    check("name it, default Segwit 1", s.has("Account 1 name:") and any(t == "Segwit 1" for x, y, t in s.screen if 50 <= y <= 68))
    s.press("PLUS")
    check("home shows it", s.has("SEGWIT 1  FP 73c5da0a"), s.texts())
    menu(s, "RECEIVE")
    check("wpkh:1 address", addr_on_screen(s) == ref_addr(ABANDON, "signet", "wpkh", 1, 0))
    s.press("B")
    s.press("X")
    menu(s, "NEW ACCOUNT")
    menu(s, "SPENDING")
    s.press("X")
    menu(s, "NEW ACCOUNT")
    menu(s, "SPENDING")
    check("only one Spending", s.has("ALREADY THERE"))
    s.press("A")
    s.press("B")
    s.press("B")
    s.press("X")
    check("three accounts", s.has("SEGWIT 1") and s.has("SPENDING") and s.has("TAPROOT · IN USE"))
    menu(s, "SEGWIT 1")
    menu(s, "HIDE")
    tap_text(s, "YES")
    tap_text(s, "YES")
    check("hidden", s.has("HIDDEN") and s.has("Segwit 1 is off the list."), s.texts())
    s.press("A")
    s.press("X")
    check("gone from the list", not s.has("SEGWIT 1") and s.has("SPENDING"))
    menu(s, "MAIN")
    check("MAIN again", s.has("SIGNET  FP 73c5da0a"))
    s.close()
    s = session(s.data)
    s.press("A")
    s.press("A")
    enter_pin(s, "1111")
    s.press("X")
    check("accounts kept across a restart", s.has("SPENDING") and not s.has("SEGWIT 1"))
    s.close()


def test_networks():
    print("mainnet and testnet")
    for net, prefix in (("bitcoin", "bc1q"), ("testnet", "tb1q")):
        data = tempfile.mkdtemp(prefix="icsim-")
        pv.Vault(data).create("1111", " ".join(ABANDON), net, passphrase="")
        s = session(data)
        s.press("A")
        s.press("A")
        enter_pin(s, "1111")
        menu(s, "RECEIVE")
        want = ref_addr(ABANDON, net, "wpkh", 0, 0)
        check(f"{net}: {want[:12]}...", addr_on_screen(s) == want, addr_on_screen(s))
        s.close()
    check("bitcoin vector", ref_addr(ABANDON, "bitcoin", "wpkh", 0, 0) == "bc1qcr8te4kr609gcawutmrza0j4xv80jy8z306fyu")


def test_wipe_clears_app_data():
    print("a wipe takes the app's data too")
    s = new_restored("1111")
    menu(s, "RECEIVE")
    s.press("X")
    s.press("B")
    check("app data written", any(f.startswith("app-") for f in os.listdir(s.data)))
    s.press("Y")
    s.press("A")
    for _ in range(10):
        enter_pin(s, "0000")
    check("wiped", s.has("WIPED"))
    check("app data gone (wiped while locked)", not any(f.startswith("app-") for f in os.listdir(s.data)))
    s.close()


def test_export_watch_only():
    print("EXPORT WATCH-ONLY (for Sparrow)")
    root = bip32.HDKey.from_seed(bip39.mnemonic_to_seed(" ".join(ABANDON)))
    s = new_restored("1111")
    setup_menu(s, "FILES", "EXPORT WATCH-ONLY")
    want = seedlib.public_descriptors(root, "signet")[0].replace("/0/*)", "/<0;1>/*)")
    check("descriptor QR = the Cardputer's", qr_text(s) == want, qr_text(s))
    check("the screen matches the Cardputer's (bar the QR's mask and A/OK)",
          *same_as(s, "watch_only.png", mask=[(12, 20, 159, 167), (170, 144, 300, 152)]))
    s.press("RIGHT")
    check("XPUB view", qr_text(s) == want[5:want.index("/<0;1>")], qr_text(s))
    s.press("A")
    s.press("PLUS")
    s.press("X")
    menu(s, "NEW ACCOUNT")
    menu(s, "SPENDING")
    setup_menu(s, "FILES", "EXPORT WATCH-ONLY")
    want = seedlib.public_descriptors(root, "signet", 0, "tr")[0].replace("/0/*)", "/<0;1>/*)")
    check("Taproot account's descriptor", qr_text(s) == want, qr_text(s))
    s.close()


def bbqr_frames(s):
    """every part of the animated QR, stepping with the d-pad"""
    first = qr_text(s)
    n = int(first[4:6], 36)
    parts = {}
    for _ in range(n + 2):
        s.press("RIGHT", 1)
        t = qr_text(s)
        if t:
            parts[int(t[6:8], 36)] = t
        if len(parts) == n:
            break
    return [parts[i] for i in sorted(parts)], n


def test_sign_psbt():
    print("SEND > SIGN PSBT FILE (offline signing)")
    import test_psbt as tp
    from embit.psbt import PSBT
    from core.qr import Collector
    s = new_restored("1111")
    menu(s, "SEND")
    check("SEND menu", s.has("SIGN PSBT FILE") and s.has("NEW PAYMENT"), s.texts())
    menu(s, "SIGN PSBT FILE")
    check("no files: says where to put them", s.has("NO PSBT FILES"), s.texts())
    s.press("A")
    s.press("A")
    s.press("A")
    s.press("PLUS")
    os.makedirs(os.path.join(s.data, "psbt"), exist_ok=True)
    pay = tp.build([("wpkh", 0, 0, 0, 60000), ("wpkh", 0, 1, 3, 50000)],
                   [(tp.EXT, 70000), (("wpkh", 0, 1, 4), 39000)])
    open(os.path.join(s.data, "psbt", "pay.psbt"), "w").write(pay.to_string())     # base64, as Sparrow saves it
    foreign = tp.build([("wpkh", 0, 0, 0, 30000)], [(tp.EXT, 29000)], root=tp.root_of(tp.OTHER),
                       deriv_root=tp.root_of(tp.OTHER))
    open(os.path.join(s.data, "psbt", "other.psbt"), "wb").write(foreign.serialize())
    os.utime(os.path.join(s.data, "psbt", "other.psbt"), (1, 1))
    sdroot = tempfile.mkdtemp(prefix="icsd-")
    move = tp.build([("wpkh", 0, 0, 0, 30000), ("wpkh", 0, 0, 1, 30000)], [(("wpkh", 0, 0, 5), 59000)])
    open(os.path.join(sdroot, "merge.psbt"), "wb").write(move.serialize())
    os.utime(os.path.join(sdroot, "merge.psbt"), (2, 2))
    s.close()
    os.environ["IC_SDROOT"] = sdroot
    s = session(s.data)
    s.press("A")
    s.press("A")
    enter_pin(s, "1111")
    menu(s, "SEND")
    menu(s, "SIGN PSBT FILE")
    names = [t for x, y, t in s.screen if t.endswith(".psbt")]
    check("files listed, newest first (data folder and top of the card)",
          names == ["pay.psbt", "merge.psbt", "other.psbt"], names)
    menu(s, "pay.psbt")
    check("CONFIRM SEND on the signer's screen",
          s.has("CONFIRM SEND") and s.has("0.00070000 BTC") and s.has("0.00071000 BTC"), s.texts())
    check("CONFIRM SEND matches the Cardputer's (bar the TAB hint)",
          *same_as(s, "check_confirm_f0.png", "check_confirm_f1.png", mask=[(14, 96, 200, 106)]))
    check("hint names X", s.has("X: SHOW FULL ADDRESS"))
    s.press("X")
    full = "".join(t for t in s.texts() if t)
    check("X: the full payee address", tp.addr(tp.EXT) in full.replace(" ", ""), s.texts())
    s.press("A")
    s.press("A")                                  # cursor starts on NO
    check("NO: back to the files, nothing written", s.has("pay.psbt") and
          not os.path.exists(os.path.join(s.data, "psbt", "pay-signed.psbt")), s.texts())
    menu(s, "pay.psbt")
    s.press("DOWN")
    check("YES selected matches the Cardputer's",
          *same_as(s, "check_confirm_yes_f0.png", "check_confirm_yes_f1.png", mask=[(14, 96, 200, 106)]))
    s.press("A")
    check("SIGNED PSBT shown as an animated QR", s.has("SIGNED PSBT") and s.has("PART"), s.texts())
    signed_path = os.path.join(s.data, "psbt", "pay-signed.psbt")
    check("saved next to the original", os.path.exists(signed_path) and s.has("pay-signed.psbt."), s.texts())
    signed = open(signed_path, "rb").read()
    tp.fails = 0
    tp.verify_signed(pay, signed, "  signed file")
    check("the signed file's signatures are valid (embit)", tp.fails == 0)
    frames, n = bbqr_frames(s)
    col = Collector()
    for f in frames:
        col.add(f)
    check(f"the {n} BBQr parts read back (Cardputer's collector) = the signed file",
          col.result is not None and col.result.kind == "psbt" and col.result.data == signed,
          (len(frames), n, col.error))
    s.press("A")
    check("done: home", s.has("RECEIVE"), s.texts())
    menu(s, "SEND")
    menu(s, "SIGN PSBT FILE")
    check("signed files aren't listed", "pay-signed.psbt" not in s.texts())
    menu(s, "other.psbt")
    check("another wallet's PSBT: refused with the reason", s.has("NOT SIGNED") and
          s.has("Input 0 is not from this wallet."), s.texts())
    s.press("A")
    menu(s, "merge.psbt")
    check("moving coins to yourself", s.has("MOVE TO SELF") and s.has("0.00000000 BTC"), s.texts())
    s.press("UP")
    s.press("A")
    check("signed at the top of the card", os.path.exists(os.path.join(sdroot, "merge-signed.psbt")))
    s.close()
    del os.environ["IC_SDROOT"]


def test_quit():
    print("closing")
    s = new_restored("1111")
    s.cmd("quit")
    check("the system's close locks, wipes and exits", getattr(s, "exited", False))
    s = session()
    s.press("PLUS")
    check("+ on the title leaves", getattr(s, "exited", False))


if __name__ == "__main__":
    if not (REF / "welcome_sel0_f0.png").exists():
        sys.exit("no references: run tests/cp_reference.py first (see the top of this file)")
    for t in (test_pixels, test_menus_and_keyboard, test_create_with_sources, test_dice_only_and_quiz_miss,
              test_mashing, test_restore_lock_unlock, test_passphrase_asked, test_cardputer_vault,
              test_pins, test_ten_wrong, test_auto_lock, test_receive, test_receive_pixels_label,
              test_wallets, test_networks, test_wipe_clears_app_data, test_export_watch_only, test_sign_psbt, test_quit):
        try:
            t()
        except AssertionError as e:
            failed += 1
            print(f"  FAIL {t.__name__}: {e}")
    print(f"{passed}/{passed + failed} passed")
    sys.exit(1 if failed else 0)
