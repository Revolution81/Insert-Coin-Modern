#!/usr/bin/env python3
"""Phase 6 on the PC simulator: the spending policy (per payment, per day,
cooldown, allow-list, max fee), phone 2FA with codes made by the Cardputer's
own core/policy.py, the bypass PIN (locks the policy, the seed words and
raising the cap), the login countdown, and the game PIN with COIN INVADERS.

    CARDPUTER=/path/to/Insert-Coin python3 tests/test_guards.py
"""
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
os.environ["IC_SIM_NET"] = "1"
import test_switch as T  # noqa: E402
import test_online as O  # noqa: E402
import fake_electrum as F  # noqa: E402
from core import policy as cp  # noqa: E402  (the Cardputer's)
from embit import ec, script  # noqa: E402
from embit.networks import NETWORKS  # noqa: E402

check = T.check
OTHER = script.p2wpkh(ec.PrivateKey(b"\x09" * 32).get_public_key()).address(NETWORKS["signet"])


def funded(*amounts):
    chain = F.Chain()
    for i, a in enumerate(amounts):
        chain.fund(O.spk(0, i), a, 199990 + i)
    s = O.wallet(chain)
    O.set_cap(s, 10_000_000)
    return s, chain


def item(s, label):
    """open a menu row, scrolling down to it if it's below the box"""
    for _ in range(12):
        if s.has(label):
            break
        s.press("DOWN", 1)
    T.menu(s, label)


def policy(s, *path):
    O.home(s)
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "LIMITS")
    T.menu(s, "SPENDING POLICY")
    for p in path:
        item(s, p)


def set_amount(s, item, value, pin="1111", bypass=None):
    policy(s, item)
    while s.has("SPACE") and any(t.isdigit() for t in s.texts() if 50 <= 0 or True) and False:
        pass
    for _ in range(14):                     # clear what's there (B on empty would leave)
        txt = [t for x, y, t in s.screen if 50 <= y <= 68 and t.isdigit()]
        if not txt:
            break
        s.press("B", 1)
    T.type_text(s, str(value))
    s.press("PLUS")
    if bypass:
        T.enter_pin(s, bypass)
    T.enter_pin(s, pin)


def right_of(s, label):
    row = [y for x, y, t in s.screen if t == label]
    return [t for x, y, t in s.screen if row and y == row[0] and t != label]


def confirm(s, addr, sats):
    O.home(s)
    O.pay(s, addr, sats)
    return O.joined(s)


def test_limits():
    print("spending policy: per payment, per day, cooldown, max fee")
    s, chain = funded(100000, 100000)
    set_amount(s, "PER PAYMENT", 10000)
    check("PER PAYMENT shown", right_of(s, "PER PAYMENT") == ["10,000"], s.texts())
    t = confirm(s, O.PAYEE_ADDR, "20000")
    check("over the per-payment limit: refused on the confirm screen",
          "OVER YOUR PER-PAYMENT LIMIT (10,000 SATS)" in t and s.has("--"), t)
    t = confirm(s, O.PAYEE_ADDR, "8000")
    check("under it: YES", s.has("YES"), t)
    s.press("DOWN")
    s.press("A")
    check("sent", s.has("SENT!"), s.texts())
    set_amount(s, "PER DAY", 12000)
    t = confirm(s, O.PAYEE_ADDR, "8000")
    check("per day: what's left today", "OVER TODAY'S LIMIT" in t and "SATS LEFT" in t, t)
    O.home(s)
    set_amount(s, "PER DAY", 0)
    policy(s, "COOLDOWN")
    T.menu(s, "10 MIN")
    T.enter_pin(s, "1111")
    check("COOLDOWN 10 MIN", right_of(s, "COOLDOWN") == ["10 MIN"], s.texts())
    t = confirm(s, O.PAYEE_ADDR, "8000")
    check("cooldown since the last payment", "COOLDOWN: WAIT 10 MIN" in t or "COOLDOWN: WAIT 11 MIN" in t, t)
    O.home(s)
    policy(s, "COOLDOWN")
    T.menu(s, "OFF")
    T.enter_pin(s, "1111")
    policy(s, "MAX FEE")
    for _ in range(4):
        s.press("B", 1)
    T.type_text(s, "3")
    s.press("PLUS")
    T.enter_pin(s, "1111")
    check("MAX FEE 3", right_of(s, "MAX FEE") == ["3 SAT/VB"], s.texts())
    t = confirm(s, O.PAYEE_ADDR, "8000")
    check("fee over your max", "FEE OVER YOUR MAX (3 SAT/VB)" in t, t)
    s.close()


def test_allow_list():
    print("allow-list")
    s, chain = funded(100000)
    policy(s, "ALLOWED ADDRESSES")
    T.menu(s, "ADD BY TYPING")
    T.type_text(s, O.PAYEE_ADDR)
    s.press("PLUS")
    T.enter_pin(s, "1111")
    check("address added", any("..." in t and "REMOVE" in s.texts() for t in s.texts()), s.texts())
    T.menu(s, "ALLOW-LIST")
    T.enter_pin(s, "1111")
    check("allow-list ON", right_of(s, "ALLOW-LIST") == ["ON"], s.texts())
    t = confirm(s, OTHER, "5000")
    check("another address refused", "ADDRESS NOT ON YOUR ALLOW-LIST" in t, t)
    t = confirm(s, O.PAYEE_ADDR, "5000")
    check("the allowed one: YES", s.has("YES") and "ALLOW-LIST" not in t, t)
    s.close()


def code_now(secret):
    return cp.totp(secret, int(time.time() // cp.STEP))


def test_totp():
    print("phone 2FA (codes from the Cardputer's core/policy.py)")
    s, chain = funded(100000)
    policy(s, "PHONE 2FA", "TURN ON")
    uri = T.qr_text(s)
    check("otpauth QR", uri.startswith("otpauth://totp/Insert%20Coin?secret=") and "issuer=Insert%20Coin" in uri, uri)
    secret = uri.split("secret=")[1].split("&")[0]
    check("a 32-character base32 secret", len(secret) == 32, secret)
    s.press("A")
    T.type_text(s, "000000" if code_now(secret) != "000000" else "111111")
    s.press("PLUS")
    check("a wrong code at setup", s.has("Wrong code: check the app's clock"), s.texts())
    for _ in range(6):
        s.press("B", 1)
    T.type_text(s, code_now(secret))
    s.press("PLUS")
    T.enter_pin(s, "1111")
    check("PHONE 2FA ON", s.has("PHONE 2FA ON"), s.texts())
    s.press("A")
    check("policy shows 2FA ON", right_of(s, "PHONE 2FA") == ["ON"], s.texts())
    confirm(s, O.PAYEE_ADDR, "5000")
    s.press("DOWN")
    s.press("A")
    check("YES asks for the code (signer)", s.has("Code from your phone:") and s.has("SIGNER"), s.texts())
    T.type_text(s, "123456" if code_now(secret) != "123456" else "654321")
    s.press("PLUS")
    check("a wrong code: stays, says so", s.has("Wrong 2FA code"), s.texts())
    for _ in range(6):
        s.press("B", 1)
    # wait for a fresh step: the setup used this one
    while int(time.time()) % 30 > 27:
        time.sleep(1)
    step = int(time.time() // 30)
    code = cp.totp(secret, step)
    T.type_text(s, code)
    s.press("PLUS")
    if s.has("Wrong 2FA code"):                    # the setup used this step: wait for the next
        while int(time.time() // 30) == step:
            time.sleep(1)
        for _ in range(6):
            s.press("B", 1)
        T.type_text(s, code_now(secret))
        s.press("PLUS")
    check("the right code: sent", s.has("SENT!"), s.texts())
    s.close()


def test_bypass():
    print("bypass PIN: the policy, seed words and cap locked")
    s, chain = funded(100000)
    policy(s, "BYPASS PIN", "SET ONE UP")
    T.enter_pin(s, "1111")
    T.enter_pin(s, "1111")
    check("must differ from your PIN", s.has("Must differ from your PIN"), s.texts())
    T.enter_pin(s, "8888")                    # a PIN screen clears itself after an error
    T.enter_pin(s, "8888")
    check("POLICY LOCKED", s.has("POLICY LOCKED"), s.texts())
    s.press("A")
    for _ in range(8):
        if s.has("BYPASS PIN"):
            break
        s.press("DOWN", 1)
    check("BYPASS PIN shows LOCKED", right_of(s, "BYPASS PIN") == ["LOCKED"], s.texts())
    O.home(s)
    T.menu(s, "SETUP")
    T.menu(s, "BACKUP")
    T.menu(s, "SHOW SEED WORDS")
    check("seed words refused while locked", s.has("POLICY LOCKED") and "showing the seed" in O.joined(s), s.texts())
    O.home(s)
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "LIMITS")
    T.menu(s, "ONLINE CAP")
    T.enter_pin(s, "1111")
    T.type_text(s, "99999999")
    s.press("PLUS")
    check("raising the cap refused while locked", s.has("POLICY LOCKED") and "raising the online cap" in O.joined(s), s.texts())
    s.press("A")
    policy(s, "PER PAYMENT")
    T.type_text(s, "5000")
    s.press("PLUS")
    check("a change asks for the BYPASS PIN first", s.has("BYPASS PIN"), s.texts())
    T.enter_pin(s, "7777")
    check("a wrong bypass PIN counts as a wrong PIN", s.has("Wrong PIN. 9 tries left"), s.texts())
    T.enter_pin(s, "8888")
    T.enter_pin(s, "1111")
    check("then your PIN: changed", right_of(s, "PER PAYMENT") == ["5,000"], s.texts())
    O.home(s)
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "PINS")
    T.menu(s, "CHANGE PIN")
    T.enter_pin(s, "1111")
    T.enter_pin(s, "8888")
    check("the bypass PIN can't become your PIN", s.has("That PIN is already in use"), s.texts())
    O.home(s)
    policy(s, "BYPASS PIN", "REMOVE")
    T.enter_pin(s, "8888")
    T.enter_pin(s, "1111")
    check("POLICY UNLOCKED", s.has("POLICY UNLOCKED"), s.texts())
    O.home(s)
    T.menu(s, "SETUP")
    T.menu(s, "BACKUP")
    T.menu(s, "SHOW SEED WORDS")
    check("seed words after unlocking the policy: asks the PIN", s.has("YOUR PIN"), s.texts())
    s.close()


def test_countdown():
    print("login countdown")
    s, chain = funded(1000)
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "PINS")
    T.menu(s, "LOGIN COUNTDOWN")
    T.menu(s, "CUSTOM")
    T.type_text(s, "1")
    s.press("PLUS")
    T.enter_pin(s, "1111")
    check("countdown set", s.has("LOGIN COUNTDOWN") and "Login countdown: 1 MIN." in O.joined(s), s.texts())
    s.press("A")
    check("PINS shows 1 MIN", right_of(s, "LOGIN COUNTDOWN") == ["1 MIN"], s.texts())
    O.home(s)
    s.press("Y")
    s.press("A")
    T.enter_pin(s, "1111")
    check("the right PIN: the countdown, not the wallet", s.has("01:00") and s.has("PIN accepted. The wallet opens")
          and not s.has("RECEIVE"), s.texts())
    s.press("PLUS")
    check("+ gives up: locked again", s.has("LOCKED"), s.texts())
    s.press("A")
    T.enter_pin(s, "1111")
    s.cmd("frames 1800")
    check("half way", s.has("00:30") or s.has("00:31") or s.has("00:29"), s.texts())
    s.cmd("frames 1900")
    check("then the wallet opens", s.has("RECEIVE") and s.has("1,000 sats"), s.texts())
    s.close()


def test_game_pin():
    print("game PIN and COIN INVADERS")
    s, chain = funded(1000)
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "PINS")
    T.menu(s, "GAME PIN")
    T.menu(s, "GAME ONLY")
    T.enter_pin(s, "1111")
    T.enter_pin(s, "4242")
    T.enter_pin(s, "4242")
    check("GAME PIN ON", s.has("GAME PIN ON") and f"hold {getattr(T, 'BTN_PLUS', '+')} to get" in O.joined(s), s.texts())
    O.home(s)
    s.press("Y")
    s.press("A")
    T.enter_pin(s, "4242")
    check("the game PIN opens COIN INVADERS", s.has("COIN") and s.has("INVADERS") and s.has("PRESS A TO START")
          or s.has("COIN") and s.has("INVADERS"), s.texts())
    check("nothing says wallet", not any(w in O.joined(s) for w in ("VAULT", "ONLINE", "SIGNER", "BTC")), s.texts())
    s.press("A")
    s.cmd("frames 30")
    check("playing: score and hi score", s.has("SCORE 000000") or any(t.startswith("SCORE") for t in s.texts()), s.texts())
    for i in range(16):                        # fire, wait for the shot, step aside
        s.press("A", 1)
        s.cmd("frames 40")
        s.cmd(f"hold {'LEFT' if i % 2 else 'RIGHT'} 3")
    scores = [t for t in s.texts() if t.startswith("SCORE")]
    check("shooting invaders scores", scores and scores[0] != "SCORE 000000", scores)
    s.cmd("hold PLUS 100")
    check("hold +: back to the lock screen", s.has("LOCKED"), s.texts())
    s.press("A")
    T.enter_pin(s, "1111")
    check("the wallet is untouched", s.has("1,000 sats"), s.texts())
    T.menu(s, "SETUP")
    T.menu(s, "SECURITY")
    T.menu(s, "PINS")
    T.menu(s, "GAME PIN")
    T.menu(s, "GAME + WIPE")
    T.enter_pin(s, "1111")
    T.enter_pin(s, "4343")
    T.enter_pin(s, "4343")
    check("GAME + WIPE on", s.has("GAME PIN ON") and "ERASES" in O.joined(s), s.texts())
    O.home(s)
    s.press("Y")
    s.press("A")
    T.enter_pin(s, "4343")
    check("game + wipe: the game", s.has("INVADERS"), s.texts())
    check("and the wallet is gone", not os.path.exists(os.path.join(s.data, "seed.vault")), os.listdir(s.data))
    s.cmd("hold PLUS 100")
    s.press("A")
    check("afterwards a first start", s.has("CREATE") or s.has("NEW WALLET") or s.has("RESTORE"), s.texts())
    s.close()


if __name__ == "__main__":
    for t in (test_limits, test_allow_list, test_totp, test_bypass, test_countdown, test_game_pin):
        try:
            t()
        except AssertionError as e:
            T.failed += 1
            print(f"  FAIL {t.__name__}: {e}")
    print(f"{T.passed}/{T.passed + T.failed} passed")
    sys.exit(1 if T.failed else 0)
