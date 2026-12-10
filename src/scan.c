/* Insert Coin - what a scanned QR code means: core/qr.py and core/ur.py in C.
 *
 * Understood: an address or BIP21 URI, a PSBT as base64 or hex, a SeedQR,
 * BBQr multi-part codes (H hex, 2 base32, Z deflate + base32), and UR
 * (ur:crypto-psbt, ur:psbt, ur:bytes), single or animated, including the
 * fountain-coded parts, so missed frames come back in later ones.
 *
 * Everything here reads data from a camera pointed at who knows what: all
 * sizes are checked, all memory is capped, and the worst a code can do is
 * set an error. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "scan.h"
#include "sha256.h"

#define MAX_STORE   (2u << 20)      /* the most an animation may hold, all parts */
#define MAX_PAYLOAD (2u << 20)
#define UR_MAX_PARTS 10000
#define UR_MAX_MIXED 4096
#define UR_MAX_SEEN  40000

static void zero(void *p, size_t n) { volatile uint8_t *v = p; while (n--) *v++ = 0; }
static void set_err(char *e, size_t cap, const char *m) { if (e && cap) snprintf(e, cap, "%s", m); }

const char *scan_kind_name(scan_kind k)
{
    static const char *const N[] = { "nothing", "address", "psbt", "tx", "seedqr", "text", "teleport" };
    return (unsigned)k < sizeof(N) / sizeof(N[0]) ? N[k] : "?";
}

void scanned_free(scanned *s)
{
    if (s->data) { zero(s->data, s->len); free(s->data); }
    if (s->text) { zero(s->text, strlen(s->text)); free(s->text); }
    zero(s, sizeof(*s));
    s->sats = -1;
}

/* ================================================================ inflate */

typedef struct {
    const uint8_t *in;
    size_t inlen, inpos;
    uint32_t bitbuf;
    int bitcnt, err;
    uint8_t *out;
    size_t outlen, outcap, max;
} inf_s;

typedef struct { short count[16], symbol[288]; } huff;

static int getbits(inf_s *s, int need)
{
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->inpos >= s->inlen) { s->err = 1; return 0; }
        val |= (uint32_t)s->in[s->inpos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1));
}

static int put(inf_s *s, uint8_t b)
{
    if (s->outlen >= s->max) { s->err = 2; return 0; }
    if (s->outlen == s->outcap) {
        size_t nc = s->outcap ? s->outcap * 2 : 4096;
        uint8_t *n;
        if (nc > s->max) nc = s->max;
        n = realloc(s->out, nc);
        if (!n) { s->err = 3; return 0; }
        s->out = n;
        s->outcap = nc;
    }
    s->out[s->outlen++] = b;
    return 1;
}

static int construct(huff *h, const short *length, int n)
{
    short offs[16];
    int left = 1;
    memset(h->count, 0, sizeof(h->count));
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    for (int len = 1; len < 16; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;
    }
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int sym = 0; sym < n; sym++)
        if (length[sym]) h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}

static int decode_sym(inf_s *s, const huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        int count;
        code |= getbits(s, 1);
        if (s->err) return -1;
        count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int codes(inf_s *s, const huff *lc, const huff *dc)
{
    static const short LBASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const short LEXT[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const short DBASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const short DEXT[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    for (;;) {
        int sym = decode_sym(s, lc);
        if (sym < 0 || s->err) return -1;
        if (sym < 256) { if (!put(s, (uint8_t)sym)) return -1; continue; }
        if (sym == 256) return 0;
        sym -= 257;
        if (sym >= 29) return -1;
        {
            int len = LBASE[sym] + getbits(s, LEXT[sym]), d, dist;
            if (s->err) return -1;
            d = decode_sym(s, dc);
            if (d < 0 || d >= 30 || s->err) return -1;
            dist = DBASE[d] + getbits(s, DEXT[d]);
            if (s->err || (size_t)dist > s->outlen) return -1;
            while (len--) if (!put(s, s->out[s->outlen - (size_t)dist])) return -1;
        }
    }
}

static int fixed_block(inf_s *s)
{
    static huff lc, dc;
    static int built;
    if (!built) {
        short l[288];
        int i;
        for (i = 0; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        construct(&lc, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        construct(&dc, l, 30);
        built = 1;
    }
    return codes(s, &lc, &dc);
}

static int dynamic_block(inf_s *s)
{
    static const short ORDER[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    short l[320];
    huff lc, dc;
    int nlen = getbits(s, 5) + 257, ndist = getbits(s, 5) + 1, ncode = getbits(s, 4) + 4, idx, err;
    if (s->err || nlen > 286 || ndist > 30) return -1;
    for (idx = 0; idx < ncode; idx++) l[ORDER[idx]] = (short)getbits(s, 3);
    for (; idx < 19; idx++) l[ORDER[idx]] = 0;
    if (s->err || construct(&lc, l, 19) != 0) return -1;
    idx = 0;
    while (idx < nlen + ndist) {
        int sym = decode_sym(s, &lc), len = 0, rep;
        if (sym < 0 || s->err) return -1;
        if (sym < 16) { l[idx++] = (short)sym; continue; }
        if (sym == 16) {
            if (!idx) return -1;
            len = l[idx - 1];
            rep = 3 + getbits(s, 2);
        } else if (sym == 17) rep = 3 + getbits(s, 3);
        else rep = 11 + getbits(s, 7);
        if (s->err || idx + rep > nlen + ndist) return -1;
        while (rep--) l[idx++] = (short)len;
    }
    if (l[256] == 0) return -1;
    err = construct(&lc, l, nlen);
    if (err < 0 || (err > 0 && nlen != lc.count[0] + lc.count[1])) return -1;
    err = construct(&dc, l + nlen, ndist);
    if (err < 0 || (err > 0 && ndist != dc.count[0] + dc.count[1])) return -1;
    return codes(s, &lc, &dc);
}

uint8_t *inflate_raw(const uint8_t *in, size_t n, size_t max_out, size_t *out_len)
{
    inf_s s;
    int last;
    memset(&s, 0, sizeof(s));
    s.in = in; s.inlen = n; s.max = max_out;
    do {
        int type, r;
        last = getbits(&s, 1);
        type = getbits(&s, 2);
        if (s.err) goto fail;
        if (type == 0) {
            unsigned len, nlen;
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.inpos + 4 > s.inlen) goto fail;
            len = s.in[s.inpos] | (unsigned)s.in[s.inpos + 1] << 8;
            nlen = s.in[s.inpos + 2] | (unsigned)s.in[s.inpos + 3] << 8;
            s.inpos += 4;
            if (len != (~nlen & 0xFFFFu) || s.inpos + len > s.inlen) goto fail;
            while (len--) if (!put(&s, s.in[s.inpos++])) goto fail;
            r = 0;
        } else if (type == 1) r = fixed_block(&s);
        else if (type == 2) r = dynamic_block(&s);
        else goto fail;
        if (r || s.err) goto fail;
    } while (!last);
    *out_len = s.outlen;
    if (!s.out) s.out = malloc(1);
    return s.out;
fail:
    if (s.out) { zero(s.out, s.outcap); free(s.out); }
    return NULL;
}

/* ================================================================ BIP21 */

static int hexv(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* urllib unquote (plus: '+' is a space first, as parse_qs) */
static void unquote(char *s, int plus)
{
    char *w = s;
    for (const char *r = s; *r; r++) {
        if (plus && *r == '+') { *w++ = ' '; continue; }
        if (*r == '%' && hexv(r[1]) >= 0 && hexv(r[2]) >= 0) { *w++ = (char)(hexv(r[1]) << 4 | hexv(r[2])); r += 2; continue; }
        *w++ = *r;
    }
    *w = 0;
}

/* the first value of a query field (parse_qs: blank values skipped) */
static int query_get(const char *query, const char *name, char *out, size_t cap)
{
    const char *p = query;
    size_t nl = strlen(name);
    while (*p) {
        const char *end = strchr(p, '&'), *eq;
        size_t len = end ? (size_t)(end - p) : strlen(p);
        char key[64];
        eq = memchr(p, '=', len);
        if (eq && eq + 1 < p + len && (size_t)(eq - p) < sizeof(key)) {
            memcpy(key, p, (size_t)(eq - p));
            key[eq - p] = 0;
            unquote(key, 1);
            if (strlen(key) == nl && !memcmp(key, name, nl)) {
                size_t vl = (size_t)(p + len - eq - 1);
                if (vl >= cap) vl = cap - 1;
                memcpy(out, eq + 1, vl);
                out[vl] = 0;
                unquote(out, 1);
                return 1;
            }
        }
        if (!end) break;
        p = end + 1;
    }
    return 0;
}

static int parse_bip21(const char *s, scanned *out, char *err, size_t cap)
{
    char body[2048], q[256];
    const char *query;
    char *qm;
    snprintf(body, sizeof(body), "%s", s);
    if (!strncasecmp(body, "bitcoin:", 8)) memmove(body, body + 8, strlen(body + 8) + 1);
    qm = strchr(body, '?');
    query = "";
    if (qm) { *qm = 0; query = qm + 1; }
    out->kind = SC_ADDRESS;
    out->sats = -1;
    snprintf(out->address, sizeof(out->address), "%.127s", body);
    if (query_get(query, "amount", q, sizeof(q))) {
        char *dot = strchr(q, '.'), *frac = dot ? dot + 1 : q + strlen(q);
        size_t wl = dot ? (size_t)(dot - q) : strlen(q), fl = strlen(frac);
        uint64_t whole = 0, f = 0;
        int ok = fl <= 8 && wl + fl > 0 && wl <= 9;
        for (size_t i = 0; ok && i < wl; i++) { if (!isdigit((unsigned char)q[i])) ok = 0; else whole = whole * 10 + (uint64_t)(q[i] - '0'); }
        for (size_t i = 0; ok && i < 8; i++) {
            int dgt = i < fl ? frac[i] : '0';
            if (!isdigit((unsigned char)dgt)) ok = 0; else f = f * 10 + (uint64_t)(dgt - '0');
        }
        if (!ok) { set_err(err, cap, "bad amount in payment request"); return 0; }
        out->sats = (int64_t)(whole * 100000000ull + f);
    }
    if (query_get(query, "label", q, sizeof(q))) { unquote(q, 0); snprintf(out->label, sizeof(out->label), "%s", q); }
    if (query_get(query, "message", q, sizeof(q))) { unquote(q, 0); snprintf(out->message, sizeof(out->message), "%s", q); }
    return 1;
}

/* ================================================================ classify */

/* base64.b64decode(validate=True): the alphabet only, whole groups, padding at the end */
static int b64_strict(const char *in, size_t n, uint8_t *out)
{
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint32_t acc = 0;
    int bits = 0, o = 0;
    size_t pad = 0;
    if (n % 4) return -1;
    while (pad < 2 && pad < n && in[n - 1 - pad] == '=') pad++;
    for (size_t i = 0; i < n - pad; i++) {
        const char *p = in[i] ? strchr(A, in[i]) : NULL;
        if (!p) return -1;
        acc = acc << 6 | (uint32_t)(p - A);
        bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (uint8_t)(acc >> bits); }
    }
    return o;
}

static int all_digits(const char *s) { if (!*s) return 0; for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0; return 1; }

static int hex_bytes(const char *t, uint8_t **out, size_t *len)
{
    size_t n = strlen(t);
    if (n % 2) return 0;
    *out = malloc(n / 2 + 1);
    if (!*out) return 0;
    for (size_t i = 0; i < n / 2; i++) {
        int a = hexv(t[2 * i]), b = hexv(t[2 * i + 1]);
        if (a < 0 || b < 0) { free(*out); *out = NULL; return 0; }
        (*out)[i] = (uint8_t)(a << 4 | b);
    }
    *len = n / 2;
    return 1;
}

int scan_classify(const char *text, scanned *out, char *err, size_t cap)
{
    const char *a = text, *b;
    char *t, *low;
    size_t n;
    int ok = 1;
    memset(out, 0, sizeof(*out));
    out->sats = -1;
    while (*a && isspace((unsigned char)*a)) a++;
    b = a + strlen(a);
    while (b > a && isspace((unsigned char)b[-1])) b--;
    n = (size_t)(b - a);
    t = malloc(n + 1);
    low = malloc(n + 1);
    if (!t || !low) { free(t); free(low); set_err(err, cap, "out of memory"); return 0; }
    memcpy(t, a, n); t[n] = 0;
    for (size_t i = 0; i <= n; i++) low[i] = (char)tolower((unsigned char)t[i]);
    if (!strncmp(low, "bitcoin:", 8)) ok = parse_bip21(t, out, err, cap);
    else if (!strncmp(low, "lightning:", 10) || !strncmp(low, "lnbc", 4) || !strncmp(low, "lntb", 4) || !strncmp(low, "lnurl", 5)) {
        set_err(err, cap, "Lightning isn't supported yet"); ok = 0;
    } else if (!strncmp(t, "cHNidP", 6)) {
        out->data = malloc(n * 3 / 4 + 4);
        int r = out->data ? b64_strict(t, n, out->data) : -1;
        if (r < 0) { set_err(err, cap, "damaged PSBT"); ok = 0; }
        else { out->kind = SC_PSBT; out->len = (size_t)r; }
    } else if (!strncmp(low, "70736274ff", 10)) {
        if (!hex_bytes(t, &out->data, &out->len)) { set_err(err, cap, "damaged PSBT"); ok = 0; }
        else out->kind = SC_PSBT;
    } else if (all_digits(t) && (n == 48 || n == 96)) {
        out->kind = SC_SEEDQR;
        out->text = strdup(t);
    } else if (!strchr(t, ' ') && n >= 25 && n <= 90) {
        out->kind = SC_ADDRESS;
        snprintf(out->address, sizeof(out->address), "%s", t);
    } else if (!strchr(t, ' ') && n <= 1023 && n > 100 &&
               (!strncmp(low, "sp1q", 4) || !strncmp(low, "tsp1q", 5) || !strncmp(low, "sprt1q", 6))) {
        out->kind = SC_ADDRESS;                       /* a silent payment address */
        snprintf(out->address, sizeof(out->address), "%.127s", t);
    } else {
        out->kind = SC_TEXT;
        out->text = strdup(t);
    }
    zero(t, n); zero(low, n);
    free(t); free(low);
    if (!ok) scanned_free(out);
    return ok;
}

/* ================================================================ UR */

static const char *const BYTEWORDS =
    "able acid also apex aqua arch atom aunt away axis back bald barn belt beta bias "
    "blue body brag brew bulb buzz calm cash cats chef city claw code cola cook cost "
    "crux curl cusp cyan dark data days deli dice diet door down draw drop drum dull "
    "duty each easy echo edge epic even exam exit eyes fact fair fern figs film fish "
    "fizz flap flew flux foxy free frog fuel fund gala game gear gems gift girl glow "
    "good gray grim guru gush gyro half hang hard hawk heat help high hill holy hope "
    "horn huts iced idea idle inch inky into iris iron item jade jazz join jolt jowl "
    "judo jugs jump junk jury keep keno kept keys kick kiln king kite kiwi knob lamb "
    "lava lazy leaf legs liar limp lion list logo loud love luau luck lung main many "
    "math maze memo menu meow mild mint miss monk nail navy need news next noon note "
    "numb obey oboe omit onyx open oval owls paid part peck play plus poem pool pose "
    "puff puma purr quad quiz race ramp real redo rich road rock roof ruby ruin runs "
    "rust safe saga scar sets silk skew slot soap solo song stub surf swan taco task "
    "taxi tent tied time tiny toil tomb toys trip tuna twin ugly undo unit urge user "
    "vast very veto vial vibe view visa void vows wall wand warm wasp wave waxy webs "
    "what when whiz wolf work yank yawn yell yoga yurt zaps zero zest zinc zone zoom";

static int16_t minimal[26 * 26];

static void bw_init(void)
{
    static int done;
    if (done) return;
    for (int i = 0; i < 26 * 26; i++) minimal[i] = -1;
    for (int i = 0; i < 256; i++) {
        const char *w = BYTEWORDS + i * 5;
        minimal[(w[0] - 'a') * 26 + (w[3] - 'a')] = (int16_t)i;
    }
    done = 1;
}

uint32_t ic_crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

/* bytewords (minimal style) -> bytes, checksum checked; malloc'd */
static uint8_t *bytewords_decode(const char *text, size_t *len, char *err, size_t cap)
{
    size_t n = strlen(text), m;
    uint8_t *body;
    uint32_t crc;
    bw_init();
    if (n % 2 || n < 10) { set_err(err, cap, "bad bytewords length"); return NULL; }
    m = n / 2;
    body = malloc(m);
    if (!body) { set_err(err, cap, "out of memory"); return NULL; }
    for (size_t i = 0; i < m; i++) {
        int a = text[2 * i] - 'a', b = text[2 * i + 1] - 'a';
        if (a < 0 || a >= 26 || b < 0 || b >= 26 || minimal[a * 26 + b] < 0) {
            free(body); set_err(err, cap, "not bytewords"); return NULL;
        }
        body[i] = (uint8_t)minimal[a * 26 + b];
    }
    crc = ic_crc32(body, m - 4);
    if ((uint8_t)(crc >> 24) != body[m - 4] || (uint8_t)(crc >> 16) != body[m - 3] ||
        (uint8_t)(crc >> 8) != body[m - 2] || (uint8_t)crc != body[m - 1]) {
        free(body); set_err(err, cap, "UR checksum failed"); return NULL;
    }
    *len = m - 4;
    return body;
}

/* CBOR head: major type and value; skips tags; 0 on error */
static int cbor_head(const uint8_t *d, size_t n, size_t *pos, int *major, uint64_t *val)
{
    for (int depth = 0; depth < 16; depth++) {
        int ai;
        if (*pos >= n) return 0;
        *major = d[*pos] >> 5;
        ai = d[*pos] & 31;
        (*pos)++;
        if (ai < 24) *val = (uint64_t)ai;
        else if (ai >= 24 && ai <= 27) {
            int size = 1 << (ai - 24);
            if (*pos + (size_t)size > n) return 0;
            *val = 0;
            for (int i = 0; i < size; i++) *val = *val << 8 | d[(*pos)++];
        } else return 0;
        if (*major != 6) return 1;
    }
    return 0;
}

typedef struct { int *idx; int n; uint8_t *data; } ur_mix;

struct ur_dec {
    char      type[32];
    uint8_t  *result;
    size_t    result_len;
    int       seq_len;
    int       have_ck;
    uint32_t  checksum;
    size_t    msg_len, frag_len;
    uint8_t **simple;
    int       nsimple;
    ur_mix   *mixed;
    int       nmixed;
    uint32_t *seen;
    int       nseen;
};

static void ur_reset(ur_dec *u)
{
    if (u->result) { zero(u->result, u->result_len); free(u->result); }
    if (u->simple) {
        for (int i = 0; i < u->seq_len; i++) if (u->simple[i]) { zero(u->simple[i], u->frag_len); free(u->simple[i]); }
        free(u->simple);
    }
    for (int i = 0; i < u->nmixed; i++) { free(u->mixed[i].idx); zero(u->mixed[i].data, u->frag_len); free(u->mixed[i].data); }
    free(u->mixed);
    free(u->seen);
    memset(u, 0, sizeof(*u));
}

/* xoshiro256** seeded from 32 bytes, big-endian words */
typedef struct { uint64_t s[4]; } xo;
static uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }
static uint64_t xo_next(xo *r)
{
    uint64_t *s = r->s, result = rotl(s[1] * 5, 7) * 9, t = s[1] << 17;
    s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t;
    s[3] = rotl(s[3], 45);
    return result;
}
static double xo_double(xo *r) { return (double)xo_next(r) / 18446744073709551616.0; }
static int xo_int(xo *r, int low, int high) { return (int)(xo_double(r) * (double)(high - low + 1)) + low; }

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* the fragment indexes in part seq_num (sorted); count returned, -1 on error */
static int choose_fragments(uint32_t seq_num, int seq_len, uint32_t checksum, int *out)
{
    uint8_t in[8], seed[32];
    xo r;
    double *P, *probs, total = 0;
    int *alias, *S, *L, ns = 0, nl = 0, degree, *rem, nrem;
    if ((int64_t)seq_num <= seq_len) { out[0] = (int)seq_num - 1; return 1; }
    for (int i = 0; i < 4; i++) { in[i] = (uint8_t)(seq_num >> (24 - 8 * i)); in[4 + i] = (uint8_t)(checksum >> (24 - 8 * i)); }
    sha256(in, 8, seed);
    for (int i = 0; i < 4; i++) {
        r.s[i] = 0;
        for (int k = 0; k < 8; k++) r.s[i] = r.s[i] << 8 | seed[i * 8 + k];
    }
    P = malloc(sizeof(double) * (size_t)seq_len);
    probs = malloc(sizeof(double) * (size_t)seq_len);
    alias = malloc(sizeof(int) * (size_t)seq_len);
    S = malloc(sizeof(int) * (size_t)seq_len);
    L = malloc(sizeof(int) * (size_t)seq_len);
    rem = malloc(sizeof(int) * (size_t)seq_len);
    if (!P || !probs || !alias || !S || !L || !rem) { degree = -1; goto out; }
    /* the Walker/Vose alias sampler, built exactly as the reference code */
    for (int i = 1; i <= seq_len; i++) total += 1.0 / i;
    for (int i = 0; i < seq_len; i++) { P[i] = (1.0 / (i + 1)) * seq_len / total; probs[i] = 0; alias[i] = 0; }
    for (int i = seq_len - 1; i >= 0; i--) { if (P[i] < 1) S[ns++] = i; else L[nl++] = i; }
    while (ns && nl) {
        int a = S[--ns], g = L[--nl];
        probs[a] = P[a];
        alias[a] = g;
        P[g] += P[a] - 1;
        if (P[g] < 1) S[ns++] = g; else L[nl++] = g;
    }
    while (nl) probs[L[--nl]] = 1.0;
    while (ns) probs[S[--ns]] = 1.0;
    {
        double r1 = xo_double(&r), r2 = xo_double(&r);
        int i = (int)(seq_len * r1);
        degree = (r2 < probs[i] ? i : alias[i]) + 1;
    }
    for (int i = 0; i < seq_len; i++) rem[i] = i;
    nrem = seq_len;
    for (int k = 0; k < seq_len; k++) {          /* shuffle, keep the first `degree` */
        int j = xo_int(&r, 0, nrem - 1);
        if (k < degree) out[k] = rem[j];
        memmove(rem + j, rem + j + 1, sizeof(int) * (size_t)(nrem - j - 1));
        nrem--;
        if (k + 1 >= degree) break;              /* the rest can't change the first ones */
    }
    qsort(out, (size_t)degree, sizeof(int), cmp_int);
out:
    free(P); free(probs); free(alias); free(S); free(L); free(rem);
    return degree;
}

static void xor_into(uint8_t *a, const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) a[i] ^= b[i]; }

/* takes ownership of idx and data */
static int ur_process(ur_dec *u, int *idx, int n, uint8_t *data)
{
    typedef struct { int *idx; int n; uint8_t *data; } item;
    item *queue = malloc(sizeof(item) * (UR_MAX_MIXED + 2));
    int nq = 0;
    if (!queue) { free(idx); free(data); return 0; }
    queue[nq++] = (item){ idx, n, data };
    while (nq) {
        item it = queue[--nq];
        /* strip fragments already known */
        for (int k = 0; k < it.n && it.n > 1;) {
            int i = it.idx[k];
            if (u->simple[i]) {
                xor_into(it.data, u->simple[i], u->frag_len);
                memmove(it.idx + k, it.idx + k + 1, sizeof(int) * (size_t)(it.n - k - 1));
                it.n--;
            } else k++;
        }
        if (it.n == 1) {
            int i = it.idx[0];
            free(it.idx);
            if (u->simple[i]) { zero(it.data, u->frag_len); free(it.data); continue; }
            u->simple[i] = it.data;
            u->nsimple++;
            /* anything mixed that has i can now shrink */
            for (int m = 0; m < u->nmixed;) {
                int has = 0;
                for (int k = 0; k < u->mixed[m].n; k++) if (u->mixed[m].idx[k] == i) has = 1;
                if (has && nq < UR_MAX_MIXED + 1) {
                    queue[nq++] = (item){ u->mixed[m].idx, u->mixed[m].n, u->mixed[m].data };
                    u->mixed[m] = u->mixed[--u->nmixed];
                } else m++;
            }
        } else {
            int dup = 0;
            for (int m = 0; m < u->nmixed && !dup; m++)
                if (u->mixed[m].n == it.n && !memcmp(u->mixed[m].idx, it.idx, sizeof(int) * (size_t)it.n)) dup = 1;
            if (dup || it.n == 0 || u->nmixed >= UR_MAX_MIXED) { free(it.idx); zero(it.data, u->frag_len); free(it.data); continue; }
            if (!u->mixed) u->mixed = malloc(sizeof(ur_mix) * UR_MAX_MIXED);
            if (!u->mixed) { free(it.idx); free(it.data); continue; }
            u->mixed[u->nmixed++] = (ur_mix){ it.idx, it.n, it.data };
        }
    }
    free(queue);
    return 1;
}

/* returns 1 if new, 0 if not, -1 error (err set), -2 "couldn't read" */
static int ur_add(ur_dec *u, const char *text, char *err, size_t cap)
{
    char *low, *p1, *p2;
    size_t n;
    int ret = -1;
    if (u->result) return 0;
    while (*text && isspace((unsigned char)*text)) text++;
    n = strlen(text);
    while (n && isspace((unsigned char)text[n - 1])) n--;
    low = malloc(n + 1);
    if (!low) return -2;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)text[i]);
    low[n] = 0;
    if (strncmp(low, "ur:", 3)) { set_err(err, cap, "not a UR"); goto out; }
    p1 = strchr(low + 3, '/');
    if (!p1) { set_err(err, cap, "bad UR"); goto out; }
    *p1++ = 0;
    p2 = strchr(p1, '/');
    if (!p2) {                                         /* single part */
        size_t len;
        uint8_t *msg = bytewords_decode(p1, &len, err, cap);
        if (!msg) goto out;
        snprintf(u->type, sizeof(u->type), "%s", low + 3);
        u->result = msg;
        u->result_len = len;
        ret = 1;
        goto out;
    }
    *p2++ = 0;
    if (strchr(p2, '/')) { set_err(err, cap, "bad UR"); goto out; }
    {
        unsigned long long sn, sl;
        char dash, tail;
        uint8_t *body, *frag;
        size_t blen, pos = 0;
        int major;
        uint64_t v[4], flen;
        int *idx, degree;
        if (sscanf(p1, "%llu%c%llu%c", &sn, &dash, &sl, &tail) != 3 || dash != '-' || !isdigit((unsigned char)p1[0])) {
            set_err(err, cap, "bad UR sequence"); goto out;
        }
        body = bytewords_decode(p2, &blen, err, cap);
        if (!body) goto out;
        if (!cbor_head(body, blen, &pos, &major, &v[0]) || major != 4 || v[0] != 5) {
            free(body); set_err(err, cap, "bad UR part"); goto out;
        }
        for (int i = 0; i < 4; i++)
            if (!cbor_head(body, blen, &pos, &major, &v[i]) || major != 0) { free(body); set_err(err, cap, "bad UR part"); goto out; }
        if (!cbor_head(body, blen, &pos, &major, &flen) || major != 2 || flen > blen - pos) {
            free(body); set_err(err, cap, "bad UR part"); goto out;
        }
        if (v[0] != sn || v[1] != sl) { free(body); set_err(err, cap, "UR part header mismatch"); goto out; }
        if (!flen || v[1] < 1 || v[1] > UR_MAX_PARTS || v[0] < 1 || !v[2] || v[2] > v[1] * flen) {
            free(body); set_err(err, cap, "bad UR part"); goto out;
        }
        if (v[0] > 0xFFFFFFFFull || v[3] > 0xFFFFFFFFull || v[1] * flen > MAX_PAYLOAD) { free(body); ret = -2; goto out; }
        if (u->have_ck && ((uint32_t)v[3] != u->checksum || strcmp(u->type, low + 3) || flen != u->frag_len)) {
            if (flen != u->frag_len && (uint32_t)v[3] == u->checksum) { free(body); set_err(err, cap, "bad UR part"); goto out; }
            ur_reset(u);                                    /* a different animation started */
        }
        if (!u->have_ck) {
            snprintf(u->type, sizeof(u->type), "%s", low + 3);
            u->seq_len = (int)v[1];
            u->checksum = (uint32_t)v[3];
            u->msg_len = (size_t)v[2];
            u->frag_len = (size_t)flen;
            u->have_ck = 1;
            u->simple = calloc((size_t)u->seq_len, sizeof(uint8_t *));
            if (!u->simple) { free(body); ret = -2; goto out; }
        }
        for (int i = 0; i < u->nseen; i++) if (u->seen[i] == (uint32_t)sn) { free(body); ret = 0; goto out; }
        if (u->nseen >= UR_MAX_SEEN) { free(body); ret = 0; goto out; }
        if (!u->seen) u->seen = malloc(sizeof(uint32_t) * UR_MAX_SEEN);
        if (!u->seen) { free(body); ret = -2; goto out; }
        u->seen[u->nseen++] = (uint32_t)sn;
        idx = malloc(sizeof(int) * (size_t)u->seq_len);
        frag = malloc(u->frag_len);
        if (!idx || !frag) { free(idx); free(frag); free(body); ret = -2; goto out; }
        memcpy(frag, body + pos, u->frag_len);
        zero(body, blen);
        free(body);
        degree = choose_fragments((uint32_t)sn, u->seq_len, u->checksum, idx);
        if (degree < 1) { free(idx); free(frag); ret = -2; goto out; }
        ur_process(u, idx, degree, frag);
        if (u->nsimple == u->seq_len) {
            uint8_t *msg = malloc(u->frag_len * (size_t)u->seq_len);
            if (!msg) { ret = -2; goto out; }
            for (int i = 0; i < u->seq_len; i++) memcpy(msg + (size_t)i * u->frag_len, u->simple[i], u->frag_len);
            if (ic_crc32(msg, u->msg_len) != u->checksum) {
                zero(msg, u->frag_len * (size_t)u->seq_len);
                free(msg);
                ur_reset(u);
                set_err(err, cap, "UR message checksum failed; rescanning");
                goto out;
            }
            u->result = msg;
            u->result_len = u->msg_len;
        }
        ret = 1;
    }
out:
    zero(low, n);
    free(low);
    return ret;
}

/* ================================================================ BBQr */

static int b36(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    return -1;
}

static int bbqr_header(const char *f, char *enc, char *type, int *total, int *idx)
{
    int a, b, c, d;
    if (strlen(f) < 8 || f[0] != 'B' || f[1] != '$') return 0;
    a = b36(f[4]); b = b36(f[5]); c = b36(f[6]); d = b36(f[7]);
    if (a < 0 || b < 0 || c < 0 || d < 0) return 0;
    *enc = f[2]; *type = f[3];
    *total = a * 36 + b; *idx = c * 36 + d;
    if (!strchr("H2Z", *enc) || !*enc || *total < 1 || *idx >= *total) return 0;
    return 1;
}

static uint8_t *b32_decode(const char *s, size_t n, size_t *len)
{
    uint8_t *out = malloc(n * 5 / 8 + 1);
    uint32_t acc = 0;
    int bits = 0;
    size_t k = 0;
    /* base64.b32decode: upper case only; padding must make whole groups */
    if (!out) return NULL;
    if (n % 8 == 1 || n % 8 == 3 || n % 8 == 6) { free(out); return NULL; }
    for (size_t i = 0; i < n; i++) {
        int v;
        char c = s[i];
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= '2' && c <= '7') v = c - '2' + 26;
        else { free(out); return NULL; }
        acc = acc << 5 | (uint32_t)v;
        bits += 5;
        if (bits >= 8) { out[k++] = (uint8_t)(acc >> (bits - 8)); bits -= 8; }
    }
    *len = k;
    return out;
}

static void bbqr_clear(collector *c)
{
    if (c->parts) {
        for (int i = 0; i < c->total; i++) if (c->parts[i]) { zero(c->parts[i], strlen(c->parts[i])); free(c->parts[i]); }
        free(c->parts);
    }
    c->parts = NULL;
    c->nparts = 0;
}

static void fail_all(collector *c, const char *msg)
{
    snprintf(c->error, sizeof(c->error), "%s", msg);
    bbqr_clear(c);
    c->total = 0;
    if (c->ur) { ur_reset(c->ur); free(c->ur); c->ur = NULL; }
}

static void finish_bbqr(collector *c)
{
    size_t n = 0, len = 0;
    char *all;
    uint8_t *data = NULL;
    for (int i = 0; i < c->total; i++) n += strlen(c->parts[i]);
    all = malloc(n + 1);
    if (!all) { fail_all(c, "couldn't read that code"); return; }
    all[0] = 0;
    for (int i = 0, p = 0; i < c->total; i++) { size_t l = strlen(c->parts[i]); memcpy(all + p, c->parts[i], l); p += (int)l; all[p] = 0; }
    if (c->enc == 'H') {
        if (!hex_bytes(all, &data, &len)) data = NULL;
    } else {
        uint8_t *raw = b32_decode(all, n, &len);
        if (raw && c->enc == 'Z') {
            size_t rl = len;
            data = inflate_raw(raw, rl, MAX_PAYLOAD, &len);
            zero(raw, rl);
            free(raw);
        } else data = raw;
    }
    zero(all, n);
    free(all);
    if (!data) {
        snprintf(c->error, sizeof(c->error), "damaged BBQr data");
        bbqr_clear(c);
        c->parts = calloc((size_t)c->total, sizeof(char *));
        return;
    }
    if (c->type == 'P' || c->type == 'T') {
        c->res.kind = c->type == 'P' ? SC_PSBT : SC_TX;
        c->res.sats = -1;
        c->res.data = data;
        c->res.len = len;
        c->done = 1;
    } else if (c->type == 'U' || c->type == 'J') {
        char *t = malloc(len + 1), err[96];
        if (t) { memcpy(t, data, len); t[len] = 0; }
        zero(data, len);
        free(data);
        if (!t) { fail_all(c, "couldn't read that code"); return; }
        if (scan_classify(t, &c->res, err, sizeof(err))) c->done = 1;
        else fail_all(c, err);
        zero(t, len);
        free(t);
    } else if (c->type == 'R' || c->type == 'S' || c->type == 'E') {
        char tt[2] = { c->type, 0 };
        c->res.kind = SC_TELEPORT;
        c->res.sats = -1;
        c->res.data = data;
        c->res.len = len;
        c->res.text = strdup(tt);
        c->done = 1;
    } else {
        zero(data, len);
        free(data);
        snprintf(c->error, sizeof(c->error), "unsupported BBQr type %c", c->type);
        bbqr_clear(c);
        c->parts = calloc((size_t)c->total, sizeof(char *));
    }
}

/* ================================================================ collector */

void collector_init(collector *c) { memset(c, 0, sizeof(*c)); c->res.sats = -1; }

void collector_free(collector *c)
{
    bbqr_clear(c);
    if (c->ur) { ur_reset(c->ur); free(c->ur); }
    scanned_free(&c->res);
    memset(c, 0, sizeof(*c));
    c->res.sats = -1;
}

void collector_progress(const collector *c, int *got, int *total)
{
    if (c->ur) { *got = c->ur->nsimple; *total = c->ur->seq_len; }
    else { *got = c->nparts; *total = c->total; }
}

static int add_ur(collector *c, const char *text)
{
    int r;
    if (!c->ur) c->ur = calloc(1, sizeof(ur_dec));
    if (!c->ur) { fail_all(c, "couldn't read that code"); return 0; }
    r = ur_add(c->ur, text, c->error, sizeof(c->error));
    if (r == -2) { fail_all(c, "couldn't read that code"); return 0; }
    if (r < 0) return 0;
    if (c->ur->result) {
        size_t pos = 0;
        int major;
        uint64_t len;
        const char *ty = c->ur->type;
        if (!strcmp(ty, "crypto-psbt") || !strcmp(ty, "psbt") || !strcmp(ty, "bytes")) {
            if (!cbor_head(c->ur->result, c->ur->result_len, &pos, &major, &len) || major != 2 || len > c->ur->result_len - pos) {
                snprintf(c->error, sizeof(c->error), "unsupported UR content (%s)", ty);
                ur_reset(c->ur); free(c->ur); c->ur = NULL;
                return 0;
            }
            if (strcmp(ty, "bytes")) {
                c->res.kind = SC_PSBT;
                c->res.sats = -1;
                c->res.data = malloc(len ? len : 1);
                if (!c->res.data) { fail_all(c, "couldn't read that code"); return 0; }
                memcpy(c->res.data, c->ur->result + pos, len);
                c->res.len = len;
                c->done = 1;
            } else {
                char *t = malloc(len + 1), err[96];
                if (!t) { fail_all(c, "couldn't read that code"); return 0; }
                memcpy(t, c->ur->result + pos, len);
                t[len] = 0;
                if (scan_classify(t, &c->res, err, sizeof(err))) c->done = 1;
                else { zero(t, len); free(t); fail_all(c, err); return 0; }
                zero(t, len);
                free(t);
            }
        } else {
            snprintf(c->error, sizeof(c->error), "%.40s codes aren't supported", ty);
            ur_reset(c->ur); free(c->ur); c->ur = NULL;
        }
    }
    return r;
}

int collector_add(collector *c, const char *text)
{
    char enc, type;
    int total, idx;
    const char *t = text;
    size_t n;
    char *s;
    if (c->done) return 0;
    while (*t && isspace((unsigned char)*t)) t++;
    n = strlen(t);
    while (n && isspace((unsigned char)t[n - 1])) n--;
    s = malloc(n + 1);
    if (!s) return 0;
    memcpy(s, t, n);
    s[n] = 0;
    if (n >= 3 && tolower((unsigned char)s[0]) == 'u' && tolower((unsigned char)s[1]) == 'r' && s[2] == ':') {
        int r = add_ur(c, s);
        zero(s, n); free(s);
        return r > 0;
    }
    if (bbqr_header(s, &enc, &type, &total, &idx)) {
        size_t stored = 0;
        if (c->total && (total != c->total || enc != c->enc || type != c->type)) bbqr_clear(c);
        if (!c->parts || total != c->total) {
            bbqr_clear(c);
            c->parts = calloc((size_t)total, sizeof(char *));
            if (!c->parts) { zero(s, n); free(s); fail_all(c, "couldn't read that code"); return 0; }
        }
        c->total = total; c->enc = enc; c->type = type;
        if (c->parts[idx]) { zero(s, n); free(s); return 0; }
        for (int i = 0; i < total; i++) if (c->parts[i]) stored += strlen(c->parts[i]);
        if (stored + n > MAX_STORE) { zero(s, n); free(s); fail_all(c, "too big to scan"); return 0; }
        c->parts[idx] = strdup(s + 8);
        zero(s, n); free(s);
        if (!c->parts[idx]) { fail_all(c, "couldn't read that code"); return 0; }
        c->nparts++;
        if (c->nparts == total) finish_bbqr(c);
        return 1;
    }
    {
        char err[96];
        int ok = scan_classify(s, &c->res, err, sizeof(err));
        zero(s, n); free(s);
        if (ok) { c->done = 1; return 1; }
        snprintf(c->error, sizeof(c->error), "%s", err);
        return 0;
    }
}
