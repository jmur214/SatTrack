/**
 * @file ntp_sync.h
 * @brief NTP time synchronization
 */

#pragma once

#include <Arduino.h>
#include <time.h>

class NTPSync {
public:
  NTPSync();

  /**
   * @brief Initialize NTP with configured servers
   */
  void begin();

  /**
   * @brief Sync time from NTP servers
   * @param timeout_ms Sync timeout in milliseconds
   * @return true if sync successful
   */
  bool sync(uint32_t timeout_ms = 10000);

  /**
   * @brief Get current Unix timestamp
   * @return Unix timestamp (seconds since 1970-01-01)
   */
  uint32_t getUnixTime();

  /**
   * @brief Get formatted time string
   * @param buffer Output buffer
   * @param buffer_size Buffer size
   * @param format strftime format string
   */
  void getFormattedTime(char *buffer, size_t buffer_size,
                        const char *format = "%Y-%m-%d %H:%M:%S");

  /**
   * @brief Check if time is synchronized
   * @return true if time has been synced
   */
  bool isSynced();

private:
  bool _synced;
  uint32_t _last_sync_time;
};
