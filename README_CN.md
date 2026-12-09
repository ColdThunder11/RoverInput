# RoverInput

[English](README.md) | **简体中文**

<p align="center">
  <img src="assets/banner.jpg" alt="RoverInput — 硬件键鼠与 Xbox 手柄控制器" width="100%" />
</p>

基于 **ESP32-S3 + ESP-IDF v5.5 (TinyUSB)** 的独立硬件 USB HID 键鼠与 **Xbox 360 (XInput) 手柄** 控制器，专为 **[Lumine2 的 Fork 项目](https://github.com/ColdThunder11/Lumine2)** 编写的硬件输入伴侣固件（也可通过 18 字节通用二进制协议独立接入其他客户端）。  
将开发板的 `USB/OTG` 口插入目标主机即可免驱识别为**标准 USB 键盘 + 16-bit 相对鼠标与滚轮 + Xbox 360 手柄（`CONFIG_ROVER_USB_XBOX=y`，默认开启）**，并通过编译配置自由选择指令传输方式：

- **单线 USB 模式（`usb_only`，默认）**：仅插 `USB/OTG` 一根线，同时枚举为 **HID 键盘+鼠标 + 免驱 USB CDC 虚拟串口**，延迟 `< 0.5 ms`，无需配置 Wi-Fi。
- **纯 Wi-Fi 无线模式（`wifi_only`）**：`USB/OTG` 口仅枚举为**纯净的 HID 键盘+鼠标**（不暴露 COM 口），通过 2.4 GHz Wi-Fi + `TCP_NODELAY` 接收局域网控制指令（延迟 `~1–3 ms`），支持 UDP 局域网自动发现。
- **双模共存（`dual`）**：同时启用 USB CDC 与 Wi-Fi TCP，共用同一套协议解析器与安全看门狗。

---

## 1. 硬件支持范围与接线说明

- **支持芯片一览（必须具备原生 USB OTG 外设）**：
  | 芯片型号 | 原生 USB OTG | Wi-Fi | RoverInput 支持情况 |
  | --- | :---: | :---: | --- |
  | **ESP32-S3** | ✅ 支持 | ✅ 2.4 GHz | **推荐**（完整支持 USB 键鼠/Xbox 手柄 + Wi-Fi） |
  | **ESP32-S2** | ✅ 支持 | ✅ 2.4 GHz | 支持（单核，支持 USB + Wi-Fi + Xbox） |
- **双 Type-C 接口说明**（常见 ESP32-S3 开发板）：
  - **`UART` / `COM` 口**：连接板载 USB 转串口芯片（CP210x / CH34x），用于**烧录固件和查看 `ESP_LOG` 串口日志**。
  - **`USB` / `OTG` 口**：直连 ESP32-S3 原生 USB 外设（`GPIO19` / `GPIO20`），**必须插这个口**才能向目标主机模拟 USB 键盘与鼠标（以及单线模式下的 USB CDC 串口）。

> 调试时两个口可以同时插在电脑上，烧录日志与 USB HID 互不干扰；日常使用 `usb_only` 单线模式只需插 `USB/OTG` 一根线即可。

---

## 2. 免编译快速烧录（使用预编译固件）

如果你只需要**单线 USB 模式（`usb_only`）**，无需在本地安装 ESP-IDF：

1. 前往本仓库的 [GitHub Releases](../../releases) 或 **GitHub Actions** 构建产物，下载对应芯片的合并镜像：
   - **ESP32-S3**：`RoverInput-esp32s3-usb_only-merged.bin`
   - **ESP32-S2**：`RoverInput-esp32s2-usb_only-merged.bin`
2. 连接开发板的 `UART` 口，将其烧录到 Flash 偏移地址 **`0x0`**：
   - **命令行（`esptool`）**：
     ```bash
     pip install esptool
     # ESP32-S3
     esptool.py --chip esp32s3 --port COMx --baud 460800 write_flash 0x0 RoverInput-esp32s3-usb_only-merged.bin
     # ESP32-S2
     esptool.py --chip esp32s2 --port COMx --baud 460800 write_flash 0x0 RoverInput-esp32s2-usb_only-merged.bin
     ```
     *（Linux / macOS 将 `COMx` 替换为 `/dev/ttyUSB0` 或 `/dev/cu.usbserial-*`。）*
   - **浏览器在线烧录**：使用 Chrome/Edge 打开 [ESP Web Tool](https://espressif.github.io/esptool-js/)，填写烧录地址 **`0x0`**，选择对应芯片的 merged `.bin` 文件烧录即可。

> **关于 Wi-Fi 模式固件**：由于 Wi-Fi 名称与密码通过本地 `sdkconfig.wifi.local` 编译写入，使用 `wifi_only` 或 `dual` 模式请按下方第 3 节在本地编译烧录。

---

## 3. 本地编译与烧录指南（ESP-IDF v5.5+）

### 3.1 安装 ESP-IDF v5.5

- **Windows（推荐）**：
  1. 下载并运行乐鑫官方 **ESP-IDF Tools Windows Installer**（选择 `v5.5.x`，例如 `v5.5.6`）。
  2. 安装完成后，从开始菜单打开 **ESP-IDF 5.5 PowerShell**（或 **ESP-IDF 5.5 CMD**）。
- **Linux / macOS**：
  ```bash
  git clone -b v5.5 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf
  cd ~/esp/esp-idf
  ./install.sh esp32s3,esp32s2
  source ~/esp/esp-idf/export.sh
  ```

克隆仓库并进入项目根目录：
```bash
git clone <你的仓库地址> RoverInput
cd RoverInput
```

> 首次编译时会自动从 Espressif 组件库拉取 `espressif/esp_tinyusb`（`^1.7.0`），请确保首次配置阶段网络畅通。
>
> **芯片目标选择（`esp32s3` / `esp32s2`）**：ESP-IDF 会根据 `set-target` 自动加载对应的芯片配置文件（`sdkconfig.defaults.esp32s3` 或 `sdkconfig.defaults.esp32s2`）。若要为 **ESP32-S2** 编译，只需将下方命令中的 `esp32s3` 替换为 `esp32s2` 即可。

### 3.2 方案 A：单线 USB/OTG 模式（`usb_only`，默认）

单根 `USB/OTG` 线同时提供 **HID 键鼠 + Xbox 360 手柄 + 免驱 USB CDC 虚拟串口**：

**Windows（ESP-IDF PowerShell）：**
```powershell
Remove-Item -ErrorAction SilentlyContinue sdkconfig, sdkconfig.old
# 如为 ESP32-S2 编译，将 esp32s3 改为 esp32s2
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" build
idf.py -p COMx flash monitor
```

**Linux / macOS：**
```bash
rm -f sdkconfig sdkconfig.old
# 如为 ESP32-S2 编译，将 esp32s3 改为 esp32s2
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.usb_only" build
idf.py -p /dev/ttyUSB0 flash monitor
```

### 3.3 方案 B：纯 Wi-Fi 无线模式（`wifi_only`）

`USB/OTG` 口仅暴露**纯 HID 键盘+鼠标**（不产生 COM 口），通过 2.4 GHz Wi-Fi TCP 接收指令并支持局域网自动发现：

1. 从模板复制本地 Wi-Fi 配置文件（`sdkconfig.wifi.local` 已加入 `.gitignore`，不会被提交到 Git）：
   ```powershell
   # Windows PowerShell
   Copy-Item sdkconfig.wifi.local.example sdkconfig.wifi.local
   ```
   ```bash
   # Linux / macOS
   cp sdkconfig.wifi.local.example sdkconfig.wifi.local
   ```
2. 编辑 `sdkconfig.wifi.local`，填入 **2.4 GHz** Wi-Fi 名称与密码（ESP32-S3 不支持 5 GHz Wi-Fi）：
   ```ini
   CONFIG_ROVER_WIFI_SSID="你的2.4G_WiFi名"
   CONFIG_ROVER_WIFI_PASSWORD="你的WiFi密码"
   CONFIG_ROVER_WIFI_TCP_PORT=9000
   CONFIG_ROVER_WIFI_DISCOVERY_PORT=9001

   # 可选静态 IP（若希望固定节点 IP 可取消注释）
   # CONFIG_ROVER_WIFI_USE_STATIC_IP=y
   # CONFIG_ROVER_WIFI_STATIC_IP="192.168.1.200"
   # CONFIG_ROVER_WIFI_GATEWAY="192.168.1.1"
   # CONFIG_ROVER_WIFI_NETMASK="255.255.255.0"
   ```
3. 清理旧 `sdkconfig` 后编译烧录：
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

### 3.4 方案 C：双模共存模式（`dual`）

同时开启 **USB CDC + Wi-Fi TCP** 两个输入通道：

```powershell
# Windows PowerShell（先按上文创建 sdkconfig.wifi.local）
Remove-Item -ErrorAction SilentlyContinue sdkconfig, sdkconfig.old
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.dual;sdkconfig.wifi.local" set-target esp32s3
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.dual;sdkconfig.wifi.local" build
idf.py -p COMx flash monitor
```

### 3.5 交互式配置（`menuconfig`）与合并单文件固件

随时可运行 `idf.py menuconfig` → **RoverInput Configuration** 调整全部参数：

| Kconfig 配置项 | 默认值 | 说明 |
| --- | :---: | --- |
| `ROVER_TRANSPORT_USB_CDC` | `y` | 是否启用单线免驱 USB CDC-ACM 虚拟串口通道 |
| `ROVER_TRANSPORT_WIFI` | `n` | 是否启用 2.4 GHz Wi-Fi STA + TCP 通道 |
| `ROVER_WIFI_SSID` / `PASSWORD` | `""` | 目标 2.4 GHz Wi-Fi 账号密码（建议放在 `sdkconfig.wifi.local`） |
| `ROVER_WIFI_TCP_PORT` | `9000` | 低延迟 `TCP_NODELAY` 控制端口 |
| `ROVER_WIFI_DISCOVERY_PORT` | `9001` | UDP 局域网自动发现监听端口（`0` 表示关闭） |
| `ROVER_WIFI_USE_STATIC_IP` | `n` | 是否启用静态 IPv4 替代 DHCP |
| `ROVER_USB_VID` / `PID` | `0x303A` / `0x4005` | USB 设备 VID/PID，用于主机客户端自动识别与防误拦截 |
| `ROVER_HID_POLL_INTERVAL_MS` | `1` | USB HID 轮询间隔（`1 ms = 1000 Hz`） |
| `ROVER_USB_XBOX` | `y` | 是否启用免驱 Xbox 360 (XInput) 手柄 USB 接口（Windows `xusb22.sys` / Linux `xpad`） |
| `ROVER_XBOX_POLL_INTERVAL_MS` | `4` | Xbox 360 手柄轮询间隔（默认 `4 ms = 250 Hz` 标准值，可调至 `1 ms`） |
| `ROVER_WATCHDOG_MS` | `500` | 防卡键/卡摇杆看门狗超时毫秒数（`0` 表示关闭） |

导出可直接烧录到 `0x0` 的合并单文件 `.bin`（相对路径默认生成在 `build/` 目录下）：
```bash
idf.py merge-bin -o RoverInput-esp32s3-merged.bin
# 输出路径：build/RoverInput-esp32s3-merged.bin
```

> **切换预设注意事项**：在 `usb_only`、`wifi_only`、`dual` 之间切换时，请务必先删除旧的 `sdkconfig` 和 `sdkconfig.old`（必要时再执行 `idf.py fullclean`），避免 ESP-IDF 沿用上次缓存的 Kconfig 开关。

---

## 4. GitHub Actions 自动编译与发布流程

仓库已内置 [`.github/workflows/build.yml`](.github/workflows/build.yml)，支持完整的 CI 验证与自动发布：

- **`protocol-test`**：每次 `push` / `pull_request` 自动运行 `python3 scripts/test_rover_input.py --self-test`，校验 18 字节协议帧与 CRC-8。
- **`build-firmware`**：使用乐鑫官方容器 `espressif/idf:v5.5` 并行编译 **6 套固件组合**（**`esp32s3` 与 `esp32s2`** × **`usb_only` / `wifi_only` / `dual`**；Wi-Fi 预设在 CI 中使用临时占位 SSID，确保完整链接 Wi-Fi + lwIP 协议栈并校验 Flash 体积），输出 `idf.py size` 统计，调用 `idf.py merge-bin` 生成单文件 `0x0` 烧录镜像与 `SHA256SUMS`，并上传为构建产物（保留 30 天）。
- **手动触发（`workflow_dispatch`）**：可在 GitHub 仓库的 **Actions** 页面手动触发构建，并按需筛选 `target`（`all` / `esp32s3` / `esp32s2`）与 `preset`（`all` / `usb_only` / `wifi_only` / `dual`）。
- **Tag 自动发布 Release**：推送任意 `v*` 标签后，工作流会自动创建 GitHub Release 并附带开箱即用的 `RoverInput-esp32s3-usb_only-merged.bin`、`RoverInput-esp32s2-usb_only-merged.bin` 与 `SHA256SUMS.txt`：
  ```bash
  git tag v1.0.0
  git push origin v1.0.0
  ```

> **安全提示**：切勿提交 `sdkconfig.wifi.local` 或在公开仓库中明文填写 Wi-Fi 密码。CI 中的 `wifi_only` 与 `dual` 构建仅使用临时占位凭据来验证全栈编译与体积，实际刷写 Wi-Fi 固件请在本地通过 `sdkconfig.wifi.local` 编译。

---

## 5. 二进制通信协议（USB CDC 与 Wi-Fi TCP 共用）

所有请求均为 **18 字节定长小端序帧**，带 CRC-8 校验（多项式 `0x07`，初值 `0x00`），解析器自动处理黏包/分包与误码滑窗重同步：

| 字节偏移 | 长度 | 字段 | 说明 |
| :---: | :---: | --- | --- |
| `0..1` | 2 B | `magic` | 固定 `0x52 0x56` (`"RV"`) |
| `2` | 1 B | `cmd` | `0x01` PING · `0x02` KEY_STATE · `0x03` MOUSE_REL · `0x04` SYNC_STATE · `0x05` RELEASE_ALL · `0x06` GAMEPAD（Xbox 手柄） |
| `3` | 1 B | `seq` | 序列号 `0..255` |
| `4` | 1 B | `modifiers` | USB HID 修饰键位掩码（LCtrl/LShift/LAlt/LGUI/RCtrl/RShift/RAlt/RGUI） |
| `5..10` | 6 B | `keys[6]` | 标准 USB HID Usage ID（6-key rollover，空位填 `0`） |
| `11` | 1 B | `buttons` | 鼠标按键位掩码（bit0=左键, bit1=右键, bit2=中键, bit3=Back, bit4=Forward） |
| `12..13` | 2 B | `dx` | `int16` 鼠标相对 X 位移（`-32767..32767`） |
| `14..15` | 2 B | `dy` | `int16` 鼠标相对 Y 位移（`-32767..32767`） |
| `16` | 1 B | `wheel` | `int8` 垂直滚轮（`-127..127`） |
| `17` | 1 B | `crc8` | 前 17 字节的 CRC-8 |

`PING (0x01)` 会返回 6 字节 ACK：`['R', 'A', cmd, seq, status, crc8]`（`status=0` 表示 USB HID 已挂载就绪）。

### Xbox 360 手柄指令帧（`CMD_GAMEPAD = 0x06`）
复用同样的 18 字节 CRC-8 定长帧，将字节 `4..16` 映射为完整 16-bit XInput 手柄状态：
- `4..5`：`buttons`（`uint16` 小端，标准 `XINPUT_GAMEPAD_*` 位掩码：十字键、Start/Back、LS/RS、LB/RB、Guide、A/B/X/Y）
- `6`：`lt`（`uint8`，`0..255`），`7`：`rt`（`uint8`，`0..255`）
- `8..9`：`lx`、`10..11`：`ly`、`12..13`：`rx`、`14..15`：`ry`（`int16` 小端，`-32768..32767`）
- `16`：保留（`0`）

如需关闭 Xbox 手柄接口仅保留键鼠，在 `idf.py menuconfig` 或配置片段中设置 `CONFIG_ROVER_USB_XBOX=n` 即可。

### 局域网自动发现（Wi-Fi 模式）
启用 `CONFIG_ROVER_WIFI_DISCOVERY_PORT`（默认 `9001`）后，客户端向局域网发送 UDP 广播探针 `ROVER_DISCOVER_V1` 即可收到 JSON 应答：
```json
{"device":"RoverInput","ver":1,"ip":"192.168.1.200","tcp_port":9000,"vid":"303A","pid":"4005","hid_ready":true}
```
主机客户端（如 [Lumine2 的 Fork 项目](https://github.com/ColdThunder11/Lumine2)在 `--input-method rover_net` 下）可借此免填 IP 自动发现并连接。

### 安全防卡键保护
- **USB CDC 断开（DTR=0）** 或 **TCP 客户端断开 / Wi-Fi 掉线**：立即释放全部按键与鼠标键。
- **看门狗超时（默认 `500 ms`）**：持续按住按键期间若超过超时时间未收到任何合法帧或 `PING` 心跳，自动释放全部输入。

---

## 6. 快速联调测试

```powershell
# 1. 离线验证协议编解码与 CRC8（无需硬件）
python scripts/test_rover_input.py --self-test

# 2. 单线 USB CDC 模式联调（替换为 USB/OTG 枚举出的 COM 口）
python scripts/test_rover_input.py --serial COM8 --demo

# 3. Wi-Fi TCP 模式联调（替换为固件日志打印的 IP）
python scripts/test_rover_input.py --host 192.168.1.200 --port 9000 --demo
```

---

## 7. 常见问题排查

- **烧录提示 `Failed to connect to ESP32-S3`**：确认线缆插在 **`UART`** 口而非 `USB/OTG` 口；或按住开发板 **`BOOT`** 键不放，短按一次 **`RST`** 后松开 `BOOT` 手动进入下载模式。
- **插上电脑未识别出 HID 键鼠**：确认插在 **`USB/OTG`** 口，且使用的是支持数据传输的 Type-C 线（部分纯充电线没有 `D+`/`D-` 数据线）。
- **Wi-Fi 连不上路由器**：ESP32-S3 仅支持 **2.4 GHz** 频段，请检查 `sdkconfig.wifi.local` 中的 SSID/密码并通过 `UART` 口 `idf.py -p COMx monitor` 查看日志错误码。
- **切换编译预设后行为没变**：先删除项目根目录下的 `sdkconfig` 与 `sdkconfig.old`，再重新执行带 `-DSDKCONFIG_DEFAULTS=...` 的编译命令。

---

## 8. 目录结构

```text
RoverInput/
├── .github/
│   └── workflows/
│       └── build.yml              # GitHub Actions CI、多预设编译与 Tag 自动发布
├── assets/
│   └── banner.jpg                 # README 封面图
├── CMakeLists.txt                 # ESP-IDF 工程入口（启用 MINIMAL_BUILD）
├── LICENSE                        # MIT 开源许可证
├── README.md                      # 英文文档（默认）
├── README_CN.md                   # 简体中文文档
├── sdkconfig.defaults             # 公共基础默认配置（240MHz, 1000Hz FreeRTOS, 默认开启 Xbox）
├── sdkconfig.defaults.esp32s3     # ESP32-S3 目标自动加载配置
├── sdkconfig.defaults.esp32s2     # ESP32-S2 目标自动加载配置（单核）
├── sdkconfig.usb_only             # 单线 USB/OTG（HID + CDC）预设
├── sdkconfig.wifi_only            # 纯 Wi-Fi 无线（纯 HID）预设
├── sdkconfig.dual                 # 双模共存（USB CDC + Wi-Fi）预设
├── sdkconfig.wifi.local.example   # 本地 Wi-Fi 配置模板
├── scripts/
│   └── test_rover_input.py        # 独立 Python 协议库与联调测试工具
└── main/
    ├── CMakeLists.txt
    ├── idf_component.yml          # espressif/esp_tinyusb 依赖声明
    ├── Kconfig.projbuild          # menuconfig 全部可配置项
    ├── rover_protocol.h / .c      # 18B 二进制协议 + CRC8 + 流式重同步解析器
    ├── rover_usb_hid.h / .c       # TinyUSB 复合 HID 键盘 + 16-bit 相对鼠标（条件拼接 CDC 与 Xbox XInput 描述符）
    ├── rover_usb_xinput.h / .c    # 自定义 TinyUSB Xbox 360 (XInput) 类驱动（CONFIG_ROVER_USB_XBOX）
    ├── rover_transport_cdc.h / .c # 免驱 USB CDC 虚拟串口接收通道
    ├── rover_transport_wifi.h / .c# Wi-Fi STA + 静态 IP + TCP_NODELAY + UDP 自动发现通道
    └── app_main.c                 # 主入口与安全看门狗
```

---

## 9. 开源许可证

本项目采用 [MIT License](LICENSE) 开源许可协议。

