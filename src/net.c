/* Insert Coin - Switch Edition: TCP/TLS and the Electrum client. See net.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "net.h"
#include "plat.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"

#define MAX_REPLY (16u << 20)    /* the biggest real reply: a 4 MB transaction in hex */
#define TIMEOUT_S 30

extern const char IC_CACERT[];
extern const size_t IC_CACERT_LEN;

static void err_set(char *err, size_t cap, const char *fmt, const char *a)
{
    if (err && cap) snprintf(err, cap, fmt, a ? a : "");
}

int net_link_up(void) { return plat_net_up(); }

/* Mbed TLS's millisecond clock: the tick counter (19.2 MHz) */
mbedtls_ms_time_t mbedtls_ms_time(void) { return (mbedtls_ms_time_t)(plat_ticks() / (PLAT_HZ / 1000)); }

/* ---------------------------------------------------------------- hosts */

int net_private_host(const char *host)
{
    size_t n = strlen(host);
    struct in_addr a;
    const char *ends[] = { ".onion", ".local", ".lan" };
    if (!strcmp(host, "localhost")) return 1;
    for (int i = 0; i < 3; i++) {
        size_t k = strlen(ends[i]);
        if (n >= k && !strcasecmp(host + n - k, ends[i])) return 1;
    }
    if (inet_pton(AF_INET, host, &a) == 1) {
        uint32_t ip = ntohl(a.s_addr);
        return (ip >> 24) == 10 || (ip >> 24) == 127 || (ip >> 20) == 0xac1 ||
               (ip >> 16) == 0xc0a8 || (ip >> 16) == 0xa9fe;
    }
    return 0;
}

const char *default_server(const char *network)
{
    if (!strcmp(network, "bitcoin")) return "ssl://electrum.blockstream.info:50002";
    if (!strcmp(network, "testnet")) return "ssl://mempool.space:40002";
    return "ssl://mempool.space:60602";
}

int parse_server(const char *text, char *out, size_t cap)
{
    char t[300], scheme[8] = "", host[256];
    const char *rest, *colon;
    size_t n;
    long port;
    char *e;
    while (*text && isspace((unsigned char)*text)) text++;
    snprintf(t, sizeof(t), "%s", text);
    n = strlen(t);
    while (n && (isspace((unsigned char)t[n - 1]) || t[n - 1] == '/')) t[--n] = 0;
    if ((rest = strstr(t, "://"))) {
        size_t k = (size_t)(rest - t);
        if (k >= sizeof(scheme)) return 0;
        for (size_t i = 0; i < k; i++) scheme[i] = (char)tolower((unsigned char)t[i]);
        scheme[k] = 0;
        rest += 3;
    } else {
        /* host:port:t / host:port:s, or host:port */
        char *a = strchr(t, ':'), *b = a ? strchr(a + 1, ':') : NULL;
        if (!a) return 0;
        if (b) {
            if (strchr(b + 1, ':') || (tolower((unsigned char)b[1]) != 't' && tolower((unsigned char)b[1]) != 's') || b[2])
                return 0;
            strcpy(scheme, tolower((unsigned char)b[1]) == 't' ? "tcp" : "ssl");
            *b = 0;
        } else {
            char h[256];
            snprintf(h, sizeof(h), "%.*s", (int)(a - t), t);
            strcpy(scheme, net_private_host(h) ? "tcp" : "ssl");
        }
        rest = t;
    }
    if (strcmp(scheme, "ssl") && strcmp(scheme, "tcp")) return 0;
    colon = strrchr(rest, ':');
    if (!colon || colon == rest || (size_t)(colon - rest) >= sizeof(host)) return 0;
    snprintf(host, sizeof(host), "%.*s", (int)(colon - rest), rest);
    for (char *c = host; *c; c++) {
        if (!isalnum((unsigned char)*c) && *c != '.' && *c != '-') return 0;
        *c = (char)tolower((unsigned char)*c);
    }
    port = strtol(colon + 1, &e, 10);
    if (*e || port < 1 || port > 65535 || !isdigit((unsigned char)colon[1])) return 0;
    snprintf(out, cap, "%s://%s:%ld", scheme, host, port);
    return 1;
}

/* ---------------------------------------------------------------- sockets + TLS */

static struct {
    int fd, tls, up;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_entropy_context ent;
    char *buf;                   /* read buffer */
    size_t blen, bcap, consumed;
    int id;
} c = { .fd = -1 };

static mbedtls_x509_crt roots;
static int roots_ready;

static int entropy_source(void *d, unsigned char *out, size_t len, size_t *olen)
{
    (void)d;
    if (!plat_random(out, (uint32_t)len)) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    *olen = len;
    return 0;
}

/* The 3DS's sockets ignore SO_RCVTIMEO: wait with poll before reading, so
 * a server that goes quiet can't hang the app (elsewhere the socket
 * timeout does it, and this is always ready). */
#ifdef IC_3DS
#include <poll.h>
static int readable(int fd, int ms)
{
    struct pollfd p = { fd, POLLIN, 0 };
    return poll(&p, 1, ms) > 0;
}
#else
#define readable(fd, ms) 1
#endif

static int bio_send(void *ctx, const unsigned char *b, size_t n)
{
    ssize_t k = send(*(int *)ctx, b, n, 0);
    if (k < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_SEND_FAILED;
    return (int)k;
}

static int bio_recv(void *ctx, unsigned char *b, size_t n)
{
    ssize_t k;
    if (!readable(*(int *)ctx, TIMEOUT_S * 1000)) return MBEDTLS_ERR_SSL_TIMEOUT;
    k = recv(*(int *)ctx, b, n, 0);
    if (k < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_NET_RECV_FAILED;
    return (int)k;
}

static int load_roots(void)
{
    const char *extra;
    if (roots_ready) return 1;
    mbedtls_x509_crt_init(&roots);
    /* some roots use what Mbed TLS can't parse: those are skipped (> 0) */
    if (mbedtls_x509_crt_parse(&roots, (const unsigned char *)IC_CACERT, IC_CACERT_LEN) < 0) return 0;
    if ((extra = getenv("IC_CA_FILE"))) {               /* tests: their own CA */
        FILE *f = fopen(extra, "rb");
        if (f) {
            static char pem[65536];
            size_t n = fread(pem, 1, sizeof(pem) - 1, f);
            fclose(f);
            pem[n] = 0;
            mbedtls_x509_crt_parse(&roots, (const unsigned char *)pem, n + 1);
        }
    }
    roots_ready = 1;
    return 1;
}

static int raw_write(const void *d, size_t n)
{
    const unsigned char *p = d;
    while (n) {
        int k;
        if (c.tls) {
            k = mbedtls_ssl_write(&c.ssl, p, n);
            if (k == MBEDTLS_ERR_SSL_WANT_READ || k == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        } else {
            k = (int)send(c.fd, p, n, 0);
        }
        if (k <= 0) return 0;
        p += k; n -= (size_t)k;
    }
    return 1;
}

static int raw_read(void *d, size_t n)
{
    for (;;) {
        int k;
        if (!c.tls && !readable(c.fd, TIMEOUT_S * 1000)) return -1;
        k = c.tls ? mbedtls_ssl_read(&c.ssl, d, n) : (int)recv(c.fd, d, n, 0);
        if (c.tls && (k == MBEDTLS_ERR_SSL_WANT_READ || k == MBEDTLS_ERR_SSL_WANT_WRITE)) continue;
        if (c.tls && k == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        return k;
    }
}

void el_close(void)
{
    if (c.tls) {
        mbedtls_ssl_close_notify(&c.ssl);
        mbedtls_ssl_free(&c.ssl);
        mbedtls_ssl_config_free(&c.conf);
        mbedtls_ctr_drbg_free(&c.drbg);
        mbedtls_entropy_free(&c.ent);
    }
    if (c.fd >= 0) close(c.fd);
    free(c.buf);
    memset(&c, 0, sizeof(c));
    c.fd = -1;
}

int el_connected(void) { return c.up; }

/* ---------------------------------------------------------------- .local names
 * Home servers are often known by a .local name (umbrel.local,
 * start9.local), which only multicast DNS answers: the devices on the
 * network reply themselves. The Switch's resolver asks DNS servers only, so
 * the app asks on the network itself (RFC 6762): one A query to
 * 224.0.0.251:5353 from an ordinary port, which responders answer straight
 * back ("legacy unicast", section 6.7), three tries a second apart.
 * IC_MDNS_ADDR (ip:port) points it elsewhere, for the tests. */

static int skip_name(const uint8_t *m, int n, int i)
{
    while (i < n) {
        if (!m[i]) return i + 1;
        if ((m[i] & 0xc0) == 0xc0) return i + 2 <= n ? i + 2 : -1;
        i += m[i] + 1;
    }
    return -1;
}

/* the name at i, dotted, lower case (follows compression) */
static int read_name(const uint8_t *m, int n, int i, char *out, int cap)
{
    int k = 0, jumps = 0;
    while (i < n && jumps < 20) {
        int l = m[i];
        if (!l) { out[k] = 0; return 1; }
        if ((l & 0xc0) == 0xc0) {
            if (i + 1 >= n) return 0;
            i = (l & 0x3f) << 8 | m[i + 1];
            jumps++;
            continue;
        }
        if (i + 1 + l > n || k + l + 2 > cap) return 0;
        if (k) out[k++] = '.';
        for (int j = 0; j < l; j++) out[k++] = (char)tolower(m[i + 1 + j]);
        i += l + 1;
    }
    return 0;
}

static int mdns_resolve(const char *host, struct in_addr *addr)
{
    uint8_t q[300], r[1500];
    int n = 0, fd, ok = 0;
    struct sockaddr_in to;
    struct timeval tv = { 1, 0 };
    const char *p = host, *env = getenv("IC_MDNS_ADDR");
    char want[256];
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(5353);
    inet_pton(AF_INET, "224.0.0.251", &to.sin_addr);
    if (env) {
        char ip[64];
        int port = 0;
        if (sscanf(env, "%63[^:]:%d", ip, &port) == 2) { inet_pton(AF_INET, ip, &to.sin_addr); to.sin_port = htons((uint16_t)port); }
    }
    /* the query: id 0, no flags, one question: host A IN */
    memset(q, 0, 12);
    q[5] = 1;
    n = 12;
    while (*p) {
        const char *dot = strchr(p, '.');
        int l = dot ? (int)(dot - p) : (int)strlen(p);
        if (l < 1 || l > 63 || n + l + 6 > (int)sizeof(q)) return 0;
        q[n++] = (uint8_t)l;
        memcpy(q + n, p, (size_t)l);
        n += l;
        p += l + (dot ? 1 : 0);
        if (!dot) break;
    }
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;        /* A */
    q[n++] = 0; q[n++] = 1;        /* IN */
    snprintf(want, sizeof(want), "%s", host);
    for (char *c = want; *c; c++) *c = (char)tolower((unsigned char)*c);
    if ((fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) return 0;
#ifdef SO_RCVTIMEO
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#else
    (void)tv;
#endif
    for (int attempt = 0; attempt < 3 && !ok; attempt++) {
        if (sendto(fd, q, (size_t)n, 0, (struct sockaddr *)&to, sizeof(to)) < 0) break;
        for (;;) {
            int got = readable(fd, 1000) ? (int)recvfrom(fd, r, sizeof(r), 0, NULL, NULL) : -1, i, qd, an;
            if (got < 12) break;   /* timeout: ask again */
            qd = r[4] << 8 | r[5];
            an = (r[6] << 8 | r[7]) + (r[8] << 8 | r[9]) + (r[10] << 8 | r[11]);
            i = 12;
            for (int k = 0; k < qd && i > 0; k++) { i = skip_name(r, got, i); if (i > 0) i += 4; }
            for (int k = 0; k < an && i > 0 && i + 10 <= got; k++) {
                char name[256];
                int ni = i, type, len;
                i = skip_name(r, got, i);
                if (i < 0 || i + 10 > got) break;
                type = r[i] << 8 | r[i + 1];
                len = r[i + 8] << 8 | r[i + 9];
                i += 10;
                if (i + len > got) break;
                if (type == 1 && len == 4 && read_name(r, got, ni, name, sizeof(name)) && !strcmp(name, want)) {
                    memcpy(&addr->s_addr, r + i, 4);
                    ok = 1;
                    break;
                }
                i += len;
            }
            if (ok) break;
        }
    }
    close(fd);
    return ok;
}

static int ends_with(const char *s, const char *end)
{
    size_t a = strlen(s), b = strlen(end);
    return a >= b && !strcasecmp(s + a - b, end);
}

static int tcp_open(const char *host, int port, char *err, size_t cap)
{
    struct addrinfo hints, *res = NULL, *r;
    char ps[8];
    int fd = -1;
    struct timeval tv = { TIMEOUT_S, 0 };
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;   /* the Switch's sockets are IPv4 */
    hints.ai_socktype = SOCK_STREAM;
    snprintf(ps, sizeof(ps), "%d", port);
    if (getaddrinfo(host, ps, &hints, &res) || !res) {
        struct in_addr a;
        struct sockaddr_in sa;
        res = NULL;
        if (!ends_with(host, ".local") || !mdns_resolve(host, &a)) {
            err_set(err, cap, ends_with(host, ".local") ? "can't find %s: no answer on this network (try its IP address)"
                                                        : "can't find %s", host);
            return -1;
        }
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((uint16_t)port);
        sa.sin_addr = a;
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd >= 0) {
#ifdef SO_RCVTIMEO
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
            if (connect(fd, (struct sockaddr *)&sa, sizeof(sa))) { close(fd); fd = -1; }
        }
        if (fd < 0) {
            char ip[32];
            inet_ntop(AF_INET, &a, ip, sizeof(ip));
            if (err && cap) snprintf(err, cap, "found %s at %s, but port %d didn't answer", host, ip, port);
        }
        return fd;
    }
    for (r = res; r; r = r->ai_next) {
        fd = socket(r->ai_family, r->ai_socktype, r->ai_protocol);
        if (fd < 0) continue;
#ifdef SO_RCVTIMEO
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#else
        (void)tv;
#endif
        if (!connect(fd, r->ai_addr, r->ai_addrlen)) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        if (err && cap) snprintf(err, cap, "can't reach %s (is port %d right?)", host, port);
    }
    return fd;
}

static cJSON *version_params(void)
{
    cJSON *p = cJSON_CreateArray();
    cJSON_AddItemToArray(p, cJSON_CreateString("czwallet 0.1"));
    cJSON_AddItemToArray(p, cJSON_CreateString("1.4"));
    return p;
}

int el_connect(const char *url, char *err, size_t cap)
{
    char u[300], host[256];
    const char *rest, *colon;
    int port, tls, verify, r;
    cJSON *v;
    el_close();
    if (!parse_server(url, u, sizeof(u))) { err_set(err, cap, "not a server address%s", ""); return 0; }
    tls = !strncmp(u, "ssl://", 6);
    rest = u + 6;
    colon = strrchr(rest, ':');
    snprintf(host, sizeof(host), "%.*s", (int)(colon - rest), rest);
    port = atoi(colon + 1);
    if (!net_link_up()) { err_set(err, cap, "no internet: connect to Wi-Fi in System Settings%s", ""); return 0; }
    c.fd = tcp_open(host, port, err, cap);
    if (c.fd < 0) return 0;
    if (tls) {
        const char *force = getenv("IC_TLS_VERIFY");
        verify = force ? atoi(force) : !net_private_host(host);
        c.tls = 1;
        mbedtls_ssl_init(&c.ssl);
        mbedtls_ssl_config_init(&c.conf);
        mbedtls_ctr_drbg_init(&c.drbg);
        mbedtls_entropy_init(&c.ent);
        mbedtls_entropy_add_source(&c.ent, entropy_source, NULL, 32, MBEDTLS_ENTROPY_SOURCE_STRONG);
        if (mbedtls_ctr_drbg_seed(&c.drbg, mbedtls_entropy_func, &c.ent,
                                  (const unsigned char *)"insert-coin-tls", 15) ||
            mbedtls_ssl_config_defaults(&c.conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT)) {
            err_set(err, cap, "TLS setup failed%s", "");
            el_close();
            return 0;
        }
        mbedtls_ssl_conf_rng(&c.conf, mbedtls_ctr_drbg_random, &c.drbg);
        if (verify) {
            if (!load_roots()) { err_set(err, cap, "can't load certificates%s", ""); el_close(); return 0; }
            mbedtls_ssl_conf_authmode(&c.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
            mbedtls_ssl_conf_ca_chain(&c.conf, &roots, NULL);
        } else {
            mbedtls_ssl_conf_authmode(&c.conf, MBEDTLS_SSL_VERIFY_NONE);
        }
        if (mbedtls_ssl_setup(&c.ssl, &c.conf) || mbedtls_ssl_set_hostname(&c.ssl, host)) {
            err_set(err, cap, "TLS setup failed%s", "");
            el_close();
            return 0;
        }
        mbedtls_ssl_set_bio(&c.ssl, &c.fd, bio_send, bio_recv, NULL);
        while ((r = mbedtls_ssl_handshake(&c.ssl))) {
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
                uint32_t f = mbedtls_ssl_get_verify_result(&c.ssl);
                err_set(err, cap, (f & MBEDTLS_X509_BADCERT_EXPIRED) ? "%s's certificate has expired (is the clock right?)" :
                        (f & MBEDTLS_X509_BADCERT_CN_MISMATCH) ? "the certificate isn't %s's" :
                        "%s's certificate isn't trusted", host);
            } else {
                char m[100];
                mbedtls_strerror(r, m, sizeof(m));
                err_set(err, cap, "TLS failed: %s", m);
            }
            el_close();
            return 0;
        }
    }
    c.up = 1;
    v = el_call("server.version", version_params(), err, cap);
    if (!v) { el_close(); return 0; }
    cJSON_Delete(v);
    return 1;
}

/* one line from the server (without the newline), NUL-terminated, in c.buf;
 * returns its length, or -1 */
static long read_line(char **line, char *err, size_t cap)
{
    if (c.consumed) {            /* drop the line handed out last time */
        memmove(c.buf, c.buf + c.consumed, c.blen - c.consumed);
        c.blen -= c.consumed;
        c.consumed = 0;
    }
    for (;;) {
        char *nl = c.buf ? memchr(c.buf, '\n', c.blen) : NULL;
        int k;
        if (nl) {
            *nl = 0;
            *line = c.buf;
            c.consumed = (size_t)(nl - c.buf) + 1;
            return nl - c.buf;
        }
        if (c.blen > MAX_REPLY) { err_set(err, cap, "server sent an oversized reply%s", ""); return -1; }
        if (c.bcap - c.blen < 65537) {
            size_t nc = c.bcap ? c.bcap * 2 : 131072;
            char *nb = realloc(c.buf, nc);
            if (!nb) { err_set(err, cap, "out of memory%s", ""); return -1; }
            c.buf = nb; c.bcap = nc;
        }
        k = raw_read(c.buf + c.blen, 65536);
        if (k <= 0) {
            err_set(err, cap, k == 0 ? "server closed the connection%s" : "the server stopped answering%s", "");
            return -1;
        }
        c.blen += (size_t)k;
    }
}

int el_call_many(const char *method, cJSON **params, int n, cJSON **results, char *err, size_t cap)
{
    int first, got = 0, ok = 1;
    if (!c.up) {
        err_set(err, cap, "not connected%s", "");
        for (int i = 0; i < n; i++) cJSON_Delete(params[i]);
        return 0;
    }
    first = c.id + 1;
    for (int i = 0; i < n; i++) {
        cJSON *m = cJSON_CreateObject();
        char *s;
        cJSON_AddStringToObject(m, "jsonrpc", "2.0");
        cJSON_AddNumberToObject(m, "id", ++c.id);
        cJSON_AddStringToObject(m, "method", method);
        cJSON_AddItemToObject(m, "params", params[i]);
        s = cJSON_PrintUnformatted(m);
        cJSON_Delete(m);
        if (!s || !raw_write(s, strlen(s)) || !raw_write("\n", 1)) {
            free(s);
            err_set(err, cap, "the server stopped answering%s", "");
            for (int j = i + 1; j < n; j++) cJSON_Delete(params[j]);
            el_close();
            return 0;
        }
        free(s);
        results[i] = NULL;
    }
    while (got < n) {
        char *line;
        cJSON *msg, *id, *e;
        if (read_line(&line, err, cap) < 0) { el_close(); ok = 0; break; }
        msg = cJSON_Parse(line);
        if (!msg) { err_set(err, cap, "server sent something that isn't JSON%s", ""); el_close(); ok = 0; break; }
        id = cJSON_GetObjectItem(msg, "id");
        if (!cJSON_IsNumber(id) || id->valueint < first || id->valueint >= first + n ||
            results[id->valueint - first]) {
            cJSON_Delete(msg);   /* a subscription notification */
            continue;
        }
        e = cJSON_GetObjectItem(msg, "error");
        if (e && !cJSON_IsNull(e)) {
            cJSON *m = cJSON_GetObjectItem(e, "message");
            err_set(err, cap, "%s", cJSON_IsString(m) ? m->valuestring : "the server refused");
            cJSON_Delete(msg);
            ok = 0;
            /* keep reading the rest so the next call starts clean */
            results[id->valueint - first] = cJSON_CreateNull();
            got++;
            continue;
        }
        results[id->valueint - first] = cJSON_DetachItemFromObject(msg, "result");
        if (!results[id->valueint - first]) results[id->valueint - first] = cJSON_CreateNull();
        cJSON_Delete(msg);
        got++;
    }
    if (!ok)
        for (int i = 0; i < n; i++) { cJSON_Delete(results[i]); results[i] = NULL; }
    return ok;
}

cJSON *el_call(const char *method, cJSON *params, char *err, size_t cap)
{
    cJSON *r = NULL;
    if (!params) params = cJSON_CreateArray();
    if (!el_call_many(method, &params, 1, &r, err, cap)) return NULL;
    return r;
}
