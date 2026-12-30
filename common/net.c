#define _GNU_SOURCE // strcasestr
#include "net.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "bearssl.h"
#include "http.h"
#include "plat.h"
#include "roots.h"

#define CHUNK      4096
#define SLICE_MS   200
#define TIMEOUT_MS 15000
#define HOLD_MS    8000

#define SOC_IN_PROGRESS -26 // 3DS-specific code; never shows up anywhere else

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static int s_fd = -1;
static bool s_tls;
bool g_netHold;
static char s_failed[48] = "";

const char *netFailed(void) { return s_failed; }

static SsResult failed(const char *step, int code)
{
    snprintf(s_failed, sizeof(s_failed), "%s %d", step, code);
    return SS_ERR_NET;
}

// ---- TCP ----

static SsResult waitFor(short what)
{
    for (int t = 0; t < (g_netHold ? HOLD_MS : TIMEOUT_MS); t += SLICE_MS) {
        struct pollfd p = {.fd = s_fd, .events = what};
        if (!g_netHold && plCancelled()) return SS_CANCELLED;
        int r = poll(&p, 1, SLICE_MS);
        if (r < 0 && errno != EINTR) return SS_ERR_NET;
        if (r > 0) return p.revents & (what | POLLHUP) ? SS_OK : SS_ERR_NET;
    }
    return SS_ERR_NET;
}

static SsResult dial(const char *host, uint16_t port)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
    struct hostent *h = gethostbyname(host); // also works for an IP address
    if (!h || h->h_addrtype != AF_INET || !h->h_addr_list[0]) return failed("dns", h_errno);
    memcpy(&a.sin_addr, h->h_addr_list[0], 4);
    s_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (s_fd < 0) return failed("socket", errno);
    int fl = fcntl(s_fd, F_GETFL, 0);
    if (fl < 0 || fcntl(s_fd, F_SETFL, fl | O_NONBLOCK) != 0) return failed("fcntl", errno);
    if (connect(s_fd, (struct sockaddr *)&a, sizeof(a)) == 0) return SS_OK;
    if (errno != EINPROGRESS && errno != EWOULDBLOCK && errno != EALREADY) return failed("connect", errno);
    SsResult r = waitFor(POLLOUT);
    if (r != SS_OK) return r == SS_ERR_NET ? failed("tcp sin respuesta", errno) : r;
    int err = 0;
    socklen_t n = sizeof(err);
    // On a 3DS, SO_ERROR keeps saying "in progress" even once connected.
    if (getsockopt(s_fd, SOL_SOCKET, SO_ERROR, &err, &n) == 0 && err && err != SOC_IN_PROGRESS) return failed("tcp", err);
    // In case the poll event arrives early.
    for (int t = 0; t < TIMEOUT_MS; t += 20) {
        struct sockaddr_in peer;
        socklen_t len = sizeof(peer);
        if (getpeername(s_fd, (struct sockaddr *)&peer, &len) == 0 || errno != ENOTCONN) return SS_OK;
        if (plCancelled()) return SS_CANCELLED;
        usleep(20 * 1000);
    }
    return failed("tcp a medias", ENOTCONN);
}

void netClose(void)
{
    if (s_fd >= 0) close(s_fd);
    s_fd = -1;
}

static bool again(void) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }

static SsResult rawSend(const void *data, uint32_t len)
{
    const char *p = data;
    while (len) {
        ssize_t n = send(s_fd, p, len > CHUNK ? CHUNK : len, MSG_NOSIGNAL);
        if (n > 0) { p += n; len -= (uint32_t)n; continue; }
        if (n == 0 || !again()) return SS_ERR_NET;
        SsResult r = waitFor(POLLOUT);
        if (r != SS_OK) return r;
    }
    return SS_OK;
}

static SsResult rawRecv(void *buf, uint32_t cap, uint32_t *got)
{
    for (;;) {
        ssize_t n = recv(s_fd, buf, cap > CHUNK ? CHUNK : cap, 0);
        if (n >= 0) { *got = (uint32_t)n; return SS_OK; }
        if (!again()) return SS_ERR_NET;
        SsResult r = waitFor(POLLIN);
        if (r != SS_OK) return r;
    }
}

// ---- TLS 1.2 (BearSSL) ----
//
// With NET_TLS the certificate is NOT validated. What proves that we are talking to our server is
// the proto.c signature, with a key only the two ends have. Validating it would require the
// console to have the right time and an up-to-date list of authorities, and failing there
// would achieve nothing but stopping the sync. TLS provides encryption against eavesdroppers
// and allows servers that only accept HTTPS, such as Cloudflare tunnels.
//
// GitHub signs nothing with a key of ours: there (NET_TLS_CHECK) it is validated, or anyone
// in between could steal the token.
//
// The user may have the console's clock on any date. If the certificate is not valid on it, the date
// is asked for over plain HTTP and it is tried once more. Anyone in between could lie about it, but
// not to a date before this build: the most they gain is passing off a certificate that has expired
// since then, and only with its private key.

typedef struct {
    const br_x509_class *vtable;
    br_x509_decoder_context dc;
    int count, err;
} AnyCert;

static void acStartChain(const br_x509_class **c, const char *name) { (void)name; ((AnyCert *)c)->count = 0; ((AnyCert *)c)->err = BR_ERR_X509_EMPTY_CHAIN; }
static void acStartCert(const br_x509_class **c, uint32_t len)
{
    (void)len;
    AnyCert *a = (AnyCert *)c;
    if (a->count == 0) br_x509_decoder_init(&a->dc, NULL, NULL);
}
static void acAppend(const br_x509_class **c, const unsigned char *b, size_t n)
{
    AnyCert *a = (AnyCert *)c;
    if (a->count == 0) br_x509_decoder_push(&a->dc, b, n);
}
static void acEndCert(const br_x509_class **c)
{
    AnyCert *a = (AnyCert *)c;
    if (a->count++ == 0) a->err = br_x509_decoder_last_error(&a->dc);
}
static unsigned acEndChain(const br_x509_class **c) { return (unsigned)((AnyCert *)c)->err; }
static const br_x509_pkey *acKey(const br_x509_class *const *c, unsigned *usages)
{
    if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return br_x509_decoder_get_pkey(&((AnyCert *)c)->dc);
}
static const br_x509_class s_anyVt = {sizeof(AnyCert), acStartChain, acStartCert, acAppend, acEndCert, acEndChain, acKey};

static br_ssl_client_context s_cc;
static AnyCert s_cert;
static br_x509_minimal_context s_real;
static unsigned char s_rec[BR_SSL_BUFSIZE_MONO];

#define DATE_HOST "connectivitycheck.gstatic.com" // GitHub doesn't give the date without encryption
static uint32_t s_ahead; // how far the console's clock is from the real date, if it had to be asked for

static bool askDate(void)
{
    static const char ask[] = "GET /generate_204 HTTP/1.1\r\nHost: " DATE_HOST "\r\nUser-Agent: " SS_AGENT "\r\nConnection: close\r\n\r\n";
    char b[1024], *d = NULL;
    uint32_t n = 0, got = 1, t;
    netClose();
    if (dial(DATE_HOST, 80) == SS_OK && rawSend(ask, sizeof(ask) - 1) == SS_OK)
        while (!d && got && n < sizeof(b) - 1 && rawRecv(b + n, sizeof(b) - 1 - n, &got) == SS_OK) {
            b[n += got] = '\0';
            d = strcasestr(b, "\nDate: ");
            if (d && !strchr(d + 1, '\n')) d = NULL;
        }
    netClose();
    t = d ? httpDate(d + 7) : 0;
    if (t < BUILD_TIME) return false;
    s_ahead = plNow() - t;
    return true;
}

static bool tlsSetup(const char *host, bool check)
{
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
    };
    br_ssl_engine_context *e = &s_cc.eng;
    uint8_t seed[32];
    br_ssl_client_zero(&s_cc);
    br_ssl_engine_set_versions(e, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(e, suites, sizeof(suites) / sizeof(*suites));
    br_ssl_engine_set_default_ecdsa(e);
    br_ssl_engine_set_default_rsavrfy(e);
    br_ssl_engine_set_hash(e, br_sha256_ID, &br_sha256_vtable);
    br_ssl_engine_set_hash(e, br_sha384_ID, &br_sha384_vtable);
    br_ssl_engine_set_hash(e, br_sha512_ID, &br_sha512_vtable);
    br_ssl_engine_set_prf_sha256(e, &br_tls12_sha256_prf);
    br_ssl_engine_set_default_chapol(e);
    br_ssl_engine_set_default_aes_gcm(e);
    s_cert.vtable = &s_anyVt;
    if (check) {
        uint32_t now = plNow() - s_ahead;
        br_x509_minimal_init(&s_real, &br_sha256_vtable, s_roots, sizeof(s_roots) / sizeof(*s_roots));
        br_x509_minimal_set_rsa(&s_real, br_rsa_pkcs1_vrfy_get_default());
        br_x509_minimal_set_ecdsa(&s_real, br_ec_get_default(), br_ecdsa_vrfy_asn1_get_default());
        br_x509_minimal_set_hash(&s_real, br_sha256_ID, &br_sha256_vtable);
        br_x509_minimal_set_hash(&s_real, br_sha384_ID, &br_sha384_vtable);
        br_x509_minimal_set_hash(&s_real, br_sha512_ID, &br_sha512_vtable);
        // The console runs on local time: a few hours of error on certificates that last months.
        br_x509_minimal_set_time(&s_real, now / 86400 + 719528, now % 86400);
        br_ssl_engine_set_x509(e, &s_real.vtable);
    } else br_ssl_engine_set_x509(e, &s_cert.vtable);
    br_ssl_engine_set_buffer(e, s_rec, sizeof(s_rec), 0);
    plRandom(seed);
    br_ssl_engine_inject_entropy(e, seed, sizeof(seed));
    return br_ssl_client_reset(&s_cc, host, 0);
}

// Moves forward until data can be sent or received. SS_ERR_NET with *closed: orderly close.
static SsResult tlsRun(unsigned target, bool *closed)
{
    br_ssl_engine_context *e = &s_cc.eng;
    for (;;) {
        unsigned st = br_ssl_engine_current_state(e);
        size_t len;
        if (st & BR_SSL_CLOSED) {
            if (closed) *closed = br_ssl_engine_last_error(e) == BR_ERR_OK;
            return SS_ERR_NET;
        }
        if (st & BR_SSL_SENDREC) {
            unsigned char *b = br_ssl_engine_sendrec_buf(e, &len);
            SsResult r = rawSend(b, (uint32_t)len);
            if (r != SS_OK) return r;
            br_ssl_engine_sendrec_ack(e, len);
            continue;
        }
        if (st & target) return SS_OK;
        if (st & BR_SSL_RECVAPP) return SS_ERR_NET; // the other side talks while we are still sending
        if (st & BR_SSL_RECVREC) {
            uint32_t got;
            unsigned char *b = br_ssl_engine_recvrec_buf(e, &len);
            SsResult r = rawRecv(b, (uint32_t)len, &got);
            if (r != SS_OK) return r;
            if (got == 0) { if (closed) *closed = true; return SS_ERR_NET; }
            br_ssl_engine_recvrec_ack(e, got);
            continue;
        }
        br_ssl_engine_flush(e, 0);
    }
}

// ---- What proto.c uses ----

bool netIsOpen(void) { return s_fd >= 0; }

bool netClockWrong(void)
{
    int e = br_ssl_engine_last_error(&s_cc.eng);
    return s_tls && (e == BR_ERR_X509_EXPIRED || e == BR_ERR_X509_TIME_UNKNOWN);
}

SsResult netOpen(const char *host, uint16_t port, NetKind kind)
{
    netClose();
    s_tls = kind != NET_PLAIN;
    s_failed[0] = '\0';
    SsResult r;
    for (int tries = 0;; tries++) {
        r = dial(host, port);
        if (r != SS_OK || !s_tls) break;
        r = tlsSetup(host, kind == NET_TLS_CHECK) ? tlsRun(BR_SSL_SENDAPP, NULL) : SS_ERR_NET;
        if (r != SS_ERR_NET) break;
        int e = br_ssl_engine_last_error(&s_cc.eng);
        if (tries || e != BR_ERR_X509_EXPIRED || !askDate()) { failed("tls", e); break; }
    }
    if (r != SS_OK) netClose();
    return r;
}

SsResult netSend(const void *data, uint32_t len)
{
    const uint8_t *p = data;
    if (!s_tls) return rawSend(data, len);
    while (len) {
        size_t room;
        SsResult r = tlsRun(BR_SSL_SENDAPP, NULL);
        if (r != SS_OK) return r;
        unsigned char *b = br_ssl_engine_sendapp_buf(&s_cc.eng, &room);
        if (room > len) room = len;
        memcpy(b, p, room);
        br_ssl_engine_sendapp_ack(&s_cc.eng, room);
        p += room;
        len -= (uint32_t)room;
    }
    return SS_OK;
}

SsResult netFlush(void)
{
    if (!s_tls) return SS_OK;
    br_ssl_engine_flush(&s_cc.eng, 0);
    return tlsRun(BR_SSL_SENDAPP | BR_SSL_RECVAPP, NULL);
}

SsResult netRecv(void *buf, uint32_t cap, uint32_t *got)
{
    size_t have;
    bool closed = false;
    *got = 0;
    if (!s_tls) return rawRecv(buf, cap, got);
    SsResult r = tlsRun(BR_SSL_RECVAPP, &closed);
    if (r != SS_OK) return closed ? SS_OK : r;
    unsigned char *b = br_ssl_engine_recvapp_buf(&s_cc.eng, &have);
    if (have > cap) have = cap;
    memcpy(buf, b, have);
    br_ssl_engine_recvapp_ack(&s_cc.eng, have);
    *got = (uint32_t)have;
    return SS_OK;
}
