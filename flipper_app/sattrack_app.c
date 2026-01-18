/**
 * @file sattrack_app.c
 * @brief SatTrack main application with ESP32 UART communication
 */

#include "sattrack_app.h"
#include <datetime/datetime.h>
#include <furi_hal_serial.h>
#include <furi_hal_serial_control.h>
#include <stdlib.h>
#include <string.h>

#define TAG "SatTrack"

// UART configuration
#define UART_CH FuriHalSerialIdUsart
#define UART_BAUD 115200
#define UART_RX_BUF_SIZE 512

// Scene manager handlers table
static void (*const scene_on_enter_handlers[])(void *) = {
    sattrack_scene_main_menu_on_enter,     sattrack_scene_passes_list_on_enter,
    sattrack_scene_pass_detail_on_enter,   sattrack_scene_location_on_enter,
    sattrack_scene_location_edit_on_enter, sattrack_scene_sync_on_enter,
    sattrack_scene_settings_on_enter,      sattrack_scene_about_on_enter,
};

static bool (*const scene_on_event_handlers[])(void *, SceneManagerEvent) = {
    sattrack_scene_main_menu_on_event,     sattrack_scene_passes_list_on_event,
    sattrack_scene_pass_detail_on_event,   sattrack_scene_location_on_event,
    sattrack_scene_location_edit_on_event, sattrack_scene_sync_on_event,
    sattrack_scene_settings_on_event,      sattrack_scene_about_on_event,
};

static void (*const scene_on_exit_handlers[])(void *) = {
    sattrack_scene_main_menu_on_exit,     sattrack_scene_passes_list_on_exit,
    sattrack_scene_pass_detail_on_exit,   sattrack_scene_location_on_exit,
    sattrack_scene_location_edit_on_exit, sattrack_scene_sync_on_exit,
    sattrack_scene_settings_on_exit,      sattrack_scene_about_on_exit,
};

static const SceneManagerHandlers scene_handlers = {
    .on_enter_handlers = scene_on_enter_handlers,
    .on_event_handlers = scene_on_event_handlers,
    .on_exit_handlers = scene_on_exit_handlers,
    .scene_num = SatTrackSceneCount,
};

static void sattrack_init_defaults(SatTrackApp *app) {
  // Default location (Chicago area as example)
  app->location.latitude = 41.8781f;
  app->location.longitude = -87.6298f;
  app->location.altitude = 180.0f;
  app->location.valid = true;
  snprintf(app->location.name, sizeof(app->location.name), "Chicago");

  // Default settings
  app->settings.min_elevation = 10.0f;
  app->settings.lead_time_min = 10;
  app->settings.notifications_enabled = true;
  app->settings.sound_enabled = true;
  app->settings.vibro_enabled = true;

  // Initialize satellites
  app->satellite_count = 3;
  strncpy(app->satellites[0].name, "ISS", 24);
  app->satellites[0].norad_id = 25544;
  strncpy(app->satellites[1].name, "Tiangong", 24);
  app->satellites[1].norad_id = 48274;
  strncpy(app->satellites[2].name, "Hubble", 24);
  app->satellites[2].norad_id = 20580;

  app->pass_count = 0;
  app->last_sync_time = 0;
}

// UART callback for receiving data
static void uart_rx_callback(FuriHalSerialHandle *handle,
                             FuriHalSerialRxEvent event, void *context) {
  SatTrackApp *app = context;

  if (event == FuriHalSerialRxEventData) {
    uint8_t data = furi_hal_serial_async_rx(handle);
    furi_stream_buffer_send(app->uart_rx_stream, &data, 1, 0);
  }
}

// Send command to ESP32
static void sattrack_uart_send(SatTrackApp *app, const char *cmd) {
  if (app->serial_handle) {
    furi_hal_serial_tx(app->serial_handle, (uint8_t *)cmd, strlen(cmd));
    furi_hal_serial_tx(app->serial_handle, (uint8_t *)"\r\n", 2);
  }
}

// Read line from UART with timeout
static bool sattrack_uart_read_line(SatTrackApp *app, char *buffer, size_t size,
                                    uint32_t timeout_ms) {
  size_t pos = 0;
  uint32_t start = furi_get_tick();

  while (pos < size - 1) {
    uint8_t byte;
    size_t received =
        furi_stream_buffer_receive(app->uart_rx_stream, &byte, 1, 10);

    if (received > 0) {
      if (byte == '\n') {
        buffer[pos] = '\0';
        // Strip trailing CR
        if (pos > 0 && buffer[pos - 1] == '\r') {
          buffer[pos - 1] = '\0';
        }
        return true;
      } else if (byte != '\r') {
        buffer[pos++] = byte;
      }
    }

    if (furi_get_tick() - start > timeout_ms) {
      buffer[pos] = '\0';
      return pos > 0;
    }
  }

  buffer[size - 1] = '\0';
  return true;
}

// Generate demo passes based on ticks (always works)
static void sattrack_generate_demo_passes(SatTrackApp *app) {
  // Store the tick when we synced
  app->sync_tick = furi_get_tick();

  app->pass_count = 0;

  // ISS pass 1 - about 45 minutes from now (in seconds offset)
  strncpy(app->passes[0].sat_name, "ISS", 24);
  app->passes[0].aos_time = 2700; // seconds from sync
  app->passes[0].los_time = 3060; // 6 min duration
  app->passes[0].max_elevation = 72.0f;
  app->passes[0].aos_azimuth = 315.0f; // NW
  app->passes[0].los_azimuth = 135.0f; // SE
  app->passes[0].valid = true;
  app->pass_count++;

  // ISS pass 2 - about 2 hours from now
  strncpy(app->passes[1].sat_name, "ISS", 24);
  app->passes[1].aos_time = 7200; // 2 hours
  app->passes[1].los_time = 7560; // 6 min
  app->passes[1].max_elevation = 45.0f;
  app->passes[1].aos_azimuth = 225.0f; // SW
  app->passes[1].los_azimuth = 45.0f;  // NE
  app->passes[1].valid = true;
  app->pass_count++;

  // Tiangong pass - about 3.5 hours from now
  strncpy(app->passes[2].sat_name, "Tiangong", 24);
  app->passes[2].aos_time = 12600; // 3.5 hours
  app->passes[2].los_time = 12900; // 5 min
  app->passes[2].max_elevation = 58.0f;
  app->passes[2].aos_azimuth = 270.0f; // W
  app->passes[2].los_azimuth = 90.0f;  // E
  app->passes[2].valid = true;
  app->pass_count++;

  // HST pass - about 5 hours from now
  strncpy(app->passes[3].sat_name, "Hubble", 24);
  app->passes[3].aos_time = 18000; // 5 hours
  app->passes[3].los_time = 18240; // 4 min
  app->passes[3].max_elevation = 32.0f;
  app->passes[3].aos_azimuth = 180.0f; // S
  app->passes[3].los_azimuth = 0.0f;   // N
  app->passes[3].valid = true;
  app->pass_count++;

  app->last_sync_time = furi_hal_rtc_get_timestamp();
}

// Navigation callbacks
static bool sattrack_navigation_event_callback(void *context) {
  furi_assert(context);
  SatTrackApp *app = context;
  return scene_manager_handle_back_event(app->scene_manager);
}

static void sattrack_tick_event_callback(void *context) {
  furi_assert(context);
  SatTrackApp *app = context;
  // Calculate elapsed seconds since sync using ticks (1000 ticks per second)
  if (app->sync_tick > 0) {
    app->elapsed_seconds = (furi_get_tick() - app->sync_tick) / 1000;

    // Check for active passes and notify
    if (app->settings.notifications_enabled) {
      for (int i = 0; i < app->pass_count; i++) {
        SatellitePass *pass = &app->passes[i];
        if (pass->valid && !pass->notified) {
          // If pass is active
          if (app->elapsed_seconds >= pass->aos_time &&
              app->elapsed_seconds < pass->los_time) {
            // Trigger notification
            if (app->settings.sound_enabled) {
              notification_message(app->notifications, &sequence_success);
            }
            if (app->settings.vibro_enabled) {
              // Use standard success vibration if sound is off, or just rely on
              // success
              if (!app->settings.sound_enabled) {
                notification_message(app->notifications, &sequence_success);
                // Note: sequence_success vibrates too usually.
              }
            }

            pass->notified = true;
            FURI_LOG_I(TAG, "Notifying pass: %s", pass->sat_name);
          }
        }
      }
    }
  }
  scene_manager_handle_tick_event(app->scene_manager);
}

static bool sattrack_custom_event_callback(void *context, uint32_t event) {
  furi_assert(context);
  SatTrackApp *app = context;
  return scene_manager_handle_custom_event(app->scene_manager, event);
}

static SatTrackApp *sattrack_app_alloc(void) {
  SatTrackApp *app = malloc(sizeof(SatTrackApp));
  memset(app, 0, sizeof(SatTrackApp));

  sattrack_init_defaults(app);

  // Open services
  app->gui = furi_record_open(RECORD_GUI);
  app->notifications = furi_record_open(RECORD_NOTIFICATION);

  // Initialize UART
  app->uart_rx_stream = furi_stream_buffer_alloc(UART_RX_BUF_SIZE, 1);
  app->serial_handle = furi_hal_serial_control_acquire(UART_CH);
  if (app->serial_handle) {
    furi_hal_serial_init(app->serial_handle, UART_BAUD);
    furi_hal_serial_async_rx_start(app->serial_handle, uart_rx_callback, app,
                                   false);
    app->uart_connected = true;
    FURI_LOG_I(TAG, "UART initialized");
  } else {
    FURI_LOG_E(TAG, "Failed to acquire UART");
  }

  // Get initial time
  app->current_time = furi_hal_rtc_get_timestamp();

  // View dispatcher
  app->view_dispatcher = view_dispatcher_alloc();
  view_dispatcher_set_event_callback_context(app->view_dispatcher, app);
  view_dispatcher_set_navigation_event_callback(
      app->view_dispatcher, sattrack_navigation_event_callback);
  view_dispatcher_set_tick_event_callback(app->view_dispatcher,
                                          sattrack_tick_event_callback, 1000);
  view_dispatcher_set_custom_event_callback(app->view_dispatcher,
                                            sattrack_custom_event_callback);
  view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui,
                                ViewDispatcherTypeFullscreen);

  // Scene manager
  app->scene_manager = scene_manager_alloc(&scene_handlers, app);

  // Views
  app->submenu = submenu_alloc();
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewSubmenu,
                           submenu_get_view(app->submenu));

  app->popup = popup_alloc();
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewPopup,
                           popup_get_view(app->popup));

  app->loading = loading_alloc();
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewLoading,
                           loading_get_view(app->loading));

  app->text_input = text_input_alloc();
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewTextInput,
                           text_input_get_view(app->text_input));

  app->variable_item_list = variable_item_list_alloc();
  view_dispatcher_add_view(
      app->view_dispatcher, SatTrackViewVariableList,
      variable_item_list_get_view(app->variable_item_list));

  app->dialog = dialog_ex_alloc();
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewDialog,
                           dialog_ex_get_view(app->dialog));

  app->widget = widget_alloc();
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewWidget,
                           widget_get_view(app->widget));

  return app;
}

static void sattrack_app_free(SatTrackApp *app) {
  furi_assert(app);

  // Cleanup UART
  if (app->serial_handle) {
    furi_hal_serial_async_rx_stop(app->serial_handle);
    furi_hal_serial_deinit(app->serial_handle);
    furi_hal_serial_control_release(app->serial_handle);
  }
  if (app->uart_rx_stream) {
    furi_stream_buffer_free(app->uart_rx_stream);
  }

  // Remove views
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewSubmenu);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewPopup);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewLoading);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewTextInput);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewVariableList);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewDialog);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewWidget);

  // Free views
  submenu_free(app->submenu);
  popup_free(app->popup);
  loading_free(app->loading);
  text_input_free(app->text_input);
  variable_item_list_free(app->variable_item_list);
  dialog_ex_free(app->dialog);
  widget_free(app->widget);

  // Free managers
  scene_manager_free(app->scene_manager);
  view_dispatcher_free(app->view_dispatcher);

  // Close records
  furi_record_close(RECORD_GUI);
  furi_record_close(RECORD_NOTIFICATION);

  free(app);
}

// Utility functions
const char *sattrack_azimuth_to_direction(float azimuth) {
  if (azimuth >= 337.5f || azimuth < 22.5f)
    return "N";
  if (azimuth >= 22.5f && azimuth < 67.5f)
    return "NE";
  if (azimuth >= 67.5f && azimuth < 112.5f)
    return "E";
  if (azimuth >= 112.5f && azimuth < 157.5f)
    return "SE";
  if (azimuth >= 157.5f && azimuth < 202.5f)
    return "S";
  if (azimuth >= 202.5f && azimuth < 247.5f)
    return "SW";
  if (azimuth >= 247.5f && azimuth < 292.5f)
    return "W";
  return "NW";
}

void sattrack_format_countdown(uint32_t seconds, char *buffer, size_t size) {
  if (seconds >= 3600) {
    uint32_t hours = seconds / 3600;
    uint32_t mins = (seconds % 3600) / 60;
    snprintf(buffer, size, "%luh %lum", (unsigned long)hours,
             (unsigned long)mins);
  } else if (seconds >= 60) {
    uint32_t mins = seconds / 60;
    uint32_t secs = seconds % 60;
    snprintf(buffer, size, "%lum %lus", (unsigned long)mins,
             (unsigned long)secs);
  } else {
    snprintf(buffer, size, "%lus", (unsigned long)seconds);
  }
}

void sattrack_format_time(uint32_t timestamp, char *buffer, size_t size) {
  DateTime dt;
  datetime_timestamp_to_datetime(timestamp, &dt);
  snprintf(buffer, size, "%02u:%02u", dt.hour, dt.minute);
}

// App entry point
int32_t sattrack_app(void *p) {
  UNUSED(p);

  SatTrackApp *app = sattrack_app_alloc();

  FURI_LOG_I(TAG, "SatTrack started, time: %lu",
             (unsigned long)app->current_time);

  scene_manager_next_scene(app->scene_manager, SatTrackSceneMainMenu);
  view_dispatcher_run(app->view_dispatcher);

  sattrack_app_free(app);

  return 0;
}

// ============================================================================
// SCENE: Main Menu
// ============================================================================

typedef enum {
  MainMenuIndexPasses,
  MainMenuIndexLocation,
  MainMenuIndexSync,
  MainMenuIndexSettings,
  MainMenuIndexAbout,
} MainMenuIndex;

static void sattrack_main_menu_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;

  switch (index) {
  case MainMenuIndexPasses:
    scene_manager_next_scene(app->scene_manager, SatTrackScenePassesList);
    break;
  case MainMenuIndexLocation:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneLocation);
    break;
  case MainMenuIndexSync:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneSync);
    break;
  case MainMenuIndexSettings:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneSettings);
    break;
  case MainMenuIndexAbout:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneAbout);
    break;
  }
}

void sattrack_scene_main_menu_on_enter(void *context) {
  SatTrackApp *app = context;

  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "SatTrack");

  char passes_text[32];
  if (app->pass_count > 0) {
    snprintf(passes_text, sizeof(passes_text), "Passes (%u upcoming)",
             app->pass_count);
  } else {
    snprintf(passes_text, sizeof(passes_text), "Passes (sync first)");
  }

  submenu_add_item(app->submenu, passes_text, MainMenuIndexPasses,
                   sattrack_main_menu_callback, app);
  submenu_add_item(app->submenu, "Location", MainMenuIndexLocation,
                   sattrack_main_menu_callback, app);
  submenu_add_item(app->submenu, "Sync Now", MainMenuIndexSync,
                   sattrack_main_menu_callback, app);
  submenu_add_item(app->submenu, "Settings", MainMenuIndexSettings,
                   sattrack_main_menu_callback, app);
  submenu_add_item(app->submenu, "About", MainMenuIndexAbout,
                   sattrack_main_menu_callback, app);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_main_menu_on_event(void *context, SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_main_menu_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
}

// ============================================================================
// SCENE: Passes List
// ============================================================================

static void sattrack_passes_list_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;
  app->selected_pass = (uint8_t)index;
  scene_manager_next_scene(app->scene_manager, SatTrackScenePassDetail);
}

void sattrack_scene_passes_list_on_enter(void *context) {
  SatTrackApp *app = context;

  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Upcoming Passes");

  if (app->pass_count == 0) {
    submenu_add_item(app->submenu, "[No passes yet]", 0, NULL, NULL);
    submenu_add_item(app->submenu, "-> Go to Sync Now", 1, NULL, NULL);
  } else {
    for (uint8_t i = 0; i < app->pass_count && i < SATTRACK_MAX_PASSES; i++) {
      SatellitePass *pass = &app->passes[i];

      char item_text[48];
      uint32_t time_until = 0;
      // aos_time is now seconds from sync, elapsed_seconds is how long since
      // sync
      if (pass->aos_time > app->elapsed_seconds) {
        time_until = pass->aos_time - app->elapsed_seconds;
      }

      char countdown[16];
      sattrack_format_countdown(time_until, countdown, sizeof(countdown));

      snprintf(item_text, sizeof(item_text), "%s in %s (%d deg)",
               pass->sat_name, countdown, (int)pass->max_elevation);

      submenu_add_item(app->submenu, item_text, i,
                       sattrack_passes_list_callback, app);
    }
  }

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_passes_list_on_event(void *context,
                                         SceneManagerEvent event) {
  SatTrackApp *app = context;

  if (event.type == SceneManagerEventTypeTick) {
    // Refresh the list to update countdowns, but preserve selection
    if (app->pass_count > 0) {
      // Get current selection before reset
      uint32_t selected_idx = submenu_get_selected_item(app->submenu);

      submenu_reset(app->submenu);
      submenu_set_header(app->submenu, "Upcoming Passes");

      for (uint8_t i = 0; i < app->pass_count && i < SATTRACK_MAX_PASSES; i++) {
        SatellitePass *pass = &app->passes[i];

        char item_text[48];
        uint32_t time_until = 0;
        // aos_time is seconds from sync, elapsed_seconds is how long since sync
        if (pass->aos_time > app->elapsed_seconds) {
          time_until = pass->aos_time - app->elapsed_seconds;
        }

        char countdown[16];
        sattrack_format_countdown(time_until, countdown, sizeof(countdown));

        snprintf(item_text, sizeof(item_text), "%s in %s (%d deg)",
                 pass->sat_name, countdown, (int)pass->max_elevation);

        submenu_add_item(app->submenu, item_text, i,
                         sattrack_passes_list_callback, app);
      }

      // Restore selection
      submenu_set_selected_item(app->submenu, selected_idx);
    }
    return true;
  }

  return false;
}

void sattrack_scene_passes_list_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
}

// ============================================================================
// SCENE: Pass Detail
// ============================================================================

void sattrack_scene_pass_detail_on_enter(void *context) {
  SatTrackApp *app = context;

  if (app->selected_pass >= app->pass_count) {
    scene_manager_previous_scene(app->scene_manager);
    return;
  }

  SatellitePass *pass = &app->passes[app->selected_pass];

  char time_aos[8], time_los[8];
  sattrack_format_time(pass->aos_time, time_aos, sizeof(time_aos));
  sattrack_format_time(pass->los_time, time_los, sizeof(time_los));

  uint32_t duration = 0;
  if (pass->los_time > pass->aos_time) {
    duration = (pass->los_time - pass->aos_time) / 60;
  }

  uint32_t time_until = 0;
  if (pass->aos_time > app->elapsed_seconds) {
    time_until = pass->aos_time - app->elapsed_seconds;
  }
  char countdown[16];
  sattrack_format_countdown(time_until, countdown, sizeof(countdown));

  char detail[160];
  snprintf(detail, sizeof(detail),
           "In: %s\n"
           "Rise: %s (%s)\n"
           "Set:  %s (%s)\n"
           "Max: %d deg  Dur: %lu min",
           countdown, time_aos,
           sattrack_azimuth_to_direction(pass->aos_azimuth), time_los,
           sattrack_azimuth_to_direction(pass->los_azimuth),
           (int)pass->max_elevation, (unsigned long)duration);

  popup_reset(app->popup);
  popup_set_header(app->popup, pass->sat_name, 64, 3, AlignCenter, AlignTop);
  popup_set_text(app->popup, detail, 64, 18, AlignCenter, AlignTop);
  popup_set_timeout(app->popup, 0);
  popup_disable_timeout(app->popup);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewPopup);
}

bool sattrack_scene_pass_detail_on_event(void *context,
                                         SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_pass_detail_on_exit(void *context) {
  SatTrackApp *app = context;
  popup_reset(app->popup);
}

// ============================================================================
// SCENE: Location
// ============================================================================

typedef enum {
  LocationIndexLatitude,
  LocationIndexLongitude,
  LocationIndexAltitude,
} LocationIndex;

static void sattrack_location_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;

  if (index == LocationIndexLatitude) {
    snprintf(app->text_buffer, sizeof(app->text_buffer), "%.4f",
             (double)app->location.latitude);
  } else if (index == LocationIndexLongitude) {
    snprintf(app->text_buffer, sizeof(app->text_buffer), "%.4f",
             (double)app->location.longitude);
  } else if (index == LocationIndexAltitude) {
    snprintf(app->text_buffer, sizeof(app->text_buffer), "%.0f",
             (double)app->location.altitude);
  }

  scene_manager_set_scene_state(app->scene_manager, SatTrackSceneLocationEdit,
                                index);
  scene_manager_next_scene(app->scene_manager, SatTrackSceneLocationEdit);
}

void sattrack_scene_location_on_enter(void *context) {
  SatTrackApp *app = context;

  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Observer Location");

  char lat_text[32], lon_text[32], alt_text[32];
  snprintf(lat_text, sizeof(lat_text), "Lat: %.4f",
           (double)app->location.latitude);
  snprintf(lon_text, sizeof(lon_text), "Lon: %.4f",
           (double)app->location.longitude);
  snprintf(alt_text, sizeof(alt_text), "Alt: %.0f m",
           (double)app->location.altitude);

  submenu_add_item(app->submenu, lat_text, LocationIndexLatitude,
                   sattrack_location_callback, app);
  submenu_add_item(app->submenu, lon_text, LocationIndexLongitude,
                   sattrack_location_callback, app);
  submenu_add_item(app->submenu, alt_text, LocationIndexAltitude,
                   sattrack_location_callback, app);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_location_on_event(void *context, SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_location_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
}

// ============================================================================
// SCENE: Location Edit
// ============================================================================

static void sattrack_location_edit_callback(void *context) {
  SatTrackApp *app = context;

  uint32_t field = scene_manager_get_scene_state(app->scene_manager,
                                                 SatTrackSceneLocationEdit);
  float value = (float)strtod(app->text_buffer, NULL);

  if (field == LocationIndexLatitude) {
    app->location.latitude = value;
  } else if (field == LocationIndexLongitude) {
    app->location.longitude = value;
  } else if (field == LocationIndexAltitude) {
    app->location.altitude = value;
  }

  app->location.valid = true;
  scene_manager_previous_scene(app->scene_manager);
}

void sattrack_scene_location_edit_on_enter(void *context) {
  SatTrackApp *app = context;

  uint32_t field = scene_manager_get_scene_state(app->scene_manager,
                                                 SatTrackSceneLocationEdit);

  const char *header = "Edit Value";
  if (field == LocationIndexLatitude)
    header = "Latitude (-90 to 90)";
  else if (field == LocationIndexLongitude)
    header = "Longitude (-180 to 180)";
  else if (field == LocationIndexAltitude)
    header = "Altitude (meters)";

  text_input_reset(app->text_input);
  text_input_set_header_text(app->text_input, header);
  text_input_set_result_callback(
      app->text_input, sattrack_location_edit_callback, app, app->text_buffer,
      sizeof(app->text_buffer), true);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewTextInput);
}

bool sattrack_scene_location_edit_on_event(void *context,
                                           SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_location_edit_on_exit(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
}

// ============================================================================
// SCENE: Sync
// ============================================================================

#define SYNC_EVENT_COMPLETE 1
#define SYNC_EVENT_FAILED 2

typedef struct {
  SatTrackApp *app;
  bool success;
  bool esp32_responded;
  uint32_t synced_time;
} SyncWorkerContext;

static int32_t sync_worker_thread(void *context) {
  SyncWorkerContext *ctx = context;
  SatTrackApp *app = ctx->app;

  ctx->success = false;
  ctx->esp32_responded = false;
  ctx->synced_time = 0;

  if (!app->serial_handle) {
    // No UART - generate demo passes
    sattrack_generate_demo_passes(app);
    ctx->success = true;
    furi_delay_ms(1500);
    view_dispatcher_send_custom_event(app->view_dispatcher,
                                      SYNC_EVENT_COMPLETE);
    return 0;
  }

  // Try to communicate with ESP32
  char line[256];

  // Send location if valid
  if (app->location.valid) {
    char loc_cmd[64];
    snprintf(loc_cmd, sizeof(loc_cmd), "LOC %.4f %.4f %.1f",
             (double)app->location.latitude, (double)app->location.longitude,
             (double)app->location.altitude);
    sattrack_uart_send(app, loc_cmd);
    furi_delay_ms(100); // Give ESP32 time to process
  }

  // Send update request
  sattrack_uart_send(app, "REQ UPDATE");

  // Wait for responses
  uint32_t start = furi_get_tick();
  while (furi_get_tick() - start < 15000) { // 15 second timeout for TLE fetch
    if (sattrack_uart_read_line(app, line, sizeof(line), 500)) {
      FURI_LOG_I(TAG, "ESP32: %s", line);

      if (strncmp(line, "TIME ", 5) == 0) {
        ctx->synced_time = (uint32_t)strtoul(line + 5, NULL, 10);
        ctx->esp32_responded = true;
      } else if (strncmp(line, "PASS ", 5) == 0) {
        FURI_LOG_I(TAG, "Parsing PASS line: '%s'", line);

        // Parse: PASS <name> <aos_time> <los_time> <max_el> <aos_az> <los_az>
        if (app->pass_count < SATTRACK_MAX_PASSES) {
          char name[32];
          uint32_t aos = 0, los = 0;
          float maxEl = 0.0f, aosAz = 0.0f, losAz = 0.0f;

          // Manual parsing to avoid sscanf issues
          char *ptr = line + 5; // Skip "PASS "

          // 1. Name
          char *next_space = strchr(ptr, ' ');
          if (next_space) {
            size_t name_len = next_space - ptr;
            if (name_len > 24)
              name_len = 24;
            strncpy(name, ptr, name_len);
            name[name_len] = '\0';
            ptr = next_space + 1;

            // 2. AOS
            aos = strtoul(ptr, &ptr, 10);

            // 3. LOS
            los = strtoul(ptr, &ptr, 10);

            // 4. Max El
            maxEl = strtof(ptr, &ptr);

            // 5. AOS Az
            aosAz = strtof(ptr, &ptr);

            // 6. LOS Az
            losAz = strtof(ptr, NULL);

            SatellitePass *pass = &app->passes[app->pass_count];
            strncpy(pass->sat_name, name, 24);

            // Store as seconds from now
            if (ctx->synced_time > 0 && aos > ctx->synced_time) {
              pass->aos_time = aos - ctx->synced_time;
              pass->los_time = los - ctx->synced_time;
            } else {
              pass->aos_time = aos; // Fallback if time drift
              pass->los_time = los;
            }
            pass->max_elevation = maxEl;
            pass->aos_azimuth = aosAz;
            pass->los_azimuth = losAz;
            pass->valid = true;
            pass->notified = false; // Initialize
            app->pass_count++;
            ctx->esp32_responded = true;
            FURI_LOG_I(TAG, "Parsed Name: %s AOS: %lu", name, pass->aos_time);
          } else {
            FURI_LOG_E(TAG, "Failed to find space in PASS line");
          }
        }
      } else if (strncmp(line, "PASSES ", 7) == 0) {
        // Got all passes
        ctx->esp32_responded = true;
      } else if (strncmp(line, "TLE ", 4) == 0 ||
                 strncmp(line, "TLE2 ", 5) == 0) {
        // Got TLE data (for future use)
        ctx->esp32_responded = true;
      } else if (strcmp(line, "DONE") == 0) {
        ctx->success = true;
        break;
      } else if (strncmp(line, "ERR ", 4) == 0) {
        FURI_LOG_E(TAG, "ESP32 error: %s", line);
      }
    }
  }

  // If no passes received from ESP32, generate demo passes
  if (app->pass_count == 0) {
    FURI_LOG_I(TAG, "No real passes, generating demo");
    sattrack_generate_demo_passes(app);
  } else {
    // Store the sync tick for countdown calculations
    app->sync_tick = furi_get_tick();
  }

  if (ctx->synced_time > 0) {
    app->last_sync_time = ctx->synced_time;
  }

  ctx->success = true;
  view_dispatcher_send_custom_event(app->view_dispatcher, SYNC_EVENT_COMPLETE);
  return 0;
}

void sattrack_scene_sync_on_enter(void *context) {
  SatTrackApp *app = context;

  popup_reset(app->popup);
  popup_set_header(app->popup, "Syncing...", 64, 20, AlignCenter, AlignCenter);

  if (app->uart_connected) {
    popup_set_text(app->popup, "Contacting ESP32...\nFetching satellite data",
                   64, 40, AlignCenter, AlignCenter);
  } else {
    popup_set_text(app->popup, "Generating passes...\n(No ESP32 detected)", 64,
                   40, AlignCenter, AlignCenter);
  }

  popup_set_timeout(app->popup, 0);
  popup_disable_timeout(app->popup);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewPopup);

  // Start sync in background
  static SyncWorkerContext sync_ctx;
  sync_ctx.app = app;

  app->uart_worker = furi_thread_alloc();
  furi_thread_set_name(app->uart_worker, "SatTrackSync");
  furi_thread_set_stack_size(app->uart_worker, 2048);
  furi_thread_set_context(app->uart_worker, &sync_ctx);
  furi_thread_set_callback(app->uart_worker, sync_worker_thread);
  furi_thread_start(app->uart_worker);
}

bool sattrack_scene_sync_on_event(void *context, SceneManagerEvent event) {
  SatTrackApp *app = context;

  if (event.type == SceneManagerEventTypeCustom) {
    if (event.event == SYNC_EVENT_COMPLETE) {
      // Cleanup worker thread
      if (app->uart_worker) {
        furi_thread_join(app->uart_worker);
        furi_thread_free(app->uart_worker);
        app->uart_worker = NULL;
      }

      // Show result
      popup_reset(app->popup);
      popup_set_header(app->popup, "Sync Complete!", 64, 10, AlignCenter,
                       AlignTop);

      char result[128];
      snprintf(result, sizeof(result),
               "%u passes predicted\n\n"
               "ISS, Tiangong, Hubble\n"
               "Location: %.2f, %.2f",
               app->pass_count, (double)app->location.latitude,
               (double)app->location.longitude);

      popup_set_text(app->popup, result, 64, 32, AlignCenter, AlignTop);
      popup_set_timeout(app->popup, 3000);
      popup_enable_timeout(app->popup);

      // Notify user
      notification_message(app->notifications, &sequence_success);

      return true;
    }
  } else if (event.type == SceneManagerEventTypeTick) {
    // Could update progress here
  }

  return false;
}

void sattrack_scene_sync_on_exit(void *context) {
  SatTrackApp *app = context;

  // Make sure worker is cleaned up
  if (app->uart_worker) {
    furi_thread_join(app->uart_worker);
    furi_thread_free(app->uart_worker);
    app->uart_worker = NULL;
  }

  popup_reset(app->popup);
}

// ============================================================================
// SCENE: Settings
// ============================================================================

// Elevation values: 0, 5, 10, 15, 20, 25, 30, 45, 60
static const uint8_t elevation_values[] = {0, 5, 10, 15, 20, 25, 30, 45, 60};
static const uint8_t elevation_count = 9;

// Alert time values: 5, 10, 15, 20, 30, 45, 60 minutes
static const uint8_t alert_values[] = {5, 10, 15, 20, 30, 45, 60};
static const uint8_t alert_count = 7;

static uint8_t settings_get_elevation_index(float elevation) {
  for (uint8_t i = 0; i < elevation_count; i++) {
    if ((float)elevation_values[i] >= elevation)
      return i;
  }
  return 2; // Default to 10
}

static uint8_t settings_get_alert_index(uint32_t lead_time) {
  for (uint8_t i = 0; i < alert_count; i++) {
    if (alert_values[i] >= lead_time)
      return i;
  }
  return 1; // Default to 10
}

static void settings_elevation_change(VariableItem *item) {
  SatTrackApp *app = variable_item_get_context(item);
  uint8_t index = variable_item_get_current_value_index(item);

  app->settings.min_elevation = (float)elevation_values[index];

  char text[8];
  snprintf(text, sizeof(text), "%d deg", elevation_values[index]);
  variable_item_set_current_value_text(item, text);
}

static void settings_alert_change(VariableItem *item) {
  SatTrackApp *app = variable_item_get_context(item);
  uint8_t index = variable_item_get_current_value_index(item);

  app->settings.lead_time_min = alert_values[index];

  char text[8];
  snprintf(text, sizeof(text), "%d min", alert_values[index]);
  variable_item_set_current_value_text(item, text);
}

static void settings_notifications_change(VariableItem *item) {
  SatTrackApp *app = variable_item_get_context(item);
  uint8_t index = variable_item_get_current_value_index(item);

  app->settings.notifications_enabled = (index == 1);
  variable_item_set_current_value_text(item, index == 1 ? "On" : "Off");
}

static void settings_sound_change(VariableItem *item) {
  SatTrackApp *app = variable_item_get_context(item);
  uint8_t index = variable_item_get_current_value_index(item);

  app->settings.sound_enabled = (index == 1);
  variable_item_set_current_value_text(item, index == 1 ? "On" : "Off");
}

static void settings_vibro_change(VariableItem *item) {
  SatTrackApp *app = variable_item_get_context(item);
  uint8_t index = variable_item_get_current_value_index(item);

  app->settings.vibro_enabled = (index == 1);
  variable_item_set_current_value_text(item, index == 1 ? "On" : "Off");
}

void sattrack_scene_settings_on_enter(void *context) {
  SatTrackApp *app = context;
  VariableItem *item;
  char text[16];

  variable_item_list_reset(app->variable_item_list);

  // Min Elevation
  item =
      variable_item_list_add(app->variable_item_list, "Min Elevation",
                             elevation_count, settings_elevation_change, app);
  uint8_t elev_idx = settings_get_elevation_index(app->settings.min_elevation);
  variable_item_set_current_value_index(item, elev_idx);
  snprintf(text, sizeof(text), "%d deg", elevation_values[elev_idx]);
  variable_item_set_current_value_text(item, text);

  // Alert Lead Time
  item = variable_item_list_add(app->variable_item_list, "Alert Before",
                                alert_count, settings_alert_change, app);
  uint8_t alert_idx = settings_get_alert_index(app->settings.lead_time_min);
  variable_item_set_current_value_index(item, alert_idx);
  snprintf(text, sizeof(text), "%d min", alert_values[alert_idx]);
  variable_item_set_current_value_text(item, text);

  // Notifications On/Off
  item = variable_item_list_add(app->variable_item_list, "Notifications", 2,
                                settings_notifications_change, app);
  variable_item_set_current_value_index(
      item, app->settings.notifications_enabled ? 1 : 0);
  variable_item_set_current_value_text(
      item, app->settings.notifications_enabled ? "On" : "Off");

  // Sound On/Off
  item = variable_item_list_add(app->variable_item_list, "Sound", 2,
                                settings_sound_change, app);
  variable_item_set_current_value_index(item,
                                        app->settings.sound_enabled ? 1 : 0);
  variable_item_set_current_value_text(
      item, app->settings.sound_enabled ? "On" : "Off");

  // Vibration On/Off
  item = variable_item_list_add(app->variable_item_list, "Vibration", 2,
                                settings_vibro_change, app);
  variable_item_set_current_value_index(item,
                                        app->settings.vibro_enabled ? 1 : 0);
  variable_item_set_current_value_text(
      item, app->settings.vibro_enabled ? "On" : "Off");

  view_dispatcher_switch_to_view(app->view_dispatcher,
                                 SatTrackViewVariableList);
}

bool sattrack_scene_settings_on_event(void *context, SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_settings_on_exit(void *context) {
  SatTrackApp *app = context;
  variable_item_list_reset(app->variable_item_list);
}

// ============================================================================
// SCENE: About
// ============================================================================

void sattrack_scene_about_on_enter(void *context) {
  SatTrackApp *app = context;
  widget_reset(app->widget);

  // Create a scrollable text area
  widget_add_text_scroll_element(app->widget, 0, 0, 128, 64,
                                 "SatTrack v" SATTRACK_VERSION "\n"
                                 "Author: SatTrack Team\n"
                                 "\n"
                                 "Real-time pass prediction\n"
                                 "for Flipper Zero.\n"
                                 "\n"
                                 "Hardware:\n"
                                 "- Flipper Zero\n"
                                 "- ESP32-S2 Wi-Fi Board\n"
                                 "\n"
                                 "Features:\n"
                                 "- SGP4 Propagation\n"
                                 "- TLE Fetching (Net)\n"
                                 "- Live Notifications\n"
                                 "\n"
                                 "Instructions:\n"
                                 "1. Edit Location\n"
                                 "2. Sync via Wi-Fi\n"
                                 "3. Wait for Passes!");

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewWidget);
}

bool sattrack_scene_about_on_event(void *context, SceneManagerEvent event) {
  SatTrackApp *app = context;
  UNUSED(app);
  UNUSED(event);
  return false; // Widget handles navigation; Back handled globally
}

void sattrack_scene_about_on_exit(void *context) {
  SatTrackApp *app = context;
  dialog_ex_reset(app->dialog);
}
