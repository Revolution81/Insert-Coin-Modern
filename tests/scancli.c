/* scan.c on the command line, for tests: one QR text per line on stdin.
 * Prints "ADD new got/total error" after each, then "RESULT ..." when done.
 * "inflate HEX" lines test the raw inflater alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scan.h"

static void hex(const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) printf("%02x", p[i]); }

int main(void)
{
    static char line[1 << 16];
    collector c;
    collector_init(&c);
    while (fgets(line, sizeof(line), stdin)) {
        int g, t, r;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "inflate ", 8)) {
            size_t n = strlen(line + 8) / 2, ol;
            uint8_t *in = malloc(n + 1), *out;
            for (size_t i = 0; i < n; i++) { unsigned v; sscanf(line + 8 + 2 * i, "%2x", &v); in[i] = (uint8_t)v; }
            out = inflate_raw(in, n, 1 << 22, &ol);
            if (!out) printf("INFLATE FAIL\n"); else { printf("INFLATE "); hex(out, ol); printf("\n"); free(out); }
            free(in);
            fflush(stdout);
            continue;
        }
        if (!strcmp(line, "reset")) { collector_free(&c); collector_init(&c); continue; }
        r = collector_add(&c, line);
        collector_progress(&c, &g, &t);
        printf("ADD %d %d/%d %s\n", r, g, t, c.error);
        c.error[0] = 0;
        if (c.done) {
            printf("RESULT %s|%s|%lld|%s|%s|", scan_kind_name(c.res.kind), c.res.address, (long long)c.res.sats, c.res.label, c.res.message);
            if (c.res.data) hex(c.res.data, c.res.len);
            printf("|%s\n", c.res.text ? c.res.text : "");
            collector_free(&c);
            collector_init(&c);
        }
        fflush(stdout);
    }
    collector_free(&c);
    return 0;
}
