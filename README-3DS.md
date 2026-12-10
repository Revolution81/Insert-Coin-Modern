<h1 align="center">Insert Coin: 3DS Edition</h1>

<p align="center">
  <b>The Cardputer Zero wallet on the Nintendo 3DS, with the camera and 3D.</b><br>
  The Switch edition's code, on the 3DS's two screens. Homebrew (.3dsx) for the Homebrew Launcher.
</p>

> [!WARNING]
> **v0.7.9: every phase of the Switch edition, plus the camera, 3D and a
> vault tied to the console.** Run on a real old 3DS: the camera, layout and
> keyboard are confirmed there. Not yet confirmed on the console: the faster
> drawing, the two-core unlock, brightness and the network after the stack
> fix. Use signet or testnet.

## What's different on a 3DS

**Two screens.** The app is on the **top screen**, filling it. SETUP ›
APPEARANCE › SCREEN (< > changes it) picks how: **FILL** the whole
screen (the default), **FIT** (same shape as the Cardputer, thin bars above
and below) or **SHARP** (pixel for pixel, framed). Scaling is by area, so
pixels stay crisp and even. The
bottom (touch) screen helps:

- **The keyboard**, always once you're past the title: the whole bottom
  screen, big keys for the stylus (or the buttons). Dimmed when there's
  nothing to type; it lights up when you are.
- **QR codes, big.** Whenever the top shows a QR (RECEIVE, the watch-only
  export, a signed PSBT's animated BBQr, the outbox), the bottom shows the
  same code as large as it fits. Phones and Sparrow's webcam read that one.
- **The camera's live picture** while scanning, to aim with.
- The title scene on the title screen.

Menus are worked with the buttons (the top screen isn't a touch screen).

**3D.** With the 3D slider up, the top screen has depth: the sky and the
stars are behind the screen (further at the top, nearer at the hills), the
menus, numbers and words sit exactly on the screen so they're sharp to
read, and on the title the INSERT COIN logo floats out with the coin in
front of it. In **COIN INVADERS** space is far back, the invaders' back
rows are behind the screen and they come closer as they descend; the
shields, your ship and its shots are in front, and explosions pop out.
**SENT!** throws a burst of coins out of the screen. Slider down (or a
2DS): flat. QR codes and the camera stay on the flat bottom screen, so 3D
never gets in the way of scanning.

**The camera.** The outer camera reads QR codes (quirc, in the app):

- **SEND › SCAN A QR**: whatever it is, the sensible thing. A payment
  request (`bitcoin:` with amount and label) goes straight to the amount; a
  PSBT, as one QR, animated **BBQr** or animated **UR** (Sparrow, Nunchuk,
  BlueWallet, Keystone...), goes to CONFIRM SEND, and once signed it's shown
  back as an animated BBQr to scan into the wallet that made it; a signed
  transaction is broadcast (Online mode).
- **NEW PAYMENT**: R on the address field scans it.
- **RESTORE › SCAN SEEDQR**: SeedSigner's Standard SeedQR. **BACKUP ›
  SEEDQR BACKUP** shows yours (after your PIN), with the Cardputer's red
  5x5 guide lines for copying onto a SeedQR card, and big on the bottom
  screen to scan straight into another device.
- **SETUP › NETWORK › server**: R scans your node's connection QR.
- **New seeds mix in camera noise**: a few raw frames are hashed (sensor
  noise, even with the lens covered) and added to the seed recipe under the
  Cardputer's "camera" label. It only ever adds randomness: the 3DS's own
  hardware RNG is always in, and your dice, coins, cards or button mashing
  still go on top.

Parts can be scanned in any order and missed frames come round again; UR's
fountain-coded frames fill gaps too.

**The vault is tied to the console.** A wallet made (or restored) on a
3DS is locked with your PIN *and* a secret only that 3DS has: its
movable.sed (read from the console's NAND), its device ID and the config
service's console-unique hash, hashed together. So a copy of the SD card
can't have its PIN guessed on a PC: every guess also needs the console's
secret, and on the console itself the 10-tries wipe applies.

- The wipe deletes only Insert Coin's own files; games, saves and the
  system are never touched, and the console's secret is only ever *read*.
- The vault opens only on the 3DS it was made on. Another 3DS, the Switch
  or the Cardputer says so (ANOTHER 3DS / TIED TO A 3DS) **without counting
  a wrong PIN**. Your seed words restore the wallet anywhere, as always.
- A system format, a new movable.sed or a repaired motherboard would
  change the secret: restore from your words then.
- Vaults copied from the Switch or the Cardputer aren't tied (they still
  open everywhere); restore from your words on the 3DS to get the tie.

**A lighter vault.** Argon2 on a new vault uses 16 MiB in one pass (the
Switch and the Cardputer use 64 MiB, three passes): an old 3DS can't spare
64 MiB next to the app, and three passes made unlocking slow at 268 MHz.
One pass with as much memory as fits is what Argon2's RFC prefers. The
cost is kept in the vault, so vaults made before 0.7.5 unlock at their old
(slower) cost until you restore from your words. A 64 MiB vault copied from
the Switch or Cardputer doesn't fit an old 3DS: the app says so (TOO BIG
HERE) **without counting a wrong PIN**; restore from your words instead.

Argon2 runs on both of the 3DS's cores (three on a New 3DS): its four
lanes are shared out, so the result is exactly the same, only sooner.
An old 3DS's second core belongs to the system and lends an app only part
of its time, and a lane can't be split, so a slow helper makes everything
wait. Since v0.7.9 the app first races the cores for 20 ms and uses the
second one only if it keeps up; it also stops using it part way if it falls
behind. SETUP › ABOUT shows the last unlock's time split into the PIN check
and the rest, and says if the other core was too slow.

Also quicker since v0.7.9: the seed's PBKDF2 (about twice as fast), the
wallet's address keys kept in its sealed cache instead of worked out again
at every unlock, and the home screen no longer reads the SD card every frame
(that was the cursor lag there).
SETUP › ABOUT shows how long the last unlock took and on how many cores.

**SETUP › APPEARANCE** also has **BOX COLOR** (CLASSIC, EMERALD, GRAPE,
RUBY, SUNSET, TEAL, ROSE, SLATE, MIDNIGHT, or CUSTOM with red/green/blue
sliders, as on the Cardputer; Sir Signer's screens stay classic blue) and
**BRIGHTNESS**, which sets both backlights, 1 to 5 as in
the HOME menu, or SYSTEM to leave them alone. Power-saving mode (HOME menu
settings) also dims the screens.

## Controls

| Cardputer | 3DS |
|---|---|
| F Z X C (move) | d-pad, or the circle pad up/down |
| OK | A |
| DEL (back) | B |
| HOME | START (on the title: leave the app) |
| L (lock, on home) | Y |
| W (wallets, on home) | X |
| N / L / V (receive: new, label, verify) | X / Y / SELECT |
| TAB (amount: units; address: scan; words: first match) | R |
| refresh (home, Online) | SELECT |
| keyboard: symbols | L |
| keyboard: cursor left / right | circle pad left / right (New 3DS: ZL / ZR too) |
| COIN INVADERS: Z / C move, OK fire, hold HOME | d-pad move, A or R fire, hold START |

Typing: the keyboard on the bottom screen, by stylus or buttons (d-pad
picks a key, A types it; B delete, Y space, X shift, L symbols, START OK).

## Install

1. A 3DS with custom firmware (Luma3DS) and the Homebrew Launcher.
2. Copy `InsertCoin.3dsx` to `/3ds/` on the SD card.
3. For sound: `/3ds/dspfirm.cdc` (made by the **DSP1** homebrew, once).
   Without it everything works, silently.
4. Open it from the Homebrew Launcher. Its files live in
   `/3ds/InsertCoin/` (the vault, settings, `psbt/` for PSBT files).

Run it from the Homebrew Launcher started as an application (the usual
way with Luma3DS), not from an applet: applets get much less memory.

## Honest notes

Everything in the Switch edition's notes holds here too (one program, not
separate processes; a copied SD card is protected by Argon2 alone; a hot
wallet on a games console). On top of that:

- **Tying the vault to the console raises the bar; it isn't a secure
  chip.** Someone with the SD card *and* your friend code (or a Mii QR)
  can work out movable.sed with a GPU in hours (the "seedminer" method
  people use to mod consoles); the device ID isn't on the card and still
  has to be guessed with every PIN. Someone with the console and modding
  know-how can read all of it. A longer PIN, or a passphrase asked at every
  unlock, protects against both.
- **16 MiB, one pass of Argon2 is weaker than 64 MiB, three passes**
  against anyone who gets that far.
- **2.4 GHz Wi-Fi with WEP/WPA2 only**, and TLS on a 268 MHz ARM11 is slow:
  the first sync takes a while. Vault mode with QR codes (Sparrow on a
  computer makes the payment, the 3DS signs it by camera) is the 3DS's best
  use.
- **Rosalina (Luma's menu) can take screenshots**, and the app can't stop
  it. The app blanks both screens when you press HOME or close the lid, so
  the HOME menu's picture of the app is empty.
- The 3DS's clock is whatever it's set to: phone 2FA needs it right.
- Camera frames never leave the app; quirc only sees pixels, and what it
  reads goes through the same checks as the Cardputer's scanner.

## Build and test

    make 3ds         # build/InsertCoin.3dsx (devkitARM + libctru)
    make sim3ds      # build/icsim3ds: the 3DS layout on the PC, with a camera
                     # that plays pictures

    CARDPUTER=/path/to/Insert-Coin python3 tests/test_3ds.py    # 255 checks
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_scan.py   # 66 checks

`tests/on3ds.py tests/test_online.py` (or test_guards, test_sound) runs
those suites on the 3DS layout too.

`test_scan.py` puts the C QR reader (src/scan.c: BIP21, BBQr with hex,
base32 and deflate, UR with fountain codes) against the Cardputer's
core/qr.py and core/ur.py: the same codes, the same results or errors,
plus 300 junk codes. `test_3ds.py` runs the Switch edition's play-through
on the 3DS layout, then the 3DS's own: the screens, the bottom screen's QR read
back with zxing, the 3D (each eye's picture: the logo out, the sky in,
the menus on the screen, the slider), seeds with camera noise against core/seed.py, payment
requests, PSBTs as animated BBQr and UR scanned, signed and read back off
the bottom screen with the Cardputer's collector and checked with embit,
SeedQR, the too-big vault, and the console tie (its file format checked
from Python; another 3DS, an unreadable key, the Switch and the Cardputer
all refuse it without counting a try).

The Switch edition's own tests (test_switch, test_online, test_guards,
test_sound...) still pass unchanged on its build.

## New files

```
src/plat_3ds.c  the 3DS (libctru): both screens, buttons, touch, PS RNG,
                camera (CAMU), motion, battery, ndsp sound, soc sockets
src/sub.c       the bottom screen: keyboard, big QR, camera view, title
src/camera.c    the scan screen (ui/qrscreens.py ScanScreen), quirc
src/scan.c      what a QR means: BIP21, BBQr, UR + fountain, SeedQR, inflate
third_party/quirc/   QR decoding (ISC licence)
```
