#include "uint256.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void u256_to_hex(const uint256_t *n, char *out, size_t out_len) {
    size_t pos = 0;
    if (out_len == 0) return;
    out[0] = '\0';
    for (int i = 7; i >= 0; i--) {
        int written = snprintf(out + pos, out_len - pos, "%08x", n->limbs[i]);
        if (written < 0) return;
        pos += (size_t)written;
        if (pos >= out_len) return;
    }
}

int parse_hex_to_u256(const char *hex, uint256_t *out) {
    size_t len = strlen(hex);
    if (len > 64) return -1;

    char full[65];
    memset(full, '0', 64);
    full[64] = '\0';
    memcpy(full + 64 - len, hex, len);

    for (int i = 0; i < 8; i++) {
        size_t off = 64 - (size_t)(i + 1) * 8;
        char word[9];
        memcpy(word, full + off, 8);
        word[8] = '\0';
        char *end = NULL;
        unsigned long v = strtoul(word, &end, 16);
        if (end == word) return -1;
        out->limbs[i] = (uint32_t)v;
    }
    return 0;
}
