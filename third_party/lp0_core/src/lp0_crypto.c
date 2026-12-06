/** @file lp0_crypto.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_crypto.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: Zephyr, tinycrypt and lorawan_tools includes replaced by
 * lp0_port.h; nothing else.
 * @brief CMAC authentication and key derivation for opaque LP0 transport.
 * @par
 * COPYRIGHT NOTICE: (c) 2026 DEWESoft RealTime. All rights reserved.
 */
#include "lp0_crypto.h"

#include "lp0_port.h"

#include <errno.h>
#include <string.h>

int32_t lp0_crypto_mac(const uint8_t key[16], const uint8_t *bytes, size_t length, uint8_t tag[16])
{
	if (tag == NULL) {
		return -EINVAL;
	}
	memset(tag, 0, 16U);
	if (key == NULL || (bytes == NULL && length != 0U)) {
		return -EINVAL;
	}
	uint8_t result[16];
	const struct lp0_port_part parts[] = {{bytes, length}};
	if (lp0_port_cmac(key, parts, 1U, result) != 0) {
		return -EIO;
	}
	memcpy(tag, result, sizeof(result));
	return 0;
}

int32_t lp0_crypto_derive(const uint8_t root[16], const char *label, const uint8_t *context,
			  size_t length, uint8_t key[16])
{
	if (key == NULL) {
		return -EINVAL;
	}
	memset(key, 0, 16U);
	if (root == NULL || label == NULL || (context == NULL && length != 0U) || length > 128U) {
		return -EINVAL;
	}
	size_t label_length = strlen(label);
	if (label_length == 0U || label_length > 32U) {
		return -EINVAL;
	}
	uint8_t input[4U + 32U + 1U + 128U + 4U + 16U];
	sys_put_be32(1U, input);
	memcpy(input + 4U, label, label_length);
	input[4U + label_length] = 0U;
	if (length != 0U) {
		memcpy(input + 5U + label_length, context, length);
	}
	size_t end = 5U + label_length + length;
	sys_put_be32(128U, input + end);
	end += 4U;
	int32_t err = lp0_crypto_mac(root, input + 4U, end - 4U, input + end);
	if (err == 0) {
		err = lp0_crypto_mac(root, input, end + 16U, key);
	}
	return err;
}

bool lp0_crypto_equal(const uint8_t *left, const uint8_t *right, size_t length)
{
	if (left == NULL || right == NULL) {
		return false;
	}
	uint8_t difference = 0U;
	for (size_t i = 0U; i < length; ++i) {
		difference |= left[i] ^ right[i];
	}
	return difference == 0U;
}
