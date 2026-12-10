"""Reference pictures from the Cardputer Zero app's own drawing code.

The Switch edition must draw the Cardputer's screens pixel for pixel. This
renders the same screens with the Cardputer's Python (ui/theme.py,
ui/widgets.py, ui/title.py) for tests/test_switch.py to compare against the
simulator's 320x170 canvas. Differences the Switch makes on purpose (button
names in hints, the edition label, no add-on icons) are drawn the Switch's
way here too, through small stand-ins, so the rest must match exactly.

Run with the Cardputer's Python environment (Pillow 12.3, as on the device):
    python3 tests/cp_reference.py /path/to/Insert-Coin OUTDIR
"""
import sys
from pathlib import Path


def main(cp, out):
    sys.path.insert(0, str(cp))
    from ui import theme as t
    from ui import title as ti
    from ui import widgets as w
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)

    class App:
        """just enough of app.App for screens to draw themselves"""
        def status_bar(self, img, d, screen):
            typing = {"shift": False} if screen.mode is w.Mode.TEXT else None
            t.status_bar(img, d, mode="VAULT", battery_frac=0.8, charging=False,
                         online=False, typing=typing, icons=())

    app = App()

    # every frame gets the signer's corner stamp last (console.compose)
    from PIL import Image as _I
    _save = _I.Image.save

    def save(im, path, *a, **k):
        im = im.copy()
        t.stamp(im, Path(str(path)).name.startswith("check"))   # the signer's screens: gold
        return _save(im, path, *a, **k)
    _I.Image.save = save

    # title, frame 0, coin step 0 (time 0), with the Switch's labels
    ti.EDITION_LABEL[""] = ("SWITCH EDITION", "orange")
    import re
    import core.version
    ver = re.search(r'IC_VERSION "(.*)"', (Path(__file__).resolve().parent.parent / "src" / "version.h").read_text())[1]
    core.version.VERSION = ver
    ti.VERSION = ver
    ti._cache.clear()
    img = ti.draw(1, now=0.0)                 # frame 1: no PRESS OK
    img.save(out / "title_f1_t0.png")
    from PIL import ImageDraw
    for step in range(len(ti.SPIN)):
        for f in (0, 1):
            im = ti.draw(1, now=step * ti.SPIN_S + 0.001)
            if f == 0:                        # the Switch says PRESS A, drawn the same way
                d = ImageDraw.Draw(im)
                d.fontmode = "1"
                t.text(d, (t.W // 2, 108), "PRESS A", t.BODY, "white", align="center")
            im.save(out / f"title_f{f}_s{step}.png")

    # welcome
    items = [("CREATE NEW WALLET", None), ("RESTORE FROM WORDS", None),
             ("NETWORK", None, "SIGNET", "cyan", lambda app, step: None)]
    m = w.MenuScreen("WELCOME", items, info=["Your keys. Your coins.", "Pick an option to begin."],
                     back=False)
    for sel in (0, 1, 2):
        m.sel = sel
        for f in (0, 1):
            m.render(app, f).save(out / f"welcome_sel{sel}_f{f}.png")

    # a message, a confirm
    msg = w.MessageScreen("NOT YET", ["Your PIN would lock the vault: the seed, encrypted on the SD card.", "",
                                      "The vault comes in phase 2. This build shows the screens and the keyboards."],
                          border="orange")
    for f in (0, 1):
        msg.render(app, f).save(out / f"message_f{f}.png")
    # RECEIVE and the signer's CHECK ADDRESS, abandon x11 about on signet
    from embit import bip32, bip39, script
    from embit.networks import NETWORKS
    from ui import flow as fl
    from ui import secure_flows as sf
    root = bip32.HDKey.from_seed(bip39.mnemonic_to_seed("abandon " * 11 + "about"))
    sig = NETWORKS["signet"]
    seg0 = script.p2wpkh(root.derive("m/84h/1h/0h/0/0")).address(sig)
    tr3 = script.p2tr(root.derive("m/86h/1h/0h/0/3")).address(sig)

    class Wallet:
        labels = {}

        def label(self, kind, ref):
            return self.labels.get(ref, "")

    app.wallet = Wallet()
    for name, addr, idx, lab in (("receive_seg0", seg0, 0, ""), ("receive_tr3", tr3, 3, "Alice")):
        Wallet.labels = {addr: lab} if lab else {}
        r = fl.ReceiveScreen()
        r.index, r.addr = idx, addr
        r.render(app, 0).save(out / f"{name}.png")
    (out / "receive_addrs.txt").write_text(f"{seg0}\n{tr3}\n")

    class Signer:
        def status_bar(self, img, d, screen):
            t.status_bar(img, d, mode="SIGNER", battery_frac=0.8, charging=False, online=False, icons=())
    chk = sf.AddressScreen(seg0, "ADDR #0")
    img = chk.render(Signer(), 0)
    img.save(out / "check_seg0.png")
    # EXPORT WATCH-ONLY's text side (the QR part is masked: mask patterns differ)
    from ui.qrscreens import AnimatedQRScreen
    desc = seedlib_desc = __import__("core.seed", fromlist=["x"]).public_descriptors(root, "signet")[0]
    desc = desc.replace("/0/*)", "/<0;1>/*)")
    key = desc[desc.index("(") + 1:desc.index("/<0;1>")]
    note = ["Public keys only:", "can watch, can't spend.", "Import in Sparrow as an", "airgapped wallet."]
    q = AnimatedQRScreen("DESCRIPTOR", [desc], note, views=[
        ("DESCRIPTOR", "DESCRIPTOR", [desc], note),
        ("XPUB", "XPUB", [key], ["Account key with its", "origin, for apps that", "want an xpub."])])
    q.render(app, 0).save(out / "watch_only.png")

    # CONFIRM SEND for tests/test_psbt.py's first PSBT (a payment and change)
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import test_psbt as tp
    chg = script.p2wpkh(root.derive("m/84h/1h/0h/1/4")).address(sig)
    vb = 10.5 + 2 * 68 + 2 * (9 + 22)
    summary = {"outputs": [{"address": tp.addr(tp.EXT), "sats": 70000, "kind": "send"},
                           {"address": chg, "sats": 39000, "kind": "change"}],
               "inputs": 2, "spend": 70000, "fee": 1000, "fee_rate": round(1000 / vb, 1),
               "warnings": [], "cap_ok": True, "cap": {"cap": 0, "spent": 0}}
    for f in (0, 1):
        cs = sf.ConfirmSendScreen(None, summary, title="CONFIRM SEND")
        cs.render(Signer(), f).save(out / f"check_confirm_f{f}.png")
        cs.sel = 0
        cs.render(Signer(), f).save(out / f"check_confirm_yes_f{f}.png")
    print("references ok")


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2])
