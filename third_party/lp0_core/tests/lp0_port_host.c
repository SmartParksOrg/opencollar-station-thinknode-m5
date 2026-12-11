/*
 * AES-128 CMAC for the LP0 core in the host tests, with no library. This repository's own
 * work (MIT), written from FIPS 197 and RFC 4493. The station uses mbedTLS instead
 * (port/lp0_port_mbedtls.c); this file exists so the tests need only a C compiler.
 * It is checked against the RFC 4493 examples in test_lp0_core.c. Not constant time: for
 * tests only.
 */

#include "lp0_port.h"

#include <string.h>

static uint8_t s_sbox[256];

static uint8_t xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1B : 0x00));
}

static uint8_t multiply(uint8_t a, uint8_t b)
{
    uint8_t product = 0;
    for (; b != 0; b >>= 1) {
        if (b & 1) {
            product ^= a;
        }
        a = xtime(a);
    }
    return product;
}

static uint8_t rotate_left(uint8_t x, int n)
{
    return (uint8_t)((x << n) | (x >> (8 - n)));
}

/* The S-box from its definition: the inverse in GF(2^8), then the affine map. */
static void sbox_init(void)
{
    if (s_sbox[0] != 0) {
        return;
    }
    for (int x = 0; x < 256; x++) {
        uint8_t inverse = 0;
        for (int y = 1; y < 256 && x != 0; y++) {
            if (multiply((uint8_t)x, (uint8_t)y) == 1) {
                inverse = (uint8_t)y;
                break;
            }
        }
        s_sbox[x] = (uint8_t)(inverse ^ rotate_left(inverse, 1) ^ rotate_left(inverse, 2) ^ rotate_left(inverse, 3) ^
                              rotate_left(inverse, 4) ^ 0x63);
    }
}

static void aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    sbox_init();
    uint8_t round_keys[176];
    memcpy(round_keys, key, 16);
    uint8_t rcon = 1;
    for (int i = 16; i < 176; i += 4) {
        uint8_t word[4];
        memcpy(word, &round_keys[i - 4], 4);
        if (i % 16 == 0) {
            const uint8_t first = word[0];
            word[0] = (uint8_t)(s_sbox[word[1]] ^ rcon);
            word[1] = s_sbox[word[2]];
            word[2] = s_sbox[word[3]];
            word[3] = s_sbox[first];
            rcon = xtime(rcon);
        }
        for (int j = 0; j < 4; j++) {
            round_keys[i + j] = (uint8_t)(round_keys[i - 16 + j] ^ word[j]);
        }
    }

    uint8_t state[16];
    for (int i = 0; i < 16; i++) {
        state[i] = (uint8_t)(in[i] ^ round_keys[i]);
    }
    for (int round = 1; round <= 10; round++) {
        uint8_t shifted[16];
        for (int column = 0; column < 4; column++) {
            for (int row = 0; row < 4; row++) {
                shifted[4 * column + row] = s_sbox[state[4 * ((column + row) % 4) + row]];
            }
        }
        for (int column = 0; column < 4; column++) {
            const uint8_t *a = &shifted[4 * column];
            uint8_t *s = &state[4 * column];
            if (round == 10) {
                memcpy(s, a, 4);
            } else {
                s[0] = (uint8_t)(xtime(a[0]) ^ xtime(a[1]) ^ a[1] ^ a[2] ^ a[3]);
                s[1] = (uint8_t)(a[0] ^ xtime(a[1]) ^ xtime(a[2]) ^ a[2] ^ a[3]);
                s[2] = (uint8_t)(a[0] ^ a[1] ^ xtime(a[2]) ^ xtime(a[3]) ^ a[3]);
                s[3] = (uint8_t)(xtime(a[0]) ^ a[0] ^ a[1] ^ a[2] ^ xtime(a[3]));
            }
        }
        for (int i = 0; i < 16; i++) {
            state[i] ^= round_keys[16 * round + i];
        }
    }
    memcpy(out, state, 16);
}

int lp0_port_aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    aes128_encrypt(key, in, out);
    return 0;
}

/* Multiply by x in GF(2^128), as RFC 4493 does for its subkeys. */
static void double_block(const uint8_t in[16], uint8_t out[16])
{
    const uint8_t carry = in[0] >> 7;
    for (int i = 0; i < 15; i++) {
        out[i] = (uint8_t)((in[i] << 1) | (in[i + 1] >> 7));
    }
    out[15] = (uint8_t)((in[15] << 1) ^ (carry ? 0x87 : 0x00));
}

int lp0_port_cmac(const uint8_t key[16], const struct lp0_port_part *parts, size_t count, uint8_t tag[16])
{
    static const uint8_t ZERO[16];
    uint8_t l[16], k1[16], k2[16];
    aes128_encrypt(key, ZERO, l);
    double_block(l, k1);
    double_block(k1, k2);

    uint8_t x[16] = {0};
    uint8_t block[16];
    size_t filled = 0;
    for (size_t p = 0; p < count; p++) {
        for (size_t i = 0; i < parts[p].length; i++) {
            /* A full block is processed only when more bytes follow: the last block is special. */
            if (filled == 16) {
                for (int j = 0; j < 16; j++) {
                    x[j] ^= block[j];
                }
                aes128_encrypt(key, x, x);
                filled = 0;
            }
            block[filled++] = parts[p].bytes[i];
        }
    }
    const uint8_t *subkey = k1;
    if (filled < 16) {
        block[filled] = 0x80;
        memset(&block[filled + 1], 0, 15 - filled);
        subkey = k2;
    }
    for (int j = 0; j < 16; j++) {
        x[j] ^= (uint8_t)(block[j] ^ subkey[j]);
    }
    aes128_encrypt(key, x, tag);
    return 0;
}
