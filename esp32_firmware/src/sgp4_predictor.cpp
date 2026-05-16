/**
 * @file sgp4_predictor.cpp
 * @brief SGP4 orbit propagation and pass prediction implementation
 *
 * Simplified SGP4 implementation for satellite pass prediction.
 * Based on the NORAD SGP4 model.
 */

#include "sgp4_predictor.h"
#include <stdlib.h>
#include <string.h>

// Parse exponential notation from TLE (like " 12345-6" meaning 0.12345e-6)
static double parseExpNotation(const char *str) {
  // Format: " NNNNN±N" or "-NNNNN±N"
  char buf[12];
  strncpy(buf, str, 11);
  buf[11] = '\0';

  // Find the exponent sign position (last + or - after first char)
  int expPos = -1;
  for (int i = strlen(buf) - 1; i > 0; i--) {
    if (buf[i] == '+' || buf[i] == '-') {
      expPos = i;
      break;
    }
  }

  if (expPos <= 0)
    return 0.0;

  // Parse mantissa
  buf[expPos] = '\0';
  double mantissa = atof(buf);

  // If no decimal point, assume implied 0.
  if (strchr(buf, '.') == NULL) {
    mantissa *= 1e-5; // Standard TLE format
  }

  // Parse exponent
  int exp = atoi(&buf[expPos + 1]);
  if (buf[expPos] == '-')
    exp = -exp;

  return mantissa * pow(10.0, exp);
}

bool parseTLE(const char *line1, const char *line2, OrbitalElements &elements) {
  if (strlen(line1) < 69 || strlen(line2) < 69) {
    return false;
  }

  // Line 1 parsing
  char tmp[20];

  // Epoch year (columns 19-20)
  strncpy(tmp, &line1[18], 2);
  tmp[2] = '\0';
  elements.epochYear = atoi(tmp);
  if (elements.epochYear < 57) {
    elements.epochYear += 2000;
  } else {
    elements.epochYear += 1900;
  }

  // Epoch day (columns 21-32)
  strncpy(tmp, &line1[20], 12);
  tmp[12] = '\0';
  elements.epochDay = atof(tmp);

  // Convert epoch to Julian Date
  int year = elements.epochYear;
  int dayOfYear = (int)elements.epochDay;
  double fracDay = elements.epochDay - dayOfYear;

  // Calculate Julian Date of Jan 0.0 of the year
  int a = (14 - 1) / 12;
  int y = year + 4800 - a;
  int m = 1 + 12 * a - 3;
  double jd0 =
      1 + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045;
  jd0 -= 0.5; // Go to Jan 0

  elements.epochJD = jd0 + dayOfYear + fracDay;

  // BSTAR drag (columns 54-61)
  strncpy(tmp, &line1[53], 8);
  tmp[8] = '\0';
  elements.bstar = parseExpNotation(tmp);

  // Line 2 parsing
  // Inclination (columns 9-16)
  strncpy(tmp, &line2[8], 8);
  tmp[8] = '\0';
  elements.inclination = atof(tmp) * DEG_TO_RAD;

  // RAAN (columns 18-25)
  strncpy(tmp, &line2[17], 8);
  tmp[8] = '\0';
  elements.raan = atof(tmp) * DEG_TO_RAD;

  // Eccentricity (columns 27-33, implied decimal)
  strncpy(tmp, &line2[26], 7);
  tmp[7] = '\0';
  elements.eccentricity = atof(tmp) * 1e-7;

  // Argument of perigee (columns 35-42)
  strncpy(tmp, &line2[34], 8);
  tmp[8] = '\0';
  elements.argPerigee = atof(tmp) * DEG_TO_RAD;

  // Mean anomaly (columns 44-51)
  strncpy(tmp, &line2[43], 8);
  tmp[8] = '\0';
  elements.meanAnomaly = atof(tmp) * DEG_TO_RAD;

  // Mean motion (columns 53-63)
  strncpy(tmp, &line2[52], 11);
  tmp[11] = '\0';
  elements.meanMotion = atof(tmp); // revs per day

  return true;
}

double unixToJulian(uint32_t unixTime) {
  return (unixTime / 86400.0) + 2440587.5;
}

uint32_t julianToUnix(double jd) {
  return (uint32_t)((jd - 2440587.5) * 86400.0);
}

double calculateGMST(double jd) {
  double tu = (jd - 2451545.0) / 36525.0;
  double gmst = 67310.54841 + tu * (876600.0 * 3600.0 + 8640184.812866 +
                                    tu * (0.093104 - tu * 6.2e-6));
  gmst = fmod(gmst, 86400.0);
  if (gmst < 0)
    gmst += 86400.0;
  return gmst * TWO_PI / 86400.0; // Convert to radians
}

bool sgp4Propagate(const OrbitalElements &elements, double minutesSinceEpoch,
                   SatPosition &pos) {
  // Simplified SGP4 implementation
  double n0 = elements.meanMotion * TWO_PI / MINS_PER_DAY; // rad/min
  double e0 = elements.eccentricity;
  double i0 = elements.inclination;
  double M0 = elements.meanAnomaly;
  double w0 = elements.argPerigee;
  double O0 = elements.raan;

  // Semi-major axis from mean motion
  double a1 = pow(SGP4_XKE / n0, 2.0 / 3.0);
  double cosi = cos(i0);
  double sini = sin(i0);
  double x3thm1 = 3.0 * cosi * cosi - 1.0;

  // Secular effects of drag and gravitation
  double d1 = 0.75 * SGP4_CK2 * x3thm1 / (a1 * a1);
  double a0 = a1 * (1.0 - d1 - d1 * d1 - (134.0 / 81.0) * d1 * d1 * d1);
  double d0 = 0.75 * SGP4_CK2 * x3thm1 / (a0 * a0);
  double nod = n0 / (1.0 + d0);
  double aod = a0 / (1.0 - d0);

  // Propagate mean motion
  double t = minutesSinceEpoch;
  double xn = nod;

  // Mean longitude (simplified)
  double M = M0 + xn * t;

  // Secular effects on RAAN and argument of perigee
  double Os = O0 - 1.5 * SGP4_CK2 * cosi / (aod * aod) / xn * t;
  double ws =
      w0 + 0.75 * SGP4_CK2 * (5.0 * cosi * cosi - 1.0) / (aod * aod) / xn * t;

  // Solve Kepler's equation
  double E = M;
  for (int iter = 0; iter < 10; iter++) {
    double dE = (M - E + e0 * sin(E)) / (1.0 - e0 * cos(E));
    E += dE;
    if (fabs(dE) < 1e-12)
      break;
  }

  // True anomaly
  double sinE = sin(E);
  double cosE = cos(E);
  double sinv = sqrt(1.0 - e0 * e0) * sinE / (1.0 - e0 * cosE);
  double cosv = (cosE - e0) / (1.0 - e0 * cosE);
  double v = atan2(sinv, cosv);

  // Radius
  double r = aod * (1.0 - e0 * cosE) * SGP4_XKMPER;

  // Position in orbital plane
  double u = ws + v;
  double sinu = sin(u);
  double cosu = cos(u);

  // Position in ECI
  double sinO = sin(Os);
  double cosO = cos(Os);

  pos.x = r * (cosO * cosu - sinO * sinu * cosi);
  pos.y = r * (sinO * cosu + cosO * sinu * cosi);
  pos.z = r * sinu * sini;

  // Velocity (simplified)
  double vr =
      sqrt(SGP4_MU / (aod * SGP4_XKMPER)) * e0 * sinv / sqrt(1.0 - e0 * e0);
  double vt = sqrt(SGP4_MU / (aod * SGP4_XKMPER)) * (1.0 + e0 * cosv) /
              sqrt(1.0 - e0 * e0);

  pos.vx = vr * (cosO * cosu - sinO * sinu * cosi) -
           vt * (cosO * sinu + sinO * cosu * cosi);
  pos.vy = vr * (sinO * cosu + cosO * sinu * cosi) -
           vt * (sinO * sinu - cosO * cosu * cosi);
  pos.vz = vr * sinu * sini + vt * cosu * sini;

  return true;
}

// Earth angular velocity (rad/s) — used for ECI->ECEF velocity transform.
#define OMEGA_EARTH 7.2921150e-5

void calculateLookAngles(const SatPosition &satPos,
                         const ObserverLocation &observer, uint32_t unixTime,
                         SatLookAngles &angles) {
  double lat = observer.latitude * DEG_TO_RAD;
  double lon = observer.longitude * DEG_TO_RAD;
  double alt = observer.altitude / 1000.0; // km

  double sinLat = sin(lat);
  double cosLat = cos(lat);
  double sinLon = sin(lon);
  double cosLon = cos(lon);
  double N = WGS84_A / sqrt(1.0 - WGS84_E2 * sinLat * sinLat);

  double obsX = (N + alt) * cosLat * cosLon;
  double obsY = (N + alt) * cosLat * sinLon;
  double obsZ = (N * (1.0 - WGS84_E2) + alt) * sinLat;

  double jd = unixToJulian(unixTime);
  double gmst = calculateGMST(jd);
  double cg = cos(gmst), sg = sin(gmst);

  // Sat position ECI -> ECEF.
  double satEcefX = satPos.x * cg + satPos.y * sg;
  double satEcefY = -satPos.x * sg + satPos.y * cg;
  double satEcefZ = satPos.z;

  // Sat velocity ECI -> ECEF: rotate, then subtract omega x r.
  double rotVx = satPos.vx * cg + satPos.vy * sg;
  double rotVy = -satPos.vx * sg + satPos.vy * cg;
  double vEcefX = rotVx + OMEGA_EARTH * satEcefY;
  double vEcefY = rotVy - OMEGA_EARTH * satEcefX;
  double vEcefZ = satPos.vz;

  // Range vector (observer is stationary in ECEF).
  double rx = satEcefX - obsX;
  double ry = satEcefY - obsY;
  double rz = satEcefZ - obsZ;
  double rangeMag = sqrt(rx * rx + ry * ry + rz * rz);
  angles.range = rangeMag;

  // Topocentric (south, east, up).
  double south = sinLat * cosLon * rx + sinLat * sinLon * ry - cosLat * rz;
  double east = -sinLon * rx + cosLon * ry;
  double up = cosLat * cosLon * rx + cosLat * sinLon * ry + sinLat * rz;

  angles.azimuth = atan2(east, -south) * RAD_TO_DEG;
  if (angles.azimuth < 0)
    angles.azimuth += 360.0;
  angles.elevation = atan2(up, sqrt(south * south + east * east)) * RAD_TO_DEG;

  // Range rate: project relative velocity onto the unit range vector.
  if (rangeMag > 1e-9) {
    angles.rangeRate =
        (rx * vEcefX + ry * vEcefY + rz * vEcefZ) / rangeMag;
  } else {
    angles.rangeRate = 0.0;
  }
}

int predictPasses(const OrbitalElements &elements, const char *satName,
                  const ObserverLocation &observer, uint32_t startTime,
                  int predictionHours, float minElevation,
                  SatellitePass *passes, int maxPasses) {

  int passCount = 0;
  bool inPass = false;
  SatellitePass currentPass;
  float currentMaxEl = 0;

  // Time step in minutes
  const double timeStep = 1.0; // 1 minute resolution
  const int totalMinutes = predictionHours * 60;

  // Calculate minutes since TLE epoch at start time
  double startJD = unixToJulian(startTime);
  double minutesSinceEpoch = (startJD - elements.epochJD) * MINS_PER_DAY;

  SatPosition pos;
  SatLookAngles angles;

  for (int i = 0; i < totalMinutes && passCount < maxPasses; i++) {
    double t = minutesSinceEpoch + i * timeStep;
    uint32_t currentTime = startTime + i * 60;

    if (!sgp4Propagate(elements, t, pos)) {
      continue;
    }

    calculateLookAngles(pos, observer, currentTime, angles);

    if (angles.elevation > minElevation) {
      if (!inPass) {
        // Pass starts
        inPass = true;
        strncpy(currentPass.satName, satName, 24);
        currentPass.satName[24] = '\0';
        currentPass.aosTime = currentTime;
        currentPass.aosAzimuth = angles.azimuth;
        currentMaxEl = angles.elevation;
        currentPass.tcaTime = currentTime;
      }

      // Track maximum elevation
      if (angles.elevation > currentMaxEl) {
        currentMaxEl = angles.elevation;
        currentPass.tcaTime = currentTime;
      }
    } else {
      if (inPass) {
        // Pass ends
        currentPass.losTime = currentTime;
        currentPass.losAzimuth = angles.azimuth;
        currentPass.maxElevation = currentMaxEl;

        passes[passCount++] = currentPass;
        inPass = false;
      }
    }
  }

  // Handle pass that extends beyond prediction window
  if (inPass && passCount < maxPasses) {
    currentPass.losTime = startTime + totalMinutes * 60;
    currentPass.losAzimuth = angles.azimuth;
    currentPass.maxElevation = currentMaxEl;
    passes[passCount++] = currentPass;
  }

  return passCount;
}
