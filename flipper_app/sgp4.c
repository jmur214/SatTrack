/**
 * @file sgp4.c
 * @brief Simplified SGP4 propagator (port from ESP32 firmware).
 *
 * Identical math to esp32_firmware/src/sgp4_predictor.cpp, translated from
 * C++ to C. The range-rate calculation is implemented here (it was a stub
 * in the original).
 */

#include "sgp4.h"

#include <stdlib.h>
#include <string.h>

// The Flipper toolchain compiles with -fsingle-precision-constant +
// -Werror=double-promotion. SGP4 needs double-precision math; suppress the
// resulting promotion warnings file-wide.
#pragma GCC diagnostic ignored "-Wdouble-promotion"

// ---- Helpers ---------------------------------------------------------------

// Parse the TLE exponent-encoded floats like " 12345-6" -> 0.12345e-6.
static double parse_exp_notation(const char *str) {
  char buf[12];
  strncpy(buf, str, 11);
  buf[11] = '\0';

  int expPos = -1;
  for (int i = (int)strlen(buf) - 1; i > 0; i--) {
    if (buf[i] == '+' || buf[i] == '-') {
      expPos = i;
      break;
    }
  }
  if (expPos <= 0) {
    return 0.0;
  }

  char sign = buf[expPos];
  buf[expPos] = '\0';
  double mantissa = strtod(buf, NULL);
  // No decimal point in the TLE field means implied 0.xxxxx
  if (strchr(buf, '.') == NULL) {
    mantissa *= 1e-5;
  }
  int exponent = (int)strtol(&buf[expPos + 1], NULL, 10);
  if (sign == '-') {
    exponent = -exponent;
  }
  return mantissa * pow(10.0, exponent);
}

// ---- Time ------------------------------------------------------------------

double sgp4_unix_to_julian(uint32_t unixTime) {
  return ((double)unixTime / 86400.0) + 2440587.5;
}

uint32_t sgp4_julian_to_unix(double jd) {
  return (uint32_t)((jd - 2440587.5) * 86400.0);
}

double sgp4_gmst(double jd) {
  double tu = (jd - 2451545.0) / 36525.0;
  double gmst = 67310.54841 +
                tu * (876600.0 * 3600.0 + 8640184.812866 +
                      tu * (0.093104 - tu * 6.2e-6));
  gmst = fmod(gmst, 86400.0);
  if (gmst < 0) {
    gmst += 86400.0;
  }
  return gmst * SGP4_TWO_PI / 86400.0; // radians
}

// ---- TLE parsing -----------------------------------------------------------

bool sgp4_parse_tle(const char *line1, const char *line2, Sgp4Elements *out) {
  if (!line1 || !line2 || !out) {
    return false;
  }
  if (strlen(line1) < 69 || strlen(line2) < 69) {
    return false;
  }

  char tmp[20];

  // Line 1: epoch year + day
  strncpy(tmp, &line1[18], 2);
  tmp[2] = '\0';
  out->epochYear = (int)strtol(tmp, NULL, 10);
  if (out->epochYear < 57) {
    out->epochYear += 2000;
  } else {
    out->epochYear += 1900;
  }

  strncpy(tmp, &line1[20], 12);
  tmp[12] = '\0';
  out->epochDay = strtod(tmp, NULL);

  // Compute Julian Date at the epoch.
  int year = out->epochYear;
  int dayOfYear = (int)out->epochDay;
  double fracDay = out->epochDay - dayOfYear;

  int a = (14 - 1) / 12;
  int y = year + 4800 - a;
  int m = 1 + 12 * a - 3;
  double jd0 =
      1 + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045;
  jd0 -= 0.5; // Jan 0 at 00:00

  out->epochJD = jd0 + dayOfYear + fracDay;

  // BSTAR drag (cols 54-61 of line 1, 1-indexed).
  strncpy(tmp, &line1[53], 8);
  tmp[8] = '\0';
  out->bstar = parse_exp_notation(tmp);

  // Line 2
  strncpy(tmp, &line2[8], 8);
  tmp[8] = '\0';
  out->inclination = strtod(tmp, NULL) * SGP4_DEG_TO_RAD;

  strncpy(tmp, &line2[17], 8);
  tmp[8] = '\0';
  out->raan = strtod(tmp, NULL) * SGP4_DEG_TO_RAD;

  // Eccentricity is encoded with an implied decimal point: ".eeeeeee".
  strncpy(tmp, &line2[26], 7);
  tmp[7] = '\0';
  out->eccentricity = strtod(tmp, NULL) * 1e-7;

  strncpy(tmp, &line2[34], 8);
  tmp[8] = '\0';
  out->argPerigee = strtod(tmp, NULL) * SGP4_DEG_TO_RAD;

  strncpy(tmp, &line2[43], 8);
  tmp[8] = '\0';
  out->meanAnomaly = strtod(tmp, NULL) * SGP4_DEG_TO_RAD;

  strncpy(tmp, &line2[52], 11);
  tmp[11] = '\0';
  out->meanMotion = strtod(tmp, NULL); // revs / day

  return true;
}

// ---- Propagator ------------------------------------------------------------

bool sgp4_propagate(const Sgp4Elements *e, double minutesSinceEpoch,
                    Sgp4Position *out) {
  if (!e || !out) {
    return false;
  }

  double n0 = e->meanMotion * SGP4_TWO_PI / SGP4_MINS_PER_DAY; // rad/min
  double e0 = e->eccentricity;
  double i0 = e->inclination;
  double M0 = e->meanAnomaly;
  double w0 = e->argPerigee;
  double O0 = e->raan;

  double a1 = pow(SGP4_XKE / n0, 2.0 / 3.0);
  double cosi = cos(i0);
  double sini = sin(i0);
  double x3thm1 = 3.0 * cosi * cosi - 1.0;

  double d1 = 0.75 * SGP4_CK2 * x3thm1 / (a1 * a1);
  double a0 = a1 * (1.0 - d1 - d1 * d1 - (134.0 / 81.0) * d1 * d1 * d1);
  double d0 = 0.75 * SGP4_CK2 * x3thm1 / (a0 * a0);
  double nod = n0 / (1.0 + d0);
  double aod = a0 / (1.0 - d0);

  double t = minutesSinceEpoch;
  double xn = nod;
  double M = M0 + xn * t;

  // Secular RAAN + argument-of-perigee precession.
  double Os = O0 - 1.5 * SGP4_CK2 * cosi / (aod * aod) / xn * t;
  double ws =
      w0 + 0.75 * SGP4_CK2 * (5.0 * cosi * cosi - 1.0) / (aod * aod) / xn * t;

  // Kepler's equation: M = E - e sin E.
  double E = M;
  for (int iter = 0; iter < 10; iter++) {
    double dE = (M - E + e0 * sin(E)) / (1.0 - e0 * cos(E));
    E += dE;
    if (fabs(dE) < 1e-12) {
      break;
    }
  }

  double sinE = sin(E);
  double cosE = cos(E);
  double sinv = sqrt(1.0 - e0 * e0) * sinE / (1.0 - e0 * cosE);
  double cosv = (cosE - e0) / (1.0 - e0 * cosE);
  double v = atan2(sinv, cosv);

  double r = aod * (1.0 - e0 * cosE) * SGP4_XKMPER;

  double u = ws + v;
  double sinu = sin(u);
  double cosu = cos(u);
  double sinO = sin(Os);
  double cosO = cos(Os);

  out->x = r * (cosO * cosu - sinO * sinu * cosi);
  out->y = r * (sinO * cosu + cosO * sinu * cosi);
  out->z = r * sinu * sini;

  // Velocity from radial + tangential components in the orbital plane.
  double vr =
      sqrt(SGP4_MU / (aod * SGP4_XKMPER)) * e0 * sinv / sqrt(1.0 - e0 * e0);
  double vt = sqrt(SGP4_MU / (aod * SGP4_XKMPER)) * (1.0 + e0 * cosv) /
              sqrt(1.0 - e0 * e0);

  out->vx = vr * (cosO * cosu - sinO * sinu * cosi) -
            vt * (cosO * sinu + sinO * cosu * cosi);
  out->vy = vr * (sinO * cosu + cosO * sinu * cosi) -
            vt * (sinO * sinu - cosO * cosu * cosi);
  out->vz = vr * sinu * sini + vt * cosu * sini;

  return true;
}

// ---- Look angles -----------------------------------------------------------

void sgp4_look_angles(const Sgp4Position *pos, const Sgp4Observer *observer,
                      uint32_t unixTime, Sgp4LookAngles *out) {
  double lat = observer->latitude * SGP4_DEG_TO_RAD;
  double lon = observer->longitude * SGP4_DEG_TO_RAD;
  double alt = observer->altitude / 1000.0; // km

  double sinLat = sin(lat);
  double cosLat = cos(lat);
  double sinLon = sin(lon);
  double cosLon = cos(lon);
  double N = SGP4_WGS84_A / sqrt(1.0 - SGP4_WGS84_E2 * sinLat * sinLat);

  double obsX = (N + alt) * cosLat * cosLon;
  double obsY = (N + alt) * cosLat * sinLon;
  double obsZ = (N * (1.0 - SGP4_WGS84_E2) + alt) * sinLat;

  double jd = sgp4_unix_to_julian(unixTime);
  double gmst = sgp4_gmst(jd);
  double cg = cos(gmst), sg = sin(gmst);

  // Sat ECI -> ECEF (rotation about z by -gmst).
  double satX = pos->x * cg + pos->y * sg;
  double satY = -pos->x * sg + pos->y * cg;
  double satZ = pos->z;

  // Sat velocity ECI -> ECEF: rotate, then subtract omega x r.
  double rotVx = pos->vx * cg + pos->vy * sg;
  double rotVy = -pos->vx * sg + pos->vy * cg;
  double vEcefX = rotVx + SGP4_OMEGA_EARTH * satY;
  double vEcefY = rotVy - SGP4_OMEGA_EARTH * satX;
  double vEcefZ = pos->vz;

  // Range vector in ECEF (observer is stationary in ECEF).
  double rx = satX - obsX;
  double ry = satY - obsY;
  double rz = satZ - obsZ;
  double rangeMag = sqrt(rx * rx + ry * ry + rz * rz);
  out->range = rangeMag;

  // Topocentric (south, east, up).
  double south = sinLat * cosLon * rx + sinLat * sinLon * ry - cosLat * rz;
  double east = -sinLon * rx + cosLon * ry;
  double up = cosLat * cosLon * rx + cosLat * sinLon * ry + sinLat * rz;

  out->azimuth = atan2(east, -south) * SGP4_RAD_TO_DEG;
  if (out->azimuth < 0) {
    out->azimuth += 360.0;
  }
  out->elevation =
      atan2(up, sqrt(south * south + east * east)) * SGP4_RAD_TO_DEG;

  if (rangeMag > 1e-9) {
    out->rangeRate = (rx * vEcefX + ry * vEcefY + rz * vEcefZ) / rangeMag;
  } else {
    out->rangeRate = 0.0;
  }
}

// ---- Sun elevation ---------------------------------------------------------

double sgp4_sun_elevation_deg(uint32_t unixTime, double lat_deg,
                              double lon_deg) {
  // Days since J2000 (Jan 1.5 2000 TT, JD 2451545.0). UTC≈TT for this precision.
  double n = (double)unixTime / 86400.0 + 2440587.5 - 2451545.0;

  double L = fmod(280.460 + 0.9856474 * n, 360.0);
  if (L < 0) L += 360.0;
  double g_deg = fmod(357.528 + 0.9856003 * n, 360.0);
  if (g_deg < 0) g_deg += 360.0;
  double g_rad = g_deg * SGP4_DEG_TO_RAD;

  double lambda_deg = L + 1.915 * sin(g_rad) + 0.020 * sin(2.0 * g_rad);
  double lambda_rad = lambda_deg * SGP4_DEG_TO_RAD;
  double eps_rad = (23.439 - 0.0000004 * n) * SGP4_DEG_TO_RAD;

  double alpha_rad =
      atan2(cos(eps_rad) * sin(lambda_rad), cos(lambda_rad));
  double delta_rad = asin(sin(eps_rad) * sin(lambda_rad));

  double gmst_hours = fmod(18.697374558 + 24.06570982441908 * n, 24.0);
  if (gmst_hours < 0) gmst_hours += 24.0;
  double lst_hours = gmst_hours + lon_deg / 15.0;
  double alpha_hours = alpha_rad / SGP4_DEG_TO_RAD / 15.0;
  double ha_rad = (lst_hours - alpha_hours) * 15.0 * SGP4_DEG_TO_RAD;

  double lat_rad = lat_deg * SGP4_DEG_TO_RAD;
  double sin_alt = sin(lat_rad) * sin(delta_rad) +
                   cos(lat_rad) * cos(delta_rad) * cos(ha_rad);
  if (sin_alt > 1.0) sin_alt = 1.0;
  if (sin_alt < -1.0) sin_alt = -1.0;
  return asin(sin_alt) * SGP4_RAD_TO_DEG;
}

// ---- Convenience -----------------------------------------------------------

bool sgp4_compute_now(const Sgp4Elements *elements,
                      const Sgp4Observer *observer, uint32_t nowUnix,
                      Sgp4LookAngles *out) {
  if (!elements || !observer || !out) {
    return false;
  }
  double jd = sgp4_unix_to_julian(nowUnix);
  double minutes = (jd - elements->epochJD) * SGP4_MINS_PER_DAY;
  Sgp4Position pos;
  if (!sgp4_propagate(elements, minutes, &pos)) {
    return false;
  }
  sgp4_look_angles(&pos, observer, nowUnix, out);
  return true;
}
