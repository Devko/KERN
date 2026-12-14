// kern-sign: the release maker's tool (a PC; never on the card). KERN's own release key, nothing of
// Akai's. docs/concept/54-online-update.md §3.
//
//   kern-sign keygen KEYFILE PUBFILE      new key pair: KEYFILE holds the 32-byte seed as 64 hex digits
//                                         (mode 0600, refuses to overwrite), PUBFILE the public key
//   kern-sign pub KEYFILE                 prints the public key as 64 hex digits
//   kern-sign sign KEYFILE MANIFEST SIG   writes the signature (128 hex digits) over the manifest
//   kern-sign verify PUBFILE MANIFEST SIG exit 0 when it checks out
//
// KEYFILE is the one secret of the update system. Keep it offline (a USB stick in a drawer), never in
// the repository and never on the web server.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../third_party/monocypher/monocypher.h"
#include "../third_party/monocypher/monocypher-ed25519.h"
#include "update_common.h"

static int usage(void) {
    fputs("usage: kern-sign keygen KEYFILE PUBFILE | pub KEYFILE | sign KEYFILE MANIFEST SIG | verify PUBFILE MANIFEST SIG\n", stderr);
    return 2;
}

static int fill_random(uint8_t* p, size_t n) {
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return -1;
    const size_t got = fread(p, 1, n, f);
    fclose(f);
    return got == n ? 0 : -1;
}

static int load_seed(const char* path, uint8_t secret[64], uint8_t pub[32]) {
    char* t = kupd_read_file(path, 256, NULL);
    uint8_t seed[32];
    if (!t || kupd_hex_decode(t, seed, 32) != 0) {
        fprintf(stderr, "kern-sign: %s is not a key file (64 hex digits)\n", path);
        free(t);
        return -1;
    }
    free(t);
    crypto_ed25519_key_pair(secret, pub, seed);   // wipes seed
    return 0;
}

static int write_text(const char* path, const char* text, int mode, int excl) {
    const int fd = open(path, O_WRONLY | O_CREAT | (excl ? O_EXCL : O_TRUNC), mode);
    if (fd < 0) {
        fprintf(stderr, "kern-sign: cannot write %s: %s\n", path, strerror(errno));
        return -1;
    }
    const size_t n = strlen(text);
    const int ok = write(fd, text, n) == (ssize_t)n;
    close(fd);
    return ok ? 0 : -1;
}

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const char* cmd = argv[1];
    uint8_t secret[64], pub[32];
    char hex[132];
    if (!strcmp(cmd, "keygen") && argc == 4) {
        uint8_t seed[32], keep[32];
        if (fill_random(seed, 32) != 0) {
            fputs("kern-sign: no randomness\n", stderr);
            return 1;
        }
        memcpy(keep, seed, 32);
        crypto_ed25519_key_pair(secret, pub, seed);
        kupd_hex_encode(keep, 32, hex);
        strcat(hex, "\n");
        if (write_text(argv[2], hex, 0600, 1) != 0) return 1;
        kupd_hex_encode(pub, 32, hex);
        strcat(hex, "\n");
        if (write_text(argv[3], hex, 0644, 0) != 0) return 1;
        crypto_wipe(keep, 32);
        crypto_wipe(secret, 64);
        printf("key file %s (secret: keep it offline), public key %s\n", argv[2], argv[3]);
        return 0;
    }
    if (!strcmp(cmd, "pub") && argc == 3) {
        if (load_seed(argv[2], secret, pub) != 0) return 1;
        kupd_hex_encode(pub, 32, hex);
        puts(hex);
        return 0;
    }
    if (!strcmp(cmd, "sign") && argc == 5) {
        size_t n;
        char* m = kupd_read_file(argv[3], 1 << 20, &n);
        if (!m) {
            fprintf(stderr, "kern-sign: cannot read %s\n", argv[3]);
            return 1;
        }
        if (kupd_manifest_check(m, n) != 0) {
            fprintf(stderr, "kern-sign: %s is not a valid manifest (flat JSON object, no duplicate keys)\n", argv[3]);
            return 1;
        }
        if (load_seed(argv[2], secret, pub) != 0) return 1;
        uint8_t sig[64];
        if (kupd_sign(sig, secret, (const uint8_t*)m, n) != 0) return 1;
        if (kupd_check(sig, pub, (const uint8_t*)m, n) != 0) {
            fputs("kern-sign: self-check failed\n", stderr);
            return 1;
        }
        kupd_hex_encode(sig, 64, hex);
        strcat(hex, "\n");
        crypto_wipe(secret, 64);
        free(m);
        return write_text(argv[4], hex, 0644, 0) == 0 ? 0 : 1;
    }
    if (!strcmp(cmd, "verify") && argc == 5) {
        char* p = kupd_read_file(argv[2], 256, NULL);
        size_t n;
        char* m = kupd_read_file(argv[3], 1 << 20, &n);
        char* s = kupd_read_file(argv[4], 512, NULL);
        uint8_t sig[64];
        if (!p || !m || !s || kupd_hex_decode(p, pub, 32) != 0 || kupd_hex_decode(s, sig, 64) != 0) {
            fputs("kern-sign: unreadable key, manifest or signature\n", stderr);
            return 1;
        }
        const int bad = kupd_check(sig, pub, (const uint8_t*)m, n);
        puts(bad ? "BAD SIGNATURE" : "OK");
        return bad ? 1 : 0;
    }
    return usage();
}
