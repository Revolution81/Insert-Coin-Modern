# Insert Coin - the code the Switch and 3DS editions share.
#
# Each edition's repo has this repo as a submodule (in engine/) and starts
# its Makefile with:
#     IC := engine
#     include $(IC)/common.mk
# then adds its own platform layer (src/plat_nx.c or src/plat_3ds.c).
IC          ?= .
APP_TITLE   := Insert Coin
APP_AUTHOR  := Revolution81
APP_VERSION := $(shell sed -n 's/.*IC_VERSION "\(.*\)"/\1/p' $(IC)/src/version.h)
INCS        := -I$(IC)/src -I$(IC)/core

QUIRC   := $(IC)/third_party/quirc/quirc.c $(IC)/third_party/quirc/decode.c $(IC)/third_party/quirc/identify.c $(IC)/third_party/quirc/version_db.c
CORE    := $(IC)/core/util.c $(IC)/core/sha256.c $(IC)/core/sha512.c $(IC)/core/ripemd160.c $(IC)/core/ec.c $(IC)/core/ecfetch.c \
           $(IC)/core/ectable_0.c $(IC)/core/ectable_1.c $(IC)/core/ectable_2.c $(IC)/core/ectable_3.c \
           $(IC)/core/encode.c $(IC)/core/wallet.c $(IC)/core/entropy.c $(IC)/core/bip39.c \
           $(IC)/core/wordlist_lo.c $(IC)/core/wordlist_hi.c
LIBS    := $(IC)/third_party/qrcodegen/qrcodegen.c $(IC)/third_party/cjson/cJSON.c \
           $(IC)/third_party/argon2/argon2.c $(IC)/third_party/argon2/core.c $(IC)/third_party/argon2/encoding.c \
           $(IC)/third_party/argon2/ref.c $(IC)/third_party/argon2/thread.c $(IC)/third_party/argon2/blake2/blake2b.c \
           $(wildcard $(IC)/third_party/mbedtls/library/*.c) \
           $(IC)/third_party/secp256k1/src/secp256k1.c $(IC)/third_party/secp256k1/src/precomputed_ecmult.c \
           $(IC)/third_party/secp256k1/src/precomputed_ecmult_gen.c
APP     := $(IC)/src/theme.c $(IC)/src/art.c $(IC)/src/ui.c $(IC)/src/kbd.c $(IC)/src/widgets.c $(IC)/src/screens.c $(IC)/src/vault.c $(IC)/src/settings.c $(IC)/src/signer.c $(IC)/src/secure.c $(IC)/src/home.c $(IC)/src/keys.c $(IC)/src/watch.c $(IC)/src/receive.c $(IC)/src/psbt.c $(IC)/src/sign.c $(IC)/src/net.c $(IC)/src/cacert.c $(IC)/src/wallet.c $(IC)/src/online.c $(IC)/src/policy.c $(IC)/src/guards.c $(IC)/src/arcade.c $(IC)/src/sound.c $(IC)/src/sub.c $(IC)/src/scan.c $(IC)/src/camera.c $(IC)/src/kdf_mt.c $(IC)/src/appearance.c $(QUIRC) $(LIBS)
LIBDEFS := -DARGON2_NO_THREADS -I$(IC)/third_party/argon2 -I$(IC)/third_party/cjson \
           -DENABLE_MODULE_EXTRAKEYS -DENABLE_MODULE_SCHNORRSIG -DENABLE_MODULE_RECOVERY \
           -DECMULT_WINDOW_SIZE=15 -DCOMB_BLOCKS=11 -DCOMB_TEETH=6 -I$(IC)/third_party/secp256k1/include -DMBEDTLS_CONFIG_FILE='"mbedtls_ic_config.h"' \
           -I$(IC)/third_party/mbedtls/include -I$(IC)/third_party/mbedtls/library
WARN    := -Werror=implicit-function-declaration -Wall -Wno-unknown-pragmas -Wno-unused-function -Wno-char-subscripts

HDRS    := $(wildcard $(IC)/src/*.h $(IC)/core/*.h)
