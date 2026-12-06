/** @file lp0_crypto.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_crypto.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: Zephyr, tinycrypt and lorawan_tools includes replaced by
 * lp0_port.h; nothing else.
 * @brief Authenticate opaque LP0 traffic and derive domain-separated keys.
 * @par
 * COPYRIGHT NOTICE: (c) 2026 DEWESoft RealTime. All rights reserved.
 */
/**
 * @file
 * @brief LP0 cryptographic contracts
 * @defgroup lp0_crypto LP0 authentication
 * @ingroup networking
 * @{
 */
#ifndef APP_LP0_CRYPTO_H_
#define APP_LP0_CRYPTO_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Cluster master key and public address; contains no device payload keys. */
struct lp0_link_key {
	uint8_t key[16]; /**< One cluster master; all byte values are valid, including all zeros. */
	uint8_t address[4]; /**< Tracker DevAddr in credential byte order. */
};

/**
 * @brief Authenticate bytes without decrypting or changing them.
 * @param key Readable 16-byte AES key.
 * @param bytes Borrowed input; NULL only for an empty input.
 * @param length Readable input bytes.
 * @param tag Writable 16-byte tag, zeroed on error.
 * @return Zero on success, -EINVAL for invalid pointers, -EIO on crypto failure.
 */
int32_t lp0_crypto_mac(const uint8_t key[16], const uint8_t *bytes, size_t length, uint8_t tag[16]);

/**
 * @brief Derive a 128-bit key using SP 800-108 CMAC counter mode with K0 binding.
 * @param root Readable 16-byte root key.
 * @param label NUL-terminated ASCII label, one through 32 bytes, excluding the terminator.
 * @param context Canonical context, at most 128 bytes; NULL only when length is zero.
 * @param length Readable context bytes.
 * @param key Writable 16-byte output, zeroed on error.
 * @return Zero on success, -EINVAL on invalid inputs, -EIO on crypto failure.
 * @details F=label||00||context||BE32(128), K0=CMAC(root,F),
 * key=CMAC(root,BE32(1)||F||K0). Inputs and output must not overlap.
 */
int32_t lp0_crypto_derive(const uint8_t root[16], const char *label, const uint8_t *context,
			  size_t length, uint8_t key[16]);

/**
 * @brief Compare authentication bytes without an early mismatch return.
 * @param left First readable input of length bytes.
 * @param right Second readable input of length bytes.
 * @param length Number of bytes; both pointers must be non-NULL.
 * @return True only when all bytes match, false for invalid pointers.
 */
bool lp0_crypto_equal(const uint8_t *left, const uint8_t *right, size_t length);

#ifdef __cplusplus
}
#endif
#endif /* APP_LP0_CRYPTO_H_ */
/** @} */
