/* Insert Coin - Switch Edition: settings. See settings.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "settings.h"
#include "plat.h"
#include "../third_party/cjson/cJSON.h"

settings_t settings = { "signet", 120, 0, "", 0, 1, 0, 0 };       /* as the Cardputer: 2 minutes */

void settings_load(void)
{
    char p[300], buf[4096];
    FILE *f;
    size_t n;
    cJSON *j, *x;
    snprintf(p, sizeof(p), "%s/settings.json", plat_data_dir());
    if (!(f = fopen(p, "rb"))) return;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    if (!(j = cJSON_Parse(buf))) return;
    x = cJSON_GetObjectItem(j, "network");
    if (cJSON_IsString(x) && (!strcmp(x->valuestring, "bitcoin") || !strcmp(x->valuestring, "testnet") ||
                              !strcmp(x->valuestring, "signet")))
        snprintf(settings.network, sizeof(settings.network), "%s", x->valuestring);
    x = cJSON_GetObjectItem(j, "auto_lock_s");
    if (cJSON_IsNumber(x) && x->valueint >= 0) settings.auto_lock_s = x->valueint;
    x = cJSON_GetObjectItem(j, "online");
    if (cJSON_IsBool(x) || cJSON_IsNumber(x)) settings.online = cJSON_IsTrue(x) || (cJSON_IsNumber(x) && x->valueint);
    x = cJSON_GetObjectItem(j, "sound");
    if (cJSON_IsBool(x)) settings.sound = cJSON_IsTrue(x);
    x = cJSON_GetObjectItem(j, "display");
    if (cJSON_IsNumber(x) && x->valueint >= 0 && x->valueint <= 2) settings.display = x->valueint;
    x = cJSON_GetObjectItem(j, "brightness");
    if (cJSON_IsNumber(x) && x->valueint >= 0 && x->valueint <= 5) settings.brightness = x->valueint;
    {
        static const char *const K[2] = { "box_color", "box_custom" };
        for (int k = 0; k < 2; k++) {
            int *has = k ? &settings.has_custom : &settings.has_box, *rgb = k ? settings.custom : settings.box;
            x = cJSON_GetObjectItem(j, K[k]);
            *has = 0;
            if (cJSON_IsArray(x) && cJSON_GetArraySize(x) == 3) {
                *has = 1;
                for (int i = 0; i < 3; i++) {
                    cJSON *c = cJSON_GetArrayItem(x, i);
                    int v = cJSON_IsNumber(c) ? c->valueint : 0;
                    rgb[i] = v < 0 ? 0 : v > 255 ? 255 : v;
                }
            }
        }
        x = cJSON_GetObjectItem(j, "box_choice");
        settings.box_custom_on = cJSON_IsString(x) && !strcmp(x->valuestring, "CUSTOM");
    }
    x = cJSON_GetObjectItem(j, "arcade_hi");
    if (cJSON_IsNumber(x) && x->valueint >= 0) settings.arcade_hi = x->valueint;
    x = cJSON_GetObjectItem(j, "server");
    if (cJSON_IsString(x)) snprintf(settings.server, sizeof(settings.server), "%s", x->valuestring);
    cJSON_Delete(j);
}

void settings_save(void)
{
    char p[300], tmp[310];
    FILE *f;
    mkdir(plat_data_dir(), 0700);
    snprintf(p, sizeof(p), "%s/settings.json", plat_data_dir());
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    if (!(f = fopen(tmp, "wb"))) return;
    {
        cJSON *j = cJSON_CreateObject();
        char *t;
        cJSON_AddStringToObject(j, "network", settings.network);
        cJSON_AddNumberToObject(j, "auto_lock_s", settings.auto_lock_s);
        cJSON_AddBoolToObject(j, "online", settings.online);
        cJSON_AddStringToObject(j, "server", settings.server);
        cJSON_AddNumberToObject(j, "arcade_hi", settings.arcade_hi);
        cJSON_AddBoolToObject(j, "sound", settings.sound);
        if (settings.has_box) cJSON_AddItemToObject(j, "box_color", cJSON_CreateIntArray(settings.box, 3));
        else cJSON_AddNullToObject(j, "box_color");
        if (settings.box_custom_on) cJSON_AddStringToObject(j, "box_choice", "CUSTOM");
        else cJSON_AddNullToObject(j, "box_choice");
        if (settings.has_custom) cJSON_AddItemToObject(j, "box_custom", cJSON_CreateIntArray(settings.custom, 3));
        else cJSON_AddNullToObject(j, "box_custom");
#ifdef IC_3DS
        cJSON_AddNumberToObject(j, "display", settings.display);
#endif
        cJSON_AddNumberToObject(j, "brightness", settings.brightness);
        t = cJSON_Print(j);
        cJSON_Delete(j);
        if (t) { fputs(t, f); fputc('\n', f); free(t); }
    }
    fclose(f);
    remove(p);
    rename(tmp, p);
}
