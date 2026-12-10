# Insert Coin - Switch and 3DS editions.
#   make            the homebrew app: build/InsertCoin.nro   (needs devkitPro)
#   make 3ds        the 3DS homebrew app: build/InsertCoin.3dsx (needs devkitARM + libctru)
#   make cia        the 3DS app to install on the HOME Menu: build/InsertCoin.cia (also makerom + bannertool)
#   make sim        the PC simulator the tests drive: build/icsim (sim3ds: the 3DS layout)
#   make art        regenerate src/art.c from the Cardputer app (CARDPUTER=path)
#   make test       simulator play-through and pixel comparison with the Cardputer
DEVKITPRO ?= /opt/devkitpro
export DEVKITPRO
LIBNX     ?= $(DEVKITPRO)/libnx
TOOLS     := $(DEVKITPRO)/tools/bin
A64       := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
CARDPUTER ?= ../cardputer
PYTHON    ?= python3
OUT       := build

APP_TITLE   := Insert Coin
APP_AUTHOR  := Revolution81
APP_VERSION := $(shell sed -n 's/.*IC_VERSION "\(.*\)"/\1/p' src/version.h)

QUIRC   := third_party/quirc/quirc.c third_party/quirc/decode.c third_party/quirc/identify.c third_party/quirc/version_db.c
CORE    := core/util.c core/sha256.c core/sha512.c core/ripemd160.c core/ec.c core/ecfetch.c \
           core/ectable_0.c core/ectable_1.c core/ectable_2.c core/ectable_3.c \
           core/encode.c core/wallet.c core/entropy.c core/bip39.c \
           core/wordlist_lo.c core/wordlist_hi.c
LIBS    := third_party/qrcodegen/qrcodegen.c third_party/cjson/cJSON.c \
           third_party/argon2/argon2.c third_party/argon2/core.c third_party/argon2/encoding.c \
           third_party/argon2/ref.c third_party/argon2/thread.c third_party/argon2/blake2/blake2b.c \
           $(wildcard third_party/mbedtls/library/*.c) \
           third_party/secp256k1/src/secp256k1.c third_party/secp256k1/src/precomputed_ecmult.c \
           third_party/secp256k1/src/precomputed_ecmult_gen.c
APP     := src/theme.c src/art.c src/ui.c src/kbd.c src/widgets.c src/screens.c src/vault.c src/settings.c src/signer.c src/secure.c src/home.c src/keys.c src/watch.c src/receive.c src/psbt.c src/sign.c src/net.c src/cacert.c src/wallet.c src/online.c src/policy.c src/guards.c src/arcade.c src/sound.c src/sub.c src/scan.c src/camera.c src/kdf_mt.c src/appearance.c $(QUIRC) $(LIBS)
LIBDEFS := -DARGON2_NO_THREADS -Ithird_party/argon2 -Ithird_party/cjson \
           -DENABLE_MODULE_EXTRAKEYS -DENABLE_MODULE_SCHNORRSIG -DENABLE_MODULE_RECOVERY \
           -DECMULT_WINDOW_SIZE=15 -DCOMB_BLOCKS=11 -DCOMB_TEETH=6 -Ithird_party/secp256k1/include -DMBEDTLS_CONFIG_FILE='"mbedtls_ic_config.h"' \
           -Ithird_party/mbedtls/include -Ithird_party/mbedtls/library
WARN    := -Werror=implicit-function-declaration -Wall -Wno-unknown-pragmas -Wno-unused-function -Wno-char-subscripts

# ---- the Switch -------------------------------------------------------------
ARCH    := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS  := -g -O2 -ffunction-sections -fno-strict-aliasing $(ARCH) $(WARN) \
           -D__SWITCH__ -DIC_SWITCH -DIC_ARGON2_WORKERS $(LIBDEFS) -I$(LIBNX)/include -Isrc -Icore
LDFLAGS := -specs=$(LIBNX)/switch.specs -g $(ARCH) -Wl,-Map,$(OUT)/InsertCoin.map
OBJ     := $(patsubst %.c,$(OUT)/nx/%.o,$(CORE) $(APP) src/plat_nx.c)

all: $(OUT)/InsertCoin.nro

$(OUT)/nx/%.o: %.c src/*.h core/*.h
	@mkdir -p $(dir $@)
	$(A64)gcc $(CFLAGS) -c -o $@ $<

$(OUT)/InsertCoin.elf: $(OBJ)
	$(A64)gcc $(LDFLAGS) -o $@ $(OBJ) -L$(LIBNX)/lib -lnx -lm

$(OUT)/InsertCoin.nacp: src/version.h
	$(TOOLS)/nacptool --create "$(APP_TITLE)" "$(APP_AUTHOR)" "$(APP_VERSION)" $@

$(OUT)/InsertCoin.nro: $(OUT)/InsertCoin.elf $(OUT)/InsertCoin.nacp icon.jpg
	$(TOOLS)/elf2nro $< $@ --icon=icon.jpg --nacp=$(OUT)/InsertCoin.nacp

# ---- the 3DS -------------------------------------------------------------------
#   make 3ds        build/InsertCoin.3dsx   (needs devkitARM + libctru)
CTRULIB  ?= $(DEVKITPRO)/libctru
ARM      := $(DEVKITPRO)/devkitARM/bin/arm-none-eabi-
ARCH3    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS3  := -g -O2 -mword-relocations -ffunction-sections -fno-strict-aliasing $(ARCH3) $(WARN) \
            -D__3DS__ -DIC_3DS -DIC_ARGON2_WORKERS $(LIBDEFS) -I$(CTRULIB)/include -Isrc -Icore
LDFLAGS3 := -specs=3dsx.specs -g $(ARCH3) -Wl,-Map,$(OUT)/InsertCoin3ds.map -Wl,--gc-sections
OBJ3     := $(patsubst %.c,$(OUT)/3ds/%.o,$(CORE) $(APP) src/plat_3ds.c)

3ds: $(OUT)/InsertCoin.3dsx

$(OUT)/3ds/%.o: %.c src/*.h core/*.h
	@mkdir -p $(dir $@)
	$(ARM)gcc $(CFLAGS3) -c -o $@ $<

$(OUT)/InsertCoin3ds.elf: $(OBJ3)
	$(ARM)gcc $(LDFLAGS3) -o $@ $(OBJ3) -L$(CTRULIB)/lib -lctru -lm

$(OUT)/InsertCoin.smdh: src/version.h icon48.png
	$(TOOLS)/smdhtool --create "$(APP_TITLE)" "Bitcoin wallet v$(APP_VERSION)" "$(APP_AUTHOR)" icon48.png $@

$(OUT)/InsertCoin.3dsx: $(OUT)/InsertCoin3ds.elf $(OUT)/InsertCoin.smdh
	$(TOOLS)/3dsxtool $< $@ --smdh=$(OUT)/InsertCoin.smdh

# The installable CIA: same program, a HOME Menu banner (the title screen)
# and the title fanfare as its jingle. cia/jingle.wav comes from
# tools/jingle.c (make cia-assets); cia/banner.png is a title screenshot.
MAKEROM    ?= makerom
BANNERTOOL ?= bannertool

cia: $(OUT)/InsertCoin.cia

cia-assets: cia/jingle.wav
cia/jingle.wav: tools/jingle.c src/sound.c src/sound.h
	$(CC) -O2 -DIC_3DS -Isrc -Icore tools/jingle.c src/sound.c -lm -o $(OUT)/jingle
	$(OUT)/jingle $@

$(OUT)/InsertCoin.bnr: cia/banner.png cia/jingle.wav
	$(BANNERTOOL) makebanner -i cia/banner.png -a cia/jingle.wav -o $@

$(OUT)/InsertCoin.icn: icon48.png src/version.h
	$(BANNERTOOL) makesmdh -s "$(APP_TITLE)" -l "Bitcoin wallet v$(APP_VERSION)" -p "$(APP_AUTHOR)" -i icon48.png -o $@

$(OUT)/InsertCoin.cia: $(OUT)/InsertCoin3ds.elf $(OUT)/InsertCoin.bnr $(OUT)/InsertCoin.icn cia/InsertCoin.rsf
	$(MAKEROM) -f cia -o $@ -target t -exefslogo -elf $(OUT)/InsertCoin3ds.elf -rsf cia/InsertCoin.rsf \
		-banner $(OUT)/InsertCoin.bnr -icon $(OUT)/InsertCoin.icn -major $(word 1,$(subst ., ,$(APP_VERSION))) \
		-minor $(word 2,$(subst ., ,$(APP_VERSION))) -micro $(word 3,$(subst ., ,$(APP_VERSION)))

# ---- PC simulator -------------------------------------------------------------
sim: $(OUT)/icsim $(OUT)/vaultcli $(OUT)/keyscli $(OUT)/psbtcli $(OUT)/soundcli $(OUT)/scancli

$(OUT)/keyscli: tests/keyscli.c src/keys.c $(CORE) $(LIBS) src/plat_sim.c src/*.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 $(WARN) -DIC_SWITCH -DIC_NO_MAIN $(LIBDEFS) -Isrc -Icore -o $@ tests/keyscli.c src/keys.c src/vault.c src/theme.c src/art.c $(CORE) $(LIBS) src/plat_sim.c -lm
$(OUT)/psbtcli: tests/psbtcli.c src/psbt.c src/keys.c $(CORE) $(LIBS) src/plat_sim.c src/*.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 $(WARN) -DIC_SWITCH -DIC_NO_MAIN $(LIBDEFS) -Isrc -Icore -o $@ tests/psbtcli.c src/psbt.c src/keys.c src/vault.c src/theme.c src/art.c $(CORE) $(LIBS) src/plat_sim.c -lm
$(OUT)/soundcli: tests/soundcli.c src/sound.c src/settings.c src/plat_sim.c src/*.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 $(WARN) -DIC_SWITCH -DIC_NO_MAIN $(LIBDEFS) -Isrc -Icore -o $@ tests/soundcli.c src/sound.c src/settings.c src/theme.c src/art.c src/plat_sim.c third_party/cjson/cJSON.c third_party/qrcodegen/qrcodegen.c core/sha256.c core/util.c -lm
$(OUT)/scancli: tests/scancli.c src/scan.c src/scan.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 -g $(WARN) -fsanitize=address,undefined -Isrc -Icore -o $@ tests/scancli.c src/scan.c core/sha256.c core/util.c
$(OUT)/icsim: $(CORE) $(APP) src/plat_sim.c src/*.h core/*.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 $(WARN) -DIC_SWITCH -DIC_ARGON2_WORKERS $(LIBDEFS) -Isrc -Icore -o $@ $(CORE) $(APP) src/plat_sim.c -lm -lpthread

# the 3DS layout on the PC (bottom screen 320x240, the top screen, a camera)
sim3ds: $(OUT)/icsim3ds
$(OUT)/icsim3ds: $(CORE) $(APP) src/plat_sim.c src/*.h core/*.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 $(WARN) -DIC_3DS -DIC_ARGON2_WORKERS $(LIBDEFS) -Isrc -Icore -o $@ $(CORE) $(APP) src/plat_sim.c -lm -lpthread

$(OUT)/vaultcli: tests/vaultcli.c $(CORE) $(LIBS) src/vault.c src/plat_sim.c src/*.h
	@mkdir -p $(OUT)
	cc -std=gnu11 -O2 $(WARN) -DIC_SWITCH -DIC_NO_MAIN $(LIBDEFS) -Isrc -Icore -o $@ tests/vaultcli.c src/vault.c src/theme.c src/art.c $(CORE) $(LIBS) src/plat_sim.c -lm

art:
	$(PYTHON) tools/gen_art.py $(CARDPUTER)

test: sim
	$(PYTHON) tests/test_switch.py

clean:
	rm -rf $(OUT)

.PHONY: all sim art test clean 3ds cia cia-assets
