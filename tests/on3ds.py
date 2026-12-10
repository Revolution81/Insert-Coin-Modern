"""Run any of the Switch edition's play-through tests on the 3DS layout
(build/icsim3ds): taps at 1:1 on the bottom screen, the 3DS's key and
radio names.

    CARDPUTER=/path/to/Insert-Coin python3 tests/on3ds.py tests/test_online.py
"""
import runpy
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import harness  # noqa: E402

harness.SIM = harness.ROOT / "build" / "icsim3ds"
harness.Sim.__init__.__defaults__ = (harness.SIM,)
import test_switch as ts  # noqa: E402



def setup():
    """the 3DS layout: the canvas is on the top screen, which a real 3DS
    can't touch (the simulator's "ctap", in canvas pixels, can: to pick rows
    quickly); the keyboard fills the bottom screen, its text logged at
    y + 1000, tapped there"""
    def tap_canvas(s, x, y, frames=2):
        if y >= 1000:
            return s.tap(x, y - 1000, frames)
        return s.cmd(f"ctap {x} {y} {frames}")
    orig_tap_text = ts.tap_text

    def tap_text(s, text, miny=0, maxy=999):
        if miny == 84:                                # the keyboard's keys
            return orig_tap_text(s, text, 1000, 9999)
        return orig_tap_text(s, text, miny, maxy)
    ts.tap_canvas = tap_canvas
    ts.tap_text = tap_text
    ts.keys = lambda s: [t for x, y, t in s.screen if y >= 1000]
    ts.RNG_LINE = "Mixed in: 3DS RNG, CAMERA"
    ts.RADIO_HINT = "wireless off"
    ts.BTN_PLUS = "START"
    ts.KBD_HIDES = False


setup()

if __name__ == "__main__":
    script = sys.argv[1]
    sys.argv = [script] + sys.argv[2:]
    runpy.run_path(script, run_name="__main__")
