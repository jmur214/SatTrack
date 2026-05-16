/**
 * @file sgp4.h
 * @brief Simplified SGP4 orbital propagation for the Flipper.
 *
 * Ported from esp32_firmware/src/sgp4_predictor.cpp so the Flipper can
 * propagate cached TLEs locally — used by the sky-chart, live-tracking,
 * and Doppler features. Identical math to the ESP32 implementation; the
 * range-rate calculation here is finished (the ESP32 version was a stub).
 */

#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ----------------------------------------------------------------------------
// Constants
// ----------------------------------------------------------------------------
#define SGP4_WGS84_A 6378.137              // Earth semi-major axis (km)
#define SGP4_WGS84_F (1.0 / 298.257223563) // Flattening
#define SGP4_WGS84_E2 (SGP4_WGS84_F * (2.0 - SGP4_WGS84_F))

#define SGP4_MU 398600.4418   // Earth gravitational parameter (km^3/s^2)
#define SGP4_XKE 0.0743669161 // sqrt(mu/a^3) for canonical SGP4 units
#define SGP4_XKMPER 6378.137  // Earth radius (km)
#define SGP4_AE 1.0
#define SGP4_J2 1.082616e-3
#define SGP4_CK2 (0.5 * SGP4_J2 * SGP4_AE * SGP4_AE)

#define SGP4_OMEGA_EARTH 7.2921150e-5 // Earth angular velocity (rad/s)
#define SGP4_LIGHT_SPEED_KMS 299792.458 // c (km/s) — for Doppler

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define SGP4_DEG_TO_RAD (M_PI / 180.0)
#define SGP4_RAD_TO_DEG (180.0 / M_PI)
#define SGP4_TWO_PI (2.0 * M_PI)
#define SGP4_MINS_PER_DAY 1440.0

// ----------------------------------------------------------------------------
// Types
// ----------------------------------------------------------------------------

// Parsed orbital elements from a TLE.
typedef struct {
  double epochJD;      // Epoch as Julian Date
  double inclination;  // radians
  double raan;         // Right ascension of ascending node (radians)
  double eccentricity;
  double argPerigee;   // Argument of perigee (radians)
  double meanAnomaly;  // radians
  double meanMotion;   // revs per day
  double bstar;        // drag term
  int epochYear;
  double epochDay;
} Sgp4Elements;

// ECI position + velocity, km and km/s.
typedef struct {
  double x, y, z;
  double vx, vy, vz;
} Sgp4Position;

// Topocentric look angles relative to an observer.
typedef struct {
  double azimuth;   // degrees (0=N, 90=E, ...)
  double elevation; // degrees
  double range;     // km
  double rangeRate; // km/s (negative = approaching)
} Sgp4LookAngles;

// Observer on Earth's surface.
typedef struct {
  double latitude;  // degrees
  double longitude; // degrees
  double altitude;  // meters above sea level
} Sgp4Observer;

// ----------------------------------------------------------------------------
// Functions
// ----------------------------------------------------------------------------

// Parse a TLE pair into orbital elements. Returns false on malformed input.
bool sgp4_parse_tle(const char *line1, const char *line2, Sgp4Elements *out);

// Propagate elements `minutesSinceEpoch` minutes from their epoch.
bool sgp4_propagate(const Sgp4Elements *elements, double minutesSinceEpoch,
                    Sgp4Position *out);

// Compute az/el/range/range-rate at `unixTime` for `pos` and `observer`.
void sgp4_look_angles(const Sgp4Position *pos, const Sgp4Observer *observer,
                      uint32_t unixTime, Sgp4LookAngles *out);

// High-level helper: propagate a sat to "now" and return look angles.
bool sgp4_compute_now(const Sgp4Elements *elements,
                      const Sgp4Observer *observer, uint32_t nowUnix,
                      Sgp4LookAngles *out);

// Time conversions.
double sgp4_unix_to_julian(uint32_t unixTime);
uint32_t sgp4_julian_to_unix(double jd);
double sgp4_gmst(double jd); // returns radians

// Sun elevation (degrees) at the given Unix time and observer location.
// Accurate to ~1 degree — plenty for "is it currently nighttime" decisions.
double sgp4_sun_elevation_deg(uint32_t unixTime, double lat_deg,
                              double lon_deg);

#ifdef __cplusplus
}
#endif
