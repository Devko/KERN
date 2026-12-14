// KERN card updater: the pieces kern-fetch (on the card) and kern-sign (on the release maker's PC)
// share. Plain C11, no allocation beyond what the callers pass in, no dependency but Monocypher.
// docs/concept/54-online-update.md.
#ifndef KERN_UPDATE_COMMON_H
#define KERN_UPDATE_COMMON_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Domain separation: the signature covers this line and then the manifest's bytes, so a signature
// made for a KERN manifest is no signature over anything else (and the reverse).
#define KERN_SIG_DOMAIN "kern-release-v1\n"

// Hex. hex_encode writes 2*n chars and a NUL; hex_decode takes exactly 2*n hex digits (either case),
// optionally followed by whitespace, and returns 0 on success.
void kupd_hex_encode(const uint8_t* in, size_t n, char* out);
int kupd_hex_decode(const char* in, uint8_t* out, size_t n);

// Reads a whole file (at most max bytes) into a malloc'd, NUL-terminated buffer. NULL on error
// (or when the file is larger than max).
char* kupd_read_file(const char* path, size_t max, size_t* len);

// Ed25519 over KERN_SIG_DOMAIN + msg. secret64 is Monocypher's 64-byte secret key (seed + public key).
int kupd_sign(uint8_t sig[64], const uint8_t secret64[64], const uint8_t* msg, size_t n);
// 0: the signature is good.
int kupd_check(const uint8_t sig[64], const uint8_t pub[32], const uint8_t* msg, size_t n);

// SHA-512 of a file, streamed. 0 on success; *size gets its length.
int kupd_sha512_file(const char* path, uint8_t out[64], uint64_t* size);

// The manifest: one flat JSON object whose values are strings or numbers (true, false and null are
// refused, so are nested objects and arrays, duplicate keys and any text after the closing brace).
// Strict on purpose: the signed bytes are what the player's card acts on.
// kupd_manifest_get copies the value of key into out as text (a string without its quotes, with
// \" \\ \/ \n \t \r \b \f and \uXXXX (Latin-1 range only, else '?') resolved; a number as written).
// Returns 0 when found, 1 when the key is absent, -1 when the text is not a valid manifest.
int kupd_manifest_get(const char* json, size_t n, const char* key, char* out, size_t outn);
// 0 when the whole text parses as a manifest.
int kupd_manifest_check(const char* json, size_t n);

#ifdef __cplusplus
}
#endif
#endif
