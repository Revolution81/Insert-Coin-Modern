/* Test tool: the Switch edition's vault from the command line, so
 * tests/test_vault.py can check it against the Cardputer's core/vault.py.
 *   vaultcli DIR create PIN NETWORK MNEMONIC [PASSPHRASE|-]
 *   vaultcli DIR unlock PIN [login]
 *   vaultcli DIR info
 *   vaultcli DIR changepin OLD NEW | duress PIN DPIN DECOY [erase]
 *   vaultcli DIR wipepin PIN WPIN | gamepin PIN GPIN MODE | clearduress PIN ...
 * Argon2 cost for new vaults: IC_ARGON_T, IC_ARGON_M_KIB (tests use small ones). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vault.h"

static const char *const R[] = { "OK", "WRONG", "WIPED", "WIPE_PIN", "GAME", "GAME_WIPED",
                                 "IN_USE", "BAD_PIN", "CHIP", "NOMEM", "BOUND", "ERROR" };

int main(int argc, char **argv)
{
    int left = -1, r;
    vault_unlocked u;
    if (argc < 3) return 2;
    vault_set_dir(argv[1]);
    if (getenv("IC_ARGON_T")) vault_set_cost((uint32_t)atoi(getenv("IC_ARGON_T")), (uint32_t)atoi(getenv("IC_ARGON_M_KIB")));
    if (!strcmp(argv[2], "create") && argc >= 6)
        r = vault_create(argv[3], argv[5], argv[4], argc > 6 && strcmp(argv[6], "-") ? argv[6] : (argc > 6 ? NULL : ""), 10);
    else if (!strcmp(argv[2], "unlock") && argc >= 4) {
        r = vault_unlock(argv[3], argc > 4, &u, &left);
        if (r == V_OK) printf("m=%s\npp=%s\npp_null=%d\ndecoy=%d\nduress=%d\nwipe=%d\ngame=%s\nslot=%d\n",
                              u.mnemonic, u.passphrase, u.pp_null, u.decoy, u.duress_set, u.wipe_set, u.game, u.slot);
    } else if (!strcmp(argv[2], "info")) {
        vault_info_t i;
        r = vault_info(&i) ? V_OK : V_ERROR;
        if (!r) printf("network=%s\nmax_tries=%d\ntries_left=%d\npp_stored=%d\n", i.network, i.max_tries, i.tries_left, i.pp_stored);
    } else if (!strcmp(argv[2], "changepin") && argc >= 5) r = vault_change_pin(argv[3], argv[4], &left);
    else if (!strcmp(argv[2], "duress") && argc >= 6) r = vault_set_duress(argv[3], argv[4], argv[5], argc > 6, &left);
    else if (!strcmp(argv[2], "clearduress") && argc >= 4) r = vault_clear_duress(argv[3], &left);
    else if (!strcmp(argv[2], "wipepin") && argc >= 5) r = vault_set_wipe_pin(argv[3], argv[4], &left);
    else if (!strcmp(argv[2], "clearwipepin") && argc >= 4) r = vault_clear_wipe_pin(argv[3], &left);
    else if (!strcmp(argv[2], "gamepin") && argc >= 6) r = vault_set_game_pin(argv[3], argv[4], argv[5], &left);
    else if (!strcmp(argv[2], "cleargamepin") && argc >= 4) r = vault_clear_game_pin(argv[3], &left);
    else return 2;
    printf("result=%s\n", R[r]);
    if (left >= 0 && r == V_WRONG) printf("tries_left=%d\n", left);
    vault_forget(&u);
    return 0;
}

void ic_progress(uint16_t step, uint16_t total) { (void)step; (void)total; }
