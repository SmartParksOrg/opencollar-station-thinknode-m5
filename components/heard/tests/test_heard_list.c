/* Host tests of the list of heard senders. The addresses and EUIs are made up. */

#include <stdio.h>
#include <string.h>

#include "heard_list.h"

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

int main(void)
{
    static heard_list_t list;
    heard_entry_t out[HEARD_LIST_ENTRIES];
    char line[HEARD_LINE_MAX_CHARS];
    const uint8_t first[4] = {0x01, 0x02, 0x03, 0x04};
    const uint8_t second[8] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};

    CHECK(heard_list_newest_first(&list, out) == 0);

    /* A sender is counted, and its last frame's time and signal are kept. */
    heard_list_note(&list, HEARD_LP1_TRACKER, first, sizeof(first), 1000, -90, 7);
    heard_list_note(&list, HEARD_LP0_TRACKER, second, sizeof(second), 2000, -101, -3);
    heard_list_note(&list, HEARD_LP1_TRACKER, first, sizeof(first), 5000, -95, 5);
    CHECK(heard_list_newest_first(&list, out) == 2);
    CHECK(out[0].kind == HEARD_LP1_TRACKER && out[0].frames == 2 && out[0].last_ms == 5000 && out[0].rssi_dbm == -95);
    CHECK(out[1].kind == HEARD_LP0_TRACKER && out[1].frames == 1 && out[1].snr_db == -3);

    /* The reply lines. */
    CHECK(heard_list_format(&out[0], 17500, line, sizeof(line)) > 0);
    CHECK(strcmp(line, "heard kind=lp1_tracker id=01020304 frames=2 age=12 rssi=-95 snr=5") == 0);
    CHECK(heard_list_format(&out[1], 2000, line, sizeof(line)) > 0);
    CHECK(strcmp(line, "heard kind=lp0_tracker id=0011223344556677 frames=1 age=0 rssi=-101 snr=-3") == 0);
    CHECK(heard_list_format(&out[1], 2000, line, 20) == 0);

    /* The same address as another kind is another sender. */
    heard_list_note(&list, HEARD_LP0_SENDER, first, sizeof(first), 6000, -80, 9);
    CHECK(heard_list_newest_first(&list, out) == 3 && out[0].kind == HEARD_LP0_SENDER && out[0].frames == 1);

    /* An id of no bytes or of too many is ignored. */
    heard_list_note(&list, HEARD_LP1_TRACKER, first, 0, 7000, 0, 0);
    heard_list_note(&list, HEARD_LP1_TRACKER, second, HEARD_ID_MAX_BYTES + 1, 7000, 0, 0);
    CHECK(heard_list_newest_first(&list, out) == 3);

    /* A full list drops the sender that was silent the longest. */
    list = (heard_list_t){0};
    for (uint8_t i = 0; i < HEARD_LIST_ENTRIES; i++) {
        const uint8_t id[4] = {0xAA, 0, 0, i};
        heard_list_note(&list, HEARD_LP1_TRACKER, id, sizeof(id), 1000 + i, -100, 0);
    }
    const uint8_t oldest[4] = {0xAA, 0, 0, 0};
    heard_list_note(&list, HEARD_LP1_TRACKER, oldest, sizeof(oldest), 5000, -100, 0); /* now the newest */
    const uint8_t newcomer[4] = {0xBB, 0, 0, 0};
    heard_list_note(&list, HEARD_LP1_TRACKER, newcomer, sizeof(newcomer), 6000, -70, 10);
    CHECK(heard_list_newest_first(&list, out) == HEARD_LIST_ENTRIES);
    CHECK(memcmp(out[0].id, newcomer, 4) == 0 && memcmp(out[1].id, oldest, 4) == 0 && out[1].frames == 2);
    int with_one = 0;
    for (size_t i = 0; i < HEARD_LIST_ENTRIES; i++) {
        with_one += out[i].id[0] == 0xAA && out[i].id[3] == 1;
    }
    CHECK(with_one == 0); /* the second sender was the one silent the longest */

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
