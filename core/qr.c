/* Insert Coin GB/GBC Edition - QR codes, using Project Nayuki's QR Code
 * generator library (MIT), compiled into this ROM bank. */
#ifdef __SDCC
#pragma bank 255
#endif
#define NDEBUG
#ifdef __SDCC
/* GBDK's string.h has no strchr; the QR library needs it. */
static char *ic_strchr(const char *s, int c)
{
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c ? 0 : (char *)s;
}
#define strchr ic_strchr
#endif
#include "../third_party/qrcodegen/qrcodegen.c"
#include "qr.h"

#ifdef __SDCC
#include <gb/gb.h>
#endif

#define QR_MAXVER 8
/* A fixed mask: trying all 8 (the library's AUTO) takes over a minute on a
 * Game Boy. Mask 5 scanned as well as AUTO in tests/test_qr.py. */
static uint8_t qrbuf[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_MAXVER)];
static uint8_t tmpbuf[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_MAXVER)];
static uint8_t qsize;

#ifdef IC_NES
/* qrcodegen_encodeText without the numeric mode (never needed here: an
 * upper-case address or a zpub), so the encoder fits two NES banks. The
 * symbol is the same encodeText would make. */
static bool encode_text(const char *text, enum qrcodegen_Ecc ecl)
{
    struct qrcodegen_Segment seg;
    size_t n = strlen(text), i;
    if (qrcodegen_isAlphanumeric(text)) {
        seg = qrcodegen_makeAlphanumeric(text, tmpbuf);
    } else {
        for (i = 0; i < n; i++) tmpbuf[i] = (uint8_t)text[i];
        seg.mode = qrcodegen_Mode_BYTE;
        seg.bitLength = calcSegmentBitLength(seg.mode, n);
        seg.numChars = (int)n;
        seg.data = tmpbuf;
    }
    return qrcodegen_encodeSegmentsAdvanced(&seg, 1, ecl, 1, QR_MAXVER, qrcodegen_Mask_5, true, tmpbuf, qrbuf);
}
#define qrcodegen_encodeText(t, tb, qb, ecl, a, b, c, d) encode_text(t, ecl)
#endif

uint8_t qr_encode(const char *text, uint8_t ecc) IC_BANKED
{
    if (!qrcodegen_encodeText(text, tmpbuf, qrbuf, ecc ? qrcodegen_Ecc_MEDIUM : qrcodegen_Ecc_LOW,
                              1, QR_MAXVER, qrcodegen_Mask_5, true)) {
        qsize = 0;
        return 0;
    }
    qsize = (uint8_t)qrcodegen_getSize(qrbuf);
    return qsize;
}

uint8_t qr_size(void) { return qsize; }
uint8_t qr_module(uint8_t x, uint8_t y)
{
    return (x < qsize && y < qsize && qrcodegen_getModule(qrbuf, x, y)) ? 1 : 0;
}

/* module at (x, y) with a 2-module quiet zone around the symbol */
static uint8_t mod(int8_t x, int8_t y)
{
    x -= 2; y -= 2;
    if (x < 0 || y < 0 || x >= (int8_t)qsize || y >= (int8_t)qsize) return 0;
    return qrcodegen_getModule(qrbuf, x, y) ? 1 : 0;
}

#ifdef __SDCC
void qr_draw_patterns(uint8_t x0, uint8_t y0, uint8_t first) IC_BANKED
{
    static uint8_t row[20];
    uint8_t n = (uint8_t)((qsize + 5) / 2), tx, ty;
    for (ty = 0; ty < n; ty++) {
        for (tx = 0; tx < n; tx++) {
            int8_t mx = (int8_t)(tx * 2), my = (int8_t)(ty * 2);
            row[tx] = (uint8_t)(first + (mod(mx, my) << 3 | mod(mx + 1, my) << 2 |
                                         mod(mx, my + 1) << 1 | mod(mx + 1, my + 1)));
        }
        set_bkg_tiles(x0, y0 + ty, n, 1, row);
    }
}

void qr_draw_bitmap(uint8_t x0, uint8_t y0, uint8_t first, uint8_t tw, uint8_t scale) IC_BANKED
{
    static uint8_t tile[16];
    static uint8_t map[20];
    static int8_t pxmod[160];
    uint8_t tx, ty, r, c, total = (uint8_t)(tw * 8u);
    uint8_t span = (uint8_t)((qsize + 4) * scale);
    uint8_t off = (uint8_t)((total - span) / 2);
    uint8_t i;

    /* pixel -> module (including quiet zone), -1 = outside */
    for (i = 0; i < total; i++) {
        if (i < off || i >= off + span) pxmod[i] = -1;
        else pxmod[i] = (int8_t)((i - off) / scale);
    }
    for (ty = 0; ty < tw; ty++) {
        for (tx = 0; tx < tw; tx++) {
            for (r = 0; r < 8; r++) {
                int8_t my = pxmod[ty * 8 + r];
                uint8_t bits = 0;
                for (c = 0; c < 8; c++) {
                    int8_t mx = pxmod[tx * 8 + c];
                    bits <<= 1;
                    if (mx >= 0 && my >= 0 && mod(mx, my)) bits |= 1;
                }
                tile[r * 2] = bits;          /* colour 3 = dark module */
                tile[r * 2 + 1] = bits;
            }
            set_bkg_data((uint8_t)(first + ty * tw + tx), 1, tile);
            map[tx] = (uint8_t)(first + ty * tw + tx);
        }
        set_bkg_tiles(x0, y0 + ty, tw, 1, map);
    }
}
#elif !defined(IC_GBA_NATIVE) && !defined(IC_SWITCH)
/* PC build: print the QR as text, for tests */
#include <stdio.h>
void qr_draw_patterns(uint8_t x0, uint8_t y0, uint8_t first)
{
    int8_t x, y;
    (void)x0; (void)y0; (void)first;
    for (y = 0; y < (int8_t)qsize + 4; y++) {
        for (x = 0; x < (int8_t)qsize + 4; x++) putchar(mod(x, y) ? '#' : ' ');
        putchar('\n');
    }
}
void qr_draw_bitmap(uint8_t x0, uint8_t y0, uint8_t first, uint8_t tw, uint8_t scale)
{
    (void)tw; (void)scale;
    qr_draw_patterns(x0, y0, first);
}
#endif

void qr_wipe(void) IC_BANKED
{
    uint16_t i;
    for (i = 0; i < sizeof(qrbuf); i++) { qrbuf[i] = 0; tmpbuf[i] = 0; }
    qsize = 0;
}
