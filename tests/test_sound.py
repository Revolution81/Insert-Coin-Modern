#!/usr/bin/env python3
"""Sound: src/sound.c's waveforms against the Cardputer's own ui/sound.py
(run at the Switch's 48 kHz), and, on the simulator, which sound plays where:
the fanfare on PRESS A, the boop in the app's menus (never on the signer's
screens or the title), SETUP › SOUND off and on, the secret code and its
screen, and COIN INVADERS' shots and explosions.

    CARDPUTER=/path/to/Insert-Coin python3 tests/test_sound.py
"""
import os
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import test_switch as T  # noqa: E402

check = T.check
ROOT = HERE.parent


def c_sounds():
    d = tempfile.mkdtemp(prefix="icsnd-")
    subprocess.run(["make", "-C", str(ROOT), "-s", "build/soundcli"], check=True)
    subprocess.run([str(ROOT / "build" / "soundcli"), d], check=True, capture_output=True)
    out = {}
    for name in ("fanfare", "secret", "ui_move", "game_shot", "game_boom", "game_hit"):
        with wave.open(os.path.join(d, name + ".wav")) as w:
            out[name] = (w.getframerate(), np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(float))
    return out


def py_sound(name):
    from ui import sound
    sound.RATE = 48000                     # the recipes, at the Switch's rate
    fn = {"fanfare": sound._fanfare, "secret": sound._secret, "ui_move": sound._ui_move,
          "game_shot": sound._game_shot, "game_boom": sound._game_boom, "game_hit": sound._game_hit}[name]
    return np.array(fn(), float)


def peak_freq(x, rate):
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x))))
    return np.fft.rfftfreq(len(x), 1 / rate)[np.argmax(spec)]


def centroid(x, rate):
    spec = np.abs(np.fft.rfft(x))
    f = np.fft.rfftfreq(len(x), 1 / rate)
    return float((spec * f).sum() / spec.sum())


def test_waveforms():
    print("waveforms against the Cardputer's ui/sound.py")
    cs = c_sounds()
    for name, (rate, c) in cs.items():
        p = py_sound(name)
        check(f"{name}: 48 kHz, same length ({len(c)} samples)", rate == 48000 and len(c) == len(p), (len(c), len(p)))
        level = 0.55 if name.startswith(("ui_", "game_")) else 0.89
        check(f"{name}: level {level}", abs(np.max(np.abs(c)) / 32000 - level) < 0.01, np.max(np.abs(c)) / 32000)
        n = min(len(c), len(p))
        cn, pn = c[:n] / np.max(np.abs(c)), p[:n] / np.max(np.abs(p))
        if name in ("ui_move", "secret"):          # no noise in these: the same samples
            corr = np.corrcoef(cn, pn)[0, 1]
            check(f"{name}: the same waveform (correlation {corr:.4f})", corr > 0.999, corr)
        else:                                      # noise differs; the notes and shape don't
            if name == "game_boom":                # mostly noise: where its energy sits
                fc, fp = centroid(cn, 48000), centroid(pn, 48000)
                check(f"{name}: spectral centre {fc:.0f} Hz (Python {fp:.0f})", abs(fc - fp) / fp < 0.1, (fc, fp))
            else:
                fc, fp = peak_freq(cn, 48000), peak_freq(pn, 48000)
                check(f"{name}: main tone {fc:.0f} Hz (Python {fp:.0f})", abs(fc - fp) < 30, (fc, fp))
            ec = np.convolve(np.abs(cn), np.ones(480) / 480, "same")
            ep = np.convolve(np.abs(pn), np.ones(480) / 480, "same")
            corr = np.corrcoef(ec, ep)[0, 1]
            check(f"{name}: the same loudness over time ({corr:.3f})", corr > 0.95, corr)


def test_where():
    print("which sound plays where (simulator)")
    s = T.session()
    s.cmd("frames 3")
    s.press("A")
    check("PRESS A: the fanfare", s.sounds == ["fanfare"], s.sounds)
    s.sounds.clear()
    s.press("DOWN")
    s.press("A")
    check("app menus boop (move, A)", s.sounds == ["ui_move", "ui_move"], s.sounds)
    s.close()
    s = T.new_restored("1111")
    s.sounds.clear()
    s.press("A")
    s.press("Y")                               # lock
    s.press("A")                               # LOCKED: unlock
    pre = list(s.sounds)
    T.type_text(s, "1")
    check("the signer's PIN screen is silent", s.sounds == pre, s.sounds)
    for _ in range(3):
        s.press("B", 1)
    s.press("PLUS")
    s.close()
    s = T.new_restored("1111")
    T.menu(s, "SETUP")
    for _ in range(6):
        s.press("DOWN", 1)
    s.sounds.clear()
    s.press("RIGHT")
    check("SETUP › SOUND OFF", s.has("OFF"), s.texts())
    s.sounds.clear()
    s.press("DOWN")
    s.press("UP")
    check("off: no boops", s.sounds == [], s.sounds)
    s.press("RIGHT")
    check("on again: a boop to say so", "ui_move" in s.sounds and s.has("ON"), (s.sounds, s.texts()))
    import json
    s.press("RIGHT")
    st = json.load(open(os.path.join(s.data, "settings.json")))
    check("saved in settings.json", st.get("sound") is False, st)
    s.press("RIGHT")
    s.close()


def test_secret_and_game():
    print("the secret code and COIN INVADERS")
    s = T.session()
    s.cmd("frames 3")
    for k in ("UP", "UP", "DOWN", "DOWN", "LEFT", "RIGHT", "LEFT", "RIGHT", "B", "A"):
        s.press(k, 1)
    check("the code's A doesn't start", s.sounds == [] and s.has("PRESS A") or s.sounds == [], s.sounds)
    s.press("PLUS")
    check("then + (START): the secret jingle", s.sounds == ["secret"], s.sounds)
    check("and the heroes' screen", s.has("SIR SIGNER:") and s.has("ALL YOUR KEYS ARE BELONG"), s.texts())
    s.press("A")
    check("any button: back to the title, quietly", s.sounds == ["secret"] and s.has("PRESS A") or
          any("EDITION" in t for t in s.texts()), s.texts())
    s.press("UP")
    s.press("PLUS")
    check("+ alone still leaves the app", getattr(s, "exited", False))
    data = tempfile.mkdtemp(prefix="icsim-")
    T.pv.Vault(data).create("1111", " ".join(T.ABANDON), "signet", passphrase="")
    s = T.session(data)
    s.press("A")
    s.press("A")
    T.enter_pin(s, "1111")
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "PINS")
    T.menu(s, "GAME PIN")
    T.menu(s, "GAME ONLY")
    T.enter_pin(s, "1111")
    T.enter_pin(s, "4242")
    T.enter_pin(s, "4242")
    for _ in range(8):                          # back home
        if s.has("RECEIVE") and s.has("SETUP"):
            break
        s.press("PLUS")
    s.press("Y")
    s.press("A")
    T.enter_pin(s, "4242")
    s.sounds.clear()
    s.press("A")
    check("starting the game: no boop", s.sounds == [], s.sounds)
    for i in range(16):
        s.press("A", 1)
        s.cmd("frames 40")
        s.cmd(f"hold {'LEFT' if i % 2 else 'RIGHT'} 3")
    check("shots", "game_shot" in s.sounds, s.sounds)
    check("explosions", "game_boom" in s.sounds, s.sounds)
    check("only game sounds", set(s.sounds) <= {"game_shot", "game_boom", "game_hit"}, set(s.sounds))
    s.close()


if __name__ == "__main__":
    sys.path.insert(0, str(T.CP))
    for t in (test_waveforms, test_where, test_secret_and_game):
        try:
            t()
        except AssertionError as e:
            T.failed += 1
            print(f"  FAIL {t.__name__}: {e}")
    print(f"{T.passed}/{T.passed + T.failed} passed")
    sys.exit(1 if T.failed else 0)
