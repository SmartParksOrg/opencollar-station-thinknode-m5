/*
 * The time and position formats the station reads: the registers of the PCF8563 clock chip
 * and the RMC sentence of a GNSS receiver. C library only, so the host tests build it.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Unix seconds of a date and time in UTC. Years 2000 to 2099. */
int64_t time_formats_unix(int year, int month, int day, int hour, int minute, int second);

/* The seven time registers of a PCF8563, from register 0x02: seconds to years, in BCD. */
#define PCF8563_TIME_BYTES 7

/**
 * The time in the clock chip's registers. Returns false when the chip says its clock was
 * without power (the VL bit), or when the registers hold no valid date.
 */
bool pcf8563_decode(const uint8_t registers[PCF8563_TIME_BYTES], int64_t *unix_seconds);

/** The registers for a time, with the VL bit cleared. */
void pcf8563_encode(int64_t unix_seconds, uint8_t registers[PCF8563_TIME_BYTES]);

typedef struct {
    bool valid;            /**< the receiver has a fix; time and position count */
    int64_t unix_seconds;
    int32_t latitude_e7;   /**< degrees times ten million, north positive */
    int32_t longitude_e7;  /**< east positive */
} gnss_fix_t;

/**
 * Read one NMEA sentence. Returns true for an RMC sentence with a correct checksum, from
 * any constellation ($GPRMC, $GNRMC, ...), and fills `fix`; `fix->valid` is false while the
 * receiver has no fix. Any other line gives false.
 */
bool nmea_parse_rmc(const char *sentence, gnss_fix_t *fix);

typedef struct {
    bool has_fix;          /**< the receiver's fix quality is not zero */
    uint8_t satellites;    /**< satellites used in the fix */
    uint16_t hdop_tenths;  /**< horizontal dilution of precision times ten; lower is better, 0 when not given */
} gnss_quality_t;

/**
 * Read one NMEA sentence. Returns true for a GGA sentence with a correct checksum, from any
 * constellation, and fills `quality`: how many satellites the receiver uses and how precise
 * its fix is. Any other line gives false.
 */
bool nmea_parse_gga(const char *sentence, gnss_quality_t *quality);

/**
 * How far the position may be off, in whole metres, from the receiver's HDOP: the HDOP times
 * the five metres a receiver of this kind is off under an open sky. A rule of thumb, not a
 * measurement. 0 when the HDOP is not known; never above 9999.
 */
uint16_t gnss_accuracy_m(uint16_t hdop_tenths);

/** True for any NMEA sentence with a correct checksum: the receiver talks at this speed. */
bool nmea_checksum_ok(const char *sentence);

#ifdef __cplusplus
}
#endif
