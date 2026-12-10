# Insert Coin - the shared core of the Switch and 3DS editions.
#
# The consoles' builds live in their own repos (Insert-Coin-Switch,
# Insert-Coin-3DS), which have this one as a submodule and include
# common.mk. This Makefile builds what the tests need:
#   make sim        the PC simulator in the Switch layout (build/icsim) + CLIs
#   make sim3ds     the PC simulator in the 3DS layout (build/icsim3ds)
#   make test       the play-throughs and pixel comparisons (CARDPUTER=path)
#   make art        regenerate src/art.c from the Cardputer app (CARDPUTER=path)
IC        := .
include common.mk
CARDPUTER ?= ../cardputer
PYTHON    ?= python3
OUT       := build

all: sim sim3ds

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

.PHONY: all sim sim3ds art test clean
