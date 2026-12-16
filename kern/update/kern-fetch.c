// kern-fetch: the card updater's download and checking helper (runs on the Force from KERN/bin, and
// on the desktop for tests). One small binary instead of curl, which the Force does not have.
// docs/concept/54-online-update.md §4.
//
//   kern-fetch get URL OUT [--max-bytes N] [--sha512 HEX] [--size N] [--progress FILE]
//                          [--timeout S] [--ca PEMFILE]...
//       http:// or https:// to OUT (written as OUT.part, renamed when complete and checked).
//       https needs the helper built with Mbed TLS (KERN_FETCH_TLS) and one or more --ca files.
//   kern-fetch verify PUBFILE MANIFEST SIG    exit 0: the manifest's signature checks out
//   kern-fetch field MANIFEST KEY             prints the value of KEY (strict flat JSON)
//   kern-fetch sha512 FILE                    prints SHA-512 and size
//
// Exit status: 0 ok; 1 failure (message on stderr, one line, starts "kern-fetch:"); 4 the file arrived
// but its size or SHA-512 is not the expected one.
//
// Trust: the downloaded bytes are only trusted after kern-fetch verify (the Ed25519 signature of
// KERN's release key over the manifest) and the manifest's SHA-512 of the archive. TLS is on top of
// that: it hides what the player downloads from the network and stops a captive portal's page from
// being mistaken for a release. It is not what makes a release genuine.
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../third_party/monocypher/monocypher-ed25519.h"
#include "update_common.h"

#ifdef KERN_FETCH_TLS
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#endif

#define FAIL(...) (fprintf(stderr, "kern-fetch: " __VA_ARGS__), fputc('\n', stderr), 1)

// ---------------------------------------------------------------- connection

typedef struct {
    int fd;
    int tls;
    int timeout_ms;
#ifdef KERN_FETCH_TLS
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    uint32_t verify_flags;   // mbedtls_ssl_get_verify_result after a failed handshake
    int tls_ret;             // the last Mbed TLS error, 0 none
#endif
} Conn;

static int wait_fd(int fd, short ev, int ms) {
    struct pollfd p = {fd, ev, 0};
    for (;;) {
        const int r = poll(&p, 1, ms);
        if (r < 0 && errno == EINTR) continue;
        return r;
    }
}

static int sock_read_raw(void* ctx, unsigned char* buf, size_t len) {
    Conn* c = (Conn*)ctx;
    for (;;) {
        if (wait_fd(c->fd, POLLIN, c->timeout_ms) <= 0) return -1;
        const ssize_t n = recv(c->fd, buf, len, 0);
        if (n < 0 && errno == EINTR) continue;
        return n <= 0 ? -1 : (int)n;
    }
}

static int sock_write_raw(void* ctx, const unsigned char* buf, size_t len) {
    Conn* c = (Conn*)ctx;
    for (;;) {
        if (wait_fd(c->fd, POLLOUT, c->timeout_ms) <= 0) return -1;
        const ssize_t n = send(c->fd, buf, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        return n <= 0 ? -1 : (int)n;
    }
}

static int conn_open(Conn* c, const char* host, const char* port, int timeout_ms, const char** err) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        *err = "cannot resolve the host name (no network?)";
        return -1;
    }
    c->fd = -1;
    c->timeout_ms = timeout_ms;
    for (struct addrinfo* a = res; a; a = a->ai_next) {
        const int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        int r = connect(fd, a->ai_addr, a->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS && wait_fd(fd, POLLOUT, timeout_ms) > 0) {
            int soerr = 0;
            socklen_t sl = sizeof soerr;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
            r = soerr ? -1 : 0;
        }
        if (r == 0) {
            c->fd = fd;
            break;
        }
        close(fd);
    }
    freeaddrinfo(res);
    if (c->fd < 0) {
        *err = "cannot connect to the server";
        return -1;
    }
    return 0;
}

static void conn_close(Conn* c) {
#ifdef KERN_FETCH_TLS
    if (c->tls) {
        mbedtls_ssl_close_notify(&c->ssl);
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
        mbedtls_ctr_drbg_free(&c->drbg);
        mbedtls_entropy_free(&c->entropy);
        c->tls = 0;
    }
#endif
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
}

static int conn_write(Conn* c, const void* buf, size_t n) {
#ifdef KERN_FETCH_TLS
    if (c->tls) {
        const unsigned char* tp = (const unsigned char*)buf;
        while (n) {
            const int w = mbedtls_ssl_write(&c->ssl, tp, n);
            if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (w <= 0) {
                c->tls_ret = w;
                return -1;
            }
            tp += w;
            n -= (size_t)w;
        }
        return 0;
    }
#endif
    const unsigned char* p = (const unsigned char*)buf;
    while (n) {
        const int w = sock_write_raw(c, p, n);
        if (w < 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

// Bytes read, 0 at the end of the stream, -1 on error.
static int conn_read(Conn* c, void* buf, size_t n) {
#ifdef KERN_FETCH_TLS
    if (c->tls) {
        for (;;) {
            const int r = mbedtls_ssl_read(&c->ssl, (unsigned char*)buf, n);
            if (r > 0) return r;
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            // The end of the stream: the server's close_notify, or the connection closed (the length and the
            // SHA-512 of the body, and the signature of a manifest, catch a body that was cut short).
            if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF) return 0;
            c->tls_ret = r;
            return -1;
        }
    }
#endif
    const int r = sock_read_raw(c, buf, n);
    return r < 0 ? (wait_fd(c->fd, POLLIN, 0) == 1 ? 0 : -1) : r;
}

// ---------------------------------------------------------------- TLS

#ifdef KERN_FETCH_TLS
static mbedtls_x509_crt g_ca;
static int g_ca_n;

// Every CERTIFICATE in a PEM file becomes a trust anchor. Returns how many were added, -1 on a bad file
// (one certificate Mbed TLS cannot parse is a bad file: a bundle is all or nothing).
static int load_pem(const char* path) {
    size_t len;
    char* text = kupd_read_file(path, 1 << 20, &len);
    if (!text) return -1;
    mbedtls_x509_crt probe;
    mbedtls_x509_crt_init(&probe);
    const int rc = mbedtls_x509_crt_parse(&probe, (const unsigned char*)text, len + 1);   // PEM wants the NUL counted
    free(text);
    int added = 0;
    if (rc == 0) {
        for (const mbedtls_x509_crt* c = &probe; c && c->raw.p; c = c->next) {
            if (mbedtls_x509_crt_get_ca_istrue(c) <= 0) {
                added = -1;   // a certificate that is not a CA is no trust anchor
                break;
            }
            ++added;
        }
    } else {
        added = -1;
    }
    if (added > 0) {
        // Append the checked certificates to the global chain by parsing their DER again.
        for (const mbedtls_x509_crt* c = &probe; c && c->raw.p; c = c->next)
            if (mbedtls_x509_crt_parse_der(&g_ca, c->raw.p, c->raw.len) != 0) added = -1;
        if (added > 0) g_ca_n += added;
    }
    mbedtls_x509_crt_free(&probe);
    return added;
}

// The validation time: the clock, but never earlier than this build's floor, so a Force that has not
// synchronised its clock yet (a year of 1970) does not fail every certificate as "not yet valid".
// A clock that is wrong in the other direction fails the check, and the message says so.
#define KERN_FETCH_TIME_FLOOR 1796083200L   /* 2026-12-01 00:00:00 UTC */

static time_t tls_now(void) {
    time_t now = time(NULL);
    return now < KERN_FETCH_TIME_FLOOR ? KERN_FETCH_TIME_FLOOR : now;
}

static int time_cmp(const mbedtls_x509_time* a, const mbedtls_x509_time* b) {   // <0, 0, >0
    const int av[6] = {a->year, a->mon, a->day, a->hour, a->min, a->sec};
    const int bv[6] = {b->year, b->mon, b->day, b->hour, b->min, b->sec};
    for (int i = 0; i < 6; i++)
        if (av[i] != bv[i]) return av[i] < bv[i] ? -1 : 1;
    return 0;
}

// Called by Mbed TLS for each certificate of the chain with the flags it found. Its own validity-period test
// reads the Force's raw clock; this one reads tls_now(), so the flags for time are set here and nowhere else.
static int verify_cb(void* ctx, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
    (void)ctx;
    (void)depth;
    *flags &= ~(uint32_t)(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
    const time_t t = tls_now();
    struct tm tm;
    gmtime_r(&t, &tm);
    mbedtls_x509_time now = {tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec};
    if (time_cmp(&crt->valid_to, &now) < 0) *flags |= MBEDTLS_X509_BADCERT_EXPIRED;
    if (time_cmp(&crt->valid_from, &now) > 0) *flags |= MBEDTLS_X509_BADCERT_FUTURE;
    return 0;
}

static int bio_send(void* ctx, const unsigned char* buf, size_t len) {
    const int r = sock_write_raw(ctx, buf, len);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

static int bio_recv(void* ctx, unsigned char* buf, size_t len) {
    const int r = sock_read_raw(ctx, buf, len);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

static const char* tls_error_text(Conn* c);

static int tls_open(Conn* c, const char* host, const char** err) {
    if (!g_ca_n) {
        *err = "no CA certificates loaded (--ca)";
        return -1;
    }
    if (psa_crypto_init() != PSA_SUCCESS) {
        *err = "TLS setup failed";
        return -1;
    }
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->drbg);
    c->tls = 1;   // from here conn_close frees what was set up
    static const char pers[] = "kern-fetch";
    if (mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->entropy, (const unsigned char*)pers, sizeof pers - 1) != 0) {
        *err = "no randomness";
        return -1;
    }
    if (mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
        *err = "TLS setup failed";
        return -1;
    }
    mbedtls_ssl_conf_min_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2);   // 1.2 and 1.3, nothing older
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&c->conf, &g_ca, NULL);
    mbedtls_ssl_conf_verify(&c->conf, verify_cb, c);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);
    if (mbedtls_ssl_setup(&c->ssl, &c->conf) != 0 || mbedtls_ssl_set_hostname(&c->ssl, host) != 0) {
        *err = "TLS setup failed";
        return -1;
    }
    mbedtls_ssl_set_bio(&c->ssl, c, bio_send, bio_recv, NULL);
    int r;
    while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        c->tls_ret = r;
        c->verify_flags = mbedtls_ssl_get_verify_result(&c->ssl);
        *err = tls_error_text(c);
        if (!*err) *err = "the TLS handshake failed";
        return -1;
    }
    return 0;
}

// Why a TLS connection failed, in words for the player's screen; NULL when TLS is not the reason.
static const char* tls_error_text(Conn* c) {
    if (!c->tls_ret && !c->verify_flags) return NULL;
    if (c->verify_flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE))
        return "the server's certificate has expired or is not valid yet (is the Force's clock right?)";
    if (c->verify_flags & (MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_CN_MISMATCH))
        return "the server's certificate is not trusted for this name";
    if (c->verify_flags) return "the server's certificate is not acceptable";
    if (c->tls_ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) return "the server's certificate is not acceptable";
    return "TLS failed";
}
#endif

// ---------------------------------------------------------------- HTTP

typedef struct {
    Conn c;
    unsigned char buf[8192];
    size_t pos, len;
} Http;

static int h_fill(Http* h) {
    const int r = conn_read(&h->c, h->buf, sizeof h->buf);
    if (r <= 0) return r;
    h->pos = 0;
    h->len = (size_t)r;
    return r;
}

// One header line (CRLF stripped) into line (cap n). 1 ok, 0 end of stream first, -1 error / too long.
static int h_line(Http* h, char* line, size_t n) {
    size_t o = 0;
    for (;;) {
        if (h->pos >= h->len) {
            const int r = h_fill(h);
            if (r == 0) return o ? -1 : 0;
            if (r < 0) return -1;
        }
        const char ch = (char)h->buf[h->pos++];
        if (ch == '\n') {
            if (o && line[o - 1] == '\r') --o;
            line[o] = 0;
            return 1;
        }
        if (o + 1 >= n) return -1;
        line[o++] = ch;
    }
}

static int h_read(Http* h, void* out, size_t n) {   // bytes, 0 end, -1 error
    if (h->pos >= h->len) {
        const int r = h_fill(h);
        if (r <= 0) return r;
    }
    size_t k = h->len - h->pos;
    if (k > n) k = n;
    memcpy(out, h->buf + h->pos, k);
    h->pos += k;
    return (int)k;
}

typedef struct {
    int tls, port;
    char host[256], path[1024], portstr[8];
} Url;

static int parse_url(const char* u, Url* o) {
    memset(o, 0, sizeof *o);
    if (!strncmp(u, "https://", 8)) {
        o->tls = 1;
        u += 8;
    } else if (!strncmp(u, "http://", 7)) {
        u += 7;
    } else {
        return -1;
    }
    const char* slash = strchr(u, '/');
    size_t hl = slash ? (size_t)(slash - u) : strlen(u);
    if (hl == 0 || hl >= sizeof o->host) return -1;
    char hostport[256];
    memcpy(hostport, u, hl);
    hostport[hl] = 0;
    if (strchr(hostport, '@')) return -1;   // no userinfo
    char* colon = strrchr(hostport, ':');
    if (colon && !strchr(colon, ']')) {
        *colon = 0;
        o->port = atoi(colon + 1);
        if (o->port <= 0 || o->port > 65535) return -1;
    } else {
        o->port = o->tls ? 443 : 80;
    }
    snprintf(o->host, sizeof o->host, "%s", hostport);
    snprintf(o->portstr, sizeof o->portstr, "%d", o->port);
    if (slash && strlen(slash) >= sizeof o->path) return -1;
    snprintf(o->path, sizeof o->path, "%s", slash ? slash : "/");
    for (const char* p = o->path; *p; ++p)
        if ((unsigned char)*p <= ' ' || *p == 0x7f) return -1;
    for (const char* p = o->host; *p; ++p)
        if ((unsigned char)*p <= ' ') return -1;
    return 0;
}

typedef struct {
    const char* out;
    uint64_t max_bytes, want_size;
    const char* want_sha;
    const char* progress;
    int timeout_ms;
} GetOpts;

static void write_progress(const char* path, int pct) {
    if (!path) return;
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "%d\n", pct);
    fclose(f);
    rename(tmp, path);
}

static int do_get_once(const char* url, const GetOpts* o, char* redirect, size_t rn) {
    Url u;
    if (parse_url(url, &u) != 0) return FAIL("not an http:// or https:// URL");
    Http* h = (Http*)calloc(1, sizeof *h);
    if (!h) return FAIL("out of memory");
    h->c.fd = -1;
    const char* err = NULL;
    int rc = 1;
    if (conn_open(&h->c, u.host, u.portstr, o->timeout_ms, &err) != 0) {
        rc = FAIL("%s", err);
        goto done;
    }
    if (u.tls) {
#ifdef KERN_FETCH_TLS
        if (tls_open(&h->c, u.host, &err) != 0) {
            rc = FAIL("%s", err);
            goto done;
        }
#else
        rc = FAIL("this build has no TLS: use an http:// URL or rebuild with Mbed TLS");
        goto done;
#endif
    }
    char req[1600];
    const int rl = snprintf(req, sizeof req,
                            "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: kern-fetch/1\r\nAccept: */*\r\n"
                            "Accept-Encoding: identity\r\nConnection: close\r\n\r\n",
                            u.path, u.host);
    if (rl <= 0 || (size_t)rl >= sizeof req || conn_write(&h->c, req, (size_t)rl) != 0) {
#ifdef KERN_FETCH_TLS
        if (u.tls && tls_error_text(&h->c)) {
            rc = FAIL("%s", tls_error_text(&h->c));
            goto done;
        }
#endif
        rc = FAIL("cannot send the request");
        goto done;
    }
    char line[2048];
    const int sl = h_line(h, line, sizeof line);
    if (sl <= 0) {
#ifdef KERN_FETCH_TLS
        if (u.tls && tls_error_text(&h->c)) {
            rc = FAIL("%s", tls_error_text(&h->c));
            goto done;
        }
#endif
        rc = FAIL("no answer from the server");
        goto done;
    }
    int status = 0;
    if (strncmp(line, "HTTP/1.", 7) != 0 || sscanf(line + 8, " %d", &status) != 1) {
        rc = FAIL("not an HTTP answer");
        goto done;
    }
    long long clen = -1;
    int chunked = 0;
    redirect[0] = 0;
    for (;;) {
        const int r = h_line(h, line, sizeof line);
        if (r <= 0) {
            rc = FAIL("the server's headers are cut off");
            goto done;
        }
        if (!line[0]) break;
        if (!strncasecmp(line, "content-length:", 15)) clen = atoll(line + 15);
        else if (!strncasecmp(line, "transfer-encoding:", 18) && strstr(line + 18, "chunked")) chunked = 1;
        else if (!strncasecmp(line, "location:", 9)) {
            const char* v = line + 9;
            while (*v == ' ') ++v;
            if (strlen(v) >= rn) {
                rc = FAIL("the server's redirect is too long");
                goto done;
            }
            memcpy(redirect, v, strlen(v) + 1);
        }
        else if (!strncasecmp(line, "content-encoding:", 17) && !strstr(line + 17, "identity")) {
            rc = FAIL("the server compressed the file (Content-Encoding)");
            goto done;
        }
    }
    if (status >= 300 && status < 400 && redirect[0]) {
        rc = 2;   // follow
        goto done;
    }
    if (status != 200) {
        rc = status == 404 ? FAIL("not found on the server (HTTP 404)") : FAIL("the server said HTTP %d", status);
        goto done;
    }
    if (clen >= 0 && (uint64_t)clen > o->max_bytes) {
        rc = FAIL("the file is larger than allowed (%lld bytes)", clen);
        goto done;
    }
    char part[1100];
    snprintf(part, sizeof part, "%s.part", o->out);
    const int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        rc = FAIL("cannot write %s: %s", part, strerror(errno));
        goto done;
    }
    crypto_sha512_ctx sha;
    crypto_sha512_init(&sha);
    uint64_t total = 0;
    int pct = -1, bad = 0;
    long long chunk_left = 0;   // chunked: bytes left in the current chunk
    int chunks_done = 0;
    unsigned char data[8192];
    for (;;) {
        size_t want = sizeof data;
        if (chunked) {
            if (chunk_left == 0) {
                if (h_line(h, line, sizeof line) <= 0) { bad = 1; break; }
                if (!line[0] && h_line(h, line, sizeof line) <= 0) { bad = 1; break; }   // CRLF after the previous chunk
                chunk_left = strtoll(line, NULL, 16);
                if (chunk_left < 0) { bad = 1; break; }
                if (chunk_left == 0) { chunks_done = 1; break; }
            }
            if ((long long)want > chunk_left) want = (size_t)chunk_left;
        } else if (clen >= 0) {
            if ((uint64_t)clen == total) { chunks_done = 1; break; }
            if ((long long)want > clen - (long long)total) want = (size_t)(clen - (long long)total);
        }
        const int r = h_read(h, data, want);
        if (r < 0) { bad = 1; break; }
        if (r == 0) {
            chunks_done = !chunked && clen < 0;   // no length: the close ends the body
            bad = !chunks_done;
            break;
        }
        total += (uint64_t)r;
        if (chunked) chunk_left -= r;
        if (total > o->max_bytes) { bad = 2; break; }
        crypto_sha512_update(&sha, data, (size_t)r);
        if (write(fd, data, (size_t)r) != r) { bad = 3; break; }
        if (clen > 0 && o->progress) {
            const int p = (int)(total * 100 / (uint64_t)clen);
            if (p != pct) { pct = p; write_progress(o->progress, p); }
        }
    }
    const int closed = close(fd);
    if (bad || !chunks_done || closed != 0) {
        unlink(part);
        rc = bad == 2 ? FAIL("the file is larger than allowed") : bad == 3 ? FAIL("cannot write %s", part)
                                                                        : FAIL("the download was cut off");
        goto done;
    }
    uint8_t digest[64];
    crypto_sha512_final(&sha, digest);
    if (o->want_size && total != o->want_size) {
        unlink(part);
        fprintf(stderr, "kern-fetch: size is %llu bytes, the manifest says %llu\n", (unsigned long long)total, (unsigned long long)o->want_size);
        rc = 4;
        goto done;
    }
    if (o->want_sha) {
        uint8_t want[64];
        if (kupd_hex_decode(o->want_sha, want, 64) != 0 || crypto_verify64(want, digest) != 0) {
            unlink(part);
            fputs("kern-fetch: SHA-512 does not match the manifest\n", stderr);
            rc = 4;
            goto done;
        }
    }
    if (rename(part, o->out) != 0) {
        unlink(part);
        rc = FAIL("cannot rename %s", part);
        goto done;
    }
    write_progress(o->progress, 100);
    rc = 0;
done:
    conn_close(&h->c);
    free(h);
    return rc;
}

static int do_get(const char* url, const GetOpts* o) {
    char cur[1300];
    if (strlen(url) >= sizeof cur) return FAIL("the URL is too long");
    memcpy(cur, url, strlen(url) + 1);
    for (int hop = 0; hop < 4; ++hop) {
        char loc[1100];
        const int rc = do_get_once(cur, o, loc, sizeof loc);
        if (rc != 2) return rc;
        Url a, b;
        if (loc[0] == '/') {   // same server, new path
            Url base;
            if (parse_url(cur, &base) != 0) return 1;
            const int fl = snprintf(cur, sizeof cur, "%s://%s:%s%s", base.tls ? "https" : "http", base.host, base.portstr, loc);
            if (fl <= 0 || (size_t)fl >= sizeof cur) return FAIL("the server's redirect is too long");
            continue;
        }
        if (parse_url(cur, &a) != 0 || parse_url(loc, &b) != 0) return FAIL("the server redirects somewhere unusable");
        if (a.tls && !b.tls) return FAIL("the server redirects from https to http: refused");
        memcpy(cur, loc, strlen(loc) + 1);
    }
    return FAIL("too many redirects");
}

// ---------------------------------------------------------------- commands

static int cmd_get(int argc, char** argv) {
    if (argc < 4) return 2;
    GetOpts o = {argv[3], 64ull << 20, 0, NULL, NULL, 20000};
    for (int i = 4; i < argc; ++i) {
        const char* a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--max-bytes") && v) { o.max_bytes = strtoull(v, NULL, 10); ++i; }
        else if (!strcmp(a, "--size") && v) { o.want_size = strtoull(v, NULL, 10); ++i; }
        else if (!strcmp(a, "--sha512") && v) { o.want_sha = v; ++i; }
        else if (!strcmp(a, "--progress") && v) { o.progress = v; ++i; }
        else if (!strcmp(a, "--timeout") && v) { o.timeout_ms = atoi(v) * 1000; ++i; }
        else if (!strcmp(a, "--ca") && v) {
#ifdef KERN_FETCH_TLS
            if (load_pem(v) < 0) return FAIL("cannot read CA certificates from %s", v);
#endif
            ++i;
        }
        else return 2;
    }
    if (o.timeout_ms < 1000) o.timeout_ms = 1000;
    return do_get(argv[2], &o);
}

static int cmd_verify(int argc, char** argv) {
    if (argc != 5) return 2;
    uint8_t pub[32], sig[64];
    size_t n;
    char* p = kupd_read_file(argv[2], 256, NULL);
    char* m = kupd_read_file(argv[3], 1 << 20, &n);
    char* s = kupd_read_file(argv[4], 512, NULL);
    if (!p || !m || !s) return FAIL("cannot read the key, the manifest or the signature");
    if (kupd_hex_decode(p, pub, 32) != 0) return FAIL("%s is not a public key (64 hex digits)", argv[2]);
    if (kupd_hex_decode(s, sig, 64) != 0) return FAIL("the signature file is not 128 hex digits");
    if (kupd_check(sig, pub, (const uint8_t*)m, n) != 0) return FAIL("the manifest's signature is not valid");
    if (kupd_manifest_check(m, n) != 0) return FAIL("the signed manifest is not a valid manifest");
    return 0;
}

static int cmd_field(int argc, char** argv) {
    if (argc != 4) return 2;
    size_t n;
    char* m = kupd_read_file(argv[2], 1 << 20, &n);
    if (!m) return FAIL("cannot read %s", argv[2]);
    char out[4096];
    const int r = kupd_manifest_get(m, n, argv[3], out, sizeof out);
    if (r < 0) return FAIL("%s is not a valid manifest", argv[2]);
    if (r > 0) return 1;
    puts(out);
    return 0;
}

static int cmd_sha512(int argc, char** argv) {
    if (argc != 3) return 2;
    uint8_t h[64];
    uint64_t size;
    if (kupd_sha512_file(argv[2], h, &size) != 0) return FAIL("cannot read %s", argv[2]);
    char hex[129];
    kupd_hex_encode(h, 64, hex);
    printf("%s %llu\n", hex, (unsigned long long)size);
    return 0;
}

int main(int argc, char** argv) {
    int rc = 2;
    if (argc >= 2) {
        if (argc == 2 && !strcmp(argv[1], "features")) {
#ifdef KERN_FETCH_TLS
            puts("tls=1");
#else
            puts("tls=0");
#endif
            return 0;
        }
        if (!strcmp(argv[1], "get")) rc = cmd_get(argc, argv);
        else if (!strcmp(argv[1], "verify")) rc = cmd_verify(argc, argv);
        else if (!strcmp(argv[1], "field")) rc = cmd_field(argc, argv);
        else if (!strcmp(argv[1], "sha512")) rc = cmd_sha512(argc, argv);
    }
    if (rc == 2)
        fputs("usage: kern-fetch get URL OUT [--max-bytes N] [--size N] [--sha512 HEX] [--progress FILE] [--timeout S] [--ca PEM]...\n"
              "       kern-fetch verify PUBFILE MANIFEST SIG | field MANIFEST KEY | sha512 FILE | features\n", stderr);
    return rc;
}
