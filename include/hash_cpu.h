#ifndef HASH_CPU_H
#define HASH_CPU_H

#include <stddef.h>
#include <stdint.h>

#include "uint256.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One-shot SHA-256. out receives 32 bytes in standard big-endian digest order. */
void sha256_cpu(const uint8_t *data, size_t len, uint8_t out[32]);

/* One-shot RIPEMD-160. out receives 20 bytes in standard digest order. */
void ripemd160_cpu(const uint8_t *data, size_t len, uint8_t out[20]);

/* HASH160(compressed pubkey) for an affine secp256k1 point. */
void hash160_pubkey(const uint256_t *x, const uint256_t *y, uint8_t out[20]);

/* Target-PKH words are the little-endian u32 view used by the GPU kernel. */
void pkh_to_words(const uint8_t pkh[20], uint32_t words[5]);
void words_to_pkh(const uint32_t words[5], uint8_t pkh[20]);

/* Base58Check version-0 P2PKH address. Returns 0 on success. */
int base58check_p2pkh(const uint8_t pkh[20], char *out, size_t out_len);

/* Base58Check WIF for a 32-byte big-endian private key. */
int base58check_wif(const uint8_t priv_be[32], char *out, size_t out_len);

/* RFC/known-answer tests. Returns 0 on success. */
int hash_cpu_selftest(void);

#ifdef __cplusplus
}
#endif

#endif /* HASH_CPU_H */
