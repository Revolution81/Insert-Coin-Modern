#!/usr/bin/env python3
"""Screenshots for the editions' READMEs, taken from the PC simulator.

    CARDPUTER=/path/to/Insert-Coin python3 tools/screenshots.py switch OUTDIR
    CARDPUTER=/path/to/Insert-Coin python3 tools/screenshots.py 3ds OUTDIR

A signet test wallet (the "abandon ... about" seed) with a few coins on a
fake Electrum server (tests/fake_electrum.py): title, PIN, home, receive,
history, the signer's CONFIRM SEND, SETUP and COIN INVADERS. The 3DS's are
both screens, top over bottom as on the console, plus the title in red-cyan
3D. Needs `make sim` / `make sim3ds` first.
"""
import os
import sys
import tempfile
from pathlib import Path

LAYOUT = sys.argv[1] if len(sys.argv) > 1 else "switch"
OUT = Path(sys.argv[2] if len(sys.argv) > 2 else "build/screens-" + LAYOUT)
OUT.mkdir(parents=True, exist_ok=True)

TESTS = Path(__file__).resolve().parent.parent / "tests"
sys.path.insert(0, str(TESTS))
os.environ["IC_SIM_NET"] = "1"
if LAYOUT == "3ds":
    import on3ds  # noqa: E402,F401  (the 3DS simulator and helpers)
import harness  # noqa: E402
import test_switch as T  # noqa: E402
import test_online as O  # noqa: E402
import fake_electrum as F  # noqa: E402
from PIL import Image  # noqa: E402


def grab(s, what="snap"):
    with tempfile.NamedTemporaryFile(suffix=".ppm", delete=False) as f:
        path = f.name
    s.cmd(f"{what} {path}")
    im = Image.open(path).convert("RGB")
    Path(path).unlink()
    return im


def save(s, name, frames=4):
    s.cmd(f"frames {frames}")
    if LAYOUT == "3ds":
        top, sub = grab(s, "snap"), grab(s, "sub")
        gap, pad = 8, 0
        im = Image.new("RGB", (top.width, top.height + gap + sub.height), (24, 24, 28))
        im.paste(top, (0, 0))
        im.paste(sub, ((top.width - sub.width) // 2, top.height + gap))
        im = im.resize((im.width * 2, im.height * 2), Image.NEAREST)
    else:
        im = grab(s)
    im.save(OUT / f"{name}.png")
    print("  ", name)


def funded():
    chain = F.Chain()
    chain.fund(O.spk(0, 0), 125000, 199990)
    chain.fund(O.spk(0, 1), 48000, 199995)
    chain.fund(O.spk(0, 2), 21000, 0)
    return chain


def main():
    # the title (and, on the 3DS, the title in 3D)
    s = T.session()
    s.cmd("frames 100")
    save(s, "1-title")
    if LAYOUT == "3ds":
        s.cmd("slider 1.0")
        s.cmd("frames 2")
        l, r = grab(s, "snap"), grab(s, "snapr")
        ana = Image.merge("RGB", (l.convert("L"), r.convert("L"), r.convert("L")))
        ana.resize((ana.width * 2, ana.height * 2), Image.NEAREST).save(OUT / "9-title-3d-red-cyan.png")
        print("   9-title-3d-red-cyan")
    s.close()

    # unlocking, then the wallet
    chain = funded()
    data = tempfile.mkdtemp(prefix="icsim-")
    T.pv.Vault(data).create("1111", " ".join(T.ABANDON), "signet", passphrase="")
    srv, port, _ = F.serve(chain)
    import json
    json.dump({"network": "signet", "auto_lock_s": 0, "online": True, "server": f"tcp://127.0.0.1:{port}"},
              open(os.path.join(data, "settings.json"), "w"))
    s = T.session(data)
    s.press("A")
    s.cmd("frames 6")
    T.type_text(s, "11")                         # two gems lit
    save(s, "2-pin")
    T.type_text(s, "11")
    s.press("PLUS")
    s.cmd("frames 20")
    save(s, "3-home")
    T.menu(s, "RECEIVE")
    save(s, "4-receive")
    O.home(s)
    T.menu(s, "HISTORY")
    save(s, "5-history")
    O.home(s)
    O.set_cap(s, 100000)                         # the online cap: 100,000 sats a day
    O.pay(s, O.PAYEE_ADDR, "15000")
    s.cmd("frames 10")
    save(s, "6-confirm-send")
    O.home(s)
    T.menu(s, "SETUP")
    save(s, "7-setup")
    O.home(s)

    # COIN INVADERS, behind a game PIN
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "PINS")
    T.menu(s, "GAME PIN")
    T.menu(s, "GAME ONLY")
    T.enter_pin(s, "1111")
    T.enter_pin(s, "4242")
    T.enter_pin(s, "4242")
    O.home(s)
    s.press("Y")
    s.press("A")
    T.enter_pin(s, "4242")
    s.cmd("frames 30")
    s.press("A")
    for _ in range(12):
        s.press("A", 6)
        s.press("RIGHT", 10)
    save(s, "8-coin-invaders", frames=2)
    s.close()


if __name__ == "__main__":
    main()
