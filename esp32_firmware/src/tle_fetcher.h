/**
 * @file tle_fetcher.h
 * @brief TLE data fetching from CelesTrak
 */

#pragma once

#include <Arduino.h>

// TLE data structure
struct TLEData {
  String satellite_id;
  String name;
  String line1;
  String line2;
  bool valid;
};

class TLEFetcher {
public:
  TLEFetcher();

  /**
   * @brief Fetch TLE for a specific satellite by NORAD ID
   * @param norad_id NORAD catalog number
   * @param tle Output TLE data
   * @return true if fetch successful
   */
  bool fetchByNoradId(uint32_t norad_id, TLEData *tle);

  /**
   * @brief Fetch TLE using a specific endpoint
   * @param endpoint API endpoint path
   * @param sat_id Satellite identifier for output
   * @param tle Output TLE data
   * @return true if fetch successful
   */
  bool fetchFromEndpoint(const char *endpoint, const char *sat_id,
                         TLEData *tle);

  /**
   * @brief Fetch all TLEs for a group (e.g., stations)
   * @param group_endpoint Group API endpoint
   * @param tles Output array of TLE data
   * @param max_count Maximum number of TLEs to fetch
   * @return Number of TLEs fetched
   */
  int fetchGroup(const char *group_endpoint, TLEData *tles, int max_count);

  /**
   * @brief Parse TLE from 3LE format string
   * @param response Raw API response
   * @param tle Output TLE data
   * @return true if parsing successful
   */
  bool parseTLE(const String &response, TLEData *tle);

  /**
   * @brief Get last error message
   * @return Error message string
   */
  String getLastError();

private:
  String _lastError;

  /**
   * @brief Make HTTPS request to CelesTrak
   * @param endpoint API endpoint
   * @param response Output response body
   * @return true if request successful
   */
  bool httpGet(const char *endpoint, String &response);
};
