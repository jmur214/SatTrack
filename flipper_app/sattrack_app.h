/**
 * @file sattrack_app.h
 * @brief SatTrack application main header
 */

#pragma once

#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_rtc.h>
#include <gui/gui.h>
#include <gui/modules/dialog_ex.h>
#include <gui/modules/loading.h>
#include <gui/modules/popup.h>
#include <gui/modules/submenu.h>
#include <gui/modules/text_input.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/widget.h>
#include <gui/scene_manager.h>
#include <gui/view.h>
#include <gui/view_dispatcher.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#include "sat_catalog.h"
#include "sgp4.h"

#define SATTRACK_VERSION "1.0.0"
#define SATTRACK_MAX_SATELLITES 16
#define SATTRACK_MAX_PASSES 20
#define SATTRACK_CATALOG_MAX 32  // upper bound on persisted enabled[] size
#define SATTRACK_MAX_CUSTOM 8    // user-added NORAD IDs not in the catalog

// Storage paths
#define SATTRACK_DATA_DIR EXT_PATH("apps_data/sattrack")
#define SATTRACK_SETTINGS_FILE SATTRACK_DATA_DIR "/settings.dat"

// UART configuration for ESP32 communication
#define SATTRACK_UART_BAUD 115200

typedef enum {
  SatTrackViewSubmenu,
  SatTrackViewPopup,
  SatTrackViewLoading,
  SatTrackViewTextInput,
  SatTrackViewVariableList,
  SatTrackViewDialog,
  SatTrackViewWidget,
  SatTrackViewSkyChart,
  SatTrackViewLiveTrack,
} SatTrackView;

#define SATTRACK_SKYCHART_SAMPLES 16

typedef struct {
  float azimuth;
  float elevation;
} SkyChartSample;

typedef enum {
  SatTrackSceneMainMenu,
  SatTrackScenePassesList,
  SatTrackScenePassDetail,
  SatTrackSceneLocation,
  SatTrackSceneLocationEdit,
  SatTrackSceneSync,
  SatTrackSceneSettings,
  SatTrackSceneSettingsWifiSSID,
  SatTrackSceneSettingsWifiPass,
  SatTrackSceneSettingsWifiScan,
  SatTrackSceneSettingsWifiScanResults,
  SatTrackSceneSatellites,
  SatTrackSceneSatellitesAddCustom,
  SatTrackSceneLiveTrackPick,
  SatTrackSceneLiveTrack,
  SatTrackSceneRadioPick,
  SatTrackSceneAbout,
  SatTrackSceneCount,
} SatTrackScene;

// Location data
typedef struct {
  float latitude;
  float longitude;
  float altitude;
  char name[32];
  bool valid;
} Location;

// Satellite TLE data (legacy — kept for compat with existing array; the new
// cache below is what Phase A+ uses).
typedef struct {
  char name[25];
  char line1[70];
  char line2[70];
  uint32_t norad_id;
  uint32_t fetch_time;
  bool valid;
} SatelliteTLE;

// Cached TLE persisted to SD; raw lines so we can re-parse with sgp4_parse_tle
// after a load and propagate locally on the Flipper.
typedef struct {
  char name[25];        // Short id matching what comes in PASS lines (e.g. "ISS")
  uint32_t norad_id;
  char line1[70];
  char line2[70];
  uint32_t fetch_time;  // Unix epoch when this TLE was fetched
  bool valid;
} CachedTLE;

// Pass prediction
typedef struct {
  char sat_name[25];
  uint32_t aos_time;   // Acquisition of signal (rise)
  uint32_t los_time;   // Loss of signal (set)
  float max_elevation; // Maximum elevation in degrees
  float aos_azimuth;   // Azimuth at rise
  float los_azimuth;   // Azimuth at set
  bool valid;
  bool notified; // Notification sent
} SatellitePass;

// App settings
typedef struct {
  float min_elevation;    // Minimum elevation to show pass
  uint32_t lead_time_min; // Alert this many minutes before pass
  bool notifications_enabled;
  bool sound_enabled;
  bool vibro_enabled;
  char wifi_ssid[32];
  char wifi_pass[64];
} SatTrackSettings;

// Main app structure
typedef struct {
  // GUI components
  Gui *gui;
  ViewDispatcher *view_dispatcher;
  SceneManager *scene_manager;
  NotificationApp *notifications;

  // Views
  Submenu *submenu;
  Popup *popup;
  Loading *loading;
  TextInput *text_input;
  VariableItemList *variable_item_list;
  DialogEx *dialog;
  Widget *widget;
  View *skychart_view;   // Custom-drawn polar sky chart for the pass detail
  View *live_track_view; // Live "where is it now" tracking view

  // Data
  Location location;
  SatelliteTLE satellites[SATTRACK_MAX_SATELLITES];
  uint8_t satellite_count;
  SatellitePass passes[SATTRACK_MAX_PASSES];
  uint8_t pass_count;
  SatTrackSettings settings;

  // Persisted TLE cache + corresponding parsed orbital elements (runtime
  // only — re-parsed from line1/line2 after a load). Index alignment between
  // tle_cache[] and tle_elements[] / tle_elements_valid[] is invariant.
  CachedTLE tle_cache[SATTRACK_MAX_SATELLITES];
  uint8_t tle_cache_count;
  Sgp4Elements tle_elements[SATTRACK_MAX_SATELLITES];
  bool tle_elements_valid[SATTRACK_MAX_SATELLITES];

  // Sky-chart per-pass state. Sampled once on scene entry; live dot updated
  // on each tick while the pass is happening.
  SkyChartSample skychart_arc[SATTRACK_SKYCHART_SAMPLES];
  uint8_t skychart_arc_count;
  float skychart_live_az;
  float skychart_live_el;
  bool skychart_live_valid;

  // Satellite picker state: per-catalog-entry enable flags + extra
  // user-added NORAD IDs that aren't in the curated catalog.
  bool catalog_enabled[SATTRACK_CATALOG_MAX];
  uint32_t custom_norads[SATTRACK_MAX_CUSTOM];
  uint8_t custom_count;

  // Live tracking scene state.
  FuriTimer *live_track_timer;
  uint8_t live_track_tle_index; // Index into tle_cache[] / tle_elements[]
  Sgp4LookAngles live_track_angles;
  bool live_track_have_data;
  bool live_track_show_doppler; // OK toggles tracking <-> Doppler
  // Sub-GHz "listen" mode driven by long-press OK from the live-track view.
  bool live_track_listening;     // CC1101 currently held + tuned
  int live_track_rssi;           // dBm, sampled each timer tick
  uint32_t live_track_listen_hz; // current tuned frequency

  // UART
  FuriStreamBuffer *uart_rx_stream;
  FuriHalSerialHandle *serial_handle;
  FuriThread *uart_worker;
  bool uart_connected;

  // State
  uint32_t current_time;
  uint32_t last_sync_time;  // Unix epoch at last sync (0 = never)
  uint32_t sync_tick;       // furi_get_tick() at moment of sync
  uint32_t elapsed_seconds; // Seconds elapsed since sync
  bool last_sync_real;      // true if ESP32 responded with TIME/PASS data
  uint8_t selected_pass;
  // If 0xFF, the user opened pass detail via a normal upcoming-pass tap.
  // Otherwise this is a tle_cache index — the user tapped a currently-
  // overhead satellite and the detail view should render in live mode.
  uint8_t selected_overhead_idx;

  // Buffers
  char text_buffer[64];

  // Wi-Fi Scan Results
  char scan_ssids[15][33];
  int8_t scan_rssis[15];
  uint8_t scan_count;
  // Scanning State
  volatile bool scanning;
  FuriThread *scan_thread;

} SatTrackApp;

// Scene handlers
void sattrack_scene_main_menu_on_enter(void *context);
bool sattrack_scene_main_menu_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_main_menu_on_exit(void *context);

void sattrack_scene_passes_list_on_enter(void *context);
bool sattrack_scene_passes_list_on_event(void *context,
                                         SceneManagerEvent event);
void sattrack_scene_passes_list_on_exit(void *context);

void sattrack_scene_pass_detail_on_enter(void *context);
bool sattrack_scene_pass_detail_on_event(void *context,
                                         SceneManagerEvent event);
void sattrack_scene_pass_detail_on_exit(void *context);

void sattrack_scene_location_on_enter(void *context);
bool sattrack_scene_location_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_location_on_exit(void *context);

void sattrack_scene_location_edit_on_enter(void *context);
bool sattrack_scene_location_edit_on_event(void *context,
                                           SceneManagerEvent event);
void sattrack_scene_location_edit_on_exit(void *context);

void sattrack_scene_sync_on_enter(void *context);
bool sattrack_scene_sync_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_sync_on_exit(void *context);

void sattrack_scene_settings_on_enter(void *context);
bool sattrack_scene_settings_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_settings_on_exit(void *context);

void sattrack_scene_settings_wifi_ssid_on_enter(void *context);
bool sattrack_scene_settings_wifi_ssid_on_event(void *context,
                                                SceneManagerEvent event);
void sattrack_scene_settings_wifi_ssid_on_exit(void *context);

void sattrack_scene_settings_wifi_pass_on_enter(void *context);
bool sattrack_scene_settings_wifi_pass_on_event(void *context,
                                                SceneManagerEvent event);
void sattrack_scene_settings_wifi_pass_on_exit(void *context);

void sattrack_scene_settings_wifi_scan_on_enter(void *context);
bool sattrack_scene_settings_wifi_scan_on_event(void *context,
                                                SceneManagerEvent event);
void sattrack_scene_settings_wifi_scan_on_exit(void *context);

void sattrack_scene_settings_wifi_scan_results_on_enter(void *context);
bool sattrack_scene_settings_wifi_scan_results_on_event(
    void *context, SceneManagerEvent event);
void sattrack_scene_settings_wifi_scan_results_on_exit(void *context);

void sattrack_scene_about_on_enter(void *context);
bool sattrack_scene_about_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_about_on_exit(void *context);

void sattrack_scene_satellites_on_enter(void *context);
bool sattrack_scene_satellites_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_satellites_on_exit(void *context);

void sattrack_scene_satellites_add_custom_on_enter(void *context);
bool sattrack_scene_satellites_add_custom_on_event(void *context,
                                                   SceneManagerEvent event);
void sattrack_scene_satellites_add_custom_on_exit(void *context);

void sattrack_scene_live_track_pick_on_enter(void *context);
bool sattrack_scene_live_track_pick_on_event(void *context,
                                             SceneManagerEvent event);
void sattrack_scene_live_track_pick_on_exit(void *context);

void sattrack_scene_live_track_on_enter(void *context);
bool sattrack_scene_live_track_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_live_track_on_exit(void *context);

void sattrack_scene_radio_pick_on_enter(void *context);
bool sattrack_scene_radio_pick_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_radio_pick_on_exit(void *context);

// Utility functions
const char *sattrack_azimuth_to_direction(float azimuth);
void sattrack_format_countdown(uint32_t seconds, char *buffer, size_t size);
void sattrack_format_time(uint32_t timestamp, char *buffer, size_t size);
