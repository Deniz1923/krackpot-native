#ifndef SECP256K1_CPU_H
#define SECP256K1_CPU_H

#include <stdint.h>

#include "uint256.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * CPU reference implementation of the secp256k1 operations the coordinator
 * needs: base-pubkey scalar multiplication, kG tables for the kernel, and hit
 * reconstruction.  It uses 8x32-bit limbs and the same pseudo-Mersenne field
 * reduction as the device code, so there is no Montgomery-domain mismatch.
 */

/* out = k*G in affine coordinates. Returns 0 on success, -1 if k*G is infinity. */
int scalar_mul_cpu(const uint256_t *k, uint256_t *out_x, uint256_t *out_y);

/* table[i] = (i+1)*G for i < half; table[half] = (2*half+1)*G. */
int build_kg_table_cpu(uint256_t *table_x, uint256_t *table_y, int half);

/* table[k] = (2^k * stride)*G, for k in [0, bits). */
int build_offset_table_cpu(uint256_t *table_x, uint256_t *table_y,
                           uint32_t stride, int bits);

/* Windowed offset table for window_bits-wide digits covering `bits` bits.
 * For window w (0-based), stores d * (2^(w*window_bits) * stride) * G for
 * d in [1, (1<<wbits)-1], packed consecutively in window order. */
int build_windowed_offset_table_cpu(uint256_t *table_x, uint256_t *table_y,
                                    uint32_t stride, int bits, int window_bits);

int privkey_in_range(const uint256_t *priv, const uint256_t *range_start,
                     const uint256_t *range_end);

/* out = chunk_start + thread_id*stride + key_offset (no modular reduction). */
void reconstruct_privkey(const uint256_t *chunk_start, uint32_t stride,
                         uint32_t thread_id, uint32_t key_offset,
                         uint256_t *out_priv);

/* Known-answer tests for field arithmetic, scalar multiplication and hashes. */
int secp256k1_cpu_selftest(void);

#ifdef __cplusplus
}
#endif

#endif /* SECP256K1_CPU_H */
