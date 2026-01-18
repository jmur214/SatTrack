/**
 * @file tle_fetcher.cpp
 * @brief TLE data fetching implementation
 */

#include "tle_fetcher.h"
#include "config.h"
#include "debug.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

TLEFetcher::TLEFetcher() {}

bool TLEFetcher::httpGet(const char *endpoint, String &response) {
  WiFiClientSecure client;
  client.setInsecure(); // Skip certificate verification for simplicity

  HTTPClient http;

  String url = String("https://") + TLE_API_HOST + endpoint;
  Serial.printf("Fetching: %s\n", url.c_str());

  if (!http.begin(client, url)) {
    _lastError = "Failed to begin HTTP connection";
    return false;
  }

  http.setTimeout(HTTP_TIMEOUT_MS);
  http.addHeader("User-Agent", "SatTrack-FlipperZero/1.0");

  int httpCode = http.GET();

  if (httpCode != HTTP_CODE_OK) {
    _lastError = String("HTTP error: ") + String(httpCode);
    http.end();
    return false;
  }

  response = http.getString();
  http.end();

  if (response.length() == 0) {
    _lastError = "Empty response";
    return false;
  }

  return true;
}

bool TLEFetcher::parseTLE(const String &response, TLEData *tle) {
  if (!tle)
    return false;

  tle->valid = false;

  int line_start = 0;
  int line_end = response.indexOf('\n', line_start);

  if (line_end < 0) {
    _lastError = "Invalid TLE format: missing lines";
    return false;
  }

  // Line 0: Name
  tle->name = response.substring(line_start, line_end);
  tle->name.trim();

  // Line 1
  line_start = line_end + 1;
  line_end = response.indexOf('\n', line_start);
  if (line_end < 0)
    line_end = response.length();

  tle->line1 = response.substring(line_start, line_end);
  tle->line1.trim();

  if (tle->line1.length() < 69 || tle->line1.charAt(0) != '1') {
    _lastError = "Invalid TLE line 1";
    return false;
  }

  // Line 2
  line_start = line_end + 1;
  line_end = response.indexOf('\n', line_start);
  if (line_end < 0)
    line_end = response.length();

  tle->line2 = response.substring(line_start, line_end);
  tle->line2.trim();

  if (tle->line2.length() < 69 || tle->line2.charAt(0) != '2') {
    _lastError = "Invalid TLE line 2";
    return false;
  }

  tle->valid = true;
  return true;
}

bool TLEFetcher::fetchByNoradId(uint32_t norad_id, TLEData *tle) {
  char endpoint[64];
  snprintf(endpoint, sizeof(endpoint),
           "/NORAD/elements/gp.php?CATNR=%lu&FORMAT=TLE",
           (unsigned long)norad_id);

  String response;
  if (!httpGet(endpoint, response)) {
    return false;
  }

  if (!parseTLE(response, tle)) {
    return false;
  }

  tle->satellite_id = String(norad_id);
  return true;
}

bool TLEFetcher::fetchFromEndpoint(const char *endpoint, const char *sat_id,
                                   TLEData *tle) {
  String response;
  if (!httpGet(endpoint, response)) {
    return false;
  }

  if (!parseTLE(response, tle)) {
    return false;
  }

  tle->satellite_id = sat_id;
  return true;
}

int TLEFetcher::fetchGroup(const char *group_endpoint, TLEData *tles,
                           int max_count) {
  String response;
  if (!httpGet(group_endpoint, response)) {
    return 0;
  }

  int count = 0;
  int pos = 0;

  while (pos < (int)response.length() && count < max_count) {
    int name_end = response.indexOf('\n', pos);
    if (name_end < 0)
      break;

    int line1_end = response.indexOf('\n', name_end + 1);
    if (line1_end < 0)
      break;

    int line2_end = response.indexOf('\n', line1_end + 1);
    if (line2_end < 0)
      line2_end = response.length();

    String tle_block = response.substring(pos, line2_end);

    if (parseTLE(tle_block, &tles[count])) {
      tles[count].satellite_id = tles[count].name;
      tles[count].satellite_id.replace(" ", "_");
      count++;
    }

    pos = line2_end + 1;

    while (pos < (int)response.length() &&
           (response.charAt(pos) == '\n' || response.charAt(pos) == '\r')) {
      pos++;
    }
  }

  return count;
}

String TLEFetcher::getLastError() { return _lastError; }
