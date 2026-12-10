#!/usr/bin/env python3
"""Play-through test for the 3DS edition, on the 3DS build of the PC
simulator (build/icsim3ds: bottom screen 320x240, the top screen, a camera
that plays PGM pictures).

  - the Switch edition's play-through (tests/test_switch.py), unchanged,
    with taps at 1:1 on the bottom screen; the few checks that must differ
    on a 3DS (the edition name, CAMERA mixed into new seeds) are checked
    here instead;
  - the layout: the canvas 1:1 between bars, the top screen;
  - the top screen: its big QR scans (zxing, as a phone) as the same text;
  - the camera: new seeds = the Cardputer's new_mnemonic with the camera's
    noise; SEND > SCAN A QR with a payment request, a PSBT as animated
    BBQr and as UR (signed, shown back as BBQr, checked with embit), a
    signed transaction; SCAN ADDRESS (R) in NEW PAYMENT; SCAN SEEDQR;
  - a vault too big for the device: a clear message, no try counted.

    make sim3ds && CARDPUTER=/path/to/Insert-Coin python3 tests/test_3ds.py
"""
import base64
import os
import sys
import tempfile
from pathlib import Path

import qrcode
from PIL import Image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import harness  # noqa: E402

harness.SIM = harness.ROOT / "build" / "icsim3ds"
harness.Sim.__init__.__defaults__ = (harness.SIM,)
import test_switch as ts  # noqa: E402

import on3ds  # noqa: E402,F401  (the 3DS layout for test_switch's helpers)
check, menu, enter_pin, read_words, quiz, finish_setup, to_welcome = (
    ts.check, ts.menu, ts.enter_pin, ts.read_words, ts.quiz, ts.finish_setup, ts.to_welcome)
seedlib, pv = ts.seedlib, ts.pv
CAMDIR = Path(tempfile.mkdtemp(prefix="ic3ds-cam-"))
ABANDON = ts.ABANDON


def shot(s, what="snap"):
    with tempfile.NamedTemporaryFile(suffix=".ppm", delete=False) as f:
        path = f.name
    s.cmd(f"{what} {path}")
    im = Image.open(path).convert("RGB")
    Path(path).unlink()
    return im


def sub_qr_text(s):
    import zxingcpp
    found = zxingcpp.read_barcodes(shot(s, "sub").convert("L"))
    return found[0].text if found else ""


_n = [0]


def qr_pgm(text, module=3, angle=0):
    """a camera frame (400x240 grey) with the QR in it, on a grey desk"""
    q = qrcode.QRCode(border=4, error_correction=qrcode.constants.ERROR_CORRECT_L, box_size=module)
    q.add_data(text)
    q.make(fit=True)
    img = q.make_image(fill_color="black", back_color="white").convert("L")
    if img.height > 236:
        img = img.resize((236, 236), Image.NEAREST)
    if angle:
        img = img.rotate(angle, expand=True, fillcolor=120)
    frame = Image.new("L", (400, 240), 120)
    frame.paste(img, ((400 - img.width) // 2, (240 - img.height) // 2))
    _n[0] += 1
    path = CAMDIR / f"f{_n[0]}.pgm"
    frame.save(path)
    return str(path)


def cam(s, *texts, module=3):
    s.cmd("cam " + " ".join(qr_pgm(t, module) for t in texts))


# ------------------------------------------------------------------ tests

def display_session(mode):
    """a session with SETUP › SCREEN already set (0 FILL, 1 FIT, 2 SHARP)"""
    import json
    data = tempfile.mkdtemp(prefix="icsim-")
    with open(os.path.join(data, "settings.json"), "w") as f:
        json.dump({"display": mode}, f)
    return ts.session(data)


def area_scale(img, dw, dh):
    """ui.c's scaler in Python: each screen pixel from the canvas pixels it
    covers; only the seams are blended"""
    sw, sh = img.size
    src = list(img.convert("RGB").tobytes())
    src = [tuple(src[i:i + 3]) for i in range(0, len(src), 3)]

    def taps(sn, dn):
        out = []
        for o in range(dn):
            start, end = o * sn, (o + 1) * sn
            i0 = start // dn
            b = (i0 + 1) * dn
            w = (end - b) * 256 // sn if end > b and i0 + 1 < sn else 0
            out.append((i0, min(w, 255)))
        return out

    def mix(a, b, w):
        return tuple(((a[k] * (256 - w) + b[k] * w) >> 8) for k in range(3)) if w else a
    tx, ty = taps(sw, dw), taps(sh, dh)
    rows = [[mix(src[y * sw + i], src[y * sw + i + (1 if w else 0)], w) for i, w in tx] for y in range(sh)]
    out = Image.new("RGB", (dw, dh))
    out.putdata([mix(rows[i][x], rows[i + (1 if w else 0)][x], w) for i, w in ty for x in range(dw)])
    return out


def test_layout():
    from PIL import ImageStat
    print("the screens: the app fills the top (SETUP › SCREEN), the keyboard fills the bottom")
    s = ts.session()
    s.cmd("frames 3")
    top, cv = shot(s), ts.canvas(s)
    check("top screen is 400x240", top.size == (400, 240))
    check("FILL (the default): the whole top screen, scaled by area",
          top.tobytes() == area_scale(cv, 400, 240).tobytes())
    check("the title says 3DS EDITION", s.has("3DS EDITION"))
    bot = shot(s, "sub")
    ink = top.getpixel((0, 0)) if False else (0, 0, 0)
    s.cmd("frames 1")
    b2 = shot(s, "sub")
    s.cmd("frames 1")
    b3 = shot(s, "sub")
    check("on the title, the bottom stays on the title scene (frame after frame)",
          all(ImageStat.Stat(b.convert("L")).mean[0] > 40 for b in (bot, b2, b3)))
    check("bottom screen: the title scene fills it, no bars", bot.size == (320, 240) and
          len(set(bot.crop((0, 0, 320, 20)).getdata())) > 1 and len(set(bot.crop((0, 220, 320, 240)).getdata())) > 1)
    to_welcome(s)
    ts.menu(s, "RESTORE FROM WORDS")
    ts.menu(s, "12 WORDS")
    s.cmd("frames 2")
    keys = ts.keys(s)
    check("typing: the keyboard is on the bottom screen", "q" in keys and "OK" in keys and "SPACE" in keys, keys)
    check("... and not on the top", not [t for x, y, t in s.screen if y < 1000 and t == "SPACE"])
    check("... using all 240 rows", max(y for x, y, t in s.screen if y >= 1000) - 1000 > 180,
          max(y for x, y, t in s.screen if y >= 1000))
    ts.tap_text(s, "w", 84)
    check("a tap on a bottom-screen key types it", any("w" in t for x, y, t in s.screen if y < 1000), s.texts())
    s.close()
    s = display_session(1)
    s.cmd("frames 3")
    top, cv = shot(s), ts.canvas(s)
    ink = top.getpixel((0, 0))
    check("FIT: 1.25x, 400x212 between thin bars", top.crop((0, 14, 400, 226)).tobytes() ==
          area_scale(cv, 400, 212).tobytes() and top.getpixel((200, 239)) == ink, top.getpixel((200, 14)))
    s.close()
    s = display_session(2)
    s.cmd("frames 3")
    top, cv = shot(s), ts.canvas(s)
    ink = top.getpixel((0, 0))
    check("SHARP: 1:1 at (40, 35), framed", top.crop((40, 35, 360, 205)).tobytes() == cv.tobytes() and
          all(top.getpixel((x, y)) == ink for x, y in ((10, 100), (390, 100), (200, 10), (200, 230))))
    s.close()
    s = ts.new_restored("1111")
    s.cmd("frames 2")
    from PIL import ImageStat
    home_bot = shot(s, "sub")
    check("past the title, the bottom shows the keyboard (dimmed: nothing to type)",
          ImageStat.Stat(home_bot.convert("L")).mean[0] < 40 and not s.has("SPACE"),
          ImageStat.Stat(home_bot.convert("L")).mean[0])
    ts.menu(s, "SEND")
    ts.menu(s, "NEW PAYMENT")
    s.cmd("frames 2")
    typing_bot = shot(s, "sub")
    check("... lit up while typing", ImageStat.Stat(typing_bot.convert("L")).mean[0] >
          ImageStat.Stat(home_bot.convert("L")).mean[0] * 1.5 and s.has("SPACE"))
    s.press("B")
    s.press("B")
    s.press("B")
    ts.menu(s, "SETUP")
    ts.menu(s, "APPEARANCE")
    s.press("DOWN")
    check("APPEARANCE has SCREEN (FILL)", s.has("SCREEN") and s.has("FILL"), s.texts())
    s.press("RIGHT")
    check("< > changes it: FIT", s.has("FIT"), s.texts())
    s.press("RIGHT")
    s.cmd("frames 2")
    top = shot(s)
    check("SHARP: the picture goes 1:1 at once", s.has("SHARP") and top.getpixel((10, 100)) == top.getpixel((0, 0)))
    s.press("RIGHT")
    s.close()


def test_camera_seed():
    print("NEW WALLET: camera noise mixed in, as core/seed.py")
    s = ts.session()
    to_welcome(s)
    menu(s, "CREATE NEW WALLET")
    check("CAMERA listed", s.has("Mixed in: 3DS RNG, CAMERA"), s.texts())
    s.rng.clear()
    menu(s, "12 WORDS")
    rng = next(r for r in s.rng if len(r) == 32)
    words = read_words(s)
    import hashlib
    noise = hashlib.sha256(b"sim-camera-noise" + (0).to_bytes(4, "little")).digest()
    seedlib.os.urandom = lambda n: rng[:n]
    want = seedlib.new_mnemonic(12, b"", noise, b"", {}).split()
    check("words = new_mnemonic(camera=noise)", words == want, (words, want))
    quiz(s, words)
    finish_setup(s, "2468")
    check("the vault opens on the Cardputer", ts.vault_words(s.data, "2468") == words)
    s.close()
    os.environ["IC_DATA"] = tempfile.mkdtemp()
    s = harness.Sim()
    s.cmd("cam none")
    s.cmd("frames 2")
    s.press("A")
    menu(s, "CREATE NEW WALLET")
    check("no camera: not listed", s.has("Mixed in: 3DS RNG") and not s.has("CAMERA"), s.texts())
    s.close()


def test_top_qr():
    print("RECEIVE: the bottom screen shows the QR big")
    s = ts.new_restored("1111")
    menu(s, "RECEIVE")
    want = ts.ref_addr(ABANDON, "signet", "wpkh", 0, 0)
    check("bottom screen QR scans as the address", sub_qr_text(s) == want.upper(), sub_qr_text(s))
    s.press("B")
    s.cmd("frames 12")
    check("back home: the bottom shows the title again", sub_qr_text(s) == "")
    s.close()


def test_scan_payment_request():
    print("SEND > SCAN A QR: a payment request")
    s = ts.new_restored("1111")
    menu(s, "SEND")
    check("SEND has SCAN A QR", s.has("SCAN A QR") and s.has("CAMERA"), s.texts())
    addr = ts.ref_addr(ABANDON, "signet", "wpkh", 0, 7)
    cam(s, f"bitcoin:{addr}?amount=0.00012&label=Pizza")
    s.cmd("cam none")
    menu(s, "SCAN A QR")
    check("no camera: says so", s.has("camera not") and s.has("available"), s.texts())
    s.press("B")
    menu(s, "SEND")
    cam(s, f"bitcoin:{addr}?amount=0.00012&label=Pizza")
    menu(s, "SCAN A QR")
    s.cmd("frames 4")
    check("on to the amount, prefilled in sats", s.has("AMOUNT") and s.has("12000"), s.texts())
    s.close()


def test_scan_address_tab():
    print("NEW PAYMENT: R scans the address; a PSBT there is refused")
    s = ts.new_restored("1111")
    menu(s, "SEND")
    menu(s, "NEW PAYMENT")
    s.cmd("frames 6")
    check("SEND TO says R scans", s.has("Type it, or R to scan a QR"), s.texts())
    cam(s, "cHNidP8BAAoCAAAAAAAAAAAAAAAA")
    s.press("ZR")
    s.cmd("frames 3")
    check("wrong kind: says so, keeps scanning", s.has("That's a psbt, not") and s.has("a address") and s.has("SCAN ADDRESS"), s.texts())
    addr = ts.ref_addr(ABANDON, "signet", "wpkh", 0, 3)
    cam(s, addr)
    s.cmd("frames 3")
    check("address scanned: AMOUNT", s.has("AMOUNT"), s.texts())
    s.close()


def _psbt():
    import test_psbt as tp
    return tp, tp.build([("wpkh", 0, 0, 0, 60000), ("wpkh", 0, 1, 3, 50000)],
                        [(tp.EXT, 70000), (("wpkh", 0, 1, 4), 39000)])


def _sign_from_scan(s, frames_text, label):
    from embit.psbt import PSBT
    from core.qr import Collector
    menu(s, "SEND")
    cam(s, *frames_text)
    menu(s, "SCAN A QR")
    for _ in range(12):
        s.cmd("frames 3")
        if s.has("CONFIRM SEND") or s.has("YES"):
            break
    check(f"{label}: all parts read, CONFIRM SEND", s.has("CONFIRM SEND"), s.texts())
    s.press("UP")
    s.press("A")
    s.cmd("frames 3")
    check(f"{label}: SIGNED PSBT shown as a QR", s.has("SIGNED PSBT"), s.texts())
    first = sub_qr_text(s)
    n = int(first[4:6], 36) if first.startswith("B$") else 0
    parts = {}
    for _ in range(n + 3):
        t = sub_qr_text(s)
        if t.startswith("B$"):
            parts[int(t[6:8], 36)] = t
        if len(parts) == n:
            break
        s.press("RIGHT", 1)
    c = Collector()
    for p in parts.values():
        c.add(p)
    ok = c.result is not None and c.result.kind == "psbt"
    check(f"{label}: the bottom screen's animated QR reads back (Cardputer collector)", ok, (n, len(parts)))
    if ok:
        signed = PSBT.parse(c.result.data)
        check(f"{label}: both inputs signed (embit)", all(len(i.partial_sigs) == 1 for i in signed.inputs))
    s.press("B")
    return s


def test_scan_psbt_bbqr_and_ur():
    print("SEND > SCAN A QR: PSBTs, animated BBQr and UR, signed and shown back")
    from core import qr as cpqr, ur as cpur
    tp, p = _psbt()
    raw = p.serialize()
    s = ts.new_restored("1111")
    frames = cpqr.bbqr_encode(raw, "P", max_chars=136)
    check("several BBQr parts", len(frames) > 1, len(frames))
    _sign_from_scan(s, list(reversed(frames)), "BBQr")
    s.close()
    s = ts.new_restored("1111")
    _sign_from_scan(s, cpur.ur_encode(raw, "crypto-psbt", 120), "UR")
    s.close()


def test_scan_tx_offline():
    print("SEND > SCAN A QR: a signed transaction in Vault mode")
    s = ts.new_restored("1111")
    menu(s, "SEND")
    tx = ("02000000000101" + "11" * 32 + "00000000" + "00" + "fdffffff" + "01" + "1027000000000000" +
          "16" + "0014" + "22" * 20 + "02" + "47" + "30" * 71 + "21" + "02" * 33 + "00000000")
    from core import qr as cpqr
    cam(s, *cpqr.bbqr_encode(bytes.fromhex(tx), "T", compress=False))
    menu(s, "SCAN A QR")
    s.cmd("frames 6")
    check("vault mode: go Online to broadcast", s.has("VAULT MODE") and s.has("Go Online (MODE) to broadcast"), s.texts())
    s.close()


def test_scan_seedqr():
    print("RESTORE > SCAN SEEDQR")
    s = ts.session()
    to_welcome(s)
    menu(s, "RESTORE FROM WORDS")
    check("SCAN SEEDQR offered", s.has("SCAN SEEDQR"), s.texts())
    bad = "".join(f"{i:04d}" for i in [0] * 12)                  # abandon x12: checksum fails
    cam(s, bad)
    menu(s, "SCAN SEEDQR")
    s.cmd("frames 3")
    check("checksum fails: says so", s.has("NOT A SEEDQR") and s.has("SeedQR checksum failed"), s.texts())
    s.press("A")
    good = "".join(f"{i:04d}" for i in [0] * 11 + [3])             # ... about
    cam(s, good)
    menu(s, "SCAN SEEDQR")
    s.cmd("frames 3")
    fp = finish_setup(s, "1357")
    check("restored from the SeedQR: 73c5da0a", fp == "73c5da0a", fp)
    s.close()


def test_vault_too_big():
    print("a 64 MiB vault on a 16 MiB device: says so, counts no try")
    data = tempfile.mkdtemp(prefix="icsim-")
    pv.Vault(data).create("1111", " ".join(ABANDON), "signet", passphrase="")
    os.environ["IC_SIM_KDF_MAX_KIB"] = "512"
    s = ts.session(data)
    s.press("A")
    s.press("A")
    enter_pin(s, "1111")
    s.cmd("frames 2")
    check("TOO BIG HERE", s.has("TOO BIG HERE") and s.has("Nothing was counted as a wrong PIN."), s.texts())
    s.close()
    del os.environ["IC_SIM_KDF_MAX_KIB"]
    s = ts.session(data)
    s.press("A")
    s.press("A")
    check("still 10 tries", not s.has("9 tries"), s.texts())
    enter_pin(s, "1111")
    check("opens where it fits", s.has("FP 73c5da0a"), s.texts())
    s.close()


def eyes(s):
    s.cmd("frames 2")
    return shot(s, "snap"), shot(s, "snapr")


def shift_of(l, r, box):
    """how far the right eye's picture of box is moved from the left's"""
    from PIL import ImageChops
    a = l.crop(box)
    best = None
    for d in range(-10, 11):
        b = r.crop((box[0] + d, box[1], box[2] + d, box[3]))
        diff = sum(ImageChops.difference(a, b).convert("L").tobytes())
        if best is None or diff < best[0]:
            best = (diff, d)
    return best[1]


def anaglyph(l, r):
    return Image.merge("RGB", (l.convert("L"), r.convert("L"), r.convert("L")))


def test_3d():
    print("3D: the slider; the logo out of the screen, the sky behind, menus on it")
    from PIL import ImageChops
    s = display_session(2)                     # SHARP: canvas pixels = screen pixels
    s.cmd("frames 3")
    l, r = eyes(s)
    check("slider down: both eyes the same (flat)", ImageChops.difference(l, r).getbbox() is None)
    s.cmd("slider 1.0")
    l, r = eyes(s)
    anaglyph(l, r).save(CAMDIR / "title-3d.png")
    logo = shift_of(l, r, (100, 45, 300, 85))
    check("the logo comes out (right eye's copy moved left)", logo < 0, logo)
    stars = shift_of(l, r, (60, 36, 340, 47))
    check("the sky goes back (moved right)", stars > 0, stars)
    text = shift_of(l, r, (150, 158, 250, 168))
    check("text on the screen's plane (not moved)", text == 0, text)
    s.cmd("slider 0.4")
    l2, r2 = eyes(s)
    logo2 = shift_of(l2, r2, (100, 45, 300, 85))
    check("less slider, less depth", logo < logo2 <= 0, (logo, logo2))
    s.close()
    s = display_session(0)
    s.cmd("slider 1.0")
    l, r = eyes(s)
    logo_fill = shift_of(l, r, (125, 56, 375, 120))
    check("FILL keeps the depth (scaled with the picture)", logo_fill < 0, logo_fill)
    s.close()
    data = tempfile.mkdtemp(prefix="icsim-")
    import json
    json.dump({"display": 2}, open(os.path.join(data, "settings.json"), "w"))
    pv.Vault(data).create("1111", " ".join(ABANDON), "signet", passphrase="")
    s = ts.session(data)
    s.press("A")
    s.press("A")
    enter_pin(s, "1111")
    s.cmd("slider 1.0")
    l, r = eyes(s)
    menu_shift = shift_of(l, r, (110, 170, 300, 205))
    check("home's menu sits on the screen", menu_shift == 0, menu_shift)
    s.close()


def _restore_by_seedqr(s, pin):
    to_welcome(s)
    menu(s, "RESTORE FROM WORDS")
    cam(s, "".join(f"{i:04d}" for i in [0] * 11 + [3]))       # abandon x11 about
    menu(s, "SCAN SEEDQR")
    s.cmd("frames 3")
    return finish_setup(s, pin)


def _login(s, pin):
    s.press("A")
    s.press("A")
    enter_pin(s, pin)
    s.cmd("frames 2")


def test_console_bound():
    print("a vault tied to the 3DS it was made on")
    import json
    import hashlib
    import hmac
    from argon2.low_level import hash_secret_raw, Type
    os.environ["IC_SIM_CONSOLE"] = "console-A"
    s = ts.session()
    fp = _restore_by_seedqr(s, "2468")
    data = s.data
    s.close()
    body = json.load(open(os.path.join(data, "seed.vault")))
    se = body.get("se") or {}
    check("the vault says it's tied to a 3DS", se.get("kind") == "3ds" and se.get("parts") == "sim" and
          len(se.get("tag", "")) == 2, se)
    check("no hash of the console's secret in it (one byte of check only)",
          not any(hashlib.sha256(b"console-A").hexdigest()[:8] in json.dumps(body) for _ in [0]))
    # the format, from outside: key = HMAC(Argon2(PIN), label || console secret), "se" in the AAD
    k = body["kdf"]
    a = hash_secret_raw(b"2468", base64.b64decode(k["salt"]), time_cost=k["t"], memory_cost=k["m"],
                        parallelism=k["p"], hash_len=32, type=Type.ID)
    ck = hashlib.sha256(b"console-A").digest()
    key = hmac.new(a, b"insert-coin-3ds-bind-v1" + ck, hashlib.sha256).digest()
    found = pv.Vault(data)._try_key(key, body)
    check("opens with Argon2(PIN) + the console's secret (the documented format)",
          found is not None and found[0]["m"] == " ".join(ABANDON), found and found[0].get("m"))
    check("not with the PIN alone", pv.Vault(data)._try_key(a, body) is None)
    # the Cardputer: sees a secure chip it doesn't have, counts nothing
    try:
        pv.Vault(data).unlock("2468")
        check("the Cardputer refuses it", False)
    except Exception as e:
        check("the Cardputer refuses it without counting a try", type(e).__name__ == "ChipMissing" and
              pv.Vault(data).info()["tries_left"] == pv.Vault(data).info()["max_tries"], repr(e))
    # the same 3DS: opens
    s = ts.session(data)
    _login(s, "2468")
    check("opens on the same 3DS", s.has("FP 73c5da0a") or s.has("SIGNET  FP 73c5da0a") or
          any("73c5da0a" in x for x in s.texts()), s.texts())
    s.close()
    # another 3DS, and a 3DS that can't read its key: said plainly, no try counted
    for other, label in (("console-B", "another 3DS"), ("", "its key unreadable")):
        os.environ["IC_SIM_CONSOLE"] = other
        s = ts.session(data)
        _login(s, "2468")
        check(f"{label}: ANOTHER 3DS, nothing counted", s.has("ANOTHER 3DS") and
              s.has("Nothing was counted as a wrong PIN."), s.texts())
        s.close()
        check(f"{label}: tries untouched", pv.Vault(data).info()["tries_left"] == 10)
    # the Switch's vault code (build/vaultcli): refuses it, counts nothing
    import subprocess
    out = subprocess.run([str(harness.ROOT / "build" / "vaultcli"), data, "unlock", "2468"],
                         capture_output=True, text=True, env=dict(os.environ, IC_ARGON_T="1", IC_ARGON_M_KIB="1024"))
    check("the Switch refuses it (V_BOUND), counts nothing",
          "result=BOUND" in out.stdout and pv.Vault(data).info()["tries_left"] == 10, out.stdout + out.stderr)
    # taking "se" off the file doesn't help: the key still needs the secret, and the AAD has it
    body2 = dict(body)
    body2.pop("se")
    check("without \"se\" it doesn't open, even with the right key",
          pv.Vault(data)._try_key(key, body2) is None)


def test_pins_status_and_brightness():
    print("SECURITY › PINS says what's on; SETUP › BRIGHTNESS")
    import json
    s = ts.new_restored("1111")
    ts.menu(s, "SETUP")
    ts.menu(s, "SECURITY")
    ts.menu(s, "PINS")
    rows = [t for x, y, t in s.screen]
    check("all three OFF at first (and the countdown)", rows.count("OFF") == 4, rows)
    ts.menu(s, "GAME PIN")
    check("GAME PIN: not on, HOW IT WORKS offered", s.has("HOW IT WORKS") and not s.has("TURN OFF"), s.texts())
    ts.menu(s, "GAME ONLY")
    enter_pin(s, "1111")
    enter_pin(s, "4242")
    enter_pin(s, "4242")
    s.cmd("frames 3")
    check("GAME PIN ON", s.has("GAME PIN ON"), s.texts())
    s.press("A")
    s.cmd("frames 3")
    check("back in PINS: GAME PIN ON", s.has("GAME PIN") and s.has("ON") and [t for x, y, t in s.screen].count("OFF") == 3,
          s.texts())
    ts.menu(s, "GAME PIN")
    check("GAME PIN says it's on, offers TURN OFF", s.has("On: game only.") and s.has("TURN OFF"), s.texts())
    s.press("B")
    s.press("B")
    s.press("B")
    s.cmd("frames 2")
    ts.menu(s, "APPEARANCE")
    s.press("DOWN")
    s.press("DOWN")
    check("APPEARANCE has BRIGHTNESS (SYSTEM)", s.has("BRIGHTNESS") and s.has("SYSTEM"), s.texts())
    s.press("RIGHT")
    s.press("RIGHT")
    check("< > sets it: 2", s.has("2"), s.texts())
    data = s.data
    s.close()
    check("saved", json.load(open(os.path.join(data, "settings.json"))).get("brightness") == 2)


def test_two_cores():
    print("Argon2 on two cores: the same vault, timed in ABOUT")
    data = tempfile.mkdtemp(prefix="icsim-")
    pv.Vault(data).create("1357", " ".join(ABANDON), "signet", passphrase="")
    for one in (False, True, "slow"):
        if one == "slow":
            os.environ.pop("IC_SIM_ONE_CORE", None)
            os.environ["IC_SIM_SLOW_HELPER"] = "300"
        elif one:
            os.environ["IC_SIM_ONE_CORE"] = "1"
        s = ts.session(data)
        s.press("A")
        s.press("A")
        enter_pin(s, "1357")
        s.cmd("frames 2")
        opened = any("73c5da0a" in x for x in s.texts())
        ts.menu(s, "SETUP")
        ts.menu(s, "ABOUT")
        s.cmd("frames 2")
        cores = "on 1 core," if one else "on 2 cores,"
        about = " ".join(s.texts())
        check(f"opens the Cardputer's vault {cores[:-1]}; ABOUT says so, with the time split", opened and
              "Last unlock:" in about and cores in about and "PIN check" in about and "the rest" in about, about)
        if one == "slow":
            check("a helper core too slow to help isn't used (and ABOUT says why)",
                  "too slow to help" in about, about)
        elif one:
            check("one core by choice: no 'too slow' note", "too slow" not in about, about)
        s.close()
    os.environ.pop("IC_SIM_ONE_CORE", None)
    os.environ.pop("IC_SIM_SLOW_HELPER", None)


def test_new_bits():
    print("SEEDQR BACKUP, APPEARANCE › BOX COLOR, title straight to the PIN, the PSBT folder, the egg in 3D")
    from PIL import ImageChops
    import json
    s = ts.new_restored("1111")
    ts.menu(s, "SETUP")
    ts.menu(s, "BACKUP")
    ts.menu(s, "SEEDQR BACKUP")
    enter_pin(s, "1111")
    s.cmd("frames 2")
    check("SEEDQR: the signer's screen", s.has("SEEDQR") and s.has("25x25 grid.") and s.has("IS your seed:"), s.texts())
    digits = sub_qr_text(s)
    check("the bottom screen's QR is the Standard SeedQR", digits == "0000" * 11 + "0003", digits)
    import qrcode
    q = qrcode.QRCode(border=0, error_correction=qrcode.constants.ERROR_CORRECT_L, version=2)
    q.add_data(digits)
    q.make(fit=False)
    want = q.get_matrix()
    cv = ts.canvas(s)
    n, mod = 25, 5
    y0 = 14 + ((170 - 14) - (n + 2) * mod) // 2
    got = [[cv.getpixel((8 + (x + 1) * mod + 2, y0 + (y + 1) * mod + 2)) != cv.getpixel((8, y0)) for x in range(n)]
           for y in range(n)]
    same = sum(got[y][x] == want[y][x] for y in range(n) for x in range(n) if x % 5 and y % 5)
    total = sum(1 for y in range(n) for x in range(n) if x % 5 and y % 5)
    check("the same matrix as the Cardputer's (python-qrcode)", same == total, (same, total))
    s.press("A")
    s.press("B")
    data = s.data
    # appearance
    ts.menu(s, "APPEARANCE")
    check("APPEARANCE: BOX COLOR CLASSIC", s.has("BOX COLOR") and s.has("CLASSIC"), s.texts())
    before = ts.canvas(s)
    s.press("RIGHT")
    s.cmd("frames 2")
    after = ts.canvas(s)
    check("< >: EMERALD, the boxes turn green", s.has("EMERALD") and after.getpixel((160, 90)) != before.getpixel((160, 90)) and
          after.getpixel((160, 90))[1] > after.getpixel((160, 90))[2], (before.getpixel((160, 90)), after.getpixel((160, 90))))
    check("saved as the Cardputer saves it", json.load(open(os.path.join(data, "settings.json")))["box_color"] == [24, 140, 88])
    for _ in range(8):
        s.press("RIGHT")
    check("... round to CUSTOM", s.has("CUSTOM") and s.has("A opens the color sliders."), s.texts())
    s.press("A")
    check("the sliders", s.has("RED") and s.has("GREEN") and s.has("BLUE"), s.texts())
    s.press("RIGHT")
    s.press("RIGHT")
    s.press("A")
    s.cmd("frames 2")
    cfg = json.load(open(os.path.join(data, "settings.json")))
    check("kept: CUSTOM, the colour saved", cfg.get("box_choice") == "CUSTOM" and cfg.get("box_custom") == [56, 40, 96] and
          s.has("CUSTOM"), cfg)
    s.press("B")
    s.press("B")
    ts.menu(s, "SETUP")
    ts.menu(s, "SECURITY")
    ts.menu(s, "PINS")
    ts.menu(s, "CHANGE PIN")
    s.cmd("frames 2")
    win = ts.canvas(s).getpixel((160, 60))
    check("Sir Signer's screens keep the classic blue", win[2] > win[0] and win[2] > win[1], win)
    s.close()
    # the title, straight to the PIN; the colour is still there
    s = ts.session(data)
    s.press("A")
    check("title: straight to ENTER PIN", s.has("ENTER PIN"), s.texts())
    s.press("A")
    check("an extra A only shows the key cursor (types nothing)", not s.has("*"), s.texts())
    enter_pin(s, "1111")
    check("opens", any("73c5da0a" in x for x in s.texts()), s.texts())
    # SIGN PSBT FILE with no files: the 3DS's folder
    ts.menu(s, "SEND")
    ts.menu(s, "SIGN PSBT FILE")
    check("NO PSBT FILES points to /3ds/InsertCoin/psbt/", "/3ds/InsertCoin/psbt/" in " ".join(s.texts()) and
          "/switch" not in " ".join(s.texts()), s.texts())
    s.close()
    # the easter egg, in 3D
    s = display_session(2)
    s.cmd("frames 3")
    for k in ["UP", "UP", "DOWN", "DOWN", "LEFT", "RIGHT", "LEFT", "RIGHT", "B"]:
        s.press(k)
    s.press("A")
    s.press("PLUS")
    s.cmd("frames 3")
    check("the egg", s.has("ALL YOUR KEYS ARE BELONG"), s.texts())
    s.cmd("slider 1.0")
    l, r = eyes(s)
    hero = shift_of(l, r, (168 + 8, 35 + 30, 168 + 56, 35 + 90))
    panel = shift_of(l, r, (44, 35 + 60, 70, 35 + 70))
    text = shift_of(l, r, (62, 35 + 130, 200, 35 + 150))
    check("the heroes come out, the panel goes back, the words stay on the screen",
          hero < 0 and panel > 0 and text == 0, (hero, panel, text))
    s.close()


def test_switch_tie():
    print("the Switch ties its vaults too (build/vaultcli: the Switch's vault code)")
    import subprocess
    import json
    data = tempfile.mkdtemp(prefix="icsim-")
    cli = str(harness.ROOT / "build" / "vaultcli")
    env = dict(os.environ, IC_ARGON_T="1", IC_ARGON_M_KIB="1024", IC_SIM_CONSOLE="switch-A")
    out = subprocess.run([cli, data, "create", "1111", "signet", " ".join(ABANDON), ""], capture_output=True, text=True, env=env)
    se = json.load(open(os.path.join(data, "seed.vault"))).get("se") or {}
    check("a Switch vault is tied to the Switch", se.get("kind") == "switch" and se.get("serial") == "switch", (se, out.stdout))
    run = lambda e: subprocess.run([cli, data, "unlock", "1111"], capture_output=True, text=True,
                                   env=dict(env, IC_SIM_CONSOLE=e)).stdout
    check("opens on the same Switch", "result=OK" in run("switch-A"), run("switch-A"))
    check("another Switch: BOUND, nothing counted", "result=BOUND" in run("switch-B") and
          pv.Vault(data).info()["tries_left"] == 10, run("switch-B"))
    try:
        pv.Vault(data).unlock("1111")
        check("the Cardputer refuses it", False)
    except Exception as e:
        check("the Cardputer refuses it without counting a try", type(e).__name__ == "ChipMissing", repr(e))
    os.environ["IC_SIM_CONSOLE"] = "switch-A"
    s = ts.session(data)
    s.press("A")
    enter_pin(s, "1111")
    s.cmd("frames 2")
    check("a 3DS: TIED TO A SWITCH, nothing counted", s.has("TIED TO A SWITCH") and
          s.has("Nothing was counted as a wrong PIN."), s.texts())
    s.close()
    os.environ["IC_SIM_CONSOLE"] = ""


SWITCH_TESTS = ("test_menus_and_keyboard", "test_dice_only_and_quiz_miss", "test_mashing",
                "test_restore_lock_unlock", "test_passphrase_asked", "test_cardputer_vault", "test_pins",
                "test_ten_wrong", "test_auto_lock", "test_receive", "test_wallets", "test_networks",
                "test_wipe_clears_app_data", "test_export_watch_only", "test_sign_psbt", "test_quit")

if __name__ == "__main__":
    tests = [test_layout, test_3d, test_camera_seed, test_top_qr, test_scan_payment_request, test_scan_address_tab,
             test_scan_psbt_bbqr_and_ur, test_scan_tx_offline, test_scan_seedqr, test_vault_too_big, test_console_bound,
             test_pins_status_and_brightness, test_two_cores,
             test_new_bits, test_switch_tie]
    only = sys.argv[1:]
    if not only or "switch" in only:
        tests += [getattr(ts, n) for n in SWITCH_TESTS]
    if only and "switch" not in only:
        tests = [t for t in tests if t.__name__ in only]
    for t in tests:
        try:
            t()
        except AssertionError as e:
            ts.failed += 1
            print(f"  FAIL {t.__name__}: {e}")
    print(f"{ts.passed}/{ts.passed + ts.failed} passed")
    sys.exit(1 if ts.failed else 0)
