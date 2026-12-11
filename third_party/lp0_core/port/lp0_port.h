/*
 * What the LP0 core needs from its platform: byte order helpers, three frame size
 * constants, AES-128 CMAC and the AES-128 block itself. This file is this repository's own work (MIT); it stands in
 * for the Zephyr, tinycrypt and lorawan_tools headers the collar firmware uses.
 *
 * Two back ends implement the CMAC: lp0_port_mbedtls.c on the station and
 * tests/lp0_port_host.c in the host tests.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* From the firmware's lora_payload_limits.h and lp0_packetization.h; plain numbers. */
#define LORA_MAX_FRAME_SIZE          255
#define LORAWAN_FRAME_OVERHEAD       13
#define LP0_CUSTOM_HEADER_SYNC_BYTES 0x4269

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

static inline void sys_put_le16(uint16_t value, uint8_t *out)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
}

static inline void sys_put_le32(uint32_t value, uint8_t *out)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

static inline void sys_put_be32(uint32_t value, uint8_t *out)
{
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

static inline uint16_t sys_get_le16(const uint8_t *in)
{
    return (uint16_t)(in[0] | (uint16_t)in[1] << 8);
}

static inline uint32_t sys_get_le32(const uint8_t *in)
{
    return (uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24;
}

/**
 * AES-128 CMAC (RFC 4493) over the parts, in order, as one message. A part may be empty.
 * Returns 0 and writes the 16-byte tag, or a non-zero value on a crypto failure.
 */
struct lp0_port_part {
    const uint8_t *bytes;
    size_t length;
};

int lp0_port_cmac(const uint8_t key[16], const struct lp0_port_part *parts, size_t count, uint8_t tag[16]);

/**
 * One block of AES-128, encrypted. The LP0 core does not use it; the test tracker builds the
 * LoRaWAN frames it offloads with it. Returns 0, or a non-zero value on a crypto failure.
 */
int lp0_port_aes128_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

#ifdef __cplusplus
}
#endif
