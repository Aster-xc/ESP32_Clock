# ESP32 高考倒计时 · 网络时钟 · 天气看板

基于 ESP32 与 ST7789 SPI TFT 屏幕（320×240 横屏）制作的桌面信息看板。支持自动 NTP 校时、高考倒计时、高三备考进度条、定时天气查询与矢量天气图标，并通过局部 `TFT_eSprite` 实现无闪烁刷新。

![Platform](https://img.shields.io/badge/Platform-ESP32-blue)
![Framework](https://img.shields.io/badge/Framework-Arduino-teal)
![Display](https://img.shields.io/badge/Display-ST7789%20320x240-green)
![License](https://img.shields.io/badge/License-MIT-yellow)

---

##  目录

- [功能特点](#-功能特点)
- [硬件清单](#-硬件清单)
- [接线参考](#-接线参考)
- [依赖库](#-依赖库)
- [TFT_eSPI配置](#-TFT_eSPI配置)
- [快速开始](#-快速开始)
- [参数配置说明](#-参数配置说明)
- [天气查询策略](#-天气查询策略)
- [防闪烁与内存优化](#-防闪烁与内存优化)
- [常见问题](#-常见问题)
- [项目结构](#-项目结构)
- [License](#-license)

---

##  功能特点

- **实时时钟**：上电自动 NTP 校时，之后每小时同步一次，其余时间由 ESP32 内部 RTC 走时。
- **日期与星期**：顶部状态栏显示 `YYYY-MM-DD` 与英文星期缩写。
- **高考倒计时**：自动计算距离目标高考日期的剩余天数。
- **高三进度条**：从设定的备考起始日期到高考日期，实时显示已走过的百分比进度。
- **实时天气**：通过 `uapis.cn` 免费接口获取指定地区天气与温度，并绘制晴 / 云 / 雨 / 雪等矢量图标。
- **定时天气查询**：默认仅在每天 `05:30`、`05:45`、`23:00`、`23:30` 查询天气，其余时间保持静默，减少请求。
- **调试模式**：一键开启“上电即查 + 每 60 秒刷新”，便于调试 UI 与接口。
- **防闪烁设计**：状态栏、时钟、倒计时、天气均使用独立局部 Sprite 离屏绘制后一次性推送，不使用全屏 Sprite，经典 ESP32 无 PSRAM 也能稳定运行。
- **WiFi 断线重连**：后台非阻塞重连，不卡死屏幕刷新。
- **纯英文界面**：不依赖外挂中文字库，使用 `TFT_eSPI` 默认字体，兼容性更好。

---

##  硬件清单

| 硬件 | 说明 |
|---|---|
| ESP32 开发板 | 经典 ESP32 Dev Module（无 PSRAM 即可） |
| TFT 屏幕 | ST7789 驱动 SPI 屏，分辨率 240×320，旋转后使用 320×240 横屏 |
| 杜邦线 | 连接 SPI 及控制引脚 |
| USB 数据线 | 供电与烧录 |

>  **供电注意**：TFT 模块请使用 **3.3V** 供电与逻辑电平，除非模块明确标注支持 5V，否则不要接 5V。

---

##  接线参考

引脚需与 `TFT_eSPI` 库中的 `User_Setup.h` 保持一致。以下为常见 ESP32 VSPI 参考接线，可按实际开发板调整：

| TFT 引脚 | ESP32 引脚（示例） | 说明 |
|---|---|---|
| VCC | 3.3V | 电源 |
| GND | GND | 地 |
| SCL / SCK | GPIO 18 | SPI 时钟 |
| SDA / MOSI | GPIO 23 | SPI 数据 |
| CS | GPIO 5 | 片选 |
| DC / RS | GPIO 2 | 数据/命令 |
| RST | GPIO 4 | 复位 |
| BL / LED | 3.3V 或 GPIO | 背光 |

> 若屏幕为 ESP32-S3 / C3 等变体，请按对应开发板引脚图调整，并在 `User_Setup.h` 中同步修改。

---

##  依赖库

在 Arduino IDE 库管理器中安装：

1. **TFT_eSPI**（需手动修改 `User_Setup.h`）
2. **ArduinoJson**（建议 v6 或 v7）

ESP32 核心自带：

- `WiFi.h`
- `HTTPClient.h`
- `WiFiClientSecure.h`
- `SPI.h`

---

##  TFT_eSPI配置

打开 Arduino 库目录下的：

```text
文档/Arduino/libraries/TFT_eSPI/User_Setup.h
```

确保包含类似配置（按你的屏幕和接线修改）：

```cpp
#define ST7789_DRIVER
// 若白屏可尝试：
// #define ST7789_2_DRIVER

#define TFT_WIDTH  240
#define TFT_HEIGHT 320

#define TFT_MOSI 23
#define TFT_SCLK 18
#define TFT_CS   5
#define TFT_DC   2
#define TFT_RST  4

#define SPI_FREQUENCY 40000000
// 若显示异常可降为 27000000 或 10000000
```

> 若背景与文字颜色反相，可在 `User_Setup.h` 中切换 `TFT_INVERSION_ON` / `TFT_INVERSION_OFF`，或在代码中调用 `tft.invertDisplay(false)`。

---

##  快速开始

1. 克隆或下载本项目。
2. 用 Arduino IDE 打开 `esp32/esp32.ino`。
3. 修改文件顶部的用户配置区：

```cpp
const char* ssid     = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";
```

4. 按需修改天气地区、高考日期、备考起始日期。
5. 选择开发板 `ESP32 Dev Module` 与对应端口。
6. 编译并上传。

>  **安全提醒**：上传 GitHub 前请确认不要把真实 WiFi 密码提交到公开仓库。

---

##  参数配置说明

| 配置项 | 说明 |
|---|---|
| `DEBUG_WEATHER` | `1` 调试模式：上电查天气 + 每 60 秒刷新；`0` 正式模式：仅上电一次 + 4 个定时点 |
| `ssid` / `password` | WiFi 名称与密码 |
| `WEATHER_ADCODE` | 地区行政区划代码，例如 `320722` 表示江苏省连云港市东海县 |
| `WEATHER_CITY_NAME` | 屏幕显示的英文城市名 |
| `ntpServer` | NTP 服务器，默认 `ntp.aliyun.com` |
| `GAOKAO_YEAR/MONTH/DAY` | 高考目标日期 |
| `TERM_START_YEAR/MONTH/DAY` | 高三备考进度条起始日期 |
| `WEATHER_HOURS/MINUTES` | 每日定时天气查询时间点 |

---

##  天气查询策略

正式模式（`DEBUG_WEATHER = 0`）下：

- 上电后查询一次，避免界面一直显示 `Loading`；
- 之后每天仅在以下 4 个时间点查询：
  - `05:30`
  - `05:45`
  - `23:00`
  - `23:30`
- 其余时间不发起天气请求，保持静默；
- 跨天自动重置定时标记。

调试模式（`DEBUG_WEATHER = 1`）下：

- 上电立即查询；
- 每 60 秒刷新一次，方便调试天气显示与图标。

天气接口示例：

```text
https://uapis.cn/api/v1/misc/weather?adcode=320722&lang=zh
```

---

##  防闪烁与内存优化

早期使用全屏 Sprite（320×240×16bit ≈ 150KB）会导致经典 ESP32 内部 RAM 紧张，出现闪屏、黑屏或反复重启。本项目采用以下方案：

- **局部 Sprite**：

| 区域 | 尺寸 | 内存占用（16 位色深） |
|---|---|---|
| 顶部状态栏 | 320×26 | ≈ 16.6KB |
| 时钟 | 260×40 | ≈ 20.8KB |
| 倒计时 | 136×84 | ≈ 22.8KB |
| 天气 | 136×84 | ≈ 22.8KB |

总占用约 **83KB**，稳定运行于无 PSRAM 的经典 ESP32。

- **按需刷新**：
  - 状态栏：分钟变化或 WiFi 状态变化时刷新；
  - 时钟：秒变化时刷新；
  - 倒计时：天数或进度变化时刷新；
  - 天气：获取到新数据时刷新。
- **关闭 `initDMA()`**：部分 ST7789 模块开启 DMA 后易出现撕裂或闪烁，局部 Sprite 直接推送更稳定。
- **日期计算**：使用 `daysFromCivil()` 纯日期算法，避免 `mktime()` 受时区和夏令时影响。

---

##  常见问题

### 1. 屏幕白屏 / 花屏

- 确认 `User_Setup.h` 中驱动为 `ST7789_DRIVER`，不行再试 `ST7789_2_DRIVER`；
- 检查 CS / DC / RST / SCLK / MOSI 接线；
- 降低 `SPI_FREQUENCY` 到 10MHz~27MHz 测试；
- 确认屏幕供电为 3.3V。

### 2. 背景白、文字黑

ST7789 初始化可能开启了反相，在 `User_Setup.h` 中切换：

```cpp
#define TFT_INVERSION_OFF
```

或在代码中调用：

```cpp
tft.invertDisplay(false);
```

### 3. 颜色红蓝颠倒

在 `User_Setup.h` 中切换：

```cpp
#define TFT_RGB_ORDER TFT_BGR
```

### 4. 天气一直显示 Loading

- 检查 WiFi 是否连接成功（串口会输出 IP）；
- 检查 `WEATHER_ADCODE` 是否有效；
- 打开 `DEBUG_WEATHER 1` 查看串口原始 JSON 返回；
- 确认已先完成 NTP 校时，HTTPS 请求依赖正确系统时间。

### 5. 上传后闪几下黑屏

通常是内存不足或看门狗复位。请确认：

- 没有创建全屏 Sprite；
- 四个局部 Sprite 尺寸与代码一致；
- 未开启 PSRAM 选项（无 PSRAM 的板子开启会崩溃）。

---

##  项目结构

```text
.
└── esp32/
    ├── esp32.ino      # 主程序
    └── README.md          # 项目说明
```
---

##  License

本项目采用 MIT License，可自由用于学习与个人项目。
