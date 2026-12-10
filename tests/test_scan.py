"""Scanned-QR checks: src/scan.c (through build/scancli) against the
Cardputer's core/qr.py and core/ur.py. Every code is fed to both; what
comes out (kind, address, amount, label, bytes, text, or the error) must
match. Animated codes go in shuffled, with repeats, and the UR fountain
parts (past the first N) are made with core/ur.py's own fragment chooser.

    CARDPUTER=../cardputer python3 tests/test_scan.py
"""
import base64
import os
import random
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.environ.get("CARDPUTER", os.path.join(ROOT, "..", "cardputer")))
from core import qr as cpqr          # noqa: E402
from core import ur as cpur          # noqa: E402

CLI = os.path.join(ROOT, "build", "scancli")
fails = 0
count = 0
rng = random.Random(81)


def check(name, cond, detail=""):
    global fails, count
    count += 1
    if cond:
        print(f"ok   {name}")
    else:
        fails += 1
        print(f"FAIL {name} {detail}")


def run_c(lines):
    out = subprocess.run([CLI], input="\n".join(lines) + "\n", capture_output=True, text=True, check=True).stdout
    return out.splitlines()


def c_result(lines):
    """(result tuple or None, [errors]) from the C collector"""
    res, errs = None, []
    for ln in run_c(lines):
        if ln.startswith("ADD"):
            parts = ln.split(" ", 3)
            if len(parts) > 3 and parts[3]:
                errs.append(parts[3])
        elif ln.startswith("RESULT "):
            k, a, s, lab, msg, data, text = ln[7:].split("|", 6)
            res = (k, a, int(s), lab, msg, data, text)
            break
    return res, errs


def py_result(lines):
    c = cpqr.Collector()
    errs = []
    for t in lines:
        c.add(t)
        if c.error:
            errs.append(c.error)
            c.error = ""
        if c.result:
            r = c.result
            sats = -1 if r.sats is None else r.sats
            return (r.kind, r.address, sats, r.label, r.message, r.data.hex(), r.text), errs
    return None, errs


def same(name, lines, expect_error=None):
    pr, pe = py_result(lines)
    cr, ce = c_result(lines)
    if expect_error is not None:
        check(name, cr is None and any(expect_error in e for e in ce), f"c={cr} {ce}")
        return
    check(name, pr == cr, f"\n  py={pr} {pe}\n  c ={cr} {ce}")


# ------------------------------------------------------------ single codes
ADDR = "bc1qar0srrr7xfkvy5l643lydnw9re59gtzzwf5mdq"
TADDR = "tb1qw508d6qejxtdg4y5r3zarvary0c5xw7kxpjzsx"
same("plain address", [ADDR])
same("signet address", [TADDR])
same("BIP21 amount + label", [f"bitcoin:{ADDR}?amount=0.0015&label=Coffee%20shop"])
same("BIP21 upper case", [f"BITCOIN:{ADDR.upper()}?amount=1"])
same("BIP21 + in label", [f"bitcoin:{ADDR}?label=Joe+Smith&message=for+lunch%21"])
same("BIP21 double-encoded label", [f"bitcoin:{ADDR}?label=%2541"])
same("BIP21 amount whole", [f"bitcoin:{ADDR}?amount=21"])
same("BIP21 amount .5", [f"bitcoin:{ADDR}?amount=.5"])
same("BIP21 blank amount ignored", [f"bitcoin:{ADDR}?amount=&label=x"])
same("BIP21 bad amount", [f"bitcoin:{ADDR}?amount=1e3"], expect_error="bad amount")
same("BIP21 9 decimals", [f"bitcoin:{ADDR}?amount=0.000000001"], expect_error="bad amount")
same("BIP21 other params", [f"bitcoin:{ADDR}?foo=bar&amount=0.1&req-x=1"])
same("lightning refused", ["lightning:lnbc1xyz"], expect_error="Lightning")
same("lnbc refused", ["LNBC20m1pvjluezpp5"], expect_error="Lightning")
psbt = b"psbt\xff" + bytes(rng.randrange(256) for _ in range(300))
same("base64 PSBT", [base64.b64encode(psbt).decode()])
same("hex PSBT", [psbt.hex()])
same("damaged base64 PSBT", ["cHNidP8B!!!"], expect_error="damaged PSBT")
same("seedqr 12", ["".join(str(rng.randrange(10)) for _ in range(48))])
same("seedqr 24", ["".join(str(rng.randrange(10)) for _ in range(96))])
same("text", ["hello there, general"])
same("whitespace stripped", ["   " + ADDR + "  \t"])
same("long text", ["x" * 2000])

# ------------------------------------------------------------------ BBQr
for kind, ftype, data in (("psbt", "P", psbt), ("tx", "T", bytes(rng.randrange(256) for _ in range(900))),
                          ("text", "U", ("hello " * 120).encode())):
    for comp in (True, False):
        frames = cpqr.bbqr_encode(data, ftype, max_chars=136, compress=comp)
        shuffled = frames[:] + rng.sample(frames, min(3, len(frames)))
        rng.shuffle(shuffled)
        same(f"BBQr {kind} {'Z' if comp and frames[0][2] == 'Z' else '2'} x{len(frames)}", shuffled)
hexframes = []
payload = psbt.hex().upper()
for i in range(0, len(payload), 200):
    hexframes.append(payload[i:i + 200])
n = len(hexframes)
hexframes = [f"B$HP{cpqr.B36[n // 36]}{cpqr.B36[n % 36]}{cpqr.B36[i // 36]}{cpqr.B36[i % 36]}{c}" for i, c in enumerate(hexframes)]
same("BBQr hex", list(reversed(hexframes)))
same("BBQr JSON", cpqr.bbqr_encode(b'{"a": 1}', "J", compress=False))
same("BBQr text that is an address", cpqr.bbqr_encode(ADDR.encode(), "U", compress=False))
frames = cpqr.bbqr_encode(psbt, "P", compress=False)
bad = frames[:]
bad[0] = bad[0][:10] + "1" + bad[0][11:]          # '1' isn't base32
same("BBQr damaged", bad, expect_error="damaged BBQr")
same("BBQr unsupported type", cpqr.bbqr_encode(b"zz", "X", compress=False), expect_error="unsupported BBQr type X")
other = cpqr.bbqr_encode(bytes(range(200)) * 3, "T", max_chars=136, compress=False)
mixed = frames[:1] + other + frames[1:]
same("BBQr switching animations", mixed)
# deflate with every window/level the encoders use, through the collector
for lvl in (1, 6, 9):
    for wbits in (-9, -10, -15):
        z = zlib.compressobj(level=lvl, wbits=wbits)
        raw = (b"The Times 03/Jan/2009 Chancellor " * 40) + bytes(rng.randrange(256) for _ in range(500))
        packed = z.compress(raw) + z.flush()
        out = run_c([f"inflate {packed.hex()}"])[0]
        check(f"inflate level {lvl} window {-wbits}", out == "INFLATE " + raw.hex(), out[:80])
z = zlib.compressobj(level=0, wbits=-15)
stored = z.compress(b"abc" * 100) + z.flush()
check("inflate stored", run_c([f"inflate {stored.hex()}"])[0] == "INFLATE " + (b"abc" * 100).hex())
check("inflate garbage", run_c(["inflate ffffffffffffffff"])[0] == "INFLATE FAIL")
check("inflate truncated", run_c([f"inflate {packed[:len(packed) // 2].hex()}"])[0] == "INFLATE FAIL")

# ------------------------------------------------------------------- UR
def ur_frames(payload, ur_type="crypto-psbt", max_fragment=85, extra=0):
    """pure parts from core/ur.py, then fountain parts made with its chooser"""
    pure = cpur.ur_encode(payload, ur_type, max_fragment)
    if len(pure) == 1:
        return pure
    message = cpur.cbor_encode(payload)
    flen = cpur.nominal_fragment_len(len(message), max_fragment)
    frags = [message[i:i + flen].ljust(flen, b"\x00") for i in range(0, len(message), flen)]
    ck = cpur.crc32(message)
    n = len(frags)
    out = list(pure)
    for seq in range(n + 1, n + 1 + extra):
        idx = cpur.choose_fragments(seq, n, ck)
        d = bytes(flen)
        for i in idx:
            d = cpur._xor(d, frags[i])
        out.append(f"ur:{ur_type}/{seq}-{n}/{cpur.bytewords_encode(cpur.cbor_encode([seq, n, len(message), ck, d]))}".upper())
    return out


same("UR single", ur_frames(psbt[:60]))
same("UR single lower case", [ur_frames(psbt[:60])[0].lower()])
frames = ur_frames(psbt)
same(f"UR multi in order x{len(frames)}", frames)
rev = list(reversed(frames))
same("UR multi reversed", rev)
same("UR psbt type", ur_frames(psbt, "psbt"))
same("UR bytes -> address", ur_frames(ADDR.encode(), "bytes"))
same("UR bytes -> text", ur_frames(("hello " * 50).encode(), "bytes"))
same("UR unsupported type", ur_frames(b"\x01\x02\x03" * 40, "crypto-account"))

# fountain: drop some pure parts, recover from mixed ones
big = b"psbt\xff" + bytes(rng.randrange(256) for _ in range(1500))
for trial in range(6):
    fr = ur_frames(big, extra=60)
    n = int(fr[0].split("/")[1].split("-")[1])
    pure, mixed = fr[:n], fr[n:]
    keep = rng.sample(pure, n - 1 - trial % 3)
    feed = keep + mixed
    rng.shuffle(feed)
    feed = feed + feed[:5]
    same(f"UR fountain recovery #{trial + 1} (dropped {n - len(keep)} of {n})", feed)

check("bad bytewords", c_result(["ur:crypto-psbt/zzzzzzzzzzzz"])[1][:1] == ["not bytewords"])
check("bad checksum", c_result(["ur:crypto-psbt/" + frames[0].split("/")[-1][:-2].lower() + "ae"])[1][:1] != [])
fr = ur_frames(psbt)
tampered = fr[:]
w = tampered[1].split("/")
body = cpur.bytewords_decode(w[2].lower())
part, _ = cpur.cbor_decode(body)
part[4] = bytes([part[4][0] ^ 1]) + part[4][1:]           # a fragment flipped, valid part checksum
w[2] = cpur.bytewords_encode(cpur.cbor_encode(part)).upper()
tampered[1] = "/".join(w)
same("UR message checksum failed", tampered, expect_error="UR message checksum failed")
same("UR then BBQr then UR", [fr[0], cpqr.bbqr_encode(b"x", "U", compress=False)[0], *fr])

# ----------------------------------------------------------- hostile codes
for i in range(300):
    junk = "".join(rng.choice("ur:/-0123456789abcdefghijklmnopqrstuvwxyzB$HZ2PTU") for _ in range(rng.randrange(1, 120)))
    run_c([junk, "ur:" + junk, "B$2P0100" + junk.upper(), "B$ZP0100" + junk.upper()])
check("300 random junk codes don't crash it", True)
fr = ur_frames(big, extra=10)
cut = [f[:rng.randrange(5, len(f))] for f in fr]
run_c(cut)
check("truncated UR parts don't crash it", True)

print(f"{count - fails}/{count} passed")
sys.exit(1 if fails else 0)
