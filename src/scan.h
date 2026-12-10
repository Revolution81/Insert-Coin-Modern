/* Insert Coin - what a scanned QR code means (core/qr.py, core/ur.py).
 *
 * Feed every string the camera reads to a collector; once a whole payload
 * has come in (one QR, or every part of an animated BBQr or UR), `done` is
 * set and `res` says what it is. Parts can come in any order and repeat.
 * Nothing a code says can do more than set an error and keep scanning. */
#ifndef IC_SCAN_H
#define IC_SCAN_H
#include <stdint.h>
#include <stddef.h>

typedef enum { SC_NONE, SC_ADDRESS, SC_PSBT, SC_TX, SC_SEEDQR, SC_TEXT, SC_TELEPORT } scan_kind;

typedef struct {
    scan_kind kind;
    char     address[128];
    int64_t  sats;            /* -1: no amount */
    char     label[96];
    char     message[96];
    uint8_t *data;            /* PSBT or tx bytes (malloc'd) */
    size_t   len;
    char    *text;            /* text, seedqr digits (malloc'd) */
} scanned;

typedef struct ur_dec ur_dec;

typedef struct {
    int      done;
    scanned  res;
    char     error[96];
    /* BBQr */
    int      total;
    char     enc, type;
    char   **parts;           /* total of them, NULL until seen */
    int      nparts;
    ur_dec  *ur;
} collector;

void collector_init(collector *c);
void collector_free(collector *c);           /* wipes and frees everything */
/* 1 when something new was learned */
int  collector_add(collector *c, const char *text);
void collector_progress(const collector *c, int *got, int *total);
void scanned_free(scanned *s);
const char *scan_kind_name(scan_kind k);

/* a single (not animated) QR; 0 and err set when it can't be used */
int  scan_classify(const char *text, scanned *out, char *err, size_t cap);

/* raw DEFLATE (RFC 1951); returns malloc'd bytes or NULL */
uint8_t *inflate_raw(const uint8_t *in, size_t n, size_t max_out, size_t *out_len);

#endif
