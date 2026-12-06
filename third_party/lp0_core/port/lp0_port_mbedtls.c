/*
 * AES-128 CMAC for the LP0 core on the station, with the mbedTLS of ESP-IDF.
 * This repository's own work (MIT).
 */

#include "lp0_port.h"

#include "mbedtls/cipher.h"
#include "mbedtls/cmac.h"

int lp0_port_cmac(const uint8_t key[16], const struct lp0_port_part *parts, size_t count, uint8_t tag[16])
{
    mbedtls_cipher_context_t context;
    mbedtls_cipher_init(&context);
    int err = mbedtls_cipher_setup(&context, mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_128_ECB));
    if (err == 0) {
        err = mbedtls_cipher_cmac_starts(&context, key, 128);
    }
    for (size_t i = 0; err == 0 && i < count; i++) {
        if (parts[i].length != 0) {
            err = mbedtls_cipher_cmac_update(&context, parts[i].bytes, parts[i].length);
        }
    }
    if (err == 0) {
        err = mbedtls_cipher_cmac_finish(&context, tag);
    }
    mbedtls_cipher_free(&context);
    return err;
}
