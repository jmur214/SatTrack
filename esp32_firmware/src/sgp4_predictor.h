/**
 * @file sgp4_predictor.h
 * @brief SGP4 orbit propagation and pass prediction
 */

#pragma once

#include <Arduino.h>
#include <math.h>
#include <stdint.h>

// WGS84 Earth constants
#define WGS84_A 6378.137 // Earth semi-major axis in km
#define WGS84_F (1.0 / 298.257223563)
#define WGS84_E2 (WGS84_F * (2.0 - WGS84_F))
#define EARTH_RADIUS_KM 6371.0

// SGP4 constants
#define SGP4_MU 398600.4418   // Earth gravitational parameter km^3/s^2
#define SGP4_XKE 0.0743669161 // (60.0/sqrt(a3/ke2))
#define SGP4_XKMPER 6378.137  // Earth radius km
#define SGP4_AE 1.0
#define SGP4_J2 1.082616e-3
#define SGP4_J3 -2.53881e-6
#define SGP4_J4 -1.65597e-6
#define SGP4_CK2 (0.5 * SGP4_J2 * SGP4_AE * SGP4_AE)
#define SGP4_CK4 (-0.375 * SGP4_J4 * pow(SGP4_AE, 4))

#ifndef DEG_TO_RAD
#define DEG_TO_RAD (M_PI / 180.0)
#endif
#ifndef RAD_TO_DEG
#define RAD_TO_DEG (180.0 / M_PI)
#endif
#ifndef TWO_PI
#define TWO_PI (2.0 * M_PI)
#endif
#define MINS_PER_DAY 1440.0

// Maximum passes to predict
#define MAX_PREDICTED_PASSES 10

// Observer location
struct ObserverLocation {
  double latitude;  // degrees
  double longitude; // degrees
  double altitude;  // meters above sea level
};

// Satellite position in ECI
struct SatPosition {
  double x, y, z;    // km
  double vx, vy, vz; // km/s
};

// Satellite position relative to observer
struct SatLookAngles {
  double azimuth;   // degrees
  double elevation; // degrees
  double range;     // km
  double rangeRate; // km/s
};

// Predicted satellite pass
struct SatellitePass {
  uint32_t aosTime;   // Acquisition of signal (rise) - Unix timestamp
  uint32_t losTime;   // Loss of signal (set) - Unix timestamp
  uint32_t tcaTime;   // Time of closest approach - Unix timestamp
  float maxElevation; // Maximum elevation in degrees
  float aosAzimuth;   // Azimuth at rise in degrees
  float losAzimuth;   // Azimuth at set in degrees
  char satName[25];   // Satellite name
};

// TLE orbital elements
struct OrbitalElements {
  double epochJD;      // Epoch as Julian Date
  double inclination;  // radians
  double raan;         // Right ascension of ascending node (radians)
  double eccentricity; //
  double argPerigee;   // Argument of perigee (radians)
  double meanAnomaly;  // radians
  double meanMotion;   // revs per day
  double bstar;        // drag term
  int epochYear;
  double epochDay;
};

/**
 * @brief Parse TLE lines into orbital elements
 */
bool parseTLE(const char *line1, const char *line2, OrbitalElements &elements);

/**
 * @brief Simplified SGP4 propagator
 * @param elements Orbital elements from TLE
 * @param minutesSinceEpoch Time since TLE epoch in minutes
 * @param pos Output satellite position in ECI
 * @return true if successful
 */
bool sgp4Propagate(const OrbitalElements &elements, double minutesSinceEpoch,
                   SatPosition &pos);

/**
 * @brief Calculate satellite look angles from observer
 * @param pos Satellite ECI position
 * @param observer Observer location
 * @param unixTime Current Unix timestamp
 * @param angles Output look angles
 */
void calculateLookAngles(const SatPosition &pos,
                         const ObserverLocation &observer, uint32_t unixTime,
                         SatLookAngles &angles);

/**
 * @brief Predict upcoming passes for a satellite
 * @param elements Orbital elements
 * @param satName Satellite name
 * @param observer Observer location
 * @param startTime Start time for prediction (Unix timestamp)
 * @param predictionHours Hours ahead to predict
 * @param minElevation Minimum elevation for a valid pass (degrees)
 * @param passes Output array of passes
 * @param maxPasses Maximum passes to find
 * @return Number of passes found
 */
int predictPasses(const OrbitalElements &elements, const char *satName,
                  const ObserverLocation &observer, uint32_t startTime,
                  int predictionHours, float minElevation,
                  SatellitePass *passes, int maxPasses);

/**
 * @brief Convert Unix timestamp to Julian Date
 */
double unixToJulian(uint32_t unixTime);

/**
 * @brief Convert Julian Date to Unix timestamp
 */
uint32_t julianToUnix(double jd);

/**
 * @brief Calculate Greenwich Mean Sidereal Time
 */
double calculateGMST(double jd);
