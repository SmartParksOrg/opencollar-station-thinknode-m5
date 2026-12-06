/*
 * Host tests of the LP0 core: the CMAC of the port against RFC 4493, then the firmware's
 * crypto and codec as ported. This repository's own work (MIT). Every key, address and
 * frame here is made up.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "lp0_codec.h"
#include "lp0_crypto.h"
#include "lp0_port.h"

static int s_checks;
static int s_failures;

#define CHECK(condition)                                                              \
    do {                                                                              \
        s_checks++;                                                                   \
        if (!(condition)) {                                                           \
            s_failures++;                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);               \
        }                                                                             \
    } while (0)

/* RFC 4493, section 4: the key and the message of the examples. */
static const uint8_t RFC_KEY[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                    0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
static const uint8_t RFC_MESSAGE[64] = {
    0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
    0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51,
    0x30, 0xc8, 0x1c, 0x46, 0xa3, 0x5c, 0xe4, 0x11, 0xe5, 0xfb, 0xc1, 0x19, 0x1a, 0x0a, 0x52, 0xef,
    0xf6, 0x9f, 0x24, 0x45, 0xdf, 0x4f, 0x9b, 0x17, 0xad, 0x2b, 0x41, 0x7b, 0xe6, 0x6c, 0x37, 0x10};

static void test_cmac_rfc4493(void)
{
    static const struct {
        size_t length;
        uint8_t tag[16];
    } EXAMPLES[] = {
        {0, {0xbb, 0x1d, 0x69, 0x29, 0xe9, 0x59, 0x37, 0x28, 0x7f, 0xa3, 0x7d, 0x12, 0x9b, 0x75, 0x67, 0x46}},
        {16, {0x07, 0x0a, 0x16, 0xb4, 0x6b, 0x4d, 0x41, 0x44, 0xf7, 0x9b, 0xdd, 0x9d, 0xd0, 0x4a, 0x28, 0x7c}},
        {40, {0xdf, 0xa6, 0x67, 0x47, 0xde, 0x9a, 0xe6, 0x30, 0x30, 0xca, 0x32, 0x61, 0x14, 0x97, 0xc8, 0x27}},
        {64, {0x51, 0xf0, 0xbe, 0xbf, 0x7e, 0x3b, 0x9d, 0x92, 0xfc, 0x49, 0x74, 0x17, 0x79, 0x36, 0x3c, 0xfe}},
    };
    for (size_t i = 0; i < sizeof(EXAMPLES) / sizeof(EXAMPLES[0]); i++) {
        uint8_t tag[16];
        CHECK(lp0_crypto_mac(RFC_KEY, RFC_MESSAGE, EXAMPLES[i].length, tag) == 0);
        CHECK(memcmp(tag, EXAMPLES[i].tag, 16) == 0);

        /* The same message in two parts gives the same tag. */
        const size_t split = EXAMPLES[i].length / 3;
        const struct lp0_port_part parts[] = {{RFC_MESSAGE, split}, {RFC_MESSAGE + split, EXAMPLES[i].length - split}};
        CHECK(lp0_port_cmac(RFC_KEY, parts, 2, tag) == 0);
        CHECK(memcmp(tag, EXAMPLES[i].tag, 16) == 0);
    }
}

static void test_crypto(void)
{
    uint8_t a[16], b[16], c[16];
    const uint8_t context[4] = {1, 2, 3, 4};
    CHECK(lp0_crypto_derive(RFC_KEY, "one", context, sizeof(context), a) == 0);
    CHECK(lp0_crypto_derive(RFC_KEY, "one", context, sizeof(context), b) == 0);
    CHECK(lp0_crypto_derive(RFC_KEY, "two", context, sizeof(context), c) == 0);
    CHECK(lp0_crypto_equal(a, b, 16));
    CHECK(!lp0_crypto_equal(a, c, 16));
    CHECK(lp0_crypto_derive(RFC_KEY, "", context, sizeof(context), a) == -EINVAL);
    CHECK(lp0_crypto_derive(RFC_KEY, "one", NULL, 1, a) == -EINVAL);
    CHECK(!lp0_crypto_equal(NULL, a, 16));
}

static const struct lp0_link_key LINK = {
    .key = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f},
    .address = {0x01, 0x02, 0x03, 0x04},
};

static void test_status(void)
{
    uint8_t inner[23];
    for (size_t i = 0; i < sizeof(inner); i++) {
        inner[i] = (uint8_t)(0x40 + i);
    }
    const struct lp0_codec_status status = {
        .counter = 7,
        .station_eui = {0x01, 0x23, 0x45, 0xFF, 0xFE, 0x67, 0x89, 0xAB},
        .inner = inner,
        .inner_length = sizeof(inner),
    };
    uint8_t body[LP0_CODEC_FRAME_BODY_MAX];
    size_t length = 0;
    CHECK(lp0_codec_status_encode(&status, &LINK, body, sizeof(body), &length) == 0);
    CHECK(length == LP0_CODEC_STATUS_OVERHEAD + sizeof(inner));

    struct lp0_codec_status decoded;
    CHECK(lp0_codec_status_decode(body, length, &LINK, &decoded) == 0);
    CHECK(decoded.counter == 7);
    CHECK(memcmp(decoded.station_eui, status.station_eui, 8) == 0);
    CHECK(decoded.inner_length == sizeof(inner));
    /* The inner frame comes out exactly as it went in: the station never changes it. */
    CHECK(decoded.inner != NULL && memcmp(decoded.inner, inner, sizeof(inner)) == 0);

    /* One changed bit anywhere is refused. */
    for (size_t i = 0; i < length; i++) {
        body[i] ^= 0x01;
        CHECK(lp0_codec_status_decode(body, length, &LINK, &decoded) != 0);
        body[i] ^= 0x01;
    }
    /* Another cluster key, or another sender address, is refused. */
    struct lp0_link_key other = LINK;
    other.key[0] ^= 0x80;
    CHECK(lp0_codec_status_decode(body, length, &other, &decoded) == -EACCES);
    other = LINK;
    other.address[3] ^= 0x01;
    CHECK(lp0_codec_status_decode(body, length, &other, &decoded) == -EACCES);
    CHECK(lp0_codec_status_decode(body, length - 1, &LINK, &decoded) != 0);
}

static void test_discover(void)
{
    struct lp0_codec_discovery discover = {
        .kind = LP0_CODEC_DISCOVER,
        .counter = 3,
        .station_count = 1,
        .response_window_ms = 2000,
        .capabilities = LP0_CODEC_CAP_FRAME_ACK | LP0_CODEC_CAP_WINDOW_ACK,
        .tracker_eui = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7},
    };
    for (size_t i = 0; i < sizeof(discover.request); i++) {
        discover.request[i] = (uint8_t)(0xC0 + i);
    }
    uint8_t body[LP0_CODEC_FRAME_BODY_MAX];
    size_t length = 0;
    CHECK(lp0_codec_discovery_encode(&discover, &LINK, body, sizeof(body), &length) == 0);
    CHECK(length == LP0_CODEC_DISCOVER_SIZE);

    struct lp0_codec_discovery decoded;
    CHECK(lp0_codec_discovery_decode(body, length, &LINK, NULL, &decoded) == 0);
    CHECK(decoded.kind == LP0_CODEC_DISCOVER);
    CHECK(decoded.counter == 3);
    CHECK(decoded.response_window_ms == 2000);
    CHECK(decoded.capabilities == discover.capabilities);
    CHECK(memcmp(decoded.tracker_eui, discover.tracker_eui, 8) == 0);
    CHECK(memcmp(decoded.request, discover.request, 16) == 0);

    body[length - 1] ^= 0x01;
    CHECK(lp0_codec_discovery_decode(body, length, &LINK, NULL, &decoded) != 0);
    body[length - 1] ^= 0x01;
    struct lp0_link_key other = LINK;
    other.key[15] ^= 0x01;
    CHECK(lp0_codec_discovery_decode(body, length, &other, NULL, &decoded) != 0);
}

static void test_window_ack(void)
{
    uint8_t body[LP0_CODEC_WINDOW_ACK_SIZE];
    size_t length = 0;
    CHECK(lp0_codec_window_ack_encode(0x1234, 5, 0x15, false, body, sizeof(body), &length) == 0);
    CHECK(length == LP0_CODEC_WINDOW_ACK_SIZE);

    const struct lp0_codec_frame_ref expected = {.window_id = 0x1234, .window_length = 5};
    struct lp0_codec_receipt receipt;
    CHECK(lp0_codec_window_ack_decode(body, length, &expected, &receipt) == 0);
    CHECK(receipt.window_id == 0x1234 && receipt.window_length == 5 && receipt.saved_slots == 0x15);
    CHECK(receipt.stop == false);

    const struct lp0_codec_frame_ref another = {.window_id = 0x1235, .window_length = 5};
    CHECK(lp0_codec_window_ack_decode(body, length, &another, &receipt) != 0);
    /* A saved bit beyond the window's length is refused. */
    CHECK(lp0_codec_window_ack_encode(0x1234, 2, 0x04, false, body, sizeof(body), &length) != 0);
    CHECK(lp0_codec_window_ack_encode(0, 5, 0x01, false, body, sizeof(body), &length) != 0);
}

int main(void)
{
    test_cmac_rfc4493();
    test_crypto();
    test_status();
    test_discover();
    test_window_ack();
    printf("%d checks, %d failures; LP0 codec version %u\n", s_checks, s_failures, (unsigned)LP0_CODEC_VERSION);
    return s_failures == 0 ? 0 : 1;
}
