/*
 * Host tests of the frame log on a flash made of memory, with power cuts.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "frame_log_core.h"

#define SECTOR 4096u
#define SECTORS 4u

static int s_checks;
static int s_failures;

#define CHECK(condition)                                                \
    do {                                                                \
        s_checks++;                                                     \
        if (!(condition)) {                                             \
            s_failures++;                                               \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                               \
    } while (0)

/* A NOR flash: writing can only clear bits, and the power can go after a number of bytes. */
static uint8_t s_memory[SECTOR * SECTORS];
static long s_bytes_until_power_cut = -1; /* -1: the power stays on */

static int flash_read(void *context, uint32_t offset, void *bytes, size_t length)
{
    (void)context;
    memcpy(bytes, &s_memory[offset], length);
    return 0;
}

static int flash_write(void *context, uint32_t offset, const void *bytes, size_t length)
{
    (void)context;
    for (size_t i = 0; i < length; i++) {
        if (s_bytes_until_power_cut == 0) {
            return -EIO;
        }
        if (s_bytes_until_power_cut > 0) {
            s_bytes_until_power_cut--;
        }
        s_memory[offset + i] &= ((const uint8_t *)bytes)[i];
    }
    return 0;
}

static int flash_erase(void *context, uint32_t offset)
{
    (void)context;
    memset(&s_memory[offset], 0xFF, SECTOR);
    return 0;
}

static const flog_flash_t FLASH = {
    .read = flash_read, .write = flash_write, .erase_sector = flash_erase,
    .size_bytes = sizeof(s_memory), .sector_bytes = SECTOR,
};

static void flash_reset(void)
{
    memset(s_memory, 0xFF, sizeof(s_memory));
    s_bytes_until_power_cut = -1;
}

/* A record whose bytes tell which one it is. */
static size_t make_record(uint8_t *out, unsigned number, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        out[i] = (uint8_t)(number * 31u + i);
    }
    return length;
}

/* Every record in the log is whole and in order; returns how many there are. */
static unsigned check_all(const flog_t *log, uint32_t first_sequence)
{
    flog_cursor_t cursor;
    flog_rewind(&cursor);
    uint8_t bytes[FRAME_LOG_RECORD_MAX_BYTES], expected[FRAME_LOG_RECORD_MAX_BYTES];
    size_t length;
    uint32_t sequence;
    unsigned count = 0;
    while (flog_next(log, &cursor, bytes, sizeof(bytes), &length, &sequence) == 0) {
        make_record(expected, sequence, length);
        CHECK(memcmp(bytes, expected, length) == 0);
        CHECK(sequence >= first_sequence + count); /* gaps are allowed, going back is not */
        count++;
    }
    return count;
}

static void test_append_and_read(void)
{
    flash_reset();
    flog_t log;
    CHECK(flog_open(&log, &FLASH, 0) == 0);
    CHECK(log.records == 0 && flog_next_sequence(&log) == 0);

    uint8_t bytes[FRAME_LOG_RECORD_MAX_BYTES];
    for (unsigned i = 0; i < 20; i++) {
        CHECK(flog_next_sequence(&log) == i);
        CHECK(flog_append(&log, bytes, make_record(bytes, i, 300 + i)) == 0);
    }
    CHECK(check_all(&log, 0) == 20);

    /* After a restart the log is found again and goes on. */
    flog_t again;
    CHECK(flog_open(&again, &FLASH, 0) == 0);
    CHECK(again.records == 20 && flog_next_sequence(&again) == 20);
    CHECK(again.write_offset == log.write_offset);
    CHECK(flog_append(&again, bytes, make_record(bytes, 20, 100)) == 0);
    CHECK(check_all(&again, 0) == 21);

    CHECK(flog_append(&again, bytes, 0) == -EMSGSIZE);
    CHECK(flog_append(&again, bytes, FRAME_LOG_RECORD_MAX_BYTES + 1) == -EMSGSIZE);
}

static void test_full_and_clear(void)
{
    flash_reset();
    flog_t log;
    CHECK(flog_open(&log, &FLASH, 100) == 0);
    uint8_t bytes[FRAME_LOG_RECORD_MAX_BYTES];
    unsigned stored = 0;
    int err;
    while ((err = flog_append(&log, bytes, make_record(bytes, 100 + stored, 500))) == 0) {
        stored++;
    }
    CHECK(err == -ENOSPC);
    CHECK(stored == SECTORS * (SECTOR / (500 + 12)));
    CHECK(flog_free_bytes(&log) == 0);
    CHECK(check_all(&log, 100) == stored);

    /* Full stays full after a restart; nothing is overwritten. */
    flog_t again;
    CHECK(flog_open(&again, &FLASH, 0) == 0);
    CHECK(flog_append(&again, bytes, make_record(bytes, 0, 500)) == -ENOSPC);
    CHECK(again.records == stored);

    /* Clearing empties the log; sequence numbers go on. */
    const uint32_t next = flog_next_sequence(&again);
    CHECK(next == 100 + stored);
    CHECK(flog_clear(&again) == 0);
    CHECK(check_all(&again, 0) == 0);
    CHECK(flog_next_sequence(&again) == next);
    CHECK(flog_append(&again, bytes, make_record(bytes, next, 200)) == 0);
    CHECK(check_all(&again, next) == 1);
}

/* Cut the power at every byte of one append; the log must come back clean each time. */
static void test_power_cut_at_every_byte(void)
{
    const size_t length = 180;
    for (long cut = 0; cut <= (long)(length + 12); cut++) {
        flash_reset();
        flog_t log;
        uint8_t bytes[FRAME_LOG_RECORD_MAX_BYTES];
        CHECK(flog_open(&log, &FLASH, 0) == 0);
        for (unsigned i = 0; i < 3; i++) {
            CHECK(flog_append(&log, bytes, make_record(bytes, i, length)) == 0);
        }

        s_bytes_until_power_cut = cut;
        const int err = flog_append(&log, bytes, make_record(bytes, 3, length));
        const bool completed = cut == (long)(length + 12);
        CHECK((err == 0) == completed); /* stored is reported only for a whole record */
        s_bytes_until_power_cut = -1;

        flog_t after;
        CHECK(flog_open(&after, &FLASH, 0) == 0);
        CHECK(after.records == (completed ? 4u : 3u));
        CHECK(check_all(&after, 0) == after.records);

        /* The station goes on storing, and what it stores is kept. */
        const uint32_t sequence = flog_next_sequence(&after);
        CHECK(flog_append(&after, bytes, make_record(bytes, sequence, length)) == 0);
        flog_t last;
        CHECK(flog_open(&last, &FLASH, 0) == 0);
        CHECK(last.records == after.records);
        CHECK(check_all(&last, 0) == last.records);
    }
}

static void test_a_flipped_bit_is_never_handed_out(void)
{
    flash_reset();
    flog_t log;
    uint8_t bytes[FRAME_LOG_RECORD_MAX_BYTES];
    CHECK(flog_open(&log, &FLASH, 0) == 0);
    for (unsigned i = 0; i < 3; i++) {
        CHECK(flog_append(&log, bytes, make_record(bytes, i, 100)) == 0);
    }
    s_memory[12 + 100 + 12 + 50] ^= 0x10; /* inside the second record */
    flog_t after;
    CHECK(flog_open(&after, &FLASH, 0) == 0);
    CHECK(after.records == 1); /* the first one; the damaged one and what follows in its sector are left out */
    CHECK(check_all(&after, 0) == 1);
}

int main(void)
{
    test_append_and_read();
    test_full_and_clear();
    test_power_cut_at_every_byte();
    test_a_flipped_bit_is_never_handed_out();
    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
