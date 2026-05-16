/**
 * @file sattrack_app.c
 * @brief SatTrack main application with ESP32 UART communication
 */

#include "sattrack_app.h"
#include <datetime/datetime.h>
#include <furi_hal_serial.h>
#include <furi_hal_serial_control.h>
#include <furi_hal_subghz.h>
#include <gui/canvas.h>
#include <stdlib.h>
#include <string.h>

// SGP4 math uses doubles end-to-end; the polar-coord helpers below want it too.
// The Flipper toolchain otherwise flags every implicit float->double promotion.
#pragma GCC diagnostic ignored "-Wdouble-promotion"

#define TAG "SatTrack"

// UART configuration
#define UART_CH FuriHalSerialIdUsart
#define UART_BAUD 115200
#define UART_RX_BUF_SIZE 512

// Scene manager handlers table
static void (*const scene_on_enter_handlers[])(void *) = {
    sattrack_scene_main_menu_on_enter,
    sattrack_scene_passes_list_on_enter,
    sattrack_scene_pass_detail_on_enter,
    sattrack_scene_location_on_enter,
    sattrack_scene_location_edit_on_enter,
    sattrack_scene_sync_on_enter,
    sattrack_scene_settings_on_enter,
    sattrack_scene_settings_wifi_ssid_on_enter,
    sattrack_scene_settings_wifi_pass_on_enter,
    sattrack_scene_settings_wifi_scan_on_enter,
    sattrack_scene_settings_wifi_scan_results_on_enter,
    sattrack_scene_satellites_on_enter,
    sattrack_scene_satellites_add_custom_on_enter,
    sattrack_scene_live_track_pick_on_enter,
    sattrack_scene_live_track_on_enter,
    sattrack_scene_radio_pick_on_enter,
    sattrack_scene_about_on_enter,
};

static bool (*const scene_on_event_handlers[])(void *, SceneManagerEvent) = {
    sattrack_scene_main_menu_on_event,
    sattrack_scene_passes_list_on_event,
    sattrack_scene_pass_detail_on_event,
    sattrack_scene_location_on_event,
    sattrack_scene_location_edit_on_event,
    sattrack_scene_sync_on_event,
    sattrack_scene_settings_on_event,
    sattrack_scene_settings_wifi_ssid_on_event,
    sattrack_scene_settings_wifi_pass_on_event,
    sattrack_scene_settings_wifi_scan_on_event,
    sattrack_scene_settings_wifi_scan_results_on_event,
    sattrack_scene_satellites_on_event,
    sattrack_scene_satellites_add_custom_on_event,
    sattrack_scene_live_track_pick_on_event,
    sattrack_scene_live_track_on_event,
    sattrack_scene_radio_pick_on_event,
    sattrack_scene_about_on_event,
};

static void (*const scene_on_exit_handlers[])(void *) = {
    sattrack_scene_main_menu_on_exit,
    sattrack_scene_passes_list_on_exit,
    sattrack_scene_pass_detail_on_exit,
    sattrack_scene_location_on_exit,
    sattrack_scene_location_edit_on_exit,
    sattrack_scene_sync_on_exit,
    sattrack_scene_settings_on_exit,
    sattrack_scene_settings_wifi_ssid_on_exit,
    sattrack_scene_settings_wifi_pass_on_exit,
    sattrack_scene_settings_wifi_scan_on_exit,
    sattrack_scene_settings_wifi_scan_results_on_exit,
    sattrack_scene_satellites_on_exit,
    sattrack_scene_satellites_add_custom_on_exit,
    sattrack_scene_live_track_pick_on_exit,
    sattrack_scene_live_track_on_exit,
    sattrack_scene_radio_pick_on_exit,
    sattrack_scene_about_on_exit,
};

static const SceneManagerHandlers scene_handlers = {
    .on_enter_handlers = scene_on_enter_handlers,
    .on_event_handlers = scene_on_event_handlers,
    .on_exit_handlers = scene_on_exit_handlers,
    .scene_num = SatTrackSceneCount,
};

// ============================================================================
// Notification sequences
// ============================================================================
// Custom sequences so the Sound and Vibration settings can be toggled
// independently. `sequence_success` (sound+vibro+LED) is reused when both are
// on, `sequence_single_vibro` for vibro-only, and we build sound-only and
// LED-only sequences inline.
static const NotificationSequence sequence_sattrack_sound_only = {
    &message_display_backlight_on,
    &message_blue_255,
    &message_note_c5,
    &message_delay_100,
    &message_note_e5,
    &message_delay_100,
    &message_note_g5,
    &message_delay_250,
    &message_sound_off,
    &message_blue_0,
    NULL,
};

static const NotificationSequence sequence_sattrack_visual_only = {
    &message_display_backlight_on,
    &message_blue_255,
    &message_delay_250,
    &message_blue_0,
    &message_delay_100,
    &message_blue_255,
    &message_delay_250,
    &message_blue_0,
    NULL,
};

// ============================================================================
// Persisted state (settings + location + Wi-Fi credentials + TLE cache)
// ============================================================================
#define SATTRACK_STATE_MAGIC 0x53415431u // 'SAT1'
#define SATTRACK_STATE_VERSION 3u

// V1 base — kept stable across versions so we can still read old files and
// preserve user settings during upgrade.
typedef struct {
  uint32_t magic;
  uint32_t version;
  SatTrackSettings settings;
  Location location;
} SatTrackPersistedBase;

// V2 extension — appended after the base; presence implied by version >= 2.
typedef struct {
  uint8_t count;
  CachedTLE entries[SATTRACK_MAX_SATELLITES];
} SatTrackPersistedV2Ext;

// V3 extension — satellite picker state; appended after V2.
typedef struct {
  bool catalog_enabled[SATTRACK_CATALOG_MAX];
  uint8_t custom_count;
  uint32_t custom_norads[SATTRACK_MAX_CUSTOM];
} SatTrackPersistedV3Ext;

// Re-parse every cached TLE into the runtime elements array. Called after
// load and after each successful sync.
static void sattrack_reparse_cached_tles(SatTrackApp *app) {
  for (uint8_t i = 0; i < SATTRACK_MAX_SATELLITES; i++) {
    app->tle_elements_valid[i] = false;
    if (i < app->tle_cache_count && app->tle_cache[i].valid) {
      if (sgp4_parse_tle(app->tle_cache[i].line1, app->tle_cache[i].line2,
                         &app->tle_elements[i])) {
        app->tle_elements_valid[i] = true;
      }
    }
  }
}

static void sattrack_save_state(SatTrackApp *app) {
  Storage *storage = furi_record_open(RECORD_STORAGE);
  storage_simply_mkdir(storage, SATTRACK_DATA_DIR);

  File *file = storage_file_alloc(storage);
  if (storage_file_open(file, SATTRACK_SETTINGS_FILE, FSAM_WRITE,
                        FSOM_CREATE_ALWAYS)) {
    SatTrackPersistedBase base = {
        .magic = SATTRACK_STATE_MAGIC,
        .version = SATTRACK_STATE_VERSION,
        .settings = app->settings,
        .location = app->location,
    };
    storage_file_write(file, &base, sizeof(base));

    SatTrackPersistedV2Ext ext2;
    memset(&ext2, 0, sizeof(ext2));
    ext2.count = app->tle_cache_count;
    memcpy(ext2.entries, app->tle_cache, sizeof(ext2.entries));
    storage_file_write(file, &ext2, sizeof(ext2));

    SatTrackPersistedV3Ext ext3;
    memset(&ext3, 0, sizeof(ext3));
    memcpy(ext3.catalog_enabled, app->catalog_enabled,
           sizeof(ext3.catalog_enabled));
    ext3.custom_count = app->custom_count;
    memcpy(ext3.custom_norads, app->custom_norads,
           sizeof(ext3.custom_norads));
    storage_file_write(file, &ext3, sizeof(ext3));

    storage_file_close(file);
  } else {
    FURI_LOG_W(TAG, "Could not open settings file for write");
  }
  storage_file_free(file);
  furi_record_close(RECORD_STORAGE);
}

static void sattrack_load_state(SatTrackApp *app) {
  Storage *storage = furi_record_open(RECORD_STORAGE);
  File *file = storage_file_alloc(storage);
  if (storage_file_open(file, SATTRACK_SETTINGS_FILE, FSAM_READ,
                        FSOM_OPEN_EXISTING)) {
    SatTrackPersistedBase base;
    uint16_t read = storage_file_read(file, &base, sizeof(base));
    if (read == sizeof(base) && base.magic == SATTRACK_STATE_MAGIC) {
      app->settings = base.settings;
      app->location = base.location;
      FURI_LOG_I(TAG, "Loaded persisted state v%lu",
                 (unsigned long)base.version);

      if (base.version >= 2) {
        SatTrackPersistedV2Ext ext2;
        if (storage_file_read(file, &ext2, sizeof(ext2)) == sizeof(ext2)) {
          app->tle_cache_count = ext2.count;
          if (app->tle_cache_count > SATTRACK_MAX_SATELLITES) {
            app->tle_cache_count = SATTRACK_MAX_SATELLITES;
          }
          memcpy(app->tle_cache, ext2.entries, sizeof(app->tle_cache));
          sattrack_reparse_cached_tles(app);
          FURI_LOG_I(TAG, "Loaded %u cached TLEs", app->tle_cache_count);
        }
      }
      if (base.version >= 3) {
        SatTrackPersistedV3Ext ext3;
        if (storage_file_read(file, &ext3, sizeof(ext3)) == sizeof(ext3)) {
          memcpy(app->catalog_enabled, ext3.catalog_enabled,
                 sizeof(app->catalog_enabled));
          app->custom_count = ext3.custom_count;
          if (app->custom_count > SATTRACK_MAX_CUSTOM) {
            app->custom_count = SATTRACK_MAX_CUSTOM;
          }
          memcpy(app->custom_norads, ext3.custom_norads,
                 sizeof(app->custom_norads));
          FURI_LOG_I(TAG, "Loaded %u custom sats", app->custom_count);
        }
      }
    } else {
      FURI_LOG_W(TAG, "Settings file present but invalid; ignoring");
    }
    storage_file_close(file);
  }
  storage_file_free(file);
  furi_record_close(RECORD_STORAGE);
}

// Pretty-print a satellite label given the NORAD ID the ESP32 sent on the
// wire. Falls back to the raw NORAD-ID string for sats not in our catalog
// (e.g. user-added custom IDs).
static void sattrack_display_for_norad_str(const char *norad_str, char *out,
                                           size_t out_size) {
  uint32_t norad = (uint32_t)strtoul(norad_str, NULL, 10);
  const CatalogEntry *entry = sat_catalog_lookup(norad);
  const char *src = (entry != NULL) ? entry->display : norad_str;
  strncpy(out, src, out_size - 1);
  out[out_size - 1] = '\0';
}

// Find or create a CachedTLE entry by short satellite id. Returns index or -1.
static int8_t sattrack_tle_cache_slot(SatTrackApp *app, const char *sat_id) {
  for (uint8_t i = 0; i < app->tle_cache_count; i++) {
    if (strncmp(app->tle_cache[i].name, sat_id,
                sizeof(app->tle_cache[i].name) - 1) == 0) {
      return (int8_t)i;
    }
  }
  if (app->tle_cache_count >= SATTRACK_MAX_SATELLITES) {
    return -1;
  }
  int8_t slot = (int8_t)app->tle_cache_count++;
  memset(&app->tle_cache[slot], 0, sizeof(app->tle_cache[slot]));
  strncpy(app->tle_cache[slot].name, sat_id,
          sizeof(app->tle_cache[slot].name) - 1);
  return slot;
}

// Fire the configured alert sequence honoring the user's sound/vibration
// toggles. Has no effect if notifications are disabled.
static void sattrack_fire_alert(SatTrackApp *app) {
  if (!app->settings.notifications_enabled) {
    return;
  }
  bool sound = app->settings.sound_enabled;
  bool vibro = app->settings.vibro_enabled;
  if (sound && vibro) {
    notification_message(app->notifications, &sequence_success);
  } else if (sound) {
    notification_message(app->notifications, &sequence_sattrack_sound_only);
  } else if (vibro) {
    notification_message(app->notifications, &sequence_single_vibro);
  } else {
    notification_message(app->notifications, &sequence_sattrack_visual_only);
  }
}

// Effective current Unix time given the last sync moment and the elapsed
// ticks since then. Returns 0 if we never had a real time reference.
static uint32_t sattrack_now_unix(const SatTrackApp *app) {
  if (app->last_sync_time == 0) {
    return 0;
  }
  return app->last_sync_time + app->elapsed_seconds;
}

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
  memset(app->settings.wifi_ssid, 0, sizeof(app->settings.wifi_ssid));
  memset(app->settings.wifi_pass, 0, sizeof(app->settings.wifi_pass));

  // Default catalog: enable the original three sats so a first-boot user can
  // sync immediately without having to visit the picker.
  static const uint32_t default_enabled[] = {25544, 48274, 20580};
  for (uint8_t i = 0; i < SATTRACK_CATALOG_MAX; i++) {
    app->catalog_enabled[i] = false;
  }
  for (uint8_t i = 0; i < SATTRACK_CATALOG_COUNT; i++) {
    for (size_t j = 0; j < sizeof(default_enabled) / sizeof(default_enabled[0]);
         j++) {
      if (SATTRACK_CATALOG[i].norad_id == default_enabled[j]) {
        app->catalog_enabled[i] = true;
      }
    }
  }
  app->custom_count = 0;

  // Legacy satellite array (unused by new code; left for compatibility).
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

// Generate demo passes (stored as absolute Unix epochs, matching the real
// sync path). Used when no ESP32 is connected so the UI is still walkable.
static void sattrack_generate_demo_passes(SatTrackApp *app) {
  uint32_t now = furi_hal_rtc_get_timestamp();
  app->last_sync_time = now;
  app->sync_tick = furi_get_tick();
  app->elapsed_seconds = 0;
  app->pass_count = 0;

  // Signed offset so the first demo pass can start in the past (currently
  // active) — useful for demoing the overhead-now experience without
  // waiting for a real satellite to fly over.
  struct {
    const char *name;
    int32_t aos_offset;
    uint32_t duration;
    float max_el;
    float aos_az;
    float los_az;
  } demo[] = {
      {"ISS", -60, 300, 67.0f, 315.0f, 135.0f},       // active right now
      {"ISS", 2700, 360, 72.0f, 315.0f, 135.0f},      // 45 min, NW->SE
      {"Tiangong", 12600, 300, 58.0f, 270.0f, 90.0f}, // 3.5h,  W->E
      {"Hubble", 18000, 240, 32.0f, 180.0f, 0.0f},    // 5h,    S->N
  };

  for (size_t i = 0; i < sizeof(demo) / sizeof(demo[0]) &&
                     app->pass_count < SATTRACK_MAX_PASSES;
       i++) {
    SatellitePass *p = &app->passes[app->pass_count++];
    strncpy(p->sat_name, demo[i].name, sizeof(p->sat_name) - 1);
    p->sat_name[sizeof(p->sat_name) - 1] = '\0';
    p->aos_time = (uint32_t)((int64_t)now + demo[i].aos_offset);
    p->los_time = p->aos_time + demo[i].duration;
    p->max_elevation = demo[i].max_el;
    p->aos_azimuth = demo[i].aos_az;
    p->los_azimuth = demo[i].los_az;
    p->valid = true;
    p->notified = false;
  }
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

  if (app->sync_tick > 0) {
    app->elapsed_seconds = (furi_get_tick() - app->sync_tick) / 1000;
  }

  // Pre-pass alert: fire once per pass when we enter the lead-time window
  // (and haven't already alerted for it). Requires a real time reference;
  // demo-mode passes use RTC time and still work.
  uint32_t now = sattrack_now_unix(app);
  if (now != 0) {
    uint32_t lead_seconds = app->settings.lead_time_min * 60u;
    for (uint8_t i = 0; i < app->pass_count; i++) {
      SatellitePass *pass = &app->passes[i];
      if (!pass->valid || pass->notified) {
        continue;
      }
      if (now >= pass->los_time) {
        // Pass is in the past; mark notified so we never alert for it.
        pass->notified = true;
        continue;
      }
      if (now + lead_seconds >= pass->aos_time) {
        sattrack_fire_alert(app);
        pass->notified = true;
        FURI_LOG_I(TAG, "Pre-pass alert: %s", pass->sat_name);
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

// Forward declarations for the custom views defined further down — the app
// allocator needs them before the corresponding scene blocks.
typedef struct {
  SatTrackApp *app;
} SkyChartModel;
typedef struct {
  SatTrackApp *app;
} LiveTrackModel;
static void sattrack_skychart_draw(Canvas *canvas, void *model_ptr);
static void sattrack_live_track_draw(Canvas *canvas, void *model_ptr);
static bool sattrack_live_track_input(InputEvent *event, void *context);
static const CatalogEntry *sattrack_live_track_catalog(SatTrackApp *app);
static uint32_t sattrack_doppler_rx_hz(const SatTrackApp *app,
                                       uint32_t f_emitted);

static SatTrackApp *sattrack_app_alloc(void) {
  SatTrackApp *app = malloc(sizeof(SatTrackApp));
  memset(app, 0, sizeof(SatTrackApp));

  sattrack_init_defaults(app);
  sattrack_load_state(app);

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

  // Sky-chart view: custom canvas drawing, model carries an app backref so
  // the draw callback can read from app fields.
  app->skychart_view = view_alloc();
  view_allocate_model(app->skychart_view, ViewModelTypeLockFree,
                      sizeof(SkyChartModel));
  with_view_model(app->skychart_view, SkyChartModel * m, { m->app = app; },
                  false);
  view_set_draw_callback(app->skychart_view, sattrack_skychart_draw);
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewSkyChart,
                           app->skychart_view);

  // Live-track view: same pattern; the timer (allocated lazily per-session)
  // writes propagation results into app fields that the draw callback reads.
  app->live_track_view = view_alloc();
  view_allocate_model(app->live_track_view, ViewModelTypeLockFree,
                      sizeof(LiveTrackModel));
  with_view_model(app->live_track_view, LiveTrackModel * m, { m->app = app; },
                  false);
  view_set_draw_callback(app->live_track_view, sattrack_live_track_draw);
  view_set_input_callback(app->live_track_view, sattrack_live_track_input);
  view_set_context(app->live_track_view, app);
  view_dispatcher_add_view(app->view_dispatcher, SatTrackViewLiveTrack,
                           app->live_track_view);

  return app;
}

static void sattrack_app_free(SatTrackApp *app) {
  furi_assert(app);

  sattrack_save_state(app);

  if (app->live_track_timer) {
    furi_timer_stop(app->live_track_timer);
    furi_timer_free(app->live_track_timer);
    app->live_track_timer = NULL;
  }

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
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewSkyChart);
  view_dispatcher_remove_view(app->view_dispatcher, SatTrackViewLiveTrack);

  // Free views
  submenu_free(app->submenu);
  popup_free(app->popup);
  loading_free(app->loading);
  view_free(app->skychart_view);
  view_free(app->live_track_view);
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
  MainMenuIndexRadio,
  MainMenuIndexLocation,
  MainMenuIndexSatellites,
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
  case MainMenuIndexRadio:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneRadioPick);
    break;
  case MainMenuIndexLocation:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneLocation);
    break;
  case MainMenuIndexSatellites:
    scene_manager_next_scene(app->scene_manager, SatTrackSceneSatellites);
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
  submenu_add_item(app->submenu, "Radio", MainMenuIndexRadio,
                   sattrack_main_menu_callback, app);
  submenu_add_item(app->submenu, "Location", MainMenuIndexLocation,
                   sattrack_main_menu_callback, app);
  submenu_add_item(app->submenu, "Satellites", MainMenuIndexSatellites,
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

// Index encoding for the merged Passes list:
//   0..15            -> overhead-now rows, value = tle_cache index
//   16..16+pass_count-> upcoming pass rows, value = pass_index + 16
//   PASSES_LIST_SYNC_NOW_INDEX -> empty-list "Sync Now" prompt
#define PASSES_LIST_OVERHEAD_BASE 0
#define PASSES_LIST_PASS_BASE 16
#define PASSES_LIST_SYNC_NOW_INDEX 0xFE

// Visibility glyph based on sun elevation at the observer at the given time.
// Returns ASCII chars since Flipper's font may not render Unicode reliably.
//   '*' visible (sun below civil-twilight horizon, sat sunlit assumed)
//   '~' twilight (sun between 0 and -6 deg)
//   ' ' daytime (no marker — observer can't see it visually)
static char sattrack_visibility_glyph(uint32_t unix_time, float lat, float lon) {
  if (unix_time == 0) return ' ';
  double sun_el =
      sgp4_sun_elevation_deg(unix_time, (double)lat, (double)lon);
  if (sun_el < -6.0) return '*';
  if (sun_el < 0.0) return '~';
  return ' ';
}

static void sattrack_passes_list_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;
  if (index == PASSES_LIST_SYNC_NOW_INDEX) {
    scene_manager_next_scene(app->scene_manager, SatTrackSceneSync);
    return;
  }
  if (index >= PASSES_LIST_PASS_BASE) {
    uint8_t pass_idx = (uint8_t)(index - PASSES_LIST_PASS_BASE);
    if (pass_idx >= app->pass_count) return;
    app->selected_pass = pass_idx;
    scene_manager_next_scene(app->scene_manager, SatTrackScenePassDetail);
    return;
  }
  // Overhead row: jump to Live Track scene with AZ/EL mode (state=0).
  uint8_t cache_idx = (uint8_t)index;
  if (cache_idx >= app->tle_cache_count) return;
  app->live_track_tle_index = cache_idx;
  app->live_track_have_data = false;
  scene_manager_set_scene_state(app->scene_manager, SatTrackSceneLiveTrack, 0);
  scene_manager_next_scene(app->scene_manager, SatTrackSceneLiveTrack);
}

static void sattrack_passes_list_populate(SatTrackApp *app) {
  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Passes");

  uint8_t shown = 0;
  uint32_t now = sattrack_now_unix(app);
  Sgp4Observer obs = {app->location.latitude, app->location.longitude,
                      app->location.altitude};

  // Section 1: currently-overhead satellites. Only meaningful if we have a
  // current-time reference and parsed TLEs.
  if (now != 0) {
    for (uint8_t i = 0; i < app->tle_cache_count; i++) {
      if (!app->tle_elements_valid[i]) continue;
      Sgp4LookAngles a;
      if (!sgp4_compute_now(&app->tle_elements[i], &obs, now, &a)) continue;
      if (a.elevation <= 0.0) continue;
      char glyph = sattrack_visibility_glyph(now, app->location.latitude,
                                             app->location.longitude);
      char item_text[48];
      snprintf(item_text, sizeof(item_text), "%c %s NOW El %d Az %d", glyph,
               app->tle_cache[i].name, (int)a.elevation, (int)a.azimuth);
      submenu_add_item(app->submenu, item_text,
                       PASSES_LIST_OVERHEAD_BASE + i,
                       sattrack_passes_list_callback, app);
      shown++;
    }
  }

  // Section 2: passes. Each row corresponds to one entry in app->passes[];
  // currently-active passes (now in [aos, los)) are tagged "NOW" instead of
  // a countdown so the user sees them at the top of the chronological list.
  if (app->pass_count > 0) {
    for (uint8_t i = 0; i < app->pass_count && i < SATTRACK_MAX_PASSES; i++) {
      SatellitePass *pass = &app->passes[i];
      if (now != 0 && now >= pass->los_time) continue; // past

      char status[16];
      uint32_t glyph_time = pass->aos_time;
      if (now != 0 && now >= pass->aos_time) {
        snprintf(status, sizeof(status), "NOW");
        glyph_time = now;
      } else {
        uint32_t time_until = (now != 0 && pass->aos_time > now)
                                  ? pass->aos_time - now
                                  : 0;
        sattrack_format_countdown(time_until, status, sizeof(status));
      }
      char glyph = sattrack_visibility_glyph(glyph_time,
                                             app->location.latitude,
                                             app->location.longitude);
      char item_text[48];
      snprintf(item_text, sizeof(item_text), "%c %s %s %d\xB0", glyph,
               pass->sat_name, status, (int)pass->max_elevation);
      submenu_add_item(app->submenu, item_text,
                       PASSES_LIST_PASS_BASE + i,
                       sattrack_passes_list_callback, app);
      shown++;
    }
  }

  if (shown == 0) {
    submenu_add_item(app->submenu, "No passes yet", 0xFF, NULL, app);
    submenu_add_item(app->submenu, "Sync Now", PASSES_LIST_SYNC_NOW_INDEX,
                     sattrack_passes_list_callback, app);
  }
}

void sattrack_scene_passes_list_on_enter(void *context) {
  SatTrackApp *app = context;
  sattrack_passes_list_populate(app);
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_passes_list_on_event(void *context,
                                         SceneManagerEvent event) {
  SatTrackApp *app = context;

  if (event.type == SceneManagerEventTypeTick) {
    if (app->pass_count > 0) {
      uint32_t selected_idx = submenu_get_selected_item(app->submenu);
      sattrack_passes_list_populate(app);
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

// ============================================================================
// Sky chart helpers (Phase B)
// ============================================================================

// SkyChartModel typedef'd up near the app allocator forward-decls.

// Polar projection: zenith at center, horizon at outer ring. North is up.
static void skychart_az_el_to_xy(int cx, int cy, int r, double az, double el,
                                 int *x, int *y) {
  double radial = (90.0 - el) / 90.0 * (double)r;
  if (radial < 0) radial = 0;
  if (radial > (double)r) radial = (double)r;
  double theta = az * (M_PI / 180.0);
  *x = cx + (int)(radial * sin(theta) + 0.5);
  *y = cy - (int)(radial * cos(theta) + 0.5);
}

// Find a cached TLE matching this pass's satellite. Returns -1 if missing.
static int8_t sattrack_find_elements_for(const SatTrackApp *app,
                                         const char *sat_name) {
  for (uint8_t i = 0; i < app->tle_cache_count; i++) {
    if (app->tle_elements_valid[i] &&
        strncmp(app->tle_cache[i].name, sat_name,
                sizeof(app->tle_cache[i].name) - 1) == 0) {
      return (int8_t)i;
    }
  }
  return -1;
}

static void sattrack_skychart_compute_arc(SatTrackApp *app) {
  app->skychart_arc_count = 0;
  app->skychart_live_valid = false;

  if (app->selected_pass >= app->pass_count) return;
  SatellitePass *pass = &app->passes[app->selected_pass];
  if (pass->los_time <= pass->aos_time) return;

  Sgp4Observer obs = {app->location.latitude, app->location.longitude,
                      app->location.altitude};
  int slot = sattrack_find_elements_for(app, pass->sat_name);

  if (slot >= 0) {
    // SGP4-driven arc: propagate at evenly-spaced times across the pass.
    Sgp4LookAngles angles;
    for (int i = 0; i < SATTRACK_SKYCHART_SAMPLES; i++) {
      uint32_t t = pass->aos_time + (uint32_t)((uint64_t)(pass->los_time -
                                                          pass->aos_time) *
                                               i / (SATTRACK_SKYCHART_SAMPLES - 1));
      if (sgp4_compute_now(&app->tle_elements[slot], &obs, t, &angles) &&
          angles.elevation > 0.0) {
        app->skychart_arc[app->skychart_arc_count].azimuth =
            (float)angles.azimuth;
        app->skychart_arc[app->skychart_arc_count].elevation =
            (float)angles.elevation;
        app->skychart_arc_count++;
      }
    }
  }

  // If the SGP4 path produced nothing usable (sub-horizon for the whole
  // window, demo-pass timing that doesn't match the real TLE, etc.) fall
  // through to the 3-point spline based on aos/peak/los azimuths.
  if (app->skychart_arc_count == 0) {
    // Demo / no-TLE fallback: 3-point arc through (aos_az, 0), (mid, max), (los_az, 0).
    // Wraparound mid: if aos and los are >180° apart, swap to the short side.
    float aoa = pass->aos_azimuth;
    float loa = pass->los_azimuth;
    float mid;
    if (fabsf(aoa - loa) > 180.0f) {
      mid = (aoa + loa) / 2.0f + 180.0f;
      if (mid >= 360.0f) mid -= 360.0f;
    } else {
      mid = (aoa + loa) / 2.0f;
    }
    app->skychart_arc[0].azimuth = aoa;
    app->skychart_arc[0].elevation = 0.5f;
    app->skychart_arc[1].azimuth = mid;
    app->skychart_arc[1].elevation = pass->max_elevation;
    app->skychart_arc[2].azimuth = loa;
    app->skychart_arc[2].elevation = 0.5f;
    app->skychart_arc_count = 3;
  }
}

// True when the pass has no cached TLE — i.e. arc came from the fallback.
static bool slot_label_is_demo(const SatTrackApp *app,
                               const SatellitePass *pass) {
  return sattrack_find_elements_for(app, pass->sat_name) < 0;
}

static void sattrack_skychart_update_live(SatTrackApp *app) {
  app->skychart_live_valid = false;
  if (app->selected_pass >= app->pass_count) return;
  SatellitePass *pass = &app->passes[app->selected_pass];

  uint32_t now = sattrack_now_unix(app);
  if (now == 0 || now < pass->aos_time || now >= pass->los_time) {
    return;
  }

  int slot = sattrack_find_elements_for(app, pass->sat_name);
  if (slot >= 0) {
    Sgp4Observer obs = {app->location.latitude, app->location.longitude,
                        app->location.altitude};
    Sgp4LookAngles angles;
    if (sgp4_compute_now(&app->tle_elements[slot], &obs, now, &angles) &&
        angles.elevation > 0.0) {
      app->skychart_live_az = (float)angles.azimuth;
      app->skychart_live_el = (float)angles.elevation;
      app->skychart_live_valid = true;
      return;
    }
  }

  // Fallback for demo passes / cases where real propagation is unavailable
  // or sub-horizon: synthesize a position by interpolating between AOS, peak
  // (at midpoint), and LOS. Elevation follows sin(pi * t) for a smooth arc.
  if (pass->los_time > pass->aos_time) {
    double t = (double)(now - pass->aos_time) /
               (double)(pass->los_time - pass->aos_time);
    double el = sin(M_PI * t) * (double)pass->max_elevation;
    double aoa = pass->aos_azimuth, loa = pass->los_azimuth;
    double diff = loa - aoa;
    if (diff > 180.0) diff -= 360.0;
    if (diff < -180.0) diff += 360.0;
    double az = aoa + diff * t;
    if (az < 0) az += 360.0;
    if (az >= 360.0) az -= 360.0;
    app->skychart_live_az = (float)az;
    app->skychart_live_el = (float)el;
    app->skychart_live_valid = true;
  }
}

static void sattrack_skychart_draw(Canvas *canvas, void *model_ptr) {
  SkyChartModel *m = model_ptr;
  SatTrackApp *app = m->app;
  if (!app || app->selected_pass >= app->pass_count) {
    canvas_clear(canvas);
    return;
  }
  SatellitePass *pass = &app->passes[app->selected_pass];

  // Geometry tuned so all four compass labels fit on the 128x64 screen:
  // centre nudged up to keep S above the bottom edge, radius leaves room
  // for E to sit clear of the right-side text panel.
  const int CX = 28, CY = 33, R = 20;

  canvas_clear(canvas);
  canvas_set_color(canvas, ColorBlack);

  canvas_draw_circle(canvas, CX, CY, R);
  canvas_draw_dot(canvas, CX, CY);

  // Compass labels just outside the rim.
  canvas_set_font(canvas, FontSecondary);
  canvas_draw_str_aligned(canvas, CX, CY - R - 1, AlignCenter, AlignBottom,
                          "N");
  canvas_draw_str_aligned(canvas, CX, CY + R + 2, AlignCenter, AlignTop, "S");
  canvas_draw_str_aligned(canvas, CX - R - 2, CY, AlignRight, AlignCenter, "W");
  canvas_draw_str_aligned(canvas, CX + R + 2, CY, AlignLeft, AlignCenter, "E");

  // Arc (connect consecutive samples).
  for (uint8_t i = 1; i < app->skychart_arc_count; i++) {
    int x1, y1, x2, y2;
    skychart_az_el_to_xy(CX, CY, R, app->skychart_arc[i - 1].azimuth,
                         app->skychart_arc[i - 1].elevation, &x1, &y1);
    skychart_az_el_to_xy(CX, CY, R, app->skychart_arc[i].azimuth,
                         app->skychart_arc[i].elevation, &x2, &y2);
    canvas_draw_line(canvas, x1, y1, x2, y2);
  }

  // AOS marker (small circle); LOS marker (small filled box).
  if (app->skychart_arc_count > 0) {
    int x, y;
    skychart_az_el_to_xy(CX, CY, R, app->skychart_arc[0].azimuth,
                         app->skychart_arc[0].elevation, &x, &y);
    canvas_draw_circle(canvas, x, y, 2);

    int last = app->skychart_arc_count - 1;
    skychart_az_el_to_xy(CX, CY, R, app->skychart_arc[last].azimuth,
                         app->skychart_arc[last].elevation, &x, &y);
    canvas_draw_box(canvas, x - 1, y - 1, 3, 3);
  }

  // Live dot during the pass.
  if (app->skychart_live_valid && app->skychart_live_el > 0) {
    int x, y;
    skychart_az_el_to_xy(CX, CY, R, app->skychart_live_az,
                         app->skychart_live_el, &x, &y);
    canvas_draw_disc(canvas, x, y, 3);
  }

  // Right-hand text panel.
  canvas_set_font(canvas, FontPrimary);
  canvas_draw_str(canvas, 60, 10, pass->sat_name);

  canvas_set_font(canvas, FontSecondary);
  char buf[24];

  uint32_t now = sattrack_now_unix(app);
  if (now != 0 && now >= pass->los_time) {
    snprintf(buf, sizeof(buf), "Past");
  } else if (now != 0 && now >= pass->aos_time) {
    snprintf(buf, sizeof(buf), "NOW");
  } else {
    uint32_t t = (now != 0) ? (pass->aos_time - now) : 0;
    uint32_t hh = t / 3600, mm = (t % 3600) / 60, ss = t % 60;
    if (hh > 0)
      snprintf(buf, sizeof(buf), "%luh %lum", (unsigned long)hh,
               (unsigned long)mm);
    else if (mm > 0)
      snprintf(buf, sizeof(buf), "%lum %lus", (unsigned long)mm,
               (unsigned long)ss);
    else
      snprintf(buf, sizeof(buf), "%lus", (unsigned long)ss);
  }
  canvas_draw_str(canvas, 60, 22, buf);

  snprintf(buf, sizeof(buf), "Max %d", (int)pass->max_elevation);
  canvas_draw_str(canvas, 60, 34, buf);

  uint32_t dur = (pass->los_time > pass->aos_time)
                     ? (pass->los_time - pass->aos_time) / 60
                     : 0;
  snprintf(buf, sizeof(buf), "Dur %lum", (unsigned long)dur);
  canvas_draw_str(canvas, 60, 46, buf);

  if (app->skychart_live_valid) {
    snprintf(buf, sizeof(buf), "El %d Az %d", (int)app->skychart_live_el,
             (int)app->skychart_live_az);
    canvas_draw_str(canvas, 60, 58, buf);
  } else if (slot_label_is_demo(app, pass)) {
    canvas_draw_str(canvas, 60, 58, "(demo)");
  }
}

// Reusable buffer so the popup-text pointer remains valid across redraws.
__attribute__((unused)) static char g_pass_detail_text[192];

__attribute__((unused))
static void sattrack_pass_detail_render(SatTrackApp *app) {
  if (app->selected_pass >= app->pass_count) return;
  SatellitePass *pass = &app->passes[app->selected_pass];

  char time_aos[8], time_los[8];
  sattrack_format_time(pass->aos_time, time_aos, sizeof(time_aos));
  sattrack_format_time(pass->los_time, time_los, sizeof(time_los));

  uint32_t duration = (pass->los_time > pass->aos_time)
                          ? (pass->los_time - pass->aos_time) / 60
                          : 0;

  uint32_t now = sattrack_now_unix(app);
  char status[24];
  if (now != 0 && now >= pass->los_time) {
    snprintf(status, sizeof(status), "Past");
  } else if (now != 0 && now >= pass->aos_time) {
    snprintf(status, sizeof(status), "NOW");
  } else {
    uint32_t t = (now != 0) ? (pass->aos_time - now) : 0;
    uint32_t hh = t / 3600, mm = (t % 3600) / 60, ss = t % 60;
    if (hh > 0)
      snprintf(status, sizeof(status), "%luh %lum %lus", (unsigned long)hh,
               (unsigned long)mm, (unsigned long)ss);
    else if (mm > 0)
      snprintf(status, sizeof(status), "%lum %lus", (unsigned long)mm,
               (unsigned long)ss);
    else
      snprintf(status, sizeof(status), "%lus", (unsigned long)ss);
  }

  snprintf(g_pass_detail_text, sizeof(g_pass_detail_text),
           "In: %s\n"
           "Rise: %s (%s)\n"
           "Set:  %s (%s)\n"
           "Max: %d deg  Dur: %lu min",
           status, time_aos, sattrack_azimuth_to_direction(pass->aos_azimuth),
           time_los, sattrack_azimuth_to_direction(pass->los_azimuth),
           (int)pass->max_elevation, (unsigned long)duration);

  popup_set_header(app->popup, pass->sat_name, 64, 3, AlignCenter, AlignTop);
  popup_set_text(app->popup, g_pass_detail_text, 64, 18, AlignCenter, AlignTop);
}

void sattrack_scene_pass_detail_on_enter(void *context) {
  SatTrackApp *app = context;
  if (app->selected_pass >= app->pass_count) {
    scene_manager_previous_scene(app->scene_manager);
    return;
  }
  sattrack_skychart_compute_arc(app);
  sattrack_skychart_update_live(app);
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSkyChart);
}

bool sattrack_scene_pass_detail_on_event(void *context,
                                         SceneManagerEvent event) {
  SatTrackApp *app = context;
  if (event.type == SceneManagerEventTypeTick) {
    sattrack_skychart_update_live(app);
    with_view_model(app->skychart_view, SkyChartModel * m, { UNUSED(m); }, true);
    return true;
  }
  return false;
}

void sattrack_scene_pass_detail_on_exit(void *context) {
  SatTrackApp *app = context;
  app->skychart_arc_count = 0;
  app->skychart_live_valid = false;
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
    if (value >= -90.0f && value <= 90.0f) {
      app->location.latitude = value;
    }
  } else if (field == LocationIndexLongitude) {
    if (value >= -180.0f && value <= 180.0f) {
      app->location.longitude = value;
    }
  } else if (field == LocationIndexAltitude) {
    app->location.altitude = value;
  }

  app->location.valid = true;
  sattrack_save_state(app);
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

  // Wipe any previous passes so we don't blend old and new data.
  app->pass_count = 0;

  if (!app->serial_handle) {
    sattrack_generate_demo_passes(app);
    app->last_sync_real = false;
    ctx->success = true;
    furi_delay_ms(1500);
    view_dispatcher_send_custom_event(app->view_dispatcher,
                                      SYNC_EVENT_COMPLETE);
    return 0;
  }

  char line[256];

  if (app->location.valid) {
    char loc_cmd[64];
    snprintf(loc_cmd, sizeof(loc_cmd), "LOC %.4f %.4f %.1f",
             (double)app->location.latitude, (double)app->location.longitude,
             (double)app->location.altitude);
    sattrack_uart_send(app, loc_cmd);
    furi_delay_ms(100);
  }

  if (strlen(app->settings.wifi_ssid) > 0) {
    char wifi_cmd[64];
    snprintf(wifi_cmd, sizeof(wifi_cmd), "WIFI_SSID %s",
             app->settings.wifi_ssid);
    sattrack_uart_send(app, wifi_cmd);
    furi_delay_ms(50);
  }
  if (strlen(app->settings.wifi_pass) > 0) {
    char wifi_cmd[96];
    snprintf(wifi_cmd, sizeof(wifi_cmd), "WIFI_PASS %s",
             app->settings.wifi_pass);
    sattrack_uart_send(app, wifi_cmd);
    furi_delay_ms(50);
  }

  // Build SAT_LIST from the picker selection. Catalog-enabled entries first,
  // then any user-added custom NORAD IDs. ESP32 falls back to defaults if it
  // never receives a SAT_LIST (e.g. legacy firmware), so this is additive.
  {
    char sat_list[256];
    int written = snprintf(sat_list, sizeof(sat_list), "SAT_LIST");
    for (uint8_t i = 0;
         i < SATTRACK_CATALOG_COUNT && written < (int)sizeof(sat_list) - 8;
         i++) {
      if (app->catalog_enabled[i]) {
        written += snprintf(sat_list + written, sizeof(sat_list) - written,
                            " %lu",
                            (unsigned long)SATTRACK_CATALOG[i].norad_id);
      }
    }
    for (uint8_t i = 0;
         i < app->custom_count && written < (int)sizeof(sat_list) - 8; i++) {
      written += snprintf(sat_list + written, sizeof(sat_list) - written,
                          " %lu", (unsigned long)app->custom_norads[i]);
    }
    if (written > 9) { // anything beyond "SAT_LIST" itself
      sattrack_uart_send(app, sat_list);
      furi_delay_ms(50);
    }
  }

  sattrack_uart_send(app, "REQ UPDATE");

  uint32_t start = furi_get_tick();
  while (furi_get_tick() - start < 60000) { // up to 60s — covers a slow WiFi
                                            // reconnect plus the TLE fetch.
    if (sattrack_uart_read_line(app, line, sizeof(line), 500)) {
      FURI_LOG_I(TAG, "ESP32: %s", line);

      if (strncmp(line, "TIME ", 5) == 0) {
        ctx->synced_time = (uint32_t)strtoul(line + 5, NULL, 10);
        ctx->esp32_responded = true;
      } else if (strncmp(line, "PASS ", 5) == 0) {
        if (app->pass_count >= SATTRACK_MAX_PASSES) {
          continue;
        }
        // PASS <id> <aos_unix> <los_unix> <max_el> <aos_az> <los_az>
        // `id` is the NORAD ID (when ESP32 honored SAT_LIST) or a short tag
        // like "ISS" (legacy path). Map to a catalog display name for the UI.
        char *ptr = line + 5;
        char *next_space = strchr(ptr, ' ');
        if (!next_space) {
          FURI_LOG_W(TAG, "Malformed PASS line: %s", line);
          continue;
        }

        char raw_id[32];
        size_t raw_len = next_space - ptr;
        if (raw_len >= sizeof(raw_id)) raw_len = sizeof(raw_id) - 1;
        strncpy(raw_id, ptr, raw_len);
        raw_id[raw_len] = '\0';

        SatellitePass *pass = &app->passes[app->pass_count];
        memset(pass, 0, sizeof(*pass));
        sattrack_display_for_norad_str(raw_id, pass->sat_name,
                                       sizeof(pass->sat_name));
        ptr = next_space + 1;

        pass->aos_time = (uint32_t)strtoul(ptr, &ptr, 10);
        pass->los_time = (uint32_t)strtoul(ptr, &ptr, 10);
        pass->max_elevation = strtof(ptr, &ptr);
        pass->aos_azimuth = strtof(ptr, &ptr);
        pass->los_azimuth = strtof(ptr, NULL);

        // Honor the user-configured minimum elevation. The ESP32 already
        // applies a 10 deg floor; raising it above that drops faint passes
        // here instead of round-tripping a setting to the board.
        if (pass->max_elevation < app->settings.min_elevation) {
          FURI_LOG_I(TAG, "Skipping low pass: %s max=%.1f < %.1f",
                     pass->sat_name, (double)pass->max_elevation,
                     (double)app->settings.min_elevation);
          ctx->esp32_responded = true;
          continue;
        }

        pass->valid = true;
        pass->notified = false;
        app->pass_count++;
        ctx->esp32_responded = true;
        FURI_LOG_I(TAG, "Parsed pass: %s AOS=%lu", pass->sat_name,
                   (unsigned long)pass->aos_time);
      } else if (strncmp(line, "PASSES ", 7) == 0) {
        ctx->esp32_responded = true;
      } else if (strncmp(line, "TLE ", 4) == 0 ||
                 strncmp(line, "TLE2 ", 5) == 0) {
        // Format: "TLE <id> <line1>" or "TLE2 <id> <line2>". `id` is the
        // NORAD ID (when ESP32 honored SAT_LIST) or a short tag like "ISS"
        // (legacy). Cache slot is keyed by display name.
        bool is_line2 = (line[3] == '2');
        char *p = line + (is_line2 ? 5 : 4);
        char *sp = strchr(p, ' ');
        if (sp) {
          *sp = '\0';
          char display[25];
          sattrack_display_for_norad_str(p, display, sizeof(display));
          uint32_t parsed_norad = (uint32_t)strtoul(p, NULL, 10);
          const char *tle_line = sp + 1;
          int8_t slot = sattrack_tle_cache_slot(app, display);
          if (slot >= 0 && parsed_norad > 0) {
            app->tle_cache[slot].norad_id = parsed_norad;
          }
          if (slot >= 0) {
            char *dst = is_line2 ? app->tle_cache[slot].line2
                                 : app->tle_cache[slot].line1;
            size_t dst_size = is_line2 ? sizeof(app->tle_cache[slot].line2)
                                       : sizeof(app->tle_cache[slot].line1);
            strncpy(dst, tle_line, dst_size - 1);
            dst[dst_size - 1] = '\0';
            // Mark valid only once both lines are present.
            if (app->tle_cache[slot].line1[0] && app->tle_cache[slot].line2[0]) {
              app->tle_cache[slot].valid = true;
              app->tle_cache[slot].fetch_time = ctx->synced_time;
              if (sgp4_parse_tle(app->tle_cache[slot].line1,
                                 app->tle_cache[slot].line2,
                                 &app->tle_elements[slot])) {
                app->tle_elements_valid[slot] = true;
                FURI_LOG_I(TAG, "Cached + parsed TLE for %s", display);
              }
            }
          }
        }
        ctx->esp32_responded = true;
      } else if (strncmp(line, "ACK", 3) == 0) {
        ctx->esp32_responded = true;
      } else if (strcmp(line, "DONE") == 0) {
        ctx->success = true;
        break;
      } else if (strncmp(line, "ERR ", 4) == 0) {
        FURI_LOG_E(TAG, "ESP32 error: %s", line);
      }
    }
  }

  if (app->pass_count == 0) {
    FURI_LOG_I(TAG, "No passes from ESP32; falling back to demo data");
    sattrack_generate_demo_passes(app);
    app->last_sync_real = false;
  } else {
    // Anchor the countdown to "now". If ESP32 didn't send TIME, fall back to
    // the Flipper RTC so countdowns are still sensible.
    if (ctx->synced_time > 0) {
      app->last_sync_time = ctx->synced_time;
    } else {
      app->last_sync_time = furi_hal_rtc_get_timestamp();
    }
    app->sync_tick = furi_get_tick();
    app->elapsed_seconds = 0;
    app->last_sync_real = ctx->esp32_responded;

    // Persist the freshly cached TLEs so live tracking works after a reboot
    // even when the ESP32 is unplugged.
    sattrack_save_state(app);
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
  // 4 KB: holds the 256-byte SAT_LIST buffer, 256-byte line buffer,
  // assorted wifi/loc cmd buffers, plus snprintf/scanf overhead.
  furi_thread_set_stack_size(app->uart_worker, 4096);
  furi_thread_set_context(app->uart_worker, &sync_ctx);
  furi_thread_set_callback(app->uart_worker, sync_worker_thread);
  furi_thread_start(app->uart_worker);
}

bool sattrack_scene_sync_on_event(void *context, SceneManagerEvent event) {
  SatTrackApp *app = context;

  if (event.type == SceneManagerEventTypeCustom) {
    if (event.event == SYNC_EVENT_COMPLETE) {
      if (app->uart_worker) {
        furi_thread_join(app->uart_worker);
        furi_thread_free(app->uart_worker);
        app->uart_worker = NULL;
      }

      popup_reset(app->popup);
      const char *header =
          app->last_sync_real ? "Sync Complete" : "Offline (demo)";
      popup_set_header(app->popup, header, 64, 10, AlignCenter, AlignTop);

      char result[160];
      if (app->last_sync_real) {
        snprintf(result, sizeof(result),
                 "%u passes loaded\n"
                 "Lat %.2f  Lon %.2f",
                 app->pass_count, (double)app->location.latitude,
                 (double)app->location.longitude);
      } else {
        snprintf(result, sizeof(result),
                 "%u demo passes\n"
                 "Connect ESP32 board\n"
                 "for real predictions",
                 app->pass_count);
      }

      popup_set_text(app->popup, result, 64, 32, AlignCenter, AlignTop);
      popup_set_timeout(app->popup, 3000);
      popup_enable_timeout(app->popup);

      sattrack_fire_alert(app);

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

static void sattrack_settings_enter_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;
  // 0: Min Elevation
  // 1: Alert
  // 2: Notif
  // 3: Sound
  // 4: Vibro
  // 5: Set Wi-Fi
  if (index == 5) {
    scene_manager_next_scene(app->scene_manager, SatTrackSceneSettingsWifiScan);
  }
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

  // Set Wi-Fi
  bool wifi_set = (strlen(app->settings.wifi_ssid) > 0);
  item = variable_item_list_add(app->variable_item_list, "Set Wi-Fi", 1, NULL,
                                NULL);
  variable_item_set_current_value_text(item, wifi_set ? "Configured" : "Setup");

  variable_item_list_set_enter_callback(app->variable_item_list,
                                        sattrack_settings_enter_callback, app);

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
  sattrack_save_state(app);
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
  widget_reset(app->widget);
}
// ============================================================================
// SCENE: Wi-Fi SSID
// ============================================================================

static void sattrack_wifi_ssid_callback(void *context) {
  SatTrackApp *app = context;
  strncpy(app->settings.wifi_ssid, app->text_buffer,
          sizeof(app->settings.wifi_ssid) - 1);
  app->settings.wifi_ssid[sizeof(app->settings.wifi_ssid) - 1] = '\0';
  sattrack_save_state(app);
  scene_manager_previous_scene(app->scene_manager);
}

void sattrack_scene_settings_wifi_ssid_on_enter(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
  text_input_set_header_text(app->text_input, "Wi-Fi SSID");
  strncpy(app->text_buffer, app->settings.wifi_ssid, sizeof(app->text_buffer));
  text_input_set_result_callback(app->text_input, sattrack_wifi_ssid_callback,
                                 app, app->text_buffer,
                                 sizeof(app->text_buffer), false);
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewTextInput);
}

bool sattrack_scene_settings_wifi_ssid_on_event(void *context,
                                                SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_settings_wifi_ssid_on_exit(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
}

// ============================================================================
// SCENE: Wi-Fi Password
// ============================================================================

static void sattrack_wifi_pass_callback(void *context) {
  SatTrackApp *app = context;
  strncpy(app->settings.wifi_pass, app->text_buffer,
          sizeof(app->settings.wifi_pass) - 1);
  app->settings.wifi_pass[sizeof(app->settings.wifi_pass) - 1] = '\0';
  sattrack_save_state(app);

  // Push credentials to the ESP32 so the next sync uses them.
  char cmd[128];
  snprintf(cmd, sizeof(cmd), "WIFI_SSID %s", app->settings.wifi_ssid);
  sattrack_uart_send(app, cmd);
  furi_delay_ms(50);
  snprintf(cmd, sizeof(cmd), "WIFI_PASS %s", app->settings.wifi_pass);
  sattrack_uart_send(app, cmd);

  scene_manager_previous_scene(app->scene_manager);
}

void sattrack_scene_settings_wifi_pass_on_enter(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
  text_input_set_header_text(app->text_input, "Wi-Fi Password");
  strncpy(app->text_buffer, app->settings.wifi_pass, sizeof(app->text_buffer));
  text_input_set_result_callback(app->text_input, sattrack_wifi_pass_callback,
                                 app, app->text_buffer,
                                 sizeof(app->text_buffer), false);
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewTextInput);
}

bool sattrack_scene_settings_wifi_pass_on_event(void *context,
                                                SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_settings_wifi_pass_on_exit(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
}

// ============================================================================
// SCENE: Wi-Fi Scan
// ============================================================================

static int32_t scan_worker_thread(void *context) {
  SatTrackApp *app = context;
  app->scan_count = 0;

  // Send REQ SCAN
  sattrack_uart_send(app, "REQ SCAN");

  // Read responses loop
  char line[128];
  uint32_t start_time = furi_get_tick();

  while (app->scanning &&
         (furi_get_tick() - start_time < 15000)) { // Check app->scanning
    if (sattrack_uart_read_line(app, line, sizeof(line), 500)) {
      // Check for NET
      if (strncmp(line, "NET ", 4) == 0) {
        int rssi;
        char ssid[33];
        // manual parsing: skip "NET ", read int, skip space, rest is SSID
        char *ptr = line + 4;
        char *endptr;
        rssi = strtol(ptr, &endptr, 10);
        if (endptr && *endptr == ' ') {
          // Warning: if SSID has spaces, endptr+1 handles it correctly
          strncpy(ssid, endptr + 1, 32);
          ssid[32] = 0;
          // Store
          if (app->scan_count < 15) {
            strncpy(app->scan_ssids[app->scan_count], ssid, 32);
            app->scan_rssis[app->scan_count] = (int8_t)rssi;
            app->scan_count++;
          }
        }
      } else if (strncmp(line, "DONE", 4) == 0) {
      }
    }
  }

  if (app->scanning) {
    view_dispatcher_send_custom_event(app->view_dispatcher,
                                      100); // 100 = Scan Complete
  }
  return 0;
}

void sattrack_scene_settings_wifi_scan_on_enter(void *context) {
  SatTrackApp *app = context;
  // loading_set_header removed as unavailable

  app->scanning = true;
  app->scan_thread = furi_thread_alloc();
  furi_thread_set_name(app->scan_thread, "SatTrackScan");
  furi_thread_set_stack_size(app->scan_thread, 2048);
  furi_thread_set_callback(app->scan_thread, scan_worker_thread);
  furi_thread_set_context(app->scan_thread, app);
  furi_thread_start(app->scan_thread);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewLoading);
}

bool sattrack_scene_settings_wifi_scan_on_event(void *context,
                                                SceneManagerEvent event) {
  SatTrackApp *app = context;
  if (event.type == SceneManagerEventTypeBack) {
    app->scanning = false; // Signal thread to stop
    // Scene Manager will call on_exit which joins thread
    scene_manager_previous_scene(app->scene_manager);
    return true;
  }
  if (event.type == SceneManagerEventTypeCustom && event.event == 100) {
    scene_manager_next_scene(app->scene_manager,
                             SatTrackSceneSettingsWifiScanResults);
    return true;
  }
  return false;
}

void sattrack_scene_settings_wifi_scan_on_exit(void *context) {
  SatTrackApp *app = context;
  furi_thread_join(app->scan_thread);
  furi_thread_free(app->scan_thread);
  app->scan_thread = NULL;
}

// ============================================================================
// SCENE: Wi-Fi Scan Results
// ============================================================================

static void sattrack_scan_result_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;
  if (index < app->scan_count) {
    strncpy(app->settings.wifi_ssid, app->scan_ssids[index], 31);
    // Go to Password scene
    scene_manager_next_scene(app->scene_manager, SatTrackSceneSettingsWifiPass);
  }
}

void sattrack_scene_settings_wifi_scan_results_on_enter(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Select Network");

  if (app->scan_count == 0) {
    submenu_add_item(app->submenu, "[No Networks Found]", 0, NULL, app);
  } else {
    for (int i = 0; i < app->scan_count; i++) {
      char label[64];
      snprintf(label, sizeof(label), "%s (%ddBm)", app->scan_ssids[i],
               app->scan_rssis[i]);
      submenu_add_item(app->submenu, label, i, sattrack_scan_result_callback,
                       app);
    }
  }
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_settings_wifi_scan_results_on_event(
    void *context, SceneManagerEvent event) {
  SatTrackApp *app = context;
  if (event.type == SceneManagerEventTypeBack) {
    // Go back to Settings (skip Scan scene)
    scene_manager_search_and_switch_to_previous_scene(app->scene_manager,
                                                      SatTrackSceneSettings);
    return true;
  }
  return false;
}

void sattrack_scene_settings_wifi_scan_results_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
}

// ============================================================================
// SCENE: Satellites (catalog picker)
// ============================================================================

// Submenu index encoding:
//   0..(CATALOG_COUNT-1)               -> catalog entry toggle
//   CATALOG_COUNT..CATALOG_COUNT+N-1   -> custom entry (click removes)
//   SATELLITES_ADD_CUSTOM_INDEX        -> open the add-custom scene
#define SATELLITES_ADD_CUSTOM_INDEX 0xFE

static void sattrack_satellites_callback(void *context, uint32_t index);

static void sattrack_satellites_populate(SatTrackApp *app) {
  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Satellites");

  char label[40];
  for (uint8_t i = 0; i < SATTRACK_CATALOG_COUNT; i++) {
    snprintf(label, sizeof(label), "[%c] %s",
             app->catalog_enabled[i] ? 'X' : ' ',
             SATTRACK_CATALOG[i].display);
    submenu_add_item(app->submenu, label, i, sattrack_satellites_callback, app);
  }
  for (uint8_t i = 0; i < app->custom_count; i++) {
    snprintf(label, sizeof(label), "[X] #%lu",
             (unsigned long)app->custom_norads[i]);
    submenu_add_item(app->submenu, label,
                     (uint32_t)(SATTRACK_CATALOG_COUNT + i),
                     sattrack_satellites_callback, app);
  }
  submenu_add_item(app->submenu, "+ Add NORAD ID", SATELLITES_ADD_CUSTOM_INDEX,
                   sattrack_satellites_callback, app);
}

static void sattrack_satellites_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;

  if (index == SATELLITES_ADD_CUSTOM_INDEX) {
    scene_manager_next_scene(app->scene_manager,
                             SatTrackSceneSatellitesAddCustom);
    return;
  }

  if (index < SATTRACK_CATALOG_COUNT) {
    app->catalog_enabled[index] = !app->catalog_enabled[index];
  } else {
    // Tap on a custom entry removes it (no separate delete UX).
    uint8_t custom_idx = (uint8_t)(index - SATTRACK_CATALOG_COUNT);
    if (custom_idx < app->custom_count) {
      for (uint8_t i = custom_idx; i + 1 < app->custom_count; i++) {
        app->custom_norads[i] = app->custom_norads[i + 1];
      }
      app->custom_count--;
    }
  }

  uint32_t selected = submenu_get_selected_item(app->submenu);
  sattrack_satellites_populate(app);
  submenu_set_selected_item(app->submenu, selected);
}

void sattrack_scene_satellites_on_enter(void *context) {
  SatTrackApp *app = context;
  sattrack_satellites_populate(app);
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_satellites_on_event(void *context, SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_satellites_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
  sattrack_save_state(app);
}

// ============================================================================
// SCENE: Satellites — Add Custom NORAD ID
// ============================================================================

static void sattrack_satellites_add_custom_callback(void *context) {
  SatTrackApp *app = context;
  uint32_t norad = (uint32_t)strtoul(app->text_buffer, NULL, 10);
  if (norad > 0 && norad < 1000000u &&
      app->custom_count < SATTRACK_MAX_CUSTOM) {
    // Reject duplicates (catalog or custom).
    bool already = false;
    for (uint8_t i = 0; i < SATTRACK_CATALOG_COUNT; i++) {
      if (SATTRACK_CATALOG[i].norad_id == norad) {
        already = true;
        break;
      }
    }
    for (uint8_t i = 0; !already && i < app->custom_count; i++) {
      if (app->custom_norads[i] == norad) {
        already = true;
        break;
      }
    }
    if (!already) {
      app->custom_norads[app->custom_count++] = norad;
    }
  }
  scene_manager_previous_scene(app->scene_manager);
}

void sattrack_scene_satellites_add_custom_on_enter(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
  text_input_set_header_text(app->text_input, "NORAD catalog number");
  app->text_buffer[0] = '\0';
  text_input_set_result_callback(
      app->text_input, sattrack_satellites_add_custom_callback, app,
      app->text_buffer, sizeof(app->text_buffer), true);
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewTextInput);
}

bool sattrack_scene_satellites_add_custom_on_event(void *context,
                                                   SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_satellites_add_custom_on_exit(void *context) {
  SatTrackApp *app = context;
  text_input_reset(app->text_input);
}

// ============================================================================
// SCENE: Live Track — sat picker
// ============================================================================

static void sattrack_live_track_pick_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;
  if (index >= SATTRACK_MAX_SATELLITES || !app->tle_elements_valid[index]) {
    return;
  }
  app->live_track_tle_index = (uint8_t)index;
  app->live_track_have_data = false;
  scene_manager_next_scene(app->scene_manager, SatTrackSceneLiveTrack);
}

void sattrack_scene_live_track_pick_on_enter(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Live Track");

  uint8_t shown = 0;
  for (uint8_t i = 0; i < app->tle_cache_count; i++) {
    if (!app->tle_elements_valid[i]) continue;
    submenu_add_item(app->submenu, app->tle_cache[i].name, i,
                     sattrack_live_track_pick_callback, app);
    shown++;
  }
  if (shown == 0) {
    submenu_add_item(app->submenu, "Sync first — no TLEs", 0xFF, NULL, app);
  }
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_live_track_pick_on_event(void *context,
                                             SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_live_track_pick_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
}

// ============================================================================
// SCENE: Live Track — actual tracking
// ============================================================================

#define LIVE_TRACK_TICK_MS 250

// Propagate the selected sat and stash the angles where the draw callback
// can pick them up. Runs on the Furi timer task, so we go through
// with_view_model to take the locking we'd want for any cross-thread write
// (the model is "lock-free" — the mutate-then-commit pattern is still the
// right way to trigger a redraw via the view dispatcher).
static void sattrack_live_track_timer_cb(void *context) {
  SatTrackApp *app = context;
  if (!app->tle_elements_valid[app->live_track_tle_index]) {
    return;
  }

  Sgp4Observer obs = {app->location.latitude, app->location.longitude,
                      app->location.altitude};
  uint32_t now = sattrack_now_unix(app);
  if (now == 0) {
    now = furi_hal_rtc_get_timestamp();
  }
  Sgp4LookAngles a;
  if (sgp4_compute_now(&app->tle_elements[app->live_track_tle_index], &obs,
                       now, &a)) {
    app->live_track_angles = a;
    app->live_track_have_data = true;
  }

  // While listening: retune to the live Doppler-shifted frequency and read
  // the latest RSSI. CC1101 stays in RX between ticks.
  if (app->live_track_listening) {
    const CatalogEntry *e = sattrack_live_track_catalog(app);
    if (e && e->downlink_hz > 0) {
      uint32_t freq = sattrack_doppler_rx_hz(app, e->downlink_hz);
      if (freq > 0 && furi_hal_subghz_is_frequency_valid(freq)) {
        furi_hal_subghz_set_frequency(freq);
        app->live_track_listen_hz = freq;
      }
    }
    app->live_track_rssi = (int)furi_hal_subghz_get_rssi();
  }

  with_view_model(app->live_track_view, LiveTrackModel * m, { UNUSED(m); },
                  true);
}

// Compute the Doppler-shifted downlink frequency at the current rangeRate.
static uint32_t sattrack_doppler_rx_hz(const SatTrackApp *app,
                                       uint32_t f_emitted) {
  double rr = app->live_track_angles.rangeRate;
  double f = (double)f_emitted * (1.0 - rr / SGP4_LIGHT_SPEED_KMS);
  if (f < 1.0) return 0;
  return (uint32_t)f;
}

// Begin tuning the CC1101 to the live Doppler frequency. Returns false if
// the band is rejected by the firmware (regional restriction etc.).
static bool sattrack_listen_start(SatTrackApp *app, uint32_t freq) {
  if (!furi_hal_subghz_is_frequency_valid(freq)) {
    FURI_LOG_W(TAG, "Frequency %lu out of CC1101 range/region",
               (unsigned long)freq);
    return false;
  }
  furi_hal_subghz_reset();
  furi_hal_subghz_idle();
  furi_hal_subghz_set_frequency_and_path(freq);
  furi_hal_subghz_rx();
  app->live_track_listening = true;
  app->live_track_listen_hz = freq;
  return true;
}

static void sattrack_listen_stop(SatTrackApp *app) {
  if (!app->live_track_listening) return;
  furi_hal_subghz_idle();
  furi_hal_subghz_sleep();
  app->live_track_listening = false;
  app->live_track_rssi = -120;
}

// Catalog entry for the currently tracked sat (NULL if not in catalog or
// no sat selected). Phase E/F use this for radio frequencies.
static const CatalogEntry *sattrack_live_track_catalog(SatTrackApp *app) {
  if (app->live_track_tle_index >= app->tle_cache_count) return NULL;
  uint32_t norad = app->tle_cache[app->live_track_tle_index].norad_id;
  if (norad == 0) return NULL;
  return sat_catalog_lookup(norad);
}

static bool sattrack_live_track_input(InputEvent *event, void *context) {
  SatTrackApp *app = context;
  const CatalogEntry *e = sattrack_live_track_catalog(app);
  if (!e || e->downlink_hz == 0) {
    return false; // No Doppler/listen actions available for this sat.
  }

  if (event->type == InputTypeShort && event->key == InputKeyOk) {
    app->live_track_show_doppler = !app->live_track_show_doppler;
    with_view_model(app->live_track_view, LiveTrackModel * m, { UNUSED(m); },
                    true);
    return true;
  }

  if (event->type == InputTypeLong && event->key == InputKeyOk) {
    // Long-press OK toggles CC1101 listen mode at the live Doppler frequency.
    if (app->live_track_listening) {
      sattrack_listen_stop(app);
    } else {
      uint32_t freq = sattrack_doppler_rx_hz(app, e->downlink_hz);
      if (freq > 0) {
        sattrack_listen_start(app, freq);
      }
    }
    with_view_model(app->live_track_view, LiveTrackModel * m, { UNUSED(m); },
                    true);
    return true;
  }
  return false;
}

static void sattrack_live_track_draw(Canvas *canvas, void *model_ptr) {
  LiveTrackModel *m = model_ptr;
  SatTrackApp *app = m->app;

  canvas_clear(canvas);
  canvas_set_color(canvas, ColorBlack);

  const char *name = (app->live_track_tle_index < app->tle_cache_count)
                         ? app->tle_cache[app->live_track_tle_index].name
                         : "?";

  canvas_set_font(canvas, FontPrimary);
  canvas_draw_str(canvas, 2, 10, name);

  // Mode indicator in the top-right when Doppler is available.
  const CatalogEntry *cat = sattrack_live_track_catalog(app);
  canvas_set_font(canvas, FontSecondary);
  if (cat && cat->downlink_hz > 0) {
    const char *tag = app->live_track_listening
                          ? "RX"
                          : (app->live_track_show_doppler ? "DOP" : "AZ/EL");
    canvas_draw_str_aligned(canvas, 126, 10, AlignRight, AlignBottom, tag);
  }

  if (!app->live_track_have_data) {
    canvas_draw_str(canvas, 2, 32, "computing...");
    return;
  }

  char buf[40];
  if (app->live_track_show_doppler && cat && cat->downlink_hz > 0) {
    double rr = app->live_track_angles.rangeRate;
    // f_observed = f_emitted * (1 - rangeRate / c) on the downlink.
    double rx = (double)cat->downlink_hz * (1.0 - rr / SGP4_LIGHT_SPEED_KMS);
    snprintf(buf, sizeof(buf), "RX %.4f", rx / 1.0e6);
    canvas_draw_str(canvas, 2, 24, buf);

    if (cat->uplink_hz > 0) {
      // Operator transmits at f_emitted * (1 + rangeRate / c) to land on
      // the sat's nominal uplink.
      double tx = (double)cat->uplink_hz * (1.0 + rr / SGP4_LIGHT_SPEED_KMS);
      snprintf(buf, sizeof(buf), "TX %.4f", tx / 1.0e6);
      canvas_draw_str(canvas, 2, 36, buf);
    } else {
      canvas_draw_str(canvas, 2, 36, "TX  --");
    }

    snprintf(buf, sizeof(buf), "%+.2f km/s", rr);
    canvas_draw_str(canvas, 2, 48, buf);
    snprintf(buf, sizeof(buf), "El %3d", (int)app->live_track_angles.elevation);
    canvas_draw_str(canvas, 2, 60, buf);
  } else {
    snprintf(buf, sizeof(buf), "Az %3d", (int)app->live_track_angles.azimuth);
    canvas_draw_str(canvas, 2, 24, buf);
    snprintf(buf, sizeof(buf), "El %3d", (int)app->live_track_angles.elevation);
    canvas_draw_str(canvas, 2, 36, buf);
    snprintf(buf, sizeof(buf), "%d km", (int)app->live_track_angles.range);
    canvas_draw_str(canvas, 2, 48, buf);
    snprintf(buf, sizeof(buf), "%+.1f km/s",
             (double)app->live_track_angles.rangeRate);
    canvas_draw_str(canvas, 2, 60, buf);
  }

  // Right side: compass arrow normally, but listen-mode shows the RSSI bar
  // + actual tuned frequency so the radio integration is visible.
  if (app->live_track_listening) {
    canvas_draw_str_aligned(canvas, 96, 24, AlignCenter, AlignTop, "Listen");
    char fbuf[20];
    snprintf(fbuf, sizeof(fbuf), "%.4f", (double)app->live_track_listen_hz /
                                             1.0e6);
    canvas_draw_str_aligned(canvas, 96, 34, AlignCenter, AlignTop, fbuf);

    // RSSI bar: range roughly -120..-20 dBm -> 0..50px wide.
    int rssi = app->live_track_rssi;
    int filled = rssi + 120;
    if (filled < 0) filled = 0;
    if (filled > 50) filled = 50;
    canvas_draw_frame(canvas, 70, 50, 52, 8);
    canvas_draw_box(canvas, 71, 51, filled, 6);
    snprintf(fbuf, sizeof(fbuf), "%d dBm", rssi);
    canvas_draw_str_aligned(canvas, 96, 64, AlignCenter, AlignBottom, fbuf);
  } else {
    const int cx = 96, cy = 36, r = 20;
    canvas_draw_circle(canvas, cx, cy, r);
    canvas_draw_str_aligned(canvas, cx, cy - r - 1, AlignCenter, AlignBottom,
                            "N");

    if (app->live_track_angles.elevation > 0) {
      double az_rad = app->live_track_angles.azimuth * (M_PI / 180.0);
      int ex = cx + (int)(r * sin(az_rad) + 0.5);
      int ey = cy - (int)(r * cos(az_rad) + 0.5);
      canvas_draw_line(canvas, cx, cy, ex, ey);
      canvas_draw_disc(canvas, ex, ey, 2);
    } else {
      canvas_draw_str_aligned(canvas, cx, cy, AlignCenter, AlignCenter,
                              "below");
    }
  }
}

void sattrack_scene_live_track_on_enter(void *context) {
  SatTrackApp *app = context;
  app->live_track_have_data = false;
  // Scene state == 1 means we were entered from the Radio menu and want
  // to start in Doppler-frequency mode. State 0 (default) starts in AZ/EL.
  uint32_t state =
      scene_manager_get_scene_state(app->scene_manager, SatTrackSceneLiveTrack);
  app->live_track_show_doppler = (state == 1);
  app->live_track_listening = false;
  app->live_track_rssi = -120;
  app->live_track_listen_hz = 0;

  if (!app->live_track_timer) {
    app->live_track_timer = furi_timer_alloc(
        sattrack_live_track_timer_cb, FuriTimerTypePeriodic, app);
  }
  // Kick once immediately so the screen isn't blank for the first tick.
  sattrack_live_track_timer_cb(app);
  furi_timer_start(app->live_track_timer, LIVE_TRACK_TICK_MS);

  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewLiveTrack);
}

bool sattrack_scene_live_track_on_event(void *context, SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_live_track_on_exit(void *context) {
  SatTrackApp *app = context;
  if (app->live_track_timer) {
    furi_timer_stop(app->live_track_timer);
  }
  if (app->live_track_listening) {
    sattrack_listen_stop(app);
  }
}

// ============================================================================
// SCENE: Radio — pick a ham satellite to track in Doppler / Listen mode
// ============================================================================

static void sattrack_radio_pick_callback(void *context, uint32_t index) {
  SatTrackApp *app = context;
  if (index >= SATTRACK_MAX_SATELLITES) return;
  if (!app->tle_elements_valid[index]) return;
  app->live_track_tle_index = (uint8_t)index;
  app->live_track_have_data = false;
  // State == 1 -> Live Track scene starts in Doppler-frequency mode.
  scene_manager_set_scene_state(app->scene_manager, SatTrackSceneLiveTrack, 1);
  scene_manager_next_scene(app->scene_manager, SatTrackSceneLiveTrack);
}

void sattrack_scene_radio_pick_on_enter(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
  submenu_set_header(app->submenu, "Radio");

  uint8_t shown = 0;
  for (uint8_t i = 0; i < app->tle_cache_count; i++) {
    if (!app->tle_elements_valid[i]) continue;
    const CatalogEntry *e = sat_catalog_lookup(app->tle_cache[i].norad_id);
    if (!e || e->downlink_hz == 0) continue;
    submenu_add_item(app->submenu, app->tle_cache[i].name, i,
                     sattrack_radio_pick_callback, app);
    shown++;
  }
  if (shown == 0) {
    submenu_add_item(app->submenu, "No ham sats — sync first", 0xFF, NULL,
                     app);
  }
  view_dispatcher_switch_to_view(app->view_dispatcher, SatTrackViewSubmenu);
}

bool sattrack_scene_radio_pick_on_event(void *context, SceneManagerEvent event) {
  UNUSED(context);
  UNUSED(event);
  return false;
}

void sattrack_scene_radio_pick_on_exit(void *context) {
  SatTrackApp *app = context;
  submenu_reset(app->submenu);
}
