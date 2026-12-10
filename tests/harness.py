"""Drive the Switch edition's PC simulator (build/switch/icsim).

Each command returns the text drawn on the last frame as (x, y, text)
tuples; see switch/plat_sim.c for the commands."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SIM = ROOT / "build" / "icsim"
# the font's extra characters (switch/gen_switch_art.py EXTRAS)
EXTRAS = {0x80 + i: c for i, c in enumerate("\u2660\u2665\u2666\u2663\u2190\u2192\u2713\u2022\u2191\u2193\u2715")}


class Sim:
    def __init__(self, path=SIM):
        self.rng = []
        self.sounds = []
        self.p = subprocess.Popen([str(path)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1, encoding="utf-8")
        self.screen = self._read()

    def _read(self):
        out = []
        for line in self.p.stdout:
            line = line.rstrip("\n")
            if line == "END":
                return out
            if line == "EXIT":
                self.exited = True
                return out
            if line.startswith("RNG "):
                _, n, hx = line.split(" ")
                self.rng.append(bytes.fromhex(hx))
                continue
            if line.startswith("SND "):
                self.sounds.append(line[4:])
                continue
            if line.startswith("T "):
                _, x, y, s = line.split(" ", 3)
                out.append((int(x), int(y), s))
        return out

    def cmd(self, c):
        self.p.stdin.write(c + "\n")
        self.p.stdin.flush()
        self.screen = self._read()
        return self.screen

    def press(self, keys, frames=3):
        return self.cmd(f"press {keys} {frames}")

    def tap(self, x, y, frames=3):
        return self.cmd(f"tap {x} {y} {frames}")

    def texts(self):
        return [s for _, _, s in self.screen]

    def has(self, s):
        return any(s in t for t in self.texts())

    def find(self, s):
        for x, y, t in self.screen:
            if s in t:
                return x, y, t
        return None

    def snap(self, png):
        from PIL import Image
        with tempfile.NamedTemporaryFile(suffix=".ppm", delete=False) as f:
            ppm = f.name
        self.cmd(f"snap {ppm}")
        Image.open(ppm).save(png)
        Path(ppm).unlink()

    def close(self):
        try:
            self.p.stdin.write("quit\n")
            self.p.stdin.flush()
        except BrokenPipeError:
            pass
        self.p.wait(timeout=10)
