/*
 * Host tests of the command protocol's lines.
 */

#include <stdio.h>
#include <string.h>

#include "control_line.h"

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
    /* The check value of CRC-16/CCITT-FALSE. */
    CHECK(control_line_crc("123456789", 9) == 0x29B1);

    /* A reply is read back as it was written. */
    char line[CONTROL_LINE_MAX_CHARS];
    int length = control_line_format(line, sizeof(line), 42, "ok stored=3 next=17");
    CHECK(length > 0 && line[length - 1] == '\n' && line[0] == '#');
    control_request_t request;
    CHECK(control_line_parse(line, &request) == 0);
    CHECK(request.framed && request.id == 42 && strcmp(request.text, "ok stored=3 next=17") == 0);

    /* A station line with its braces, quotes and stars inside survives as text. */
    const char *json = "frame 7 {\"gatewayEui\": \"012345FFFE6789AB\", \"note\": \"a*b\"}";
    length = control_line_format(line, sizeof(line), 7, json);
    CHECK(length > 0);
    CHECK(control_line_parse(line, &request) == 0 && strcmp(request.text, json) == 0);

    /* One changed character is refused. */
    length = control_line_format(line, sizeof(line), 5, "frames ack 120");
    line[12] = '9';
    CHECK(control_line_parse(line, &request) == -2);
    /* So is a line that was cut short, or has no id. */
    length = control_line_format(line, sizeof(line), 5, "frames ack 120");
    line[length - 3] = '\0';
    CHECK(control_line_parse(line, &request) == -2);
    char no_star[] = "#5 status";
    CHECK(control_line_parse(no_star, &request) == -2);
    char no_id[32];
    snprintf(no_id, sizeof(no_id), "# status*%04X", (unsigned)control_line_crc("# status", 8));
    CHECK(control_line_parse(no_id, &request) == -2);

    /* A line a person types has no id and no CRC. */
    char typed[] = "  status\r\n";
    CHECK(control_line_parse(typed, &request) == 0 && !request.framed && strcmp(request.text, "status") == 0);
    char empty[] = "\r\n";
    CHECK(control_line_parse(empty, &request) == -1);

    /* A reply that does not fit is not written half. */
    char small[16];
    CHECK(control_line_format(small, sizeof(small), 1, "this does not fit") == -1);

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
