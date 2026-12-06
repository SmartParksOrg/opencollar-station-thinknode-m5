/*
 * Host tests of the clock chip's registers and the GNSS sentence. The position is a
 * textbook example, not a place of ours.
 */

#include <stdio.h>
#include <string.h>

#include "time_formats.h"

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

/* A sentence with its checksum worked out here, so the test data needs no hand arithmetic. */
static const char *with_checksum(const char *body)
{
    static char sentence[128];
    unsigned char sum = 0;
    for (const char *c = body + 1; *c != '\0'; c++) {
        sum ^= (unsigned char)*c;
    }
    snprintf(sentence, sizeof(sentence), "%s*%02X", body, sum);
    return sentence;
}

int main(void)
{
    /* Known moments. */
    CHECK(time_formats_unix(1970, 1, 1, 0, 0, 0) == 0);
    CHECK(time_formats_unix(2024, 1, 1, 0, 0, 0) == 1704067200);
    CHECK(time_formats_unix(2026, 12, 2, 10, 42, 16) == 1796208136);
    CHECK(time_formats_unix(2024, 2, 29, 23, 59, 59) == 1709251199);

    /* The clock chip: what is written is read back, across a year and a leap day. */
    static const int64_t MOMENTS[] = {1704067200, 1796208136, 1709251199, 1735689599, 1735689600, 4102444799};
    for (size_t i = 0; i < sizeof(MOMENTS) / sizeof(MOMENTS[0]); i++) {
        uint8_t registers[PCF8563_TIME_BYTES];
        int64_t back = 0;
        pcf8563_encode(MOMENTS[i], registers);
        CHECK(pcf8563_decode(registers, &back) && back == MOMENTS[i]);
    }
    /* 2026-12-02 10:42:16, a Wednesday, as the chip holds it. */
    uint8_t registers[PCF8563_TIME_BYTES];
    pcf8563_encode(1796208136, registers);
    CHECK(registers[0] == 0x16 && registers[1] == 0x42 && registers[2] == 0x10 && registers[3] == 0x02);
    CHECK(registers[4] == 3 && registers[5] == 0x12 && registers[6] == 0x26);
    /* A chip that lost power says so, and is not believed. */
    int64_t unix_seconds = 0;
    registers[0] |= 0x80;
    CHECK(!pcf8563_decode(registers, &unix_seconds));
    /* Bits the chip leaves undefined are ignored; a month 13 is not a date. */
    pcf8563_encode(1796208136, registers);
    registers[1] |= 0x80;
    registers[2] |= 0xC0;
    registers[5] |= 0x80; /* the century bit */
    CHECK(pcf8563_decode(registers, &unix_seconds) && unix_seconds == 1796208136);
    registers[5] = 0x13;
    CHECK(!pcf8563_decode(registers, &unix_seconds));

    /* GNSS: the example sentence of the NMEA literature, with a date of our century. */
    gnss_fix_t fix;
    CHECK(nmea_parse_rmc(with_checksum("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,021226,003.1,W"), &fix));
    CHECK(fix.valid && fix.unix_seconds == time_formats_unix(2026, 12, 2, 12, 35, 19));
    CHECK(fix.latitude_e7 == 481173000 && fix.longitude_e7 == 115166667);
    /* Another constellation prefix, fractions of a second, south and west. */
    CHECK(nmea_parse_rmc(with_checksum("$GNRMC,000001.00,A,3351.000,S,07030.600,W,0.0,,010124,,,A"), &fix));
    CHECK(fix.valid && fix.unix_seconds == 1704067201);
    CHECK(fix.latitude_e7 == -338500000 && fix.longitude_e7 == -705100000);
    /* No fix yet: an RMC sentence, but nothing to believe. */
    CHECK(nmea_parse_rmc(with_checksum("$GNRMC,,V,,,,,,,,,,N"), &fix) && !fix.valid);
    /* A wrong checksum, another sentence, noise. */
    CHECK(!nmea_parse_rmc("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,021226,003.1,W*00", &fix));
    CHECK(!nmea_parse_rmc(with_checksum("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,"), &fix));
    CHECK(nmea_checksum_ok(with_checksum("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,")));
    CHECK(!nmea_checksum_ok("garbage") && !nmea_checksum_ok("$GPRMC,no star"));
    /* A date that is none, and a minute value of 60. */
    CHECK(nmea_parse_rmc(with_checksum("$GPRMC,123519,A,4807.038,N,01131.000,E,0,0,320126,,"), &fix) && !fix.valid);
    CHECK(nmea_parse_rmc(with_checksum("$GPRMC,123519,A,4860.000,N,01131.000,E,0,0,021226,,"), &fix) && !fix.valid);

    /* How well the receiver sees the sky: the GGA sentence. */
    gnss_quality_t quality;
    CHECK(nmea_parse_gga(with_checksum("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,"), &quality));
    CHECK(quality.has_fix && quality.satellites == 8 && quality.hdop_tenths == 9);
    CHECK(nmea_parse_gga(with_checksum("$GNGGA,000001.00,,,,,0,03,99.99,,,,,,"), &quality));
    CHECK(!quality.has_fix && quality.satellites == 3 && quality.hdop_tenths == 1000);
    CHECK(nmea_parse_gga(with_checksum("$GNGGA,,,,,,0,00,,,,,,,"), &quality) && quality.satellites == 0 && quality.hdop_tenths == 0);
    CHECK(!nmea_parse_gga(with_checksum("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,021226,003.1,W"), &quality));
    CHECK(!nmea_parse_gga("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*00", &quality));

    /* The precision in metres: five per unit of HDOP. */
    CHECK(gnss_accuracy_m(0) == 0 && gnss_accuracy_m(1) == 1 && gnss_accuracy_m(9) == 5 && gnss_accuracy_m(25) == 13);
    CHECK(gnss_accuracy_m(1000) == 500 && gnss_accuracy_m(60000) == 9999);

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
