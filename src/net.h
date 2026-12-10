/* Insert Coin - Switch Edition: connections to the Electrum server
 * (core/electrum.py ElectrumClient), TCP or TLS 1.2 (Mbed TLS).
 *
 * Certificates: public servers are checked against Mozilla's roots
 * (src/cacert.c) and the host name; your own server at home (.local, .lan,
 * localhost, a private IP) or a .onion usually has a self-signed
 * certificate, so it isn't checked, as on the Cardputer. There's no Tor on
 * the Switch: a public server sees your IP address and your addresses. */
#ifndef IC_NET_H
#define IC_NET_H
#include <stddef.h>
#include "cJSON.h"

int  net_link_up(void);                      /* the console has internet now */
int  net_private_host(const char *host);     /* home network / .onion: no cert check */

/* server addresses: "ssl://host:port", "tcp://host:port", "host:port",
 * "host:port:s" / ":t" (Electrum's style). 0 if it isn't one. */
int  parse_server(const char *text, char *out, size_t cap);
const char *default_server(const char *network);

/* the Electrum connection (one at a time) */
int   el_connect(const char *url, char *err, size_t cap);
void  el_close(void);
int   el_connected(void);
/* one call; the result (free with cJSON_Delete) or NULL and err */
cJSON *el_call(const char *method, cJSON *params, char *err, size_t cap);
/* n calls sent together, results in order (each NULL-able); 1 ok, 0 err.
 * params are consumed. */
int   el_call_many(const char *method, cJSON **params, int n, cJSON **results,
                   char *err, size_t cap);

#endif
