#ifndef UINT256_H
#define UINT256_H

#include <stdint.h>
#include <stddef.h>

/* Little-endian 8 x 32-bit limbs, matching the WGSL U256 layout. */
typedef struct {
    uint32_t limbs[8];
} uint256_t;

#ifdef __cplusplus
extern "C" {
#endif

void u256_to_hex(const uint256_t *n, char *out, size_t out_len);
int parse_hex_to_u256(const char *hex, uint256_t *out);

#ifdef __cplusplus
}
#endif

#endif /* UINT256_H */
