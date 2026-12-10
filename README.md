<h1 align="center">Insert Coin: Switch Edition</h1>

> There's a **3DS edition** too, from the same code, with QR scanning by
> camera, 3D, and the bottom screen for the keyboard and big QR codes: see
> [README-3DS.md](README-3DS.md).

<p align="center">
  <b>The Cardputer Zero wallet, rewritten in C for the Nintendo Switch.</b><br>
  Same screens, pixel for pixel, shown 4x on the Switch. Homebrew (.nro) for Atmosphère.
</p>

> [!WARNING]
> **Phase 6 of 6 (v0.6.0): the whole planned wallet.** It makes, restores,
> locks and unlocks a wallet, receives, goes online over Wi-Fi to an
> Electrum server (balance, history, coins), sends with a daily online cap,
> bumps or cancels payments (RBF), signs Sparrow's PSBTs from the SD card,
> and guards spending: a spending policy, phone 2FA, a bypass PIN, a login
> countdown and the game PIN with COIN INVADERS. Not
> tried on a real Switch yet, and not reviewed by anyone outside the project.
> Use signet or testnet.

## What's in it

**The Cardputer's look, exactly.** Everything draws on the Cardputer's
320x170 canvas with its palette, fonts, windows, night sky and status bar,
then shows it 4x (1280x680, thin bars above and below). `tools/gen_art.py`
takes the fonts, skies, title logo and sprites straight from the Cardputer
app's code, and the tests compare screens with the Cardputer's own drawing.

**New wallet** (the signer's screens: gold shield in the corner, SIGNER
badge): 12, 18 or 24 words from the Switch's hardware random number
generator, plus anything you add: DICE ROLLS, BUTTON MASHING (the Switch's
take on key mashing: the exact timing of each press and how the console was
moving), COIN FLIPS, CARD SHUFFLE. All hashed together exactly as the
Cardputer's `core/seed.py` does. Or **DICE ONLY**, from your rolls alone,
checkable with another tool. Then the words four to a page, a three-word
backup check, an optional passphrase (asked at every unlock or stored
encrypted), and your PIN twice.

**Restore from words**: type 3-4 letters of each word; suggestions appear
(tap one, ZR for the first, or Y/space), the checksum is checked at the end.

**The vault**: the Cardputer's format exactly: Argon2id (64 MiB, 3 passes),
AES-256-GCM, two slots, ten tries then erased. A `seed.vault` made on a
Cardputer opens on the Switch and the other way round (the tests check this
both ways). It lives in `sdmc:/switch/InsertCoin/`.

**Tied to this Switch (since v0.7.8).** A new vault's key also mixes in a
secret of this console (its device ID and serial number), so a copied SD
card won't open on another Switch or on a PC. The catch: a vault made on
the Switch now won't open on the Cardputer either (ABOUT says which kind you
have). To move a wallet, restore from your words or a SeedQR on the other
device. Vaults made before v0.7.8, and vaults copied from a Cardputer, stay
untied and still work both ways. A wrong console counts no tries.

**Faster unlock.** Argon2 runs its lanes on three CPU cores (after a short
race to check they keep up); the seed's PBKDF2 is quicker, and the wallet's
address keys are kept in its sealed cache. ABOUT shows how long the last
unlock took, split into the PIN check and the rest.

**Unlock**: A on the title goes straight to the PIN screen, with gems and
hearts; a wrong PIN costs a heart.

**SETUP**: SECURITY › PINS (CHANGE PIN, DURESS PIN, WIPE PIN, GAME PIN,
LOGIN COUNTDOWN), LIMITS (ONLINE CAP, SPENDING POLICY), AUTO LOCK (2, 5, 15
minutes or off; 2 by default), LOCK NOW; NETWORK › SERVER, ONLINE CAP, SYNC
NOW; BACKUP › SHOW SEED WORDS, SEEDQR BACKUP (after your PIN; a SeedQR any
SeedSigner-style wallet can scan back in); FILES › EXPORT WATCH-ONLY, SIGN
PSBT FILE; WALLETS; APPEARANCE › BOX COLOR (the Cardputer's presets or your
own colour), BRIGHTNESS; SOUND; ABOUT; WIPE DEVICE.

**Receive**: the Cardputer's RECEIVE screen: the address as a QR and in
groups of four, its number and label. X a new address (it stops 20 ahead, as
a restore only looks that far), Y a label, - VERIFY: the signer derives the
address from the seed itself and shows it on its own screen (gold shield);
a mismatch is flagged. Native SegWit (BIP84) and Taproot (BIP86), on
bitcoin, testnet and signet.

**Spending policy** (SETUP › SECURITY › LIMITS): checked by the signer
before every payment, Vault or Online, on top of the online cap: PER
PAYMENT, PER DAY, COOLDOWN, ALLOWED ADDRESSES (an allow-list), PHONE 2FA (a
6-digit code from an authenticator app, every payment or above an amount)
and MAX FEE. CONFIRM SEND shows the first rule a payment breaks and won't
sign it. Every change needs your PIN on the signer's screen. A **BYPASS
PIN** locks the policy: then a change needs the bypass PIN first (a wrong one
counts as a wrong PIN), the seed words can't be shown and the online cap
can't be raised, so your PIN alone can't get round the rules.

**Login countdown** (SECURITY › PINS): after the right PIN the wallet waits
5 minutes to 24 hours before it opens; + gives up. Someone forcing you to
unlock has to wait too.

**Game PIN** (SECURITY › PINS): a PIN that opens **COIN INVADERS** instead
of the wallet, so the app looks like a game. GAME ONLY keeps the wallet
locked underneath (hold + in the game to get back to the lock screen);
GAME + WIPE erases everything first. The game: five rows of invaders,
shields, a saucer, three lives, waves that speed up, a saved high score.

**Sound** (SETUP › SOUND, on by default, saved): the Cardputer's sounds,
synthesized in code the same way (no audio files): a chiptune fanfare on
PRESS A, a short boop in the app's menus (the signer's screens, the title
and the game stay quiet), COIN INVADERS' shots and explosions, and a secret
jingle. The Switch's own volume buttons set how loud.

**A secret**: on the title, ↑ ↑ ↓ ↓ ← → ← → B A, then + (START).

**Mode** (home › MODE): VAULT or ONLINE, as on the Cardputer. The Switch
can't turn its own Wi-Fi off, so the mode is the app's: Online, it connects
to your Electrum server; Vault, it never connects. The signer looks at the
real network either way: while the console is online it signs at most the
day's **online cap** (SETUP › LIMITS, after your PIN; 0 at first, so Online
mode only receives). Turn on Airplane Mode to sign bigger payments.

**Online**: syncing (SYNCING...) when going online, after unlocking in
Online mode, after sending, and with - on the home screen. Balance with
pending, HISTORY (BUMP FEE, CANCEL TX, LABEL, SHOW TXID as a mempool.space
link), COINS (A picks, X sends the picked ones, Y merges them or all), the
receive address moves past used ones. The server: SETUP › NETWORK › SERVER,
`ssl://host:port`, `tcp://host:port`, `host:port` or Electrum's
`host:port:s` / `:t`; empty = the public one (mempool.space for signet and
testnet4, Blockstream for bitcoin). TLS 1.2 (Mbed TLS): public servers'
certificates are checked against Mozilla's roots and the host name; your
own server at home (.local, .lan, a private IP) usually has a self-signed
one, so it isn't checked. `.local` names (umbrel.local, start9.local) are
looked up on your network by the app itself (multicast DNS), since the
Switch's own resolver can't; if nothing answers, use the node's IP address. No Tor on the Switch: a public server sees your
IP address and your addresses, so use your own node if you can.

**Send › New payment**: type the address (other coins, the other network
and typos are caught by name), the amount in SATS, BTC or MAX (ZR), the fee
(FAST / NORMAL / SLOW from the server, or CUSTOM). If the fee doesn't fit,
it offers to take it out of the amount. The signer's CONFIRM SEND shows it;
YES signs and broadcasts (SENT!). In Vault mode the signed payment waits in
the outbox (with its QR, for another wallet to send now) and sends itself
at the next sync. What the wallet learns is cached sealed with the seed's
key (`cache-*.dat`), so the balance shows at once after unlocking.

**Send › Sign PSBT file**: make the payment in Sparrow with the watch-only
wallet and save the PSBT (binary, base64 or hex) in `/switch/InsertCoin/psbt/`
or at the top of the SD card. The signer reads it and checks every input
against the seed itself: the key path re-derived and the script compared,
SegWit inputs with their whole previous transaction (so a PSBT can't lie
about amounts), all from one account. Its CONFIRM SEND screen (gold shield)
shows the payee, amount, fee rate and total, with the Cardputer's warnings
(high fee, fee over 10%, change far ahead) and X for every full address.
Change counts as change only inside the same account. YES signs (SegWit:
BIP143 ECDSA, low R like Bitcoin Core; Taproot: BIP341 key-path Schnorr) and
saves `NAME-signed.psbt` next to the original, and shows it as an animated
BBQr for Sparrow's camera. Refused, with the reason: other wallets' coins,
mixed accounts, unusual signature types, extra scripts, a zero, negative or
absurd fee. Not yet: multisig, silent payments, PSBT version 2, spending
limits (phase 6). Also under SETUP › FILES.

**Wallets** (X on home): MAIN plus your own accounts from the same seed:
SPENDING (Taproot), CUSTOM TAPROOT, CUSTOM SEGWIT, each with OPEN and HIDE.
The open account shows on the home screen.

**Export watch-only** (SETUP › FILES): the account's descriptor as a QR,
`wpkh([fp/84'/1'/0']tpub.../<0;1>/*)`, exactly as the Cardputer exports it,
or the key alone (left/right). Scan it into Sparrow as an airgapped wallet.

**Your data stays private**: the accounts you add, how far the receive
address has moved and your labels are saved encrypted with a key made from
the seed (`app-<fingerprint>-<network>.dat`), so a copied SD card shows
neither addresses nor labels. A wipe removes them too.

**Home**: the Cardputer's home screen, with the balance, the network line
(SYNCED 5 MIN AGO  BLOCK ..., NET ERROR: ..., VAULT MODE - ...) and how many
signed payments wait in the outbox. X wallets, Y locks.

**The keyboard**: a pixel-art panel that slides up while you type and tucks
away with HIDE or -. Touch the keys, or use the controller: d-pad picks a
key (the gold highlight appears only once you use the d-pad), A types, B
deletes (on an empty field: back), Y space, X shift (twice: caps lock), ZL
symbols, ZR the Cardputer's TAB, L/R move the cursor, + OK. Typing never
leaves the app. When the panel is up, the screens move their messages
(tries, errors) above it.

## Controls

| Cardputer | Switch |
|---|---|
| F Z X C (move) | d-pad or left stick |
| OK | A, or tap (a tap selects a row, a second tap opens it) |
| DEL (back) | B |
| HOME | + (on the title: leave the app) |
| L (lock, on home) | Y |
| W (wallets, on home) | X |
| N / L / V (receive: new, label, verify) | X / Y / - |
| TAB (confirm send: full address) | X |
| TAB (amount: units) | ZR |
| S / M (coins: send, merge) | X / Y |
| refresh (home, Online) | - |
| COIN INVADERS: Z / C move, OK fire, hold HOME | d-pad move, A fire, hold + |

## Honest notes

- **One program, not separate processes.** On the Cardputer the signer is a
  locked-down process of its own; here it's a module (`signer.c`) that the
  rest of the code only asks for public things. That's weaker.
- **No security words** on the PIN screens: they guard against a fake PIN
  screen from the app process, which doesn't exist here.
- **A copied SD card** can be attacked offline, slowed only by Argon2 (as on
  the Cardputer without its secure chip). Use a long PIN, or a passphrase
  that's asked at every unlock.
- Vaults locked to the Cardputer's secure chip can't open here.
- **The console tie isn't a secure chip.** Homebrew on the same Switch can
  read the same console secret, so it only stops the SD card being attacked
  on its own.
- **A hot wallet on a games console.** Online, the seed sits in the memory
  of a networked device that runs other homebrew. Keep only spending money
  in it, keep the online cap low, and sign big payments with Airplane Mode
  on (or from the SD card in Vault mode).
- **No Tor.** A public Electrum server sees your IP address and which
  addresses are yours. Your own node (Umbrel, Start9, ...) is better.
- **What someone with the SD card and your PIN can do.** On the Cardputer
  the signer's own files are out of the app's reach. On the Switch the
  spending policy and the login countdown are files on the SD card: sealed,
  so they can't be read or edited, but someone who takes the card out can
  delete them, and with your PIN then spend without them. The bypass PIN and
  2FA protect you against someone who only has the Switch and your PIN.
- **The online cap trusts the clock a little.** A new day resets it, but
  within one power-on of the console only after 20 hours on its tick
  counter, which changing the clock can't move.

## Build

Needs devkitPro (devkitA64, libnx, switch-tools):

    make            # build/InsertCoin.nro
    make sim        # build/icsim (the PC simulator), build/vaultcli, build/keyscli, build/psbtcli
    make 3ds        # build/InsertCoin.3dsx (devkitARM + libctru; README-3DS.md)
    make art CARDPUTER=/path/to/Insert-Coin   # regenerate src/art.c and icon.jpg

## Test

With the Cardputer app's Python environment (Pillow, embit, argon2-cffi,
cryptography) plus zxing-cpp (to read QR codes off the screen):

    make sim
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
src/sound.c     the sounds, synthesized (ui/sound.py); audout mixing in plat_nx.c
src/secure.c    the signer's screens: PIN, words, word entry, new wallet,
                restore, unlock, the PIN settings
src/home.c      home screen, SETUP
src/screens.c   title, welcome, start-up
src/settings.c  settings.json (no secrets)
src/plat_nx.c   the Switch (libnx): frame buffer, input, touch, csrng,
                motion, rumble, battery; screenshots off; HOME close caught
src/plat_3ds.c  the 3DS (libctru): see README-3DS.md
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
