# Smart Hairclip Display

![Platform](https://img.shields.io/badge/MCU-ESP32--C3%20SuperMini-blue?style=flat-square)
![Display](https://img.shields.io/badge/Display-1.28%22%20GC9A01%20240x240-ff69b4?style=flat-square)
![Storage](https://img.shields.io/badge/FS-LittleFS-orange?style=flat-square)
![Material](https://img.shields.io/badge/Enclosure-PETG%203D%20Printed-lightgrey?style=flat-square)
[![License](https://img.shields.io/badge/License-MIT-green?style=flat-square)](LICENSE)

> *A Christmas gift built with both heart and engineering discipline.*  
> A lightweight (~27–28 g) wearable smart hairclip featuring a **240×240 circular IPS display**, wireless media management via an embedded **SoftAP Web App**, and **in-browser photo, GIF, and video-to-MJPEG conversion**—powered by an **ESP32-C3 SuperMini** and a **300mAh Li-Po** cell.

| Front View (Active Display) | Back View (Hairclip & Enclosure) |
| :---: | :---: |
| <img src="docs/front.jpg" alt="Smart Hairclip Front View" width="260"/> | <img src="docs/back.jpg" alt="Smart Hairclip Back View" width="260"/> |

---

## Story Behind `192.168.13.14`

When configuration mode is enabled, the device hosts its captive-style web portal at **`http://192.168.13.14`**.  
In Chinese internet slang, **1314** (*yī sān yī sì* / 一生一世) sounds like *"one life, one world"* — meaning **"forever and always"**.

---

## Key Features

### Wireless Web App (Zero App Install)
- **Standalone SoftAP (`SSID: Hairclip`):** Hosts a responsive soft-pink & white web interface directly from flash memory.
- **Interactive Circular Framing:** Drag, zoom (`0.5x–3.0x`), and rotate (`0°–360°`) photos or video frames inside a live 240×240 circular preview.
- **Browser-Side Video & GIF Transcoding:** Converts `.mp4`, `.mov`, `.webm`, and animated `.gif` (`ImageDecoder` API) directly on your phone into a custom lightweight **MJPEG (`MJPK`)** binary stream before uploading—no heavy processing needed on the microcontroller.
- **Live Display & Library Controls:**
  - Brightness slider (`10%–100%`, default `55%`) with smooth boot fade-in.
  - Screen orientation (`0°`, `90°`, `180°`, `270°`) so it can be worn on either side of the head.
  - Playback mode: **Single Item** or **Slideshow** (`10s / 20s / 30s / 1m / 5m`).
  - Media library management (switch active item, delete files, real-time LittleFS capacity readout).

### Screenshots

| Wi-Fi AP Screen (`192.168.13.14`) | Web App — Settings & Upload | Web App — Library & Controls |
| :---: | :---: | :---: |
| <img src="docs/wifiap.jpg" alt="Wi-Fi AP Screen" width="220"/> | <img src="docs/web.jpg" alt="Web UI Settings and Upload" width="220"/> | <img src="docs/web2.jpg" alt="Web UI Library and Controls" width="220"/> |

### Engineering, Power & Stability
- **Dynamic CPU Frequency Scaling:** Runs at `80 MHz` during static display/idle and scales up to `160 MHz` only for Wi-Fi or `.mjpeg` playback.
- **Radio Off During Normal Wear:** Wi-Fi remains completely disabled (`WIFI_OFF`) during playback; Tx power is capped at `15 dBm` when active.
- **Atomic Flash Uploads:** Writes incoming files to a temporary staging path (`/.tmp_up`) and reserves `32 KB` of LittleFS overhead to prevent filesystem corruption.
- **Fault Tolerance:** `10s` Hardware Task Watchdog (`esp_task_wdt`) and periodic `60s` display orientation register refresh to recover from ESD glitches.
- **Persistent NVS Storage:** Saves brightness, rotation, playback mode, interval, and active file across reboots via `Preferences`.

---

## Hardware & Wiring

### Bill of Materials
| Component | Specification | Notes |
| :--- | :--- | :--- |
| **MCU** | ESP32-C3 SuperMini | Onboard Power LED removed to save ~2 mA |
| **Display** | 1.28" Round IPS TFT (`GC9A01`) | 240×240 resolution, SPI interface, `44×36 mm` PCB |
| **Battery** | 3.7V `300mAh` Li-Po (`602030`) | With built-in PCM protection circuit |
| **Charger & Protection** | `HW-107` (TP4056 + DW01A/8205A, Micro-USB) | Replace `R3` (`122` / `1.2 kΩ`) with `4.7–6.8 kΩ` (`~175–255 mA` charge current) |
| **Power Switch** | Mini slide switch | Wired on `OUT+` → `5V` for hard power cut-off (turn OFF while charging) |
| **Control Button** | Tactile push switch (4-pin, `6×6 mm`) | External push button wired between `GPIO 9` and `GND` (mirrors onboard `BOOT`) |
| **Enclosure** | Custom 3D-printed PETG shell | `~8.7 g` (`Cliplid.stl` + `Clipbox.stl`), `8.5 cm` hairclip |

### Pinout (`ESP32-C3 SuperMini` → `GC9A01` & Peripherals)

| Signal | ESP32-C3 Pin | Connected To | Description |
| :--- | :---: | :---: | :--- |
| `VCC` | `3.3V` | `GC9A01 VCC` | 3.3V display power |
| `GND` | `G` (`GND`) | `GC9A01 GND`, `HW-107 OUT-`, Button | Common ground |
| `VIN` | `5V` | `HW-107 OUT+` (via slide switch) | Battery power input through power switch |
| `TFT_SCK` | `GPIO 4` | `GC9A01 SCL` | SPI Clock (`40 MHz`) |
| `TFT_MOSI` | `GPIO 6` | `GC9A01 SDA` | SPI MOSI |
| `TFT_RST` | `GPIO 3` | `GC9A01 RES` | Reset |
| `TFT_DC` | `GPIO 5` | `GC9A01 DC` | Data / Command |
| `TFT_CS` | `GPIO 7` | `GC9A01 CS` | Chip Select |
| `TFT_BLK` | `GPIO 10` | `GC9A01 BLK` | Backlight PWM (`5 kHz`, 8-bit) |
| `BTN_PIN` | `GPIO 9` | External Push Switch (to `GND`) | External control button (`INPUT_PULLUP`, parallel to `BOOT`) |
| `LED_PIN` | `GPIO 8` | Onboard LED | Status LED (active `LOW`, ON in Wi-Fi mode) |

---

## Controls

All physical button actions use the external **Control Button** wired to `GPIO 9` (which replaces having to reach the internal `BOOT` button inside the enclosure):

| Input | Current State | Action |
| :--- | :--- | :--- |
| **Short Press** (`GPIO 9`) | Playback | Cycle to next saved media file |
| **Hold > 1.2s** (`GPIO 9`) | Playback | Enable Wi-Fi AP & Web Server |
| **Short Press** (`GPIO 9`) | Wi-Fi Mode | Disable Wi-Fi AP & resume display |
| **"Show on Clip"** button | Web UI | Close Wi-Fi AP and display immediately |

---

## Power & Battery Life

Measured on a single `300mAh` Li-Po cell:
- **100% Brightness (with Power LED):** `~5.5 hours` continuous playback
- **50% Brightness (Power LED removed):** `~8–9 hours` (static `.jpg` / slideshow) or `~5.5–6.5 hours` (continuous `.mjpeg`)

> **Safety Note:** Because this device is worn on the hair, always use a healthy Li-Po cell with an integrated protection circuit (PCM), connect the battery to `B+/B-` and the load (via slide switch) to `OUT+/OUT-` on the `HW-107` module, insulate all solder joints/PCB backs facing the battery (e.g., Kapton tape), and replace `R3` (`122`) with `4.7–6.8 kΩ` to limit charging current to `≤ 1C` (`~175–255 mA` for `300mAh`). Always switch power **OFF** before charging.

---

## Custom `MJPK` Binary Format

Browser-encoded animations are stored as `.mjpeg` files using a minimal little-endian `MJPK` container for fast sequential reading on ESP32-C3:

```text
Header (8 bytes):
  [0..3]  char[4]   Magic: "MJPK" (0x4D 0x4A 0x50 0x4B)
  [4..5]  uint16_t  Frame delay in milliseconds (clamped >= 25 ms)
  [6..7]  uint16_t  Total frame count

Frames (repeated N times):
  [0..3]  uint32_t  JPEG frame payload size in bytes (max 85,000 B)
  [4..]   uint8_t[] Raw 240x240 JPEG bytes
```

Other supported formats:
- **`.jpg`**: Standard 240×240 baseline JPEG decoded via `JPEGDEC`.
- **`.rgb`**: Raw 16-bit RGB565 bitmap (`240 × 240 × 2 = 115,200 bytes`).

---

## 3D Enclosure (`hardware/`)

- Designed in **FreeCAD** (`~72 × 42 × 14–15 mm`, `1.2 mm` wall thickness, `0.7 mm` chamfered lid with countersunk M2/M2.5 screw holes).
- Recommended print settings: **PETG**, `0.12–0.16 mm` layer height, face `Ø36 mm` display cutout down on the build plate (no supports needed).
- Total printed shell mass: **`~7.7 g`**; full assembled hairclip weight: **`~27–28 g`**.

---

## Build & Flash

### 1. Required Libraries
Install via **Arduino IDE Library Manager** or **PlatformIO**:
- [`Arduino_GFX_Library`](https://github.com/moononournation/Arduino_GFX)
- [`JPEGDEC`](https://github.com/bitbank2/JPEGDEC)

*(Core ESP32 libraries used: `WiFi`, `WebServer`, `LittleFS`, `Preferences`.)*

### 2. Configure Credentials
In `firmware/hairclip_display/hairclip_display.ino`, set your SoftAP password before flashing:
```cpp
const char* AP_SSID = "Hairclip";
const char* AP_PASS = "YOUR_AP_PASSWORD"; // Minimum 8 characters
```

### 3. Board Settings (Arduino IDE)
- **Board:** `ESP32C3 Dev Module` (or `Nologo ESP32C3 Super Mini`)
- **USB CDC On Boot:** `Enabled` (if you want Serial monitor logs over USB-C)
- **Partition Scheme:** Choose a scheme with generous **LittleFS / SPIFFS** space (e.g., `Default 4MB with spiffs` or `Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)` — pick the one maximizing filesystem storage for your media clips).

### 4. First-Time Usage
1. Flash the firmware to the ESP32-C3 SuperMini and slide the power switch **ON**.
2. Hold the external **Control Button** (`GPIO 9`) for `1.2s` until the Wi-Fi screen appears.
3. Connect your phone to Wi-Fi **`Hairclip`**.
4. Open **`http://192.168.13.14`** in your mobile browser.
5. Crop/encode your photo, GIF, or video, click **Save to Clip**, then tap **Show on Clip** (or short-press the Control Button).

---

## Repository Structure

```text
.
├── firmware/
│   └── hairclip_display/
│       └── hairclip_display.ino
├── hardware/
│   ├── cad/          # FreeCAD source files
│   └── stl/          # Ready-to-print STL files
├── docs/             # Photos & UI screenshots
│   ├── front.jpg
│   ├── back.jpg
│   ├── wifiap.jpg
│   ├── web.jpg
│   └── web2.jpg
├── .gitignore
├── LICENSE
└── README.md
```

---

## Author

**Chu Xuân Hồng**  
Merry Christmas!

## License

Distributed under the [MIT License](LICENSE). See `LICENSE` for more information.