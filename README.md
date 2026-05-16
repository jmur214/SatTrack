# SatTrack - Flipper Zero Satellite Pass Tracker

**SatTrack** is a Flipper Zero application that notifies you about upcoming satellite passes overhead. It uses the Flipper Wi-Fi Dev Board (ESP32-S2) for internet access to fetch orbital data (TLE) and sync time via NTP.

## Features

- **Manual Location Entry** - Input your latitude, longitude, and altitude. Values persist across launches.
- **Wi-Fi Setup On Device** - Scan for networks, pick one, enter the password — all from the Flipper. No need to rebuild firmware.
- **Satellite Tracking** - ISS, Tiangong, Hubble Space Telescope (extendable in `esp32_firmware/src/config.h`).
- **TLE Fetching** - Automatic TLE updates from CelesTrak over HTTPS.
- **NTP Time Sync** - Accurate UTC from `pool.ntp.org` / `time.nist.gov` / `time.google.com`.
- **SGP4 Pass Prediction** - Runs on the ESP32-S2; pre-computed passes are streamed to the Flipper.
- **Pre-Pass Notifications** - Configurable sound, vibration, and LED alerts that fire `lead_time_min` minutes before each pass.
- **Offline Demo Mode** - With the Wi-Fi board missing, the Flipper falls back to demo passes so the UI is still walkable.

### Phase 2 (scaffolded, disabled by default)
- **Wi-Fi Geolocation** - Auto-locate using nearby APs. Requires an API key; see `FEATURE_WIFI_GEOLOCATION` in `esp32_firmware/src/config.h`.

---

## Hardware Requirements

1. **Flipper Zero** - Main device running the app
2. **Flipper Wi-Fi Dev Board** (ESP32-S2) - For Wi-Fi connectivity

## Installation

### Flipper Zero App

#### Option 1: Using ufbt (Recommended)

```bash
cd flipper_app

# Install/update ufbt SDK
ufbt update

# Build the app
ufbt

# Deploy and run (with Flipper connected via USB)
ufbt launch
```

#### Option 2: Using fbt (From Firmware Source)

```bash
# From your Flipper firmware source root
./fbt fap_sattrack
```

The compiled `.fap` file will be in the `dist` folder. Copy it to your Flipper's SD card under `apps/GPIO/`.

### ESP32-S2 Firmware

1. **Install PlatformIO** (if not already installed):
   ```bash
   pip install platformio
   ```

2. **(Optional) Set default Wi-Fi credentials**:

   You can configure Wi-Fi entirely from the Flipper UI (Settings → Set Wi-Fi). If you'd rather hard-code defaults for the very first boot, edit `esp32_firmware/src/config.h`:
   ```cpp
   #define WIFI_SSID "your_wifi_network"
   #define WIFI_PASSWORD "your_wifi_password"
   ```
   Credentials received over UART always take precedence at runtime and persist on the Flipper.

3. **Build and Flash**:
   ```bash
   cd esp32_firmware
   
   # Build
   pio run
   
   # Flash (connect ESP32-S2 via USB-C, hold BOOT button if needed)
   pio run -t upload
   
   # IMPORTANT: If upload says "Hash of data verified" but ends with "Error 1", 
   # it succeeded! Just press the physical RESET button on the ESP32 to start it.

   # Monitor serial output (optional, for debugging)
   pio device monitor
   ```

---

## Usage

### Initial Setup

1. **Connect the Wi-Fi Dev Board** to your Flipper Zero.
2. **Launch SatTrack** from the Flipper menu (GPIO → SatTrack).
3. **Set your location**:
   - Go to **Location**
   - Enter your **Latitude** (e.g., `41.8781` for Chicago)
   - Enter your **Longitude** (e.g., `-87.6298` for Chicago)
   - Optionally enter **Altitude** in meters
   - Values are saved to the SD card automatically.
4. **Set Wi-Fi** (Settings → Set Wi-Fi):
   - Pick your network from the scan list and enter the password.
   - Credentials are saved on the Flipper and pushed to the ESP32.
5. **Sync data**: choose **Sync Now** from the main menu. The Flipper waits up to 30 s while the ESP32 syncs NTP, fetches TLEs, runs SGP4, and streams back the next 24 h of passes.
6. **View passes**: choose **Passes** to see what's upcoming.

### Understanding Pass Information

Each pass shows:
- **Satellite Name** (e.g., ISS)
- **Countdown** (e.g., "2h 15m")
- **Max Elevation** (e.g., "67°" - higher is better for viewing)
- **Direction** (e.g., "NW→SE" - where it rises and sets)

Tap a pass for more details:
- **AOS** (Acquisition of Signal) - When it rises above horizon
- **LOS** (Loss of Signal) - When it sets below horizon
- **Duration** - How long the pass lasts

### Settings (configurable from the Flipper UI)

| Setting | Description | Default | Options |
|---------|-------------|---------|---------|
| Min Elevation | Hide passes with a peak below this angle | 10° | 0, 5, 10, 15, 20, 25, 30, 45, 60 |
| Alert Before | Lead time for the pre-pass notification | 10 min | 5, 10, 15, 20, 30, 45, 60 |
| Notifications | Master enable for alerts | On | On / Off |
| Sound | Play tones on alert | On | On / Off |
| Vibration | Vibrate on alert | On | On / Off |
| Set Wi-Fi | Scan + pick + enter password | — | — |

Prediction horizon (24 h) and max-passes-returned (10) are currently fixed in the ESP32 firmware (`esp32_firmware/src/main.cpp::sendPassPredictions`). Min Elevation below 10° is also clamped by the ESP32 floor.

### Offline Mode

If the Wi-Fi Dev Board is missing or unreachable, syncing yields a fixed set of **demo passes** (clearly labelled "Offline (demo)" in the sync result popup). This lets you exercise the UI without hardware; values are not real predictions. Pass caching across power cycles is not implemented.

---

## Protocol Specification

### UART Configuration
- **Baud Rate**: 115200
- **Format**: 8N1
- **Line Ending**: CRLF or LF

### Messages: ESP32 → Flipper

| Message | Format | Example | Description |
|---------|--------|---------|-------------|
| Time | `TIME <unix_epoch>` | `TIME 1737169736` | NTP time sync |
| Pass | `PASS <name> <aos> <los> <max_el> <aos_az> <los_az>` | `PASS ISS 1737170000 1737170600 45.0 270.0 90.0` | Predicted pass |
| Passes Count | `PASSES <count>` | `PASSES 5` | Total prediction count |
| TLE Line 1 | `TLE <sat_id> <line1>` | `TLE ISS 1 25544U 98067A...` | (Legacy) raw TLE |
| TLE Line 2 | `TLE2 <sat_id> <line2>` | `TLE2 ISS 2 25544 51.64...` | (Legacy) raw TLE |
| Complete | `DONE` | `DONE` | Transaction complete |
| Error | `ERR <code> <message>` | `ERR 404 TLE not found` | Error reporting |

### Messages: ESP32 → Flipper (extended)

| Message | Format | Example | Description |
|---------|--------|---------|-------------|
| Network | `NET <rssi> <ssid>` | `NET -52 MyWiFi` | One Wi-Fi network found during scan |
| Ack | `ACK` | `ACK` | Acknowledges WIFI_SSID / WIFI_PASS / LOC |

### Messages: Flipper → ESP32

| Message | Format | Description |
|---------|--------|-------------|
| Request Time | `REQ TIME` | Request NTP time |
| Request TLE | `REQ TLE <sat_id>` | Request specific satellite TLE |
| Request Update | `REQ UPDATE` | Sync time, fetch TLEs, run SGP4, return all passes |
| Request Geo | `REQ GEO` | Request Wi-Fi geolocation (Phase 2 — returns ERR 501) |
| Request Scan | `REQ SCAN` | Scan nearby Wi-Fi networks; ESP32 replies with `NET` lines + `DONE` |
| Set SSID | `WIFI_SSID <ssid>` | Configure Wi-Fi SSID at runtime |
| Set Password | `WIFI_PASS <password>` | Configure Wi-Fi password; triggers ESP32 reconnect |
| Set Location | `LOC <lat> <lon> <alt>` | Observer position used for SGP4 look-angle math |

### Error Codes

| Code | Meaning |
|------|---------|
| 400 | Bad request |
| 404 | Resource not found |
| 408 | Request timeout |
| 500 | Internal error |
| 501 | Not implemented |
| 503 | Network unavailable |

---

## Default Satellites

| ID | Name | NORAD ID |
|----|------|----------|
| ISS | International Space Station | 25544 |
| TIANGONG | Tiangong Space Station | 48274 |
| HST | Hubble Space Telescope | 20580 |

Additional satellites can be added by modifying the `DEFAULT_SATELLITES` array in:
- `flipper_app/models/satellite.h`
- `esp32_firmware/src/config.h`

---

## Phase 2: Wi-Fi Geolocation (Scaffolding)

Phase 2 adds code structure for Wi-Fi-based geolocation but is **disabled by default**.

### Enabling (Future)

1. Set feature flag in both codebases:
   - `flipper_app/sattrack_app.h`: `#define FEATURE_WIFI_GEOLOCATION 1`
   - `esp32_firmware/src/config.h`: `#define FEATURE_WIFI_GEOLOCATION 1`

2. Add API key in ESP32 config:
   ```cpp
   #define GEOLOCATION_API_KEY "your_api_key_here"
   ```

3. Rebuild and flash both firmwares

### How It Would Work

1. ESP32 scans nearby Wi-Fi access points (MAC addresses + signal strength)
2. Sends scan results to geolocation API (Google, Mozilla, etc.)
3. API returns estimated latitude/longitude with accuracy
4. Flipper receives location and uses it for pass predictions

---

## Troubleshooting

### "Wi-Fi Board Not Connected"
- Ensure the Wi-Fi Dev Board is properly seated in the GPIO header
- Check that ESP32 firmware is flashed and running

### "Sync Failed"
- Verify Wi-Fi credentials in `config.h` are correct
- Check that your network has internet access
- Try moving closer to your Wi-Fi router

### No Passes Shown
- Ensure location is set correctly (valid lat/lon)
- Sync time and TLEs from the menu
- Check that satellites are enabled in the Satellites menu

### Time Seems Wrong
- Resync time from the Sync Data menu
- Check GMT_OFFSET in ESP32 config for timezone issues

---

## Technical Details

### Where the math runs
**SGP4 orbital propagation runs on the ESP32-S2**, not on the Flipper. The ESP32 parses TLEs, propagates the orbit, computes look-angles from the observer position the Flipper sent, and streams pre-computed pass records back over UART. The Flipper just displays them and handles countdowns / notifications.

### SGP4 Implementation
The ESP32 uses a simplified SGP4 propagator (`esp32_firmware/src/sgp4_predictor.cpp`) sufficient for predicting LEO satellite passes a day ahead. It is not a full SDP4 (deep-space) implementation; expect ~1–2 km position error over a day.

### Pass Detection Algorithm
The ESP32 steps forward in 1-minute intervals over the prediction horizon and looks for elevation crossings above the threshold. AOS, LOS, max elevation, and azimuth are taken from the boundary samples — accuracy is therefore on the order of ±1 minute on AOS/LOS. Higher resolution is on the wishlist.

### Storage
The Flipper writes a single versioned binary file to its SD card:
- `/ext/apps_data/sattrack/settings.dat` — observer location, alert/elevation settings, Wi-Fi credentials.

Pass predictions and TLEs are intentionally not persisted; they're fetched fresh on every sync.

---

## License

MIT License - See LICENSE file for details.

## Contributing

Contributions are welcome! Please open an issue or pull request.

## Acknowledgments

- [CelesTrak](https://celestrak.org/) for public TLE data
- [Flipper Zero](https://flipperzero.one/) team for the amazing platform
- David Vallado for the SGP4 algorithm reference implementation
