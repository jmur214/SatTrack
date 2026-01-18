# SatTrack Implementation Plan

## Project Overview

**SatTrack** is a Flipper Zero application that notifies users about upcoming satellite passes overhead using publicly available orbital data (TLE). The system consists of two components:

1. **Flipper Zero App (FAP)**: Main application handling UI, SGP4 propagation, pass computation, notifications, and storage
2. **ESP32-S2 Firmware**: Wi-Fi Dev Board firmware for TLE fetching, NTP time sync, and UART communication

---

## Architecture

```
┌─────────────────────────────────────────┐
│           Flipper Zero                  │
│  ┌─────────────────────────────────┐   │
│  │         SatTrack App            │   │
│  │  ┌─────────┐  ┌──────────────┐  │   │
│  │  │   UI    │  │  SGP4 Engine │  │   │
│  │  └────┬────┘  └──────┬───────┘  │   │
│  │       │              │          │   │
│  │  ┌────┴──────────────┴────┐     │   │
│  │  │    Pass Predictor       │     │   │
│  │  └───────────┬────────────┘     │   │
│  │              │                   │   │
│  │  ┌───────────┴────────────┐     │   │
│  │  │  Storage / Persistence │     │   │
│  │  └───────────┬────────────┘     │   │
│  │              │                   │   │
│  │  ┌───────────┴────────────┐     │   │
│  │  │   UART Protocol Layer  │     │   │
│  │  └───────────┬────────────┘     │   │
│  └──────────────┼──────────────────┘   │
└─────────────────┼───────────────────────┘
                  │ UART
┌─────────────────┼───────────────────────┐
│  Wi-Fi Dev Board (ESP32-S2)             │
│  ┌──────────────┴────────────────┐     │
│  │      UART Protocol Layer      │     │
│  └──────────────┬────────────────┘     │
│                 │                       │
│  ┌──────────────┴────────────────┐     │
│  │        Network Handler        │     │
│  ├───────────────────────────────┤     │
│  │  • Wi-Fi Connection           │     │
│  │  • HTTP GET (TLE Fetch)       │     │
│  │  • NTP Time Sync              │     │
│  │  • [Phase 2] Geolocation API  │     │
│  └───────────────────────────────┘     │
└─────────────────────────────────────────┘
```

---

## Phase 1: Full Implementation

### Module Breakdown

#### 1. Flipper Zero Application Structure

```
flipper_app/
├── application.fam           # App manifest
├── sattrack_app.c            # Main entry point
├── sattrack_app.h            # App-wide types and constants
├── icon.png                  # 10x10 app icon
├── images/                   # UI assets
│   ├── satellite.png
│   └── antenna.png
├── scenes/                   # View handlers (screens)
│   ├── scenes.h
│   ├── scene_main_menu.c
│   ├── scene_passes_list.c
│   ├── scene_pass_detail.c
│   ├── scene_location.c
│   ├── scene_satellites.c
│   ├── scene_sync.c
│   └── scene_settings.c
├── views/                    # Custom views
│   ├── pass_list_view.c
│   └── pass_detail_view.c
├── models/                   # Data structures
│   ├── satellite.h
│   ├── tle.h
│   ├── pass.h
│   ├── location.h
│   └── settings.h
├── core/                     # Core logic
│   ├── sgp4.c                # SGP4 propagator
│   ├── sgp4.h
│   ├── pass_predictor.c      # Pass computation
│   ├── pass_predictor.h
│   ├── observer.c            # Observer position/coordinate transforms
│   └── observer.h
├── protocol/                 # UART communication
│   ├── uart_protocol.c
│   ├── uart_protocol.h
│   ├── messages.c
│   └── messages.h
├── storage/                  # Persistence
│   ├── storage_manager.c
│   └── storage_manager.h
├── notification/             # Alert handling
│   ├── notification_manager.c
│   └── notification_manager.h
└── providers/                # Phase 2 scaffolding
    ├── location_provider.h   # Abstract interface
    ├── manual_location.c     # Phase 1 implementation
    └── wifi_geo_location.c   # Phase 2 stub
```

#### 2. ESP32-S2 Firmware Structure

```
esp32_firmware/
├── platformio.ini            # PlatformIO config
├── src/
│   ├── main.cpp              # Entry point
│   ├── wifi_manager.cpp      # Wi-Fi connection
│   ├── wifi_manager.h
│   ├── tle_fetcher.cpp       # HTTP TLE fetching
│   ├── tle_fetcher.h
│   ├── ntp_sync.cpp          # NTP time sync
│   ├── ntp_sync.h
│   ├── uart_protocol.cpp     # UART communication
│   ├── uart_protocol.h
│   ├── config.h              # Wi-Fi creds, endpoints
│   └── geolocation.cpp       # Phase 2 stub
└── lib/                      # Dependencies
```

---

### Detailed Implementation Tasks

#### Task 1.1: Project Setup & Build System

- [ ] Create Flipper app directory structure
- [ ] Create `application.fam` manifest
- [ ] Set up ESP32 PlatformIO project
- [ ] Create build/flash scripts
- [ ] Write initial README

#### Task 1.2: Data Models

- [ ] Define `Location` struct (lat, lon, alt, name)
- [ ] Define `TLE` struct (norad_id, name, line1, line2, epoch)
- [ ] Define `Satellite` struct (id, name, enabled, tle)
- [ ] Define `Pass` struct (satellite, aos_time, los_time, max_el, aos_az, los_az, duration)
- [ ] Define `Settings` struct (elevation_threshold, lead_time, horizon, max_passes)
- [ ] Define `AppState` struct (current location, satellites, passes, settings)

#### Task 1.3: SGP4 Implementation

- [ ] Port/adapt embedded-friendly SGP4 (based on SpaceTrack Report #3)
- [ ] Implement TLE parsing
- [ ] Implement time conversions (Unix epoch <-> Julian date)
- [ ] Implement ECI to ECEF transformation
- [ ] Implement ECEF to topocentric (az/el) transformation
- [ ] Unit tests for propagation accuracy

#### Task 1.4: Pass Predictor

- [ ] Implement coarse pass search (60s steps)
- [ ] Implement fine-grain AOS/LOS refinement (5s steps)
- [ ] Implement max elevation detection
- [ ] Implement direction summary (cardinal directions)
- [ ] Cache computed passes
- [ ] Unit tests for pass detection

#### Task 1.5: UART Protocol (Both Sides)

**Flipper Side:**
- [ ] Initialize UART with dev board
- [ ] Implement message parser (line-based)
- [ ] Handle TIME message
- [ ] Handle TLE/TLE2 messages
- [ ] Handle DONE message
- [ ] Handle ERR message
- [ ] Implement REQ commands
- [ ] Timeout and error handling

**ESP32 Side:**
- [ ] Initialize UART
- [ ] Implement message formatter
- [ ] Parse REQ commands
- [ ] Send TIME/TLE/DONE messages

#### Task 1.6: ESP32 Network Functions

- [ ] Wi-Fi connection (from config)
- [ ] NTP sync and epoch retrieval
- [ ] HTTP GET to CelesTrak
- [ ] TLE parsing from response
- [ ] Error handling and retries

#### Task 1.7: Flipper Storage

- [ ] Implement settings save/load (JSON or binary)
- [ ] Implement location presets save/load
- [ ] Implement TLE cache save/load
- [ ] Implement pass cache save/load
- [ ] Handle storage versioning

#### Task 1.8: Notification System

- [ ] Register notification callback in app lifecycle
- [ ] Check for upcoming passes within lead_time
- [ ] Trigger vibrate/beep sequence
- [ ] Track notified passes (prevent duplicates)
- [ ] Cooldown logic

#### Task 1.9: UI Scenes

**Scene: Main Menu**
- [ ] Menu structure with navigation
- [ ] Options: Upcoming Passes, Location, Satellites, Sync, Settings

**Scene: Passes List**
- [ ] Scrollable list of next N passes
- [ ] Per-pass: satellite name, countdown, max elevation, direction
- [ ] Navigate to detail on select

**Scene: Pass Detail**
- [ ] AOS/LOS times (formatted)
- [ ] Duration
- [ ] Max elevation
- [ ] AOS/LOS azimuth
- [ ] Direction arc visualization

**Scene: Location**
- [ ] Manual lat/lon entry
- [ ] Altitude entry  
- [ ] Save as preset
- [ ] Select from presets
- [ ] [Phase 2] "Auto-locate (Wi-Fi)" button (disabled)

**Scene: Satellites**
- [ ] List of available satellites
- [ ] Toggle enabled/disabled
- [ ] Show last TLE update time

**Scene: Sync**
- [ ] "Sync Now" button
- [ ] Status: connecting, fetching, complete, error
- [ ] Last sync timestamp
- [ ] Offline mode message when no dev board

**Scene: Settings**
- [ ] Elevation threshold slider/input
- [ ] Lead time slider/input
- [ ] Prediction horizon slider/input
- [ ] Max passes display count

**Scene: Debug View**
- [ ] Current epoch
- [ ] Selected location
- [ ] TLE ages
- [ ] Next pass computed values

#### Task 1.10: Integration & Testing

- [ ] End-to-end flow test
- [ ] Offline mode verification
- [ ] Notification timing verification
- [ ] Multi-satellite handling
- [ ] Edge cases (no passes in horizon, invalid TLE, etc.)

---

### Protocol Specification (Phase 1)

#### Message Format
- Line-terminated ASCII messages (CRLF or LF)
- Maximum line length: 256 bytes
- UTF-8 compatible

#### Messages: ESP32 → Flipper

```
TIME <unix_epoch>
  Example: TIME 1737169736

TLE <sat_id> <line1_69_chars>
  Example: TLE ISS 1 25544U 98067A   24018.50000000  .00016717  00000-0  10270-3 0  9993

TLE2 <sat_id> <line2_69_chars>
  Example: TLE2 ISS 2 25544  51.6416 208.0000 0007417  35.0000 325.1000 15.50000000000000

DONE
  Indicates end of response

ERR <code> <message>
  Example: ERR 404 TLE not found
  Example: ERR 500 Network timeout
```

#### Messages: Flipper → ESP32

```
REQ TIME
  Request current Unix epoch

REQ TLE <sat_id>
  Request TLE for specific satellite

REQ UPDATE
  Request time + all enabled satellite TLEs

WIFI_SSID <ssid>
  Set Wi-Fi SSID (optional config)

WIFI_PASS <password>
  Set Wi-Fi password (optional config)
```

#### Error Codes

| Code | Meaning |
|------|---------|
| 400  | Bad request |
| 404  | Resource not found |
| 408  | Request timeout |
| 500  | Internal error |
| 503  | Network unavailable |

---

### Default Satellite List (Phase 1)

| ID | Name | NORAD ID | TLE Source |
|----|------|----------|------------|
| ISS | Intl Space Station | 25544 | CelesTrak stations |
| TIANGONG | Tiangong | 48274 | CelesTrak stations |
| HST | Hubble Space Telescope | 20580 | CelesTrak science |

---

### TLE Data Source

**CelesTrak API Endpoint:**
```
https://celestrak.org/NORAD/elements/gp.php?CATNR=25544&FORMAT=TLE
```

For multiple satellites (stations group):
```
https://celestrak.org/NORAD/elements/gp.php?GROUP=stations&FORMAT=TLE
```

---

### Default Settings

| Setting | Default Value | Range |
|---------|---------------|-------|
| Elevation Threshold | 10° | 0-90° |
| Lead Time | 10 minutes | 1-60 minutes |
| Prediction Horizon | 24 hours | 1-72 hours |
| Max Passes Display | 10 | 1-50 |
| Location Presets | 5 | - |

---

## Phase 2: Scaffolding (Disabled by Default)

### Additional Protocol Messages

```
# ESP32 → Flipper
LOC <lat> <lon> <accuracy_m>
  Example: LOC 41.8781 -87.6298 25.5

# Flipper → ESP32
REQ GEO
  Request Wi-Fi geolocation scan
```

### Location Provider Abstraction

```c
// location_provider.h
typedef enum {
    LOCATION_PROVIDER_MANUAL,
    LOCATION_PROVIDER_WIFI_GEO,  // Phase 2
    LOCATION_PROVIDER_GPS,       // Future
} LocationProviderType;

typedef struct {
    LocationProviderType type;
    bool available;
    Location (*get_location)(void* context);
    void (*request_update)(void* context);
} LocationProvider;
```

### Feature Flag

```c
// config.h
#define FEATURE_WIFI_GEOLOCATION 0  // Set to 1 to enable Phase 2
```

### UI Placeholders

- Location screen: "Auto-locate (Wi-Fi)" button shown but grayed out
- Tooltip: "Coming soon - requires API key configuration"

### API Key Storage Placeholder

```c
// settings.h (Phase 2 extension)
typedef struct {
    // ... Phase 1 settings ...
    
    // Phase 2 - Geolocation
    char geolocation_api_key[64];  // Empty = disabled
    bool wifi_geo_enabled;         // Default: false
} Settings;
```

---

## Build & Flash Instructions

### Flipper Zero App

```bash
# Option 1: Using ufbt
cd flipper_app
ufbt update  # Get latest SDK
ufbt         # Build
ufbt launch  # Deploy and run

# Option 2: Using fbt (from firmware source)
./fbt fap_sattrack
```

### ESP32-S2 Firmware

```bash
cd esp32_firmware
# Install PlatformIO if needed
pip install platformio

# Build
pio run

# Flash (connect ESP32-S2 via USB)
pio run -t upload

# Monitor serial
pio device monitor
```

### Configuration (Phase 1)

Edit `esp32_firmware/src/config.h`:
```cpp
#define WIFI_SSID "your_network"
#define WIFI_PASS "your_password"
```

---

## Testing Checklist

### Unit Tests
- [ ] TLE parsing
- [ ] Julian date conversion
- [ ] SGP4 propagation (compare to reference)
- [ ] Coordinate transformations
- [ ] Pass detection algorithm
- [ ] Protocol message parsing

### Integration Tests
- [ ] ESP32 Wi-Fi connection
- [ ] TLE fetch from CelesTrak
- [ ] NTP time sync
- [ ] UART bidirectional communication
- [ ] Full sync workflow
- [ ] Notification trigger timing

### Manual Tests
- [ ] UI navigation flow
- [ ] Location preset save/load
- [ ] Settings persistence
- [ ] Offline mode behavior
- [ ] Pass countdown accuracy
- [ ] Multi-satellite passes

---

## Acceptance Criteria Checklist (Phase 1)

- [ ] User can enter manual lat/lon coordinates
- [ ] User can save and select location presets
- [ ] App syncs time via ESP32/NTP
- [ ] App fetches ISS TLE via ESP32
- [ ] TLEs are stored persistently
- [ ] App computes next 24h passes for ISS
- [ ] Passes displayed with countdown, elevation, direction
- [ ] App sends notification at configured lead time
- [ ] App works with cached data when Wi-Fi board removed
- [ ] Debug view shows current state information

---

## Risk Mitigation

| Risk | Mitigation |
|------|------------|
| SGP4 accuracy | Use validated implementation, compare to space-track reference |
| Memory constraints | Static allocation, limit satellite/pass counts |
| UART reliability | Timeouts, checksums (optional), retries |
| TLE freshness | Show age warning, auto-refresh suggestion |
| Time drift | Recommend sync before critical observations |

---

## Timeline Estimate

| Phase | Component | Estimated Effort |
|-------|-----------|------------------|
| 1.1 | Project setup | 2 hours |
| 1.2 | Data models | 2 hours |
| 1.3 | SGP4 engine | 6 hours |
| 1.4 | Pass predictor | 4 hours |
| 1.5 | UART protocol | 4 hours |
| 1.6 | ESP32 network | 4 hours |
| 1.7 | Storage | 3 hours |
| 1.8 | Notifications | 2 hours |
| 1.9 | UI scenes | 8 hours |
| 1.10 | Integration/testing | 4 hours |
| **Total Phase 1** | | **~39 hours** |
| 2.x | Phase 2 scaffolding | 4 hours |
| **Total** | | **~43 hours** |

---

*Implementation will proceed with Phase 1 first, pause for feedback, then add Phase 2 scaffolding.*
