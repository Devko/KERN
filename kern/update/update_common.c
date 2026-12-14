#include "update_common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../third_party/monocypher/monocypher.h"
#include "../third_party/monocypher/monocypher-ed25519.h"

void kupd_hex_encode(const uint8_t* in, size_t n, char* out) {
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        out[2 * i] = d[in[i] >> 4];
        out[2 * i + 1] = d[in[i] & 15];
    }
    out[2 * n] = 0;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int kupd_hex_decode(const char* in, uint8_t* out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const int hi = hexval(in[2 * i]);
        if (hi < 0) return -1;
        const int lo = hexval(in[2 * i + 1]);
        if (lo < 0) return -1;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    for (const char* p = in + 2 * n; *p; ++p)
        if (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return -1;
    return 0;
}

char* kupd_read_file(const char* path, size_t max, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    char* buf = (char*)malloc(max + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, max + 1, f);
    const int bad = ferror(f) || n > max;
    fclose(f);
    if (bad) {
        free(buf);
        return NULL;
    }
    buf[n] = 0;
    if (len) *len = n;
    return buf;
}

static uint8_t* with_domain(const uint8_t* msg, size_t n, size_t* total) {
    const size_t dn = sizeof KERN_SIG_DOMAIN - 1;
    uint8_t* m = (uint8_t*)malloc(dn + n + 1);
    if (!m) return NULL;
    memcpy(m, KERN_SIG_DOMAIN, dn);
    if (n) memcpy(m + dn, msg, n);
    *total = dn + n;
    return m;
}

int kupd_sign(uint8_t sig[64], const uint8_t secret64[64], const uint8_t* msg, size_t n) {
    size_t total;
    uint8_t* m = with_domain(msg, n, &total);
    if (!m) return -1;
    crypto_ed25519_sign(sig, secret64, m, total);
    free(m);
    return 0;
}

int kupd_check(const uint8_t sig[64], const uint8_t pub[32], const uint8_t* msg, size_t n) {
    size_t total;
    uint8_t* m = with_domain(msg, n, &total);
    if (!m) return -1;
    const int r = crypto_ed25519_check(sig, pub, m, total);
    free(m);
    return r;
}

int kupd_sha512_file(const char* path, uint8_t out[64], uint64_t* size) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    crypto_sha512_ctx ctx;
    crypto_sha512_init(&ctx);
    uint8_t buf[16384];
    uint64_t total = 0;
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        crypto_sha512_update(&ctx, buf, n);
        total += n;
    }
    const int bad = ferror(f);
    fclose(f);
    if (bad) return -1;
    crypto_sha512_final(&ctx, out);
    if (size) *size = total;
    return 0;
}

// ---------------------------------------------------------------- the manifest

typedef struct {
    const char* p;
    const char* end;
} Cur;

static void ws(Cur* c) {
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) ++c->p;
}

static void put(char* out, size_t outn, size_t* o, char ch) {
    if (out && *o + 1 < outn) out[*o] = ch;
    ++*o;
}

// A JSON string at c->p (on the opening quote) into out (may be NULL); *len gets the decoded length.
// 0 ok, -1 malformed.
static int str(Cur* c, char* out, size_t outn, size_t* len) {
    size_t o = 0;
    if (c->p >= c->end || *c->p != '"') return -1;
    ++c->p;
    while (c->p < c->end && *c->p != '"') {
        unsigned char ch = (unsigned char)*c->p++;
        if (ch < 0x20) return -1;
        if (ch != '\\') {
            put(out, outn, &o, (char)ch);
            continue;
        }
        if (c->p >= c->end) return -1;
        ch = (unsigned char)*c->p++;
        switch (ch) {
        case '"': case '\\': case '/': put(out, outn, &o, (char)ch); break;
        case 'n': put(out, outn, &o, '\n'); break;
        case 't': put(out, outn, &o, '\t'); break;
        case 'r': put(out, outn, &o, '\r'); break;
        case 'b': put(out, outn, &o, '\b'); break;
        case 'f': put(out, outn, &o, '\f'); break;
        case 'u': {
            unsigned v = 0;
            if (c->end - c->p < 4) return -1;
            for (int i = 0; i < 4; ++i) {
                const int h = hexval(*c->p++);
                if (h < 0) return -1;
                v = v << 4 | (unsigned)h;
            }
            put(out, outn, &o, v < 256 && v != 0 ? (char)v : '?');
            break;
        }
        default: return -1;
        }
    }
    if (c->p >= c->end) return -1;
    ++c->p;   // the closing quote
    if (out && outn) out[o < outn ? o : outn - 1] = 0;
    if (len) *len = o;
    return 0;
}

// A number as JSON writes it, copied as text.
static int num(Cur* c, char* out, size_t outn, size_t* len) {
    const char* s = c->p;
    if (c->p < c->end && *c->p == '-') ++c->p;
    const char* digits = c->p;
    while (c->p < c->end && ((*c->p >= '0' && *c->p <= '9') || *c->p == '.' || *c->p == 'e' || *c->p == 'E' ||
                             *c->p == '+' || *c->p == '-'))
        ++c->p;
    if (c->p == digits) return -1;
    size_t n = (size_t)(c->p - s), o = 0;
    for (size_t i = 0; i < n; ++i) put(out, outn, &o, s[i]);
    if (out && outn) out[o < outn ? o : outn - 1] = 0;
    if (len) *len = o;
    return 0;
}

enum { kKeyMax = 64 };

// Walks the object; for the key wanted (NULL: none) copies its value. Returns 0 found, 1 absent, -1 bad.
static int walk(const char* json, size_t n, const char* want, char* out, size_t outn) {
    Cur c = {json, json + n};
    char seen[32][kKeyMax];
    int nseen = 0, found = 0;
    ws(&c);
    if (c.p >= c.end || *c.p++ != '{') return -1;
    ws(&c);
    if (c.p < c.end && *c.p == '}') {
        ++c.p;
    } else {
        for (;;) {
            char key[kKeyMax];
            size_t kl;
            ws(&c);
            if (str(&c, key, sizeof key, &kl) != 0 || kl >= sizeof key - 1) return -1;
            for (int i = 0; i < nseen; ++i)
                if (!strcmp(seen[i], key)) return -1;   // a duplicate key: refused
            if (nseen >= 32) return -1;
            memcpy(seen[nseen++], key, kl + 1);
            ws(&c);
            if (c.p >= c.end || *c.p++ != ':') return -1;
            ws(&c);
            const int here = want && !strcmp(key, want);
            char* o = here ? out : NULL;
            size_t l;
            if (c.p >= c.end) return -1;
            if (*c.p == '"') {
                if (str(&c, o, o ? outn : 0, &l) != 0) return -1;
            } else if (*c.p == '-' || (*c.p >= '0' && *c.p <= '9')) {
                if (num(&c, o, o ? outn : 0, &l) != 0) return -1;
            } else {
                return -1;
            }
            if (here) {
                if (l >= outn) return -1;   // too long for the caller's buffer: not silently cut
                found = 1;
            }
            ws(&c);
            if (c.p >= c.end) return -1;
            if (*c.p == ',') {
                ++c.p;
                continue;
            }
            if (*c.p == '}') {
                ++c.p;
                break;
            }
            return -1;
        }
    }
    ws(&c);
    if (c.p != c.end) return -1;
    return found ? 0 : 1;
}

int kupd_manifest_get(const char* json, size_t n, const char* key, char* out, size_t outn) {
    if (!key || !out || !outn) return -1;
    out[0] = 0;
    return walk(json, n, key, out, outn);
}

int kupd_manifest_check(const char* json, size_t n) {
    const int r = walk(json, n, NULL, NULL, 0);
    return r < 0 ? -1 : 0;
}
