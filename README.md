# Insert Coin Modern: the shared core

The code the **Switch** and **3DS** editions of Insert Coin share: the
wallet, the screens, the vault, the signer, the network code, the sounds,
the PC simulator and the tests. The Cardputer Zero app, rewritten in C.

Insert Coin comes in three families, each made for its hardware:

| Family | Repo | What it is |
|---|---|---|
| Cardputer Zero (the original) | [Insert-Coin](https://github.com/Revolution81/Insert-Coin) | The full wallet, with a secure chip |
| **Modern consoles** | **this repo** + Insert-Coin-Switch + Insert-Coin-3DS | The full wallet in C: vault, online mode, PSBT signing |
| Retro consoles | [Insert-Coin-Retro](https://github.com/Revolution81/Insert-Coin-Retro) | Stateless wallets: NES, SNES, Genesis, Game Boy/Color, GBA |

The editions themselves are built and released from their own repos, which
have this one as a submodule in `engine/`:

| Repo | Builds | Platform layer |
|---|---|---|
| [Insert-Coin-Switch](https://github.com/Revolution81/Insert-Coin-Switch) | `InsertCoin.nro` (Homebrew Menu) | `src/plat_nx.c` (libnx) |
| [Insert-Coin-3DS](https://github.com/Revolution81/Insert-Coin-3DS) | `InsertCoin.3dsx` + `InsertCoin.cia` | `src/plat_3ds.c` (libctru) |

<table><tr>
<td align="center"><img src="docs/switch-home.png" width="380" alt="Switch edition"><br><sub>Switch edition</sub></td>
<td align="center"><img src="docs/3ds-home.png" width="230" alt="3DS edition"><br><sub>3DS edition (both screens)</sub></td>
</tr></table>

A change here reaches both editions when their repos move `engine/` to it
(`git -C engine pull && git add engine`), so they stay alike. What differs
by console is decided in `src/plat.h` (`IC_SWITCH` / `IC_3DS`), and the
3DS-only parts (second screen, camera, 3D) are behind `IC_3DS`.

## Build

`common.mk` lists the shared sources for the editions' Makefiles. Here:

    make sim        # build/icsim: the PC simulator in the Switch layout, plus the test CLIs
    make sim3ds     # build/icsim3ds: the 3DS layout (two screens, camera, 3D)
    make art CARDPUTER=/path/to/Insert-Coin   # regenerate src/art.c (and build/icon.jpg)

The version (`src/version.h`) is shared: both editions carry the same number.

## Test

With the Cardputer app's Python environment (Pillow, embit, argon2-cffi,
cryptography) plus zxing-cpp (to read QR codes off the screen):

    make sim sim3ds
    python3 tests/cp_reference.py /path/to/Insert-Coin build/ref
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_vault.py    # 38 checks
    python3 tests/test_keys.py                                    # 44 checks
    python3 tests/test_psbt.py                                    # 45 checks
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_switch.py   # 168 checks
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_online.py   # 69 checks
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_guards.py   # 49 checks
    CARDPUTER=/path/to/Insert-Coin python3 tests/test_sound.py    # 38 checks (numpy)

`test_vault.py` puts the C vault against `core/vault.py`: files from either
open in the other, with duress, wipe and game PINs, passphrases, try
counting and wiping. `test_keys.py` puts the keys and addresses against
embit (the Cardputer's library) and the BIP84/BIP86 test vectors, on every
network, from the account's public key and from the seed.
`test_psbt.py` builds PSBTs the way Sparrow does and checks what the
Switch reads, refuses and signs against embit: every signature valid, the
ECDSA ones byte-identical to embit's, nothing else in the PSBT changed.
`test_online.py` runs Online mode against a fake Electrum server
(tests/fake_electrum.py) that checks every signature it's sent the way a
node would: sync, the cap, payments (SegWit and Taproot), RBF, the outbox,
merging coins, the server setting and TLS (self-signed at home, a checked
certificate, an untrusted one refused).
`test_guards.py` plays through phase 6: each policy rule refusing a
payment, 2FA with codes made by the Cardputer's own core/policy.py, the
bypass PIN locking the policy, seed words and cap, the login countdown, and
the game PIN (game only and game + wipe) with COIN INVADERS played a little.
`test_sound.py` puts every sound against the Cardputer's ui/sound.py run
at 48 kHz (the same length and level; the noise-free ones sample for sample)
and checks on the simulator which sound plays where.
`test_switch.py` plays through the app: pixels against
the Cardputer's drawing, seeds against `core/seed.py` (given the same
"hardware" random bytes), fingerprints against embit, vault files against
`core/vault.py`, plus the keyboard, lock and unlock, wrong PINs and the
ten-tries wipe, every SETUP flow and auto lock; RECEIVE, CHECK ADDRESS and
the watch-only export against the Cardputer's screens, with their QR codes
decoded from the Switch's picture (zxing-cpp) and checked; CONFIRM SEND
against the Cardputer's screen, signing from the SD card, and the animated
QR's parts read back with the Cardputer's own BBQr collector.

The 3DS layout has its own suite, and runs the online, guards and sound
suites again on its two screens:

    CARDPUTER=/path/to/Insert-Coin python3 tests/test_3ds.py      # 255 checks
    CARDPUTER=/path/to/Insert-Coin python3 tests/on3ds.py tests/test_online.py

## Layout

```
src/theme.c     ui/theme.py in C: canvas, text, windows, lists, status bar, QR
src/art.c       generated: fonts, skies, title, sprites (tools/gen_art.py)
src/ui.c        screen stack, main loop, buttons -> events, 4x display
src/widgets.c   ui/widgets.py: menu, message, confirm, text entry, busy
src/kbd.c       the on-screen keyboard
src/vault.c     core/vault.py: the encrypted seed, the same file format
src/signer.c    the only code that holds the seed in memory
src/keys.c      BIP32, BIP84/86 addresses, bech32/bech32m (libsecp256k1)
src/watch.c     the watch-only wallet: accounts, receive index, labels (encrypted)
src/receive.c   RECEIVE, CHECK ADDRESS (signer), WALLETS
src/psbt.c      PSBTs: read, check against the seed, sign, write (BIP174/143/341)
src/sign.c      CONFIRM SEND (signer) for PSBT files and payments made here
src/net.c       TCP / TLS 1.2 (Mbed TLS) and the Electrum client
src/wallet.c    sync, balance, history, coins, building payments, RBF, outbox
src/online.c    MODE, NEW PAYMENT, COINS, HISTORY, SETUP › NETWORK
src/cacert.c    Mozilla's root certificates (tools/gen_cacert.py)
src/policy.c    the spending policy, TOTP, the bypass PIN (core/policy.py)
src/guards.c    SECURITY › PINS and LIMITS menus, SPENDING POLICY
src/arcade.c    COIN INVADERS (ui/arcade.py)
src/sound.c     the sounds, synthesized (ui/sound.py)
src/secure.c    the signer's screens: PIN, words, word entry, new wallet,
                restore, unlock, the PIN settings
src/home.c      home screen, SETUP
src/screens.c   title, welcome, start-up
src/settings.c  settings.json (no secrets)
src/sub.c       the second screen (3DS bottom): keyboard, big QR, the camera's picture, the title
src/camera.c    the camera's scan screen (3DS), QR decoding with quirc
src/scan.c      what a scanned QR means: BIP21, BBQr, UR (core/qr.py, core/ur.py)
src/plat_sim.c  the PC simulator for the tests (make sim3ds: the 3DS layout)
core/           the shared C Bitcoin core (BIP39, BIP32/84, bech32, secp256k1 maths)
third_party/    Argon2 (CC0), Mbed TLS (Apache 2.0), cJSON (MIT), QR Code generator (MIT),
                libsecp256k1 0.7.0 (MIT); src/cacert.c from certifi (MPL 2.0)
```

## Licence

Part of Insert Coin: the same licence as the Cardputer app (PolyForm Strict
1.0.0 with its extra permissions). Fonts: SIL Open Font License 1.1.
Third-party libraries keep their own licences (in `third_party/`).

## Donate

Insert Coin is free and made by one person. If it's useful to you, a
donation helps pay for the work, test devices and an outside security audit.
Bitcoin only, on-chain:

<p>
  <img src="docs/donate.svg" width="160" alt="QR code of the donation address">
</p>

```
bc1qca69hxsnkwtqn7j9wmjeyg5tutwx38rdwfzx8k
```
