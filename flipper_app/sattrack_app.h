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
#include <gui/view_dispatcher.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#define SATTRACK_VERSION "1.0.0"
#define SATTRACK_MAX_SATELLITES 5
#define SATTRACK_MAX_PASSES 20

// Storage paths
#define SATTRACK_DATA_DIR EXT_PATH("apps_data/sattrack")
#define SATTRACK_SETTINGS_FILE SATTRACK_DATA_DIR "/settings.txt"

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
} SatTrackView;

typedef enum {
  SatTrackSceneMainMenu,
  SatTrackScenePassesList,
  SatTrackScenePassDetail,
  SatTrackSceneLocation,
  SatTrackSceneLocationEdit,
  SatTrackSceneSync,
  SatTrackSceneSettings,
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

// Satellite TLE data
typedef struct {
  char name[25];
  char line1[70];
  char line2[70];
  uint32_t norad_id;
  uint32_t fetch_time;
  bool valid;
} SatelliteTLE;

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

  // Data
  Location location;
  SatelliteTLE satellites[SATTRACK_MAX_SATELLITES];
  uint8_t satellite_count;
  SatellitePass passes[SATTRACK_MAX_PASSES];
  uint8_t pass_count;
  SatTrackSettings settings;

  // UART
  FuriStreamBuffer *uart_rx_stream;
  FuriHalSerialHandle *serial_handle;
  FuriThread *uart_worker;
  bool uart_connected;

  // State
  uint32_t current_time;
  uint32_t last_sync_time;
  uint32_t sync_tick;       // Tick count when sync was performed
  uint32_t elapsed_seconds; // Seconds elapsed since sync
  uint8_t selected_pass;

  // Buffers
  char text_buffer[64];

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

void sattrack_scene_about_on_enter(void *context);
bool sattrack_scene_about_on_event(void *context, SceneManagerEvent event);
void sattrack_scene_about_on_exit(void *context);

// Utility functions
const char *sattrack_azimuth_to_direction(float azimuth);
void sattrack_format_countdown(uint32_t seconds, char *buffer, size_t size);
void sattrack_format_time(uint32_t timestamp, char *buffer, size_t size);
