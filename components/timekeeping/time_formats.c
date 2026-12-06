/*
 * The time and position formats the station reads, see time_formats.h. C library only.
 */

#include "time_formats.h"

#include <stdlib.h>
#include <string.h>

/* Days from 1970-01-01 to a date of the Gregorian calendar. */
static int64_t days_from_civil(int year, int month, int day)
{
    year -= month <= 2;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const int64_t year_of_era = year - era * 400;
    const int64_t day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

static void civil_from_days(int64_t days, int *year, int *month, int *day)
{
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const int64_t day_of_era = days - era * 146097;
    const int64_t year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    const int64_t day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const int64_t month_index = (5 * day_of_year + 2) / 153;
    *day = (int)(day_of_year - (153 * month_index + 2) / 5 + 1);
    *month = (int)(month_index < 10 ? month_index + 3 : month_index - 9);
    *year = (int)(year_of_era + era * 400 + (*month <= 2));
}

static bool date_time_valid(int year, int month, int day, int hour, int minute, int second)
{
    static const int DAYS[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return year >= 2000 && year <= 2099 && month >= 1 && month <= 12 && day >= 1 && day <= DAYS[month - 1] &&
           (month != 2 || day <= 28 || year % 4 == 0) && hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59 &&
           second >= 0 && second <= 59;
}

int64_t time_formats_unix(int year, int month, int day, int hour, int minute, int second)
{
    return days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
}

/* ---- PCF8563 ---- */

static int from_bcd(uint8_t value)
{
    return (value >> 4) * 10 + (value & 0x0F);
}

static uint8_t to_bcd(int value)
{
    return (uint8_t)((value / 10) << 4 | value % 10);
}

bool pcf8563_decode(const uint8_t registers[PCF8563_TIME_BYTES], int64_t *unix_seconds)
{
    if (registers[0] & 0x80) {
        return false; /* VL: the clock stopped at some time, its date means nothing */
    }
    const int second = from_bcd(registers[0] & 0x7F);
    const int minute = from_bcd(registers[1] & 0x7F);
    const int hour = from_bcd(registers[2] & 0x3F);
    const int day = from_bcd(registers[3] & 0x3F);
    const int month = from_bcd(registers[5] & 0x1F);
    const int year = 2000 + from_bcd(registers[6]);
    if (!date_time_valid(year, month, day, hour, minute, second)) {
        return false;
    }
    *unix_seconds = time_formats_unix(year, month, day, hour, minute, second);
    return true;
}

void pcf8563_encode(int64_t unix_seconds, uint8_t registers[PCF8563_TIME_BYTES])
{
    const int64_t days = unix_seconds / 86400;
    const int seconds_of_day = (int)(unix_seconds % 86400);
    int year, month, day;
    civil_from_days(days, &year, &month, &day);
    registers[0] = to_bcd(seconds_of_day % 60); /* VL cleared: the clock is good from now */
    registers[1] = to_bcd(seconds_of_day / 60 % 60);
    registers[2] = to_bcd(seconds_of_day / 3600);
    registers[3] = to_bcd(day);
    registers[4] = (uint8_t)((days + 4) % 7); /* 1970-01-01 was a Thursday; 0 is Sunday */
    registers[5] = to_bcd(month);
    registers[6] = to_bcd(year % 100);
}

/* ---- NMEA ---- */

bool nmea_checksum_ok(const char *sentence)
{
    if (sentence[0] != '$') {
        return false;
    }
    uint8_t sum = 0;
    const char *c = sentence + 1;
    while (*c != '\0' && *c != '*') {
        sum ^= (uint8_t)*c++;
    }
    if (*c != '*' || strlen(c) < 3) {
        return false;
    }
    char digits[3] = {c[1], c[2], '\0'};
    char *end = NULL;
    return strtoul(digits, &end, 16) == sum && *end == '\0';
}

/* "ddmm.mmmm" or "dddmm.mmmm" to degrees times ten million. */
static bool parse_coordinate(const char *field, int degree_digits, char hemisphere, int32_t *e7)
{
    if (strlen(field) < (size_t)degree_digits + 2) {
        return false;
    }
    int64_t degrees = 0;
    for (int i = 0; i < degree_digits; i++) {
        if (field[i] < '0' || field[i] > '9') {
            return false;
        }
        degrees = degrees * 10 + (field[i] - '0');
    }
    const double minutes = strtod(field + degree_digits, NULL);
    if (minutes < 0 || minutes >= 60) {
        return false;
    }
    int64_t value = degrees * 10000000 + (int64_t)(minutes / 60.0 * 10000000.0 + 0.5);
    if (hemisphere == 'S' || hemisphere == 'W') {
        value = -value;
    } else if (hemisphere != 'N' && hemisphere != 'E') {
        return false;
    }
    *e7 = (int32_t)value;
    return true;
}

static int two_digits(const char *text)
{
    if (text[0] < '0' || text[0] > '9' || text[1] < '0' || text[1] > '9') {
        return -1;
    }
    return (text[0] - '0') * 10 + (text[1] - '0');
}

bool nmea_parse_rmc(const char *sentence, gnss_fix_t *fix)
{
    /* $ttRMC,hhmmss.ss,A,ddmm.mmmm,N,dddmm.mmmm,E,speed,course,ddmmyy,... */
    if (!nmea_checksum_ok(sentence) || strlen(sentence) < 7 || strncmp(sentence + 3, "RMC,", 4) != 0) {
        return false;
    }
    char copy[100];
    strncpy(copy, sentence + 7, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    copy[strcspn(copy, "*")] = '\0';
    const char *fields[12] = {0};
    size_t count = 0;
    char *cursor = copy;
    while (count < 12) {
        fields[count++] = cursor;
        char *comma = strchr(cursor, ',');
        if (comma == NULL) {
            break;
        }
        *comma = '\0';
        cursor = comma + 1;
    }
    *fix = (gnss_fix_t){.valid = false};
    if (count < 9 || fields[1][0] != 'A') {
        return true; /* an RMC sentence, but the receiver has no fix */
    }
    const int hour = two_digits(fields[0]), minute = strlen(fields[0]) >= 4 ? two_digits(fields[0] + 2) : -1,
              second = strlen(fields[0]) >= 6 ? two_digits(fields[0] + 4) : -1;
    const int day = strlen(fields[8]) == 6 ? two_digits(fields[8]) : -1, month = day >= 0 ? two_digits(fields[8] + 2) : -1,
              year = day >= 0 ? two_digits(fields[8] + 4) : -1;
    if (hour < 0 || minute < 0 || second < 0 || day < 0 || month < 0 || year < 0 ||
        !date_time_valid(2000 + year, month, day, hour, minute, second) ||
        !parse_coordinate(fields[2], 2, fields[3][0], &fix->latitude_e7) ||
        !parse_coordinate(fields[4], 3, fields[5][0], &fix->longitude_e7)) {
        return true;
    }
    fix->unix_seconds = time_formats_unix(2000 + year, month, day, hour, minute, second);
    fix->valid = true;
    return true;
}

bool nmea_parse_gga(const char *sentence, gnss_quality_t *quality)
{
    /* $ttGGA,hhmmss.ss,ddmm.mmmm,N,dddmm.mmmm,E,quality,satellites,hdop,altitude,M,... */
    if (!nmea_checksum_ok(sentence) || strlen(sentence) < 7 || strncmp(sentence + 3, "GGA,", 4) != 0) {
        return false;
    }
    char copy[100];
    strncpy(copy, sentence + 7, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';
    copy[strcspn(copy, "*")] = '\0';
    const char *fields[9] = {0};
    size_t count = 0;
    char *cursor = copy;
    while (count < 9) {
        fields[count++] = cursor;
        char *comma = strchr(cursor, ',');
        if (comma == NULL) {
            break;
        }
        *comma = '\0';
        cursor = comma + 1;
    }
    *quality = (gnss_quality_t){0};
    if (count < 8) {
        return true; /* a GGA sentence, with nothing in it yet */
    }
    const long satellites = strtol(fields[6], NULL, 10);
    const double hdop = strtod(fields[7], NULL);
    quality->has_fix = fields[5][0] >= '1' && fields[5][0] <= '9';
    quality->satellites = satellites < 0 ? 0 : satellites > 255 ? 255 : (uint8_t)satellites;
    quality->hdop_tenths = hdop <= 0 ? 0 : hdop > 6000 ? 60000 : (uint16_t)(hdop * 10.0 + 0.5);
    return true;
}

#define METRES_PER_HDOP 5

uint16_t gnss_accuracy_m(uint16_t hdop_tenths)
{
    if (hdop_tenths == 0) {
        return 0;
    }
    const uint32_t metres = ((uint32_t)hdop_tenths * METRES_PER_HDOP + 5) / 10;
    return metres < 1 ? 1 : metres > 9999 ? 9999 : (uint16_t)metres;
}
