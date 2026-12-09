# RoverInput

**English** | [简体中文](README_CN.md)

<p align="center">
  <img src="assets/banner.jpg" alt="RoverInput — Keyboard, Mouse & Xbox Gamepad Hardware Controller" width="100%" />
</p>

Standalone **ESP32-S3 + ESP-IDF v5.5 (TinyUSB)** USB HID keyboard, mouse & **Xbox 360 (XInput) gamepad** hardware controller, built specifically as the hardware input companion for the **[Lumine2 fork](https://github.com/ColdThunder11/Lumine2)** (and usable standalone with any host via its 18-byte binary protocol).  
Plug its `USB/OTG` port into a target host to enumerate driverlessly as a **standard USB Keyboard + 16-bit Relative Mouse & Scroll Wheel + Xbox 360 Controller (`CONFIG_ROVER_USB_XBOX=y`, enabled by default)**, with compile-time selectable command transports:

- **Single-cable USB mode (`usb_only`, default)**: Connect only the `USB/OTG` port to expose **HID Keyboard + Mouse + driverless USB CDC-ACM virtual serial port** (`< 0.5 ms` latency, zero Wi-Fi setup).
- **Pure Wi-Fi wireless mode (`wifi_only`)**: `USB/OTG` exposes **pure HID Keyboard + Mouse only** (no COM port); commands arrive over 2.4 GHz Wi-Fi via a `TCP_NODELAY` socket (`~1–3 ms` latency) with UDP LAN auto-discovery.
- **Dual-transport mode (`dual`)**: Enable both USB CDC and Wi-Fi simultaneously; both transports share the same binary parser and safety watchdog.

---

## 1. Hardware Requirements & Supported MCUs

- **Supported MCUs (Native USB OTG required)**:
  | Chip | USB OTG | Wi-Fi | RoverInput Support |
  | --- | :---: | :---: | --- |
  | **ESP32-S3** | ✅ Yes | ✅ 2.4 GHz | **Recommended** (USB + Wi-Fi + Xbox XInput) |
  | **ESP32-S2** | ✅ Yes | ✅ 2.4 GHz | Supported (single-core, USB + Wi-Fi + Xbox) |
- **Dual Type-C ports** (common on ESP32-S3 DevKits):
  - **`UART` / `COM` port**: Connected to the onboard USB-to-UART bridge (CP210x / CH34x). Use this port to **flash firmware and monitor `ESP_LOG` output**.
  - **`USB` / `OTG` port**: Connected directly to the ESP32-S3 native USB peripheral (`GPIO19` / `GPIO20`). **Must be connected to the target host** for USB HID keyboard/mouse emulation (and USB CDC in single-cable mode).

> Both ports can stay plugged in simultaneously during development — flashing/logging on `UART` and HID/CDC on `USB/OTG` never conflict. For daily single-cable use (`usb_only`), plug only the `USB/OTG` port.

---

## 2. Quick Flash Prebuilt Firmware (No ESP-IDF Required)

If you only need **Single-cable USB mode (`usb_only`)**, you do **not** need to install ESP-IDF locally:

1. Download the merged image for your chip from [GitHub Releases](../../releases) or a **GitHub Actions** workflow run artifact:
   - **ESP32-S3**: `RoverInput-esp32s3-usb_only-merged.bin`
   - **ESP32-S2**: `RoverInput-esp32s2-usb_only-merged.bin`
2. Connect the board's `UART` port and flash at offset **`0x0`** using either:
   - **CLI (`esptool`)**:
     ```bash
     pip install esptool
     # ESP32-S3
     esptool.py --chip esp32s3 --port COMx --baud 460800 write_flash 0x0 RoverInput-esp32s3-usb_only-merged.bin
     # ESP32-S2
     esptool.py --chip esp32s2 --port COMx --baud 460800 write_flash 0x0 RoverInput-esp32s2-usb_only-merged.bin
     ```
     *(Replace `COMx` with `/dev/ttyUSB0` or `/dev/cu.usbserial-*` on Linux/macOS.)*
   - **Browser**: Use [ESP Web Tool / Espressif Launchpad](https://espressif.github.io/esptool-js/) in Chrome/Edge, select flash address **`0x0`**, and upload the merged `.bin` for your chip.

> **Note on Wi-Fi builds**: Because Wi-Fi SSID & password are compiled into the firmware via your local `sdkconfig.wifi.local`, Wi-Fi (`wifi_only` / `dual`) firmware should be built locally using the guide below.

---

## 3. Local Build Guide (ESP-IDF v5.5+)

### 3.1 Install ESP-IDF v5.5

- **Windows (Recommended)**:
  1. Download and run the official **ESP-IDF Tools Windows Installer** from Espressif (`v5.5.x`, e.g. `v5.5.6`).
  2. Launch **ESP-IDF 5.5 PowerShell** (or **ESP-IDF 5.5 CMD**) from the Start Menu.
- **Linux / macOS**:
  ```bash
  git clone -b v5.5 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf
  cd ~/esp/esp-idf
  ./install.sh esp32s3,esp32s2
  source ~/esp/esp-idf/export.sh
  ```

Clone this repository and enter the project directory:
```bash
git clone <your-repo-url> RoverInput
cd RoverInput
```

> First build will automatically fetch `espressif/esp_tinyusb` (`^1.7.0`) from the Espressif Component Registry. Make sure you have internet access during the first configure step.
>
> **Selecting MCU target (`esp32s3` vs `esp32s2`)**: Target-specific defaults (`sdkconfig.defaults.esp32s3` and `sdkconfig.defaults.esp32s2`) are auto-loaded by ESP-IDF based on `set-target`. Simply replace `esp32s3` with `esp32s2` in any build command below to compile for **ESP32-S2**.

### 3.2 Preset A: Single-Cable USB/OTG Mode (`usb_only`, Default)

Exposes **HID Keyboard + 16-bit Mouse + Xbox 360 Controller + driverless USB CDC serial port** over one `USB/OTG` cable:

**Windows (ESP-IDF PowerShell):**
```powershell
Remove-Item -ErrorAction SilentlyContinue sdkconfig, sdkconfig.old
# Change esp32s3 -> esp32s2 if building for ESP32-S2
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" build
idf.py -p COMx flash monitor
```

**Linux / macOS:**
```bash
rm -f sdkconfig sdkconfig.old
# Change esp32s3 -> esp32s2 if building for ESP32-S2
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" build
idf.py -p /dev/ttyUSB0 flash monitor
```

### 3.3 Preset B: Pure Wi-Fi Wireless Mode (`wifi_only`)

`USB/OTG` enumerates as **pure HID Keyboard + Mouse only** (no virtual COM port); commands arrive over 2.4 GHz Wi-Fi TCP with UDP auto-discovery:

1. Create your git-ignored local Wi-Fi config from the template:
   ```powershell
   # Windows PowerShell
   Copy-Item sdkconfig.wifi.local.example sdkconfig.wifi.local
   ```
   ```bash
   # Linux / macOS
   cp sdkconfig.wifi.local.example sdkconfig.wifi.local
   ```
2. Edit `sdkconfig.wifi.local` with your **2.4 GHz** Wi-Fi credentials (ESP32-S3 does not support 5 GHz Wi-Fi):
   ```ini
   CONFIG_ROVER_WIFI_SSID="YOUR_2.4G_WIFI_SSID"
   CONFIG_ROVER_WIFI_PASSWORD="YOUR_WIFI_PASSWORD"
   CONFIG_ROVER_WIFI_TCP_PORT=9000
   CONFIG_ROVER_WIFI_DISCOVERY_PORT=9001

   # Optional static IPv4 (recommended for fixed host configs)
   # CONFIG_ROVER_WIFI_USE_STATIC_IP=y
   # CONFIG_ROVER_WIFI_STATIC_IP="192.168.1.200"
   # CONFIG_ROVER_WIFI_GATEWAY="192.168.1.1"
   # CONFIG_ROVER_WIFI_NETMASK="255.255.255.0"
   ```
3. Build and flash:
   ```powershell
   # Windows PowerShell
   Remove-Item -ErrorAction SilentlyContinue sdkconfig, sdkconfig.old
   idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.wifi_only;sdkconfig.wifi.local" set-target esp32s3
   idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.wifi_only;sdkconfig.wifi.local" build
   idf.py -p COMx flash monitor
   ```
   ```bash
   # Linux / macOS
   rm -f sdkconfig sdkconfig.old
   idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.wifi_only;sdkconfig.wifi.local" set-target esp32s3
   idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.wifi_only;sdkconfig.wifi.local" build
   idf.py -p /dev/ttyUSB0 flash monitor
   ```

### 3.4 Preset C: Dual-Transport Mode (`dual`)

Enables **both USB CDC and Wi-Fi TCP** simultaneously:

```powershell
# Windows PowerShell (after creating sdkconfig.wifi.local)
Remove-Item -ErrorAction SilentlyContinue sdkconfig, sdkconfig.old
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.dual;sdkconfig.wifi.local" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.dual;sdkconfig.wifi.local" build
idf.py -p COMx flash monitor
```

### 3.5 Interactive Configuration (`menuconfig`) & Single-File Image

Run `idf.py menuconfig` → **RoverInput Configuration** to customize any option interactively:

| Kconfig Option | Default | Description |
| --- | :---: | --- |
| `ROVER_TRANSPORT_USB_CDC` | `y` | Enable driverless USB CDC-ACM serial transport |
| `ROVER_TRANSPORT_WIFI` | `n` | Enable 2.4 GHz Wi-Fi STA + TCP transport |
| `ROVER_WIFI_SSID` / `PASSWORD` | `""` | Target 2.4 GHz AP credentials (prefer `sdkconfig.wifi.local`) |
| `ROVER_WIFI_TCP_PORT` | `9000` | Low-latency `TCP_NODELAY` control port |
| `ROVER_WIFI_DISCOVERY_PORT` | `9001` | UDP LAN discovery port (`0` to disable) |
| `ROVER_WIFI_USE_STATIC_IP` | `n` | Use static IPv4 instead of DHCP |
| `ROVER_USB_VID` / `PID` | `0x303A` / `0x4005` | USB Vendor/Product ID for host auto-detection |
| `ROVER_HID_POLL_INTERVAL_MS` | `1` | USB HID polling interval (`1 ms = 1000 Hz`) |
| `ROVER_USB_XBOX` | `y` | Enable driverless Xbox 360 (XInput) USB gamepad interface (`xusb22.sys` / `xpad`) |
| `ROVER_XBOX_POLL_INTERVAL_MS` | `4` | Xbox 360 XInput polling interval (`4 ms = 250 Hz` standard, down to `1 ms`) |
| `ROVER_WATCHDOG_MS` | `500` | Auto-release held keys/buttons/sticks if idle (`0` to disable) |

To export a single merged flashable `.bin` (flashable at `0x0` with `esptool`; relative paths are created inside `build/`):
```bash
idf.py merge-bin -o RoverInput-esp32s3-merged.bin
# Output: build/RoverInput-esp32s3-merged.bin
```

> **Switching presets**: Always delete `sdkconfig` (and optionally run `idf.py fullclean`) before switching between `usb_only`, `wifi_only`, and `dual`, otherwise ESP-IDF retains cached Kconfig values from the previous build.

---

## 4. GitHub Actions CI/CD Workflow

This repository includes [`.github/workflows/build.yml`](.github/workflows/build.yml) for automated testing, firmware compilation, and release publishing:

- **`protocol-test`**: Runs `python3 scripts/test_rover_input.py --self-test` on Ubuntu for every push and PR.
- **`build-firmware`**: Uses the official `espressif/idf:v5.5` Docker image to compile all **6 combinations** (`esp32s3` & `esp32s2` × `usb_only` / `wifi_only` / `dual` — using a temporary placeholder SSID for Wi-Fi presets so the full Wi-Fi + lwIP stack is linked and size-checked), prints flash/RAM usage via `idf.py size`, generates merged `0x0`-flashable binaries via `idf.py merge-bin` + `SHA256SUMS`, and uploads artifacts (retained 30 days).
- **Manual trigger (`workflow_dispatch`)**: Trigger from the GitHub **Actions** tab and optionally filter by `target` (`all`, `esp32s3`, `esp32s2`) and `preset` (`all`, `usb_only`, `wifi_only`, `dual`).
- **Automated Releases**: Push any `v*` tag to automatically publish ready-to-flash `RoverInput-esp32s3-usb_only-merged.bin`, `RoverInput-esp32s2-usb_only-merged.bin`, and `SHA256SUMS.txt` to GitHub Releases:
  ```bash
  git tag v1.0.0
  git push origin v1.0.0
  ```

> **Security notice**: Never commit `sdkconfig.wifi.local` or hardcode real Wi-Fi passwords into public workflows. CI builds `wifi_only` and `dual` with temporary placeholder credentials purely to verify full-stack linking and binary size; build Wi-Fi firmware locally with `sdkconfig.wifi.local`.

---

## 5. Binary Protocol (Shared by USB CDC & Wi-Fi TCP)

Every command is a **fixed 18-byte little-endian frame** protected by CRC-8 (polynomial `0x07`, init `0x00`). The firmware parser handles TCP/serial fragmentation, coalescing, and sliding-window resynchronization automatically:

| Byte Offset | Size | Field | Description |
| :---: | :---: | --- | --- |
| `0..1` | 2 B | `magic` | Constant `0x52 0x56` (`"RV"`) |
| `2` | 1 B | `cmd` | `0x01` PING · `0x02` KEY_STATE · `0x03` MOUSE_REL · `0x04` SYNC_STATE · `0x05` RELEASE_ALL · `0x06` GAMEPAD (Xbox) |
| `3` | 1 B | `seq` | Sequence number `0..255` |
| `4` | 1 B | `modifiers` | USB HID modifier bitmask (LCtrl/LShift/LAlt/LGUI/RCtrl/RShift/RAlt/RGUI) |
| `5..10` | 6 B | `keys[6]` | Standard USB HID Usage IDs (6-key rollover, unused slots `0`) |
| `11` | 1 B | `buttons` | Mouse button bitmask (bit0=Left, bit1=Right, bit2=Middle, bit3=Back, bit4=Forward) |
| `12..13` | 2 B | `dx` | `int16` relative mouse X delta (`-32767..32767`) |
| `14..15` | 2 B | `dy` | `int16` relative mouse Y delta (`-32767..32767`) |
| `16` | 1 B | `wheel` | `int8` vertical scroll wheel delta (`-127..127`) |
| `17` | 1 B | `crc8` | CRC-8 over bytes `0..16` |

`PING (0x01)` replies with a 6-byte ACK: `['R', 'A', cmd, seq, status, crc8]` (`status=0` means USB HID is mounted and ready).

### Xbox 360 Gamepad Frame (`CMD_GAMEPAD = 0x06`)
Uses the same fixed 18-byte CRC-8 frame with payload bytes `4..16` mapped to standard 16-bit XInput fields:
- `4..5`: `buttons` (`uint16` LE, standard `XINPUT_GAMEPAD_*` bitmask: DPAD, Start/Back, LS/RS, LB/RB, Guide, A/B/X/Y)
- `6`: `lt` (`uint8`, `0..255`), `7`: `rt` (`uint8`, `0..255`)
- `8..9`: `lx`, `10..11`: `ly`, `12..13`: `rx`, `14..15`: `ry` (`int16` LE, `-32768..32767`)
- `16`: reserved (`0`)

To disable the Xbox interface at compile time, set `CONFIG_ROVER_USB_XBOX=n` via `idf.py menuconfig` or an sdkconfig preset.

### LAN Auto-Discovery (Wi-Fi Mode)
When `CONFIG_ROVER_WIFI_DISCOVERY_PORT` (default `9001`) is enabled, sending the UDP broadcast probe `ROVER_DISCOVER_V1` returns a JSON descriptor:
```json
{"device":"RoverInput","ver":1,"ip":"192.168.1.200","tcp_port":9000,"vid":"303A","pid":"4005","hid_ready":true}
```
Host clients (such as the [Lumine2 fork](https://github.com/ColdThunder11/Lumine2) with `--input-method rover_net`) use this to auto-discover the node without a hardcoded IP.

### Anti-Stuck-Key Safety Watchdog
- **USB CDC disconnect (`DTR=0`)**, **TCP disconnect**, or **Wi-Fi drop**: immediately releases all held keys and mouse buttons.
- **Idle watchdog (default `500 ms`)**: if any key/button is held and no valid command or `PING` arrives within the timeout, all inputs are released automatically.

---

## 6. Quick Verification

```powershell
# 1. Offline protocol + CRC-8 self-test (no hardware needed)
python scripts/test_rover_input.py --self-test

# 2. Single-cable USB CDC test (replace COM8 with the enumerated USB/OTG COM port)
python scripts/test_rover_input.py --serial COM8 --demo

# 3. Wi-Fi TCP test (replace IP with the address printed in the firmware log)
python scripts/test_rover_input.py --host 192.168.1.200 --port 9000 --demo
```

---

## 7. Troubleshooting

- **Flash fails to connect (`Failed to connect to ESP32-S3`)**: Confirm you plugged the **`UART`** port (not `USB/OTG`), or hold the **`BOOT`** button, press & release **`RST`**, then release **`BOOT`** to enter ROM download mode manually.
- **No HID mouse/keyboard appears on host**: Make sure you plugged the **`USB/OTG`** port with a **data-capable** USB-C cable (many charging-only cables lack `D+`/`D-` lines).
- **Wi-Fi cannot connect**: ESP32-S3 only supports **2.4 GHz** Wi-Fi (WPA2/WPA3). Check `idf.py -p COMx monitor` on the `UART` port for exact disconnect reason codes.
- **Build still uses old transport after switching presets**: Delete `sdkconfig` and `sdkconfig.old`, then rebuild with `-DSDKCONFIG_DEFAULTS=...`.

---

## 8. Project Layout

```text
RoverInput/
├── .github/
│   └── workflows/
│       └── build.yml              # GitHub Actions CI, matrix firmware build & tag release
├── assets/
│   └── banner.jpg                 # README banner image
├── CMakeLists.txt                 # ESP-IDF project entry (MINIMAL_BUILD ON)
├── LICENSE                        # MIT License
├── README.md                      # English documentation (default)
├── README_CN.md                   # 简体中文文档
├── sdkconfig.defaults             # Shared base defaults (240 MHz, 1000 Hz FreeRTOS, Xbox XInput ON)
├── sdkconfig.defaults.esp32s3     # Auto-loaded ESP32-S3 target defaults
├── sdkconfig.defaults.esp32s2     # Auto-loaded ESP32-S2 target defaults (single-core)
├── sdkconfig.usb_only             # Preset: single-cable USB/OTG (HID + CDC)
├── sdkconfig.wifi_only            # Preset: pure Wi-Fi wireless (pure HID)
├── sdkconfig.dual                 # Preset: dual-transport (USB CDC + Wi-Fi)
├── sdkconfig.wifi.local.example   # Local Wi-Fi config template (copy to sdkconfig.wifi.local)
├── scripts/
│   └── test_rover_input.py        # Standalone Python protocol client & test CLI
└── main/
    ├── CMakeLists.txt
    ├── idf_component.yml          # espressif/esp_tinyusb dependency
    ├── Kconfig.projbuild          # menuconfig options
    ├── rover_protocol.h / .c      # 18B binary protocol + CRC8 + resync stream parser
    ├── rover_usb_hid.h / .c       # TinyUSB composite HID keyboard + 16-bit mouse (+ optional CDC & XInput)
    ├── rover_usb_xinput.h / .c    # Custom TinyUSB Xbox 360 (XInput) class driver (CONFIG_ROVER_USB_XBOX)
    ├── rover_transport_cdc.h / .c # Driverless USB CDC-ACM virtual serial transport
    ├── rover_transport_wifi.h / .c# Wi-Fi STA + static IP + TCP_NODELAY + UDP discovery transport
    └── app_main.c                 # Entry point & safety watchdog
```

---

## 9. License

This project is licensed under the [MIT License](LICENSE).

