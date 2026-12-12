/*
 * Host tests of the tracker's log on a flash made of memory, with power cuts.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "tracker_log.h"

#define SECTOR  512u
#define SECTORS 4u
#define SLOTS   ((SECTOR - 8u) / TLOG_SLOT_BYTES) /* 21 */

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
    if (s_bytes_until_power_cut == 0) {
        return -EIO;
    }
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
static tracker_record_t make_record(uint32_t number)
{
    tracker_record_t record = {.port = (uint8_t)(number % 2 ? 4 : 13), .unix_seconds = 1700000000u + number};
    for (size_t i = 0; i < TRACKER_MESSAGE_BYTES; i++) {
        record.message[i] = (uint8_t)(number * 7u + i);
    }
    return record;
}

static bool is_record(const tracker_record_t *record)
{
    const tracker_record_t expected = make_record(record->unix_seconds - 1700000000u);
    return record->port == expected.port && memcmp(record->message, expected.message, TRACKER_MESSAGE_BYTES) == 0;
}

/* Every record the log hands out is whole, and the newest come first. Returns how many there are. */
static unsigned check_all(const tlog_t *log)
{
    static tlog_entry_t entries[SECTORS * SLOTS];
    const size_t count = tlog_newest(log, entries, SECTORS * SLOTS);
    unsigned unconfirmed = 0;
    for (size_t i = 0; i < count; i++) {
        CHECK(is_record(&entries[i].record));
        CHECK(i == 0 || entries[i].id < entries[i - 1].id);
        unconfirmed += entries[i].confirmed ? 0 : 1;
    }
    unsigned positions = 0, unconfirmed_positions = 0;
    for (size_t i = 0; i < count; i++) {
        const bool position = entries[i].record.port == TRACKER_PORT_POSITION;
        positions += position ? 1 : 0;
        unconfirmed_positions += position && !entries[i].confirmed ? 1 : 0;
    }
    CHECK(unconfirmed_positions == log->unconfirmed_positions);
    CHECK(count == log->records);
    CHECK(unconfirmed == log->unconfirmed);
    CHECK(positions == log->positions);
    CHECK(log->newest_seconds == (count == 0 ? 0 : entries[0].record.unix_seconds));
    return (unsigned)count;
}

/* The unconfirmed records, the oldest first, as an offload takes them. */
static unsigned count_unconfirmed(tlog_t *log, uint32_t *first_id)
{
    tlog_entry_t entry;
    uint32_t after = 0;
    unsigned count = 0;
    while (tlog_next_unconfirmed(log, after, &entry) == 0) {
        CHECK(entry.id > after && !entry.confirmed && is_record(&entry.record));
        if (count == 0 && first_id != NULL) {
            *first_id = entry.id;
        }
        after = entry.id;
        count++;
    }
    return count;
}

static void test_append_and_restart(void)
{
    flash_reset();
    tlog_t log;
    CHECK(tlog_open(&log, &FLASH) == 0);
    CHECK(log.records == 0 && log.unconfirmed == 0 && tlog_capacity(&log) == 3 * SLOTS);
    tlog_entry_t entry;
    CHECK(tlog_next_unconfirmed(&log, 0, &entry) == -ENOENT);

    for (uint32_t i = 1; i <= 30; i++) {
        const tracker_record_t record = make_record(i);
        uint32_t id = 0;
        CHECK(tlog_append(&log, &record, &id) == 0 && id == i);
    }
    CHECK(check_all(&log) == 30);

    /* After a restart the log is found again and goes on. */
    tlog_t again;
    CHECK(tlog_open(&again, &FLASH) == 0);
    CHECK(again.records == 30 && again.unconfirmed == 30 && again.write_slot == log.write_slot);
    uint32_t first = 0;
    CHECK(count_unconfirmed(&again, &first) == 30 && first == 1);
    const tracker_record_t record = make_record(31);
    uint32_t id = 0;
    CHECK(tlog_append(&again, &record, &id) == 0 && id == 31);
    CHECK(check_all(&again) == 31);
}

static void test_confirmed_records_stay(void)
{
    flash_reset();
    tlog_t log;
    CHECK(tlog_open(&log, &FLASH) == 0);
    for (uint32_t i = 1; i <= 30; i++) {
        const tracker_record_t record = make_record(i);
        CHECK(tlog_append(&log, &record, NULL) == 0);
    }
    /* A station confirms the first frame and the third; the second is still to go. */
    for (uint32_t id = 1; id <= 11; id++) {
        CHECK(tlog_confirm(&log, id) == 0);
    }
    for (uint32_t id = 23; id <= 30; id++) {
        CHECK(tlog_confirm(&log, id) == 0);
    }
    CHECK(log.records == 30 && log.unconfirmed == 11);
    uint32_t first = 0;
    CHECK(count_unconfirmed(&log, &first) == 11 && first == 12);
    CHECK(tlog_confirm(&log, 5) == 0 && log.unconfirmed == 11); /* twice is once */
    CHECK(tlog_confirm(&log, 31) == -ENOENT && tlog_confirm(&log, 0) == -ENOENT);
    CHECK(check_all(&log) == 30);

    /* The flags are in flash: a restart knows what was confirmed. */
    tlog_t again;
    CHECK(tlog_open(&again, &FLASH) == 0);
    CHECK(again.records == 30 && again.unconfirmed == 11);
    CHECK(count_unconfirmed(&again, &first) == 11 && first == 12);
    for (uint32_t id = 12; id <= 22; id++) {
        CHECK(tlog_confirm(&again, id) == 0);
    }
    CHECK(again.unconfirmed == 0 && count_unconfirmed(&again, NULL) == 0);
    /* What comes after that is unconfirmed again. */
    const tracker_record_t record = make_record(31);
    CHECK(tlog_append(&again, &record, NULL) == 0);
    CHECK(count_unconfirmed(&again, &first) == 1 && first == 31);
    CHECK(check_all(&again) == 31);
}

static void test_a_full_log_gives_up_its_oldest_sector(void)
{
    flash_reset();
    tlog_t log;
    CHECK(tlog_open(&log, &FLASH) == 0);
    uint32_t number = 0;
    for (uint32_t i = 0; i < SECTORS * SLOTS; i++) {
        const tracker_record_t record = make_record(++number);
        CHECK(tlog_append(&log, &record, NULL) == 0);
    }
    CHECK(log.records == SECTORS * SLOTS && log.overwritten == 0);
    /* Ten of the oldest sector are confirmed; the other eleven are lost with it, and counted. */
    for (uint32_t id = 1; id <= 10; id++) {
        CHECK(tlog_confirm(&log, id) == 0);
    }
    const tracker_record_t record = make_record(++number);
    uint32_t id = 0;
    CHECK(tlog_append(&log, &record, &id) == 0 && id == SECTORS * SLOTS + 1);
    CHECK(log.records == 3 * SLOTS + 1 && log.overwritten == SLOTS - 10 && log.unconfirmed == 3 * SLOTS + 1);
    CHECK(tlog_confirm(&log, 5) == -ENOENT); /* gone */
    uint32_t first = 0;
    CHECK(count_unconfirmed(&log, &first) == 3 * SLOTS + 1 && first == SLOTS + 1);
    CHECK(check_all(&log) == 3 * SLOTS + 1);

    /* Round and round: the ids go on, and a restart finds the same log. */
    for (uint32_t i = 0; i < 5 * SLOTS; i++) {
        const tracker_record_t next = make_record(++number);
        CHECK(tlog_append(&log, &next, &id) == 0 && id == number);
    }
    tlog_t again;
    CHECK(tlog_open(&again, &FLASH) == 0);
    CHECK(again.records == log.records && again.unconfirmed == log.unconfirmed);
    CHECK(again.tail == log.tail && again.head == log.head && again.write_slot == log.write_slot);
    CHECK(check_all(&again) == log.records);
    const tracker_record_t next = make_record(++number);
    CHECK(tlog_append(&again, &next, &id) == 0 && id == number);
}

static void test_clear(void)
{
    flash_reset();
    tlog_t log;
    CHECK(tlog_open(&log, &FLASH) == 0);
    for (uint32_t i = 1; i <= 50; i++) {
        const tracker_record_t record = make_record(i);
        CHECK(tlog_append(&log, &record, NULL) == 0);
    }
    CHECK(tlog_clear(&log) == 0);
    CHECK(log.records == 0 && log.unconfirmed == 0 && check_all(&log) == 0 && count_unconfirmed(&log, NULL) == 0);
    for (size_t i = 0; i < sizeof(s_memory); i++) {
        if (s_memory[i] != 0xFF) {
            CHECK(!"the flash is erased");
            break;
        }
    }
    /* The ids go on while the device runs, so a host never sees one twice. */
    const tracker_record_t record = make_record(51);
    uint32_t id = 0;
    CHECK(tlog_append(&log, &record, &id) == 0 && id > 50);
    uint32_t first = 0;
    CHECK(count_unconfirmed(&log, &first) == 1 && first == id);
    tlog_t again;
    CHECK(tlog_open(&again, &FLASH) == 0);
    CHECK(again.records == 1 && check_all(&again) == 1);

    /* A power cut during a clear leaves a log, and a second clear finishes it. */
    flash_reset();
    CHECK(tlog_open(&log, &FLASH) == 0);
    for (uint32_t i = 1; i <= 50; i++) {
        const tracker_record_t filler = make_record(i);
        CHECK(tlog_append(&log, &filler, NULL) == 0);
    }
    memset(&s_memory[0], 0xFF, SECTOR); /* the first sector went, then the power */
    CHECK(tlog_open(&again, &FLASH) == 0);
    CHECK(again.records == 50 - SLOTS && check_all(&again) == 50 - SLOTS);
    CHECK(tlog_clear(&again) == 0 && again.records == 0);
}

/* The power goes at every byte of an append and of a confirmation. */
static void test_power_cut_at_every_byte(void)
{
    /* 20 records leave one free slot, so the second append starts a new sector. */
    for (long cut = 0; cut < 84; cut++) {
        flash_reset();
        tlog_t log;
        CHECK(tlog_open(&log, &FLASH) == 0);
        for (uint32_t i = 1; i <= 20; i++) {
            const tracker_record_t record = make_record(i);
            CHECK(tlog_append(&log, &record, NULL) == 0);
        }
        CHECK(tlog_confirm(&log, 1) == 0);

        s_bytes_until_power_cut = cut;
        unsigned stored = 20;
        for (uint32_t i = 21; i <= 23; i++) {
            const tracker_record_t record = make_record(i);
            if (tlog_append(&log, &record, NULL) != 0) {
                break;
            }
            stored++;
        }
        const bool confirmed = tlog_confirm(&log, 2) == 0;
        s_bytes_until_power_cut = -1;

        tlog_t after;
        CHECK(tlog_open(&after, &FLASH) == 0);
        CHECK(after.records == stored);
        /* A flag that was reported as written is written; one that was not may or may not be. */
        CHECK(after.unconfirmed == stored - 2 || (!confirmed && after.unconfirmed == stored - 1));
        CHECK(check_all(&after) == stored);
        /* The log goes on, and the new record is not lost in what the cut left behind. */
        const tracker_record_t record = make_record(40);
        uint32_t id = 0;
        CHECK(tlog_append(&after, &record, &id) == 0);
        CHECK(check_all(&after) == stored + 1);
        tlog_t last;
        CHECK(tlog_open(&last, &FLASH) == 0);
        CHECK(last.records == stored + 1 && check_all(&last) == stored + 1);
    }
}

static void test_a_flipped_bit_is_never_handed_out(void)
{
    flash_reset();
    tlog_t log;
    CHECK(tlog_open(&log, &FLASH) == 0);
    for (uint32_t i = 1; i <= 3; i++) {
        const tracker_record_t record = make_record(i);
        CHECK(tlog_append(&log, &record, NULL) == 0);
    }
    s_memory[8 + TLOG_SLOT_BYTES + 5] ^= 0x10; /* inside the second record */
    tlog_t after;
    CHECK(tlog_open(&after, &FLASH) == 0);
    CHECK(after.records == 2 && check_all(&after) == 2); /* the others are still there */
    CHECK(tlog_confirm(&after, 2) == -ENOENT);
    CHECK(count_unconfirmed(&after, NULL) == 2);
}

int main(void)
{
    test_append_and_restart();
    test_confirmed_records_stay();
    test_a_full_log_gives_up_its_oldest_sector();
    test_clear();
    test_power_cut_at_every_byte();
    test_a_flipped_bit_is_never_handed_out();
    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
