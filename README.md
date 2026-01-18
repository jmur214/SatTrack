# SatTrack - Flipper Zero Satellite Pass Tracker

<p align="center">
  <img src="flipper_app/icon.png" alt="SatTrack Icon" width="100">
</p>

**SatTrack** is a Flipper Zero application that notifies you about upcoming satellite passes overhead. It uses the Flipper Wi-Fi Dev Board (ESP32-S2) for internet access to fetch orbital data (TLE) and sync time via NTP.

## Features

### Phase 1 (Fully Implemented)
- **Manual Location Entry** - Input your latitude, longitude, and altitude
- **Location Presets** - Save up to 5 location presets (Home, Work, etc.)
- **Satellite Tracking** - Track ISS, Tiangong, Hubble Space Telescope (expandable)
- **TLE Fetching** - Automatic TLE updates from CelesTrak via Wi-Fi
- **NTP Time Sync** - Accurate time from network servers
- **Pass Prediction** - SGP4 orbital propagation for accurate pass times
- **Notifications** - Vibration/sound alerts before passes
- **Offline Mode** - Works with cached data when Wi-Fi board is disconnected

### Phase 2 (Scaffolding Only)
- **Wi-Fi Geolocation** - Auto-locate using nearby Wi-Fi networks (disabled, requires API key)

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

2. **Configure Wi-Fi credentials**:
   
   Edit `esp32_firmware/src/config.h`:
   ```cpp
   #define WIFI_SSID "your_wifi_network"
   #define WIFI_PASSWORD "your_wifi_password"
   ```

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

1. **Connect the Wi-Fi Dev Board** to your Flipper Zero
2. **Launch SatTrack** from the Flipper menu (GPIO → SatTrack)
3. **Set your location**:
   - Go to **Location** menu
   - Enter your **Latitude** (e.g., 41.8781 for Chicago)
   - Enter your **Longitude** (e.g., -87.6298 for Chicago)
   - Optionally enter **Altitude** in meters
   - **Save as Preset** for future use
4. **Sync data**:
   - Go to **Sync Data** menu
   - The app will fetch current time and TLE data
5. **View passes**:
   - Go to **Upcoming Passes** to see next satellite passes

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

### Settings

| Setting | Description | Default |
|---------|-------------|---------|
| Min Elevation | Ignore passes below this angle | 10° |
| Lead Time | How early to notify before pass | 10 min |
| Predict Ahead | How far to look for passes | 24 hours |
| Max Passes | Number of passes to display | 10 |
| Notifications | Enable/disable alerts | ON |
| Vibration | Vibrate on alert | ON |
| Sound | Beep on alert | ON |

### Offline Mode

If the Wi-Fi Dev Board is disconnected:
- The app continues to work with cached TLE data
- Pass predictions remain accurate for ~1-2 weeks
- "Sync Data" shows a message to connect the board for updates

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

### Messages: Flipper → ESP32

| Message | Format | Description |
|---------|--------|-------------|
| Request Time | `REQ TIME` | Request NTP time |
| Request TLE | `REQ TLE <sat_id>` | Request specific satellite TLE |
| Request Update | `REQ UPDATE` | Request time + calculate new pass predictions |
| Request Geo | `REQ GEO` | Request Wi-Fi geolocation (Phase 2) |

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

## Debug View

The Debug Info screen shows:
- Current UTC time
- Location status and coordinates
- TLE validity and age
- Number of passes found
- Next pass information
- UART connection status

---

## Technical Details

### SGP4 Implementation
The app uses the SGP4 (Simplified General Perturbations 4) model for orbital propagation. This is the standard algorithm for predicting satellite positions from TLE data, providing accuracy within ~1 km for typical prediction horizons.

### Pass Detection Algorithm
1. **Coarse Search**: Steps through time in 60-second intervals looking for elevation threshold crossings
2. **Fine Refinement**: Uses binary search with 1-second resolution to find precise AOS/LOS times
3. **Max Elevation**: Ternary search finds the peak elevation during each pass

### Storage
Data is persisted to the Flipper's SD card:
- `/ext/apps_data/sattrack/settings.dat` - User settings
- `/ext/apps_data/sattrack/locations.dat` - Location presets
- `/ext/apps_data/sattrack/satellites.dat` - Satellite configs + TLEs
- `/ext/apps_data/sattrack/passes.dat` - Cached pass predictions

---

## License

MIT License - See LICENSE file for details.

## Contributing

Contributions are welcome! Please open an issue or pull request.

## Acknowledgments

- [CelesTrak](https://celestrak.org/) for public TLE data
- [Flipper Zero](https://flipperzero.one/) team for the amazing platform
- David Vallado for the SGP4 algorithm reference implementation
