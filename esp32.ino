/*
 * ============================================================================
 * 项目名称：ESP32 高考倒计时 + 网络时钟 + 天气看板
 * ============================================================================
 *
 * 【项目简介】
 *   本项目基于 ESP32 和 ST7789 SPI TFT 屏幕（320x240 横屏），实现一个桌面看板：
 *   1. 实时时钟：上电通过 NTP 校时，之后每小时同步一次，其余时间由 ESP32 内部 RTC 走时；
 *   2. 日期与星期显示；
 *   3. 高考倒计时：自动计算距离指定高考日期的天数，并显示高三学年进度条；
 *   4. 天气显示：通过 uapis.cn 免费天气接口获取指定地区天气与温度，并绘制天气图标；
 *   5. 定时天气查询：默认每天 5:30、5:45、23:00、23:30 查询，其余时间保持静默；
 *   6. 调试模式：可通过 DEBUG_WEATHER 开关启用“上电即查 + 每 60 秒刷新”，方便调试；
 *   7. 防闪烁：所有动态区域均使用局部 TFT_eSprite 离屏绘制后一次性推送，
 *      不使用全屏 Sprite，避免内存耗尽和屏幕闪烁。
 *
 * 【硬件要求】
 *   - 主控：ESP32 Dev Module（经典 ESP32，无 PSRAM 也可稳定运行）
 *   - 屏幕：ST7789 驱动 SPI TFT，分辨率 240x320，代码中使用 setRotation(1) 横屏 320x240
 *   - 接线：CS / DC / RST / MOSI / SCLK / BL / VCC / GND 按 TFT_eSPI 配置连接
 *   - 注意：屏幕 VCC 与逻辑电平务必使用 3.3V，除非模块明确支持 5V
 *
 * 【依赖库】
 *   1. TFT_eSPI        —— 需手动修改库目录下的 User_Setup.h 配置驱动与引脚
 *   2. ArduinoJson     —— 用于解析天气接口返回的 JSON
 *   3. WiFi / HTTPClient / WiFiClientSecure —— ESP32 核心自带
 *
 * 【TFT_eSPI 配置提示】
 *   在 Arduino/libraries/TFT_eSPI/User_Setup.h 中：
 *   - 启用对应驱动，例如：#define ST7789_DRIVER（白屏可尝试 ST7789_2_DRIVER）
 *   - 设置分辨率：#define TFT_WIDTH 240  #define TFT_HEIGHT 320
 *   - 配置 TFT_MOSI / TFT_SCLK / TFT_CS / TFT_DC / TFT_RST
 *   - 如出现白底黑字，调整 TFT_INVERSION_ON / TFT_INVERSION_OFF
 *
 * 【使用说明】
 *   1. 修改下方“用户配置区”中的 WiFi 名称、密码；
 *   2. 按需修改 WEATHER_ADCODE（地区行政编码）、高考日期、高三起始日期；
 *   3. 调试天气时可把 DEBUG_WEATHER 设为 1；正式部署改为 0；
 *   4. 由于默认字体不支持中文，界面标签使用英文，避免显示方块或空白。
 *
 * 【防闪烁设计说明】
 *   - 顶部状态栏、时钟、倒计时、天气分别使用独立的 TFT_eSprite；
 *   - 各区域仅在数据变化时重绘：
 *       状态栏：分钟变化或 WiFi 状态变化时刷新；
 *       时钟：秒变化时刷新；
 *       倒计时：天数或进度百分比变化时刷新；
 *       天气：获取到新天气数据时刷新；
 *   - 未启用 tft.initDMA()，避免部分 ST7789 模块出现撕裂或闪烁；
 *   - 倒计时日期计算使用 daysFromCivil() 纯日期算法，避免 mktime 受时区/夏令时影响。
 *
 * ============================================================================
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>

// ================= 调试与用户配置区 =================

// 天气调试开关：
// 1 = 调试模式：上电立即查询天气，并每 60 秒刷新一次，便于观察效果；
// 0 = 正式模式：上电查询一次，之后仅在 5:30 / 5:45 / 23:00 / 23:30 查询。
#define DEBUG_WEATHER 1

// WiFi 账号密码
const char* ssid     = "wifi名称";
const char* password = "wifi密码";

// 天气地区配置
// 320722 = 江苏省连云港市东海县（中国行政区划代码）
const String WEATHER_ADCODE    = "320722";
// 屏幕显示的英文城市名（默认字体不支持中文，因此使用英文缩写）
const String WEATHER_CITY_NAME = "DONGHAI";

// NTP 时间服务器与北京时间偏移
const char* ntpServer      = "ntp.aliyun.com";
const long  gmtOffset_sec  = 8 * 3600;  // UTC+8
const int   daylightOffset = 0;         // 中国无夏令时

// NTP 自动同步间隔：每小时同步一次
const unsigned long NTP_SYNC_INTERVAL_MS = 3600UL * 1000UL;

// 高考目标日期
const int GAOKAO_YEAR  = 2027;
const int GAOKAO_MONTH = 6;
const int GAOKAO_DAY   = 7;

// 高三学年进度条起始日期（用于计算已走过的备考进度）
const int TERM_START_YEAR  = 2026;
const int TERM_START_MONTH = 9;
const int TERM_START_DAY   = 1;

// 每天定时查询天气的时间点（时、分），共 4 个时间槽
const int WEATHER_HOURS[]   = {5, 5, 23, 23};
const int WEATHER_MINUTES[] = {30, 45, 0, 30};
const int WEATHER_SLOTS     = 4;

// ================= 全局对象 =================

// TFT_eSPI 对象，引脚与驱动在库的 User_Setup.h 中配置
TFT_eSPI tft = TFT_eSPI();

// 局部 Sprite：只在内存中开辟各区域对应大小，绘制完成后一次性推送屏幕，
// 避免“先清屏再画字”造成中间空白帧闪烁。
// 总内存约 83KB，经典 ESP32 可安全运行。
TFT_eSprite sprHeader    = TFT_eSprite(&tft); // 顶部状态栏：320x26 ≈ 16.6KB
TFT_eSprite sprClock     = TFT_eSprite(&tft); // 时钟区域：260x40 ≈ 20.8KB
TFT_eSprite sprCountdown = TFT_eSprite(&tft); // 倒计时卡片：136x84 ≈ 22.8KB
TFT_eSprite sprWeather   = TFT_eSprite(&tft); // 天气卡片：136x84 ≈ 22.8KB

// 颜色变量（在 setup 中通过 tft.color565 初始化）
uint16_t C_BG, C_HEADER, C_CARD, C_CARD_IN;
uint16_t C_BLUE, C_YELLOW, C_GREEN, C_TEXT, C_MUTED, C_RED;

// ================= 状态与缓存变量 =================

String weatherRaw         = "Sunny";   // 天气接口返回的原始文本，用于判断图标类型
String weatherText        = "Loading"; // 屏幕显示的英文天气描述
String temperature        = "--.- C";  // 温度字符串
String lastWeatherTimeStr = "--:--";   // 最近一次天气更新时间
bool weatherDirty         = true;      // 天气数据更新标记，为 true 时需要重绘天气卡片

int daysRemaining    = -1;     // 距离高考剩余天数
int termProgress     = 0;      // 高三备考进度百分比
int lastRenderedDays = -9999;  // 上次绘制的天数，避免重复刷新
int lastRenderedPct  = -9999;  // 上次绘制的进度百分比

int lastClockSec   = -1;       // 上次绘制的秒数，秒变化才刷时钟
int lastHeaderMin  = -1;       // 上次绘制状态栏的分钟数
int lastWiFiState  = -1;       // 上次 WiFi 状态
int lastCheckedDay = -1;       // 上次检查天气定时的日期，用于跨天重置标记

// 当天 4 个天气时间槽是否已触发
bool weatherDone[WEATHER_SLOTS] = {false, false, false, false};

// 非阻塞定时计数器
unsigned long lastDisplayUpdate    = 0;
unsigned long lastNtpSyncMs        = 0;
unsigned long lastWiFiRetryMs      = 0;
unsigned long lastDebugWeatherMs   = 0;
unsigned long lastWeatherAttemptMs = 0;

// ================= 工具函数 =================

/**
 * 判断 NTP 时间是否已经有效同步。
 * 若年份小于 2024，一般说明尚未完成校时，仍处于默认初始时间。
 */
bool isTimeValid(const struct tm* ti) {
  return (ti->tm_year + 1900) >= 2024;
}

/**
 * 获取当前本地时间，超时 10ms，避免阻塞主循环。
 */
bool getCurrentTime(struct tm* ti) {
  return getLocalTime(ti, 10);
}

/**
 * 纯日期转“自 1970-01-01 起的天数”的算法（Howard Hinnant 算法）。
 * 不依赖 mktime，不受时区、夏令时影响，适合做精确的天数差计算。
 */
long daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int>(doe) - 719468;
}

/**
 * 将天气接口返回的中文天气描述映射为英文显示，
 * 同时保留原始字符串 weatherRaw 用于判断应该绘制哪种天气图标。
 */
void mapWeatherText(const String& raw) {
  weatherRaw = raw;

  if (raw.indexOf("晴") >= 0 && raw.indexOf("云") < 0)       weatherText = "Sunny";
  else if (raw.indexOf("雷") >= 0)                           weatherText = "Thunder";
  else if (raw.indexOf("雨") >= 0)                           weatherText = "Rain";
  else if (raw.indexOf("雪") >= 0)                           weatherText = "Snow";
  else if (raw.indexOf("阴") >= 0)                           weatherText = "Overcast";
  else if (raw.indexOf("云") >= 0)                           weatherText = "Cloudy";
  else if (raw.indexOf("雾") >= 0 || raw.indexOf("霾") >= 0) weatherText = "Haze";
  else if (raw.length() > 0 && raw[0] < 128)                 weatherText = raw;
  else                                                       weatherText = "Unknown";
}

// ================= WiFi 管理 =================

/**
 * 上电阻塞式连接 WiFi，最多等待 timeoutMs 毫秒。
 * 连接失败不会死等，后续由 loop() 中的 checkWiFiReconnect() 后台重试。
 */
void connectWiFiBlocking(uint32_t timeoutMs = 15000) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  Serial.print("Connecting WiFi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nWiFi OK, IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\nWiFi timeout");
  }
}

/**
 * 非阻塞 WiFi 重连：
 * 当 WiFi 断开时，每 30 秒尝试重连一次，避免阻塞屏幕刷新。
 */
void checkWiFiReconnect() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (millis() - lastWiFiRetryMs < 30000UL) return;

  lastWiFiRetryMs = millis();
  Serial.println("[WiFi] Reconnecting...");
  WiFi.disconnect();
  WiFi.begin(ssid, password);
}

// ================= NTP 校时 =================

/**
 * 发起 NTP 校时请求。
 * configTime 是非阻塞的，后续时间由 ESP32 内部 RTC 自动推进。
 */
void requestNtpSync() {
  if (WiFi.status() != WL_CONNECTED) return;
  configTime(gmtOffset_sec, daylightOffset, ntpServer);
  lastNtpSyncMs = millis();
  Serial.println("[NTP] Sync requested");
}

// ================= 天气查询 =================

/**
 * 通过 uapis.cn 获取指定 adcode 的实时天气。
 *
 * 注意：
 * 1. 使用 HTTPS 时创建 WiFiClientSecure 并 setInsecure()，
 *    跳过证书校验，避免 ESP32 因缺少根证书导致握手失败；
 * 2. 增加 5 秒内不重复请求的保护，避免调试模式或定时触发重叠；
 * 3. 返回 JSON 可能是顶层字段，也可能包在 data 中，这里做了兼容。
 */
void fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Weather] WiFi offline, skip");
    return;
  }

  // 5 秒内不重复请求
  if (millis() - lastWeatherAttemptMs < 5000UL) return;
  lastWeatherAttemptMs = millis();

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  String url = "https://uapis.cn/api/v1/misc/weather?adcode=" + WEATHER_ADCODE + "&lang=zh";

  http.begin(client, url);
  http.setTimeout(8000);

  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();

    if (DEBUG_WEATHER) {
      Serial.printf("[Weather] Raw: %s\n", payload.c_str());
    }

    DynamicJsonDocument doc(2048);
    DeserializationError err = deserializeJson(doc, payload);

    if (!err) {
      JsonVariant root = doc.as<JsonVariant>();
      if (doc.containsKey("data")) root = doc["data"];

      // 天气文字
      String rawW = root["weather"] | root["text"] | "Unknown";
      mapWeatherText(rawW);

      // 温度，兼容字符串和数值两种返回形式
      double tempVal = 0.0;
      if (root["temperature"].is<const char*>()) {
        tempVal = atof(root["temperature"].as<const char*>());
      } else {
        tempVal = root["temperature"] | root["temp"] | 0.0;
      }

      char tbuf[16];
      sprintf(tbuf, "%.1f C", tempVal);
      temperature = tbuf;

      // 记录天气更新时间
      struct tm ti;
      if (getCurrentTime(&ti) && isTimeValid(&ti)) {
        char ubuf[8];
        sprintf(ubuf, "%02d:%02d", ti.tm_hour, ti.tm_min);
        lastWeatherTimeStr = ubuf;
      }

      // 标记天气需要重绘
      weatherDirty = true;

      Serial.printf("[Weather] %s / %s\n", weatherText.c_str(), temperature.c_str());
    } else {
      Serial.printf("[Weather] JSON err: %s\n", err.c_str());
    }
  } else {
    Serial.printf("[Weather] HTTP %d\n", httpCode);
  }

  http.end();
}

// ================= 倒计时与进度计算 =================

/**
 * 根据当前日期计算：
 * 1. 距离高考还剩多少天；
 * 2. 从高三起始日期到高考，目前已经走过的百分比。
 * 使用纯日期算法，不受时区和夏令时影响。
 */
void updateCountdownData(const struct tm* ti) {
  if (!isTimeValid(ti)) return;

  long today  = daysFromCivil(ti->tm_year + 1900, ti->tm_mon + 1, ti->tm_mday);
  long target = daysFromCivil(GAOKAO_YEAR, GAOKAO_MONTH, GAOKAO_DAY);
  long start  = daysFromCivil(TERM_START_YEAR, TERM_START_MONTH, TERM_START_DAY);

  long diff = target - today;
  daysRemaining = (diff > 0) ? (int)diff : 0;

  if (target > start) {
    int pct = (int)(((today - start) * 100L) / (target - start));
    termProgress = constrain(pct, 0, 100);
  } else {
    termProgress = 0;
  }
}

// ================= 天气图标绘制 =================

/**
 * 在指定 Sprite 上绘制简单天气图标。
 * 根据 weatherRaw 中的中文关键字或 weatherText 英文描述选择图标：
 * 太阳、云、雨、雪、阴天等。
 */
void drawWeatherIcon(TFT_eSprite* spr, int cx, int cy) {
  bool isSunny  = (weatherRaw.indexOf("晴") >= 0 && weatherRaw.indexOf("云") < 0) || weatherText == "Sunny";
  bool isRain   = (weatherRaw.indexOf("雨") >= 0 || weatherRaw.indexOf("雷") >= 0) ||
                  weatherText == "Rain" || weatherText == "Thunder";
  bool isSnow   = (weatherRaw.indexOf("雪") >= 0) || weatherText == "Snow";
  bool isCloudy = (weatherRaw.indexOf("云") >= 0 || weatherRaw.indexOf("阴") >= 0 ||
                   weatherRaw.indexOf("雾") >= 0 || weatherRaw.indexOf("霾") >= 0) ||
                  weatherText == "Cloudy" || weatherText == "Overcast" || weatherText == "Haze";

  if (isSunny) {
    // 太阳：中心圆 + 8 条光芒
    spr->fillCircle(cx, cy, 8, C_YELLOW);
    for (int a = 0; a < 360; a += 45) {
      float rad = a * PI / 180.0;
      spr->drawLine(cx + cos(rad) * 11, cy + sin(rad) * 11,
                    cx + cos(rad) * 15, cy + sin(rad) * 15, C_YELLOW);
    }
  } else if (isRain || isSnow) {
    // 云 + 雨滴/雪花
    spr->fillCircle(cx - 6, cy - 2, 7, C_TEXT);
    spr->fillCircle(cx + 4, cy - 4, 9, C_TEXT);
    spr->fillCircle(cx + 9, cy + 1, 6, C_TEXT);
    spr->fillRect(cx - 8, cy, 22, 6, C_TEXT);

    if (isRain) {
      for (int i = 0; i < 3; i++) {
        spr->drawLine(cx - 4 + i * 7, cy + 9, cx - 7 + i * 7, cy + 15, C_BLUE);
      }
    } else {
      spr->fillCircle(cx - 4, cy + 12, 2, C_TEXT);
      spr->fillCircle(cx + 4, cy + 13, 2, C_TEXT);
      spr->fillCircle(cx + 10, cy + 11, 2, C_TEXT);
    }
  } else if (isCloudy) {
    // 多云：太阳 + 云
    spr->fillCircle(cx + 6, cy - 7, 7, C_YELLOW);
    spr->fillCircle(cx - 6, cy + 2, 8, C_TEXT);
    spr->fillCircle(cx + 2, cy, 10, C_TEXT);
    spr->fillCircle(cx + 9, cy + 4, 7, C_TEXT);
    spr->fillRect(cx - 6, cy + 4, 18, 6, C_TEXT);
  } else {
    // 未知/默认云
    spr->fillCircle(cx - 4, cy, 8, C_MUTED);
    spr->fillCircle(cx + 6, cy - 2, 9, C_MUTED);
    spr->fillRect(cx - 4, cy + 2, 18, 6, C_MUTED);
  }
}

// ================= 静态界面绘制 =================

/**
 * 绘制所有不会动态变化的界面元素：
 * 背景、顶部栏底色、卡片圆角框、标题文字等。
 * 只在 setup() 中调用一次，避免反复全屏清屏造成闪烁。
 */
void drawStaticUI() {
  tft.fillScreen(C_BG);

  // 顶部状态栏
  tft.fillRect(0, 0, 320, 26, C_HEADER);
  tft.drawFastHLine(0, 26, 320, C_BLUE);

  // 时钟卡片外框与标题
  tft.fillRoundRect(8, 32, 304, 76, 10, C_CARD);
  tft.drawRoundRect(8, 32, 304, 76, 10, C_BLUE);
  tft.fillRoundRect(12, 40, 4, 60, 2, C_BLUE);
  tft.setTextColor(C_BLUE, C_CARD);
  tft.setTextSize(2);
  tft.drawString("SYSTEM TIME", 22, 39);

  // 倒计时卡片外框与标题
  tft.fillRoundRect(8, 116, 148, 116, 10, C_CARD);
  tft.drawRoundRect(8, 116, 148, 116, 10, C_YELLOW);
  tft.fillRoundRect(12, 124, 4, 100, 2, C_YELLOW);
  tft.setTextColor(C_YELLOW, C_CARD);
  tft.setTextSize(2);
  tft.drawString("GAOKAO 2027", 24, 122);

  // 天气卡片外框与标题
  tft.fillRoundRect(164, 116, 148, 116, 10, C_CARD);
  tft.drawRoundRect(164, 116, 148, 116, 10, C_GREEN);
  tft.fillRoundRect(168, 124, 4, 100, 2, C_GREEN);
  tft.setTextColor(C_GREEN, C_CARD);
  tft.setTextSize(2);
  tft.drawString(WEATHER_CITY_NAME + " WEATHER", 180, 122);
}

// ================= 动态区域刷新 =================

/**
 * 刷新顶部状态栏（日期、星期、WiFi 状态）。
 * 仅当“分钟变化”或“WiFi 状态变化”或 force=true 时才重绘。
 * 整个过程在 sprHeader 内完成，最后一次性推送，避免闪烁。
 */
void updateHeader(const struct tm* ti, bool force = false) {
  if (!isTimeValid(ti)) return;

  int wday = ti->tm_wday % 7;
  if (wday < 0) wday += 7;
  static const char* weekStr[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

  int wifiState = (WiFi.status() == WL_CONNECTED) ? 1 : 0;

  if (!force && ti->tm_min == lastHeaderMin && wifiState == lastWiFiState) return;

  lastHeaderMin = ti->tm_min;
  lastWiFiState = wifiState;

  sprHeader.fillSprite(C_HEADER);

  char buf[32];
  sprintf(buf, "%04d-%02d-%02d %s",
          ti->tm_year + 1900, ti->tm_mon + 1, ti->tm_mday, weekStr[wday]);

  sprHeader.setTextColor(C_TEXT, C_HEADER);
  sprHeader.setTextSize(2);
  sprHeader.drawString(buf, 10, 5);

  // WiFi 状态指示圆点 + 文本
  sprHeader.fillCircle(232, 13, 4, wifiState ? C_GREEN : C_RED);
  sprHeader.setTextColor(C_MUTED, C_HEADER);
  sprHeader.setTextSize(1);
  sprHeader.drawString(wifiState ? "WiFi OK" : "WiFi OFF", 240, 9);

  sprHeader.pushSprite(0, 0);
}

/**
 * 刷新时钟区域。
 * 只有秒数变化时才重绘，内容在 sprClock 内完成后一次性推送。
 */
void updateClock(const struct tm* ti) {
  char timeBuf[16];

  if (isTimeValid(ti)) {
    sprintf(timeBuf, "%02d:%02d:%02d", ti->tm_hour, ti->tm_min, ti->tm_sec);
    if (ti->tm_sec == lastClockSec) return;
    lastClockSec = ti->tm_sec;
  } else {
    sprintf(timeBuf, "--:--:--");
  }

  sprClock.fillSprite(C_CARD);
  sprClock.setTextColor(C_TEXT, C_CARD);
  sprClock.setTextSize(5);
  sprClock.drawString(timeBuf, 10, 0);
  sprClock.pushSprite(34, 56);
}

/**
 * 刷新高考倒计时卡片：
 * - 大号天数数字；
 * - 高三备考进度条；
 * - 进度百分比文字。
 * 仅当天数或进度百分比变化时重绘。
 */
void updateCountdownUI(bool force = false) {
  if (!force && daysRemaining == lastRenderedDays && termProgress == lastRenderedPct) return;

  lastRenderedDays = daysRemaining;
  lastRenderedPct  = termProgress;

  sprCountdown.fillSprite(C_CARD);

  if (daysRemaining < 0) {
    sprCountdown.setTextColor(C_MUTED, C_CARD);
    sprCountdown.setTextSize(2);
    sprCountdown.drawString("Syncing...", 6, 30);
  } else {
    // 剩余天数大数字
    char numBuf[12];
    sprintf(numBuf, "%d", daysRemaining);

    sprCountdown.setTextColor(C_YELLOW, C_CARD);
    sprCountdown.setTextSize(5);
    sprCountdown.drawString(numBuf, 4, 0);

    int numW = strlen(numBuf) * 30;
    sprCountdown.setTextColor(C_TEXT, C_CARD);
    sprCountdown.setTextSize(3);
    sprCountdown.drawString("D", 4 + numW + 4, 16);

    // 进度条底槽
    sprCountdown.fillRoundRect(4, 54, 128, 6, 3, C_CARD_IN);

    // 进度条填充
    int fillW = map(termProgress, 0, 100, 0, 128);
    if (fillW > 0) {
      sprCountdown.fillRoundRect(4, 54, fillW, 6, 3, C_YELLOW);
    }

    // 进度百分比文字
    sprCountdown.setTextColor(C_MUTED, C_CARD);
    sprCountdown.setTextSize(1);
    char sub[32];
    sprintf(sub, "PROGRESS %d%%", termProgress);
    sprCountdown.drawString(sub, 4, 68);
  }

  sprCountdown.pushSprite(14, 142);
}

/**
 * 刷新天气卡片：
 * - 天气图标；
 * - 温度；
 * - 英文天气描述；
 * - 最近更新时间。
 * 仅在 weatherDirty 或 force=true 时重绘。
 */
void updateWeatherUI(bool force = false) {
  if (!force && !weatherDirty) return;
  weatherDirty = false;

  sprWeather.fillSprite(C_CARD);

  drawWeatherIcon(&sprWeather, 24, 26);

  sprWeather.setTextColor(C_TEXT, C_CARD);
  sprWeather.setTextSize(2);
  sprWeather.drawString(temperature, 48, 8);

  sprWeather.setTextColor(C_GREEN, C_CARD);
  sprWeather.setTextSize(2);
  sprWeather.drawString(weatherText, 48, 34);

  sprWeather.setTextColor(C_MUTED, C_CARD);
  sprWeather.setTextSize(1);
  char up[24];
  sprintf(up, "UP %s", lastWeatherTimeStr.c_str());
  sprWeather.drawString(up, 6, 68);

  sprWeather.pushSprite(170, 142);
}

// ================= 定时天气检查 =================

/**
 * 检查当前时间是否到达预设的 4 个天气查询点：
 * 5:30、5:45、23:00、23:30。
 * 每天只触发一次，跨天时自动清空 weatherDone 标记。
 */
void checkScheduledWeather(const struct tm* ti) {
  if (!isTimeValid(ti)) return;

  int today = (ti->tm_year + 1900) * 10000 + (ti->tm_mon + 1) * 100 + ti->tm_mday;

  // 跨天重置
  if (today != lastCheckedDay) {
    lastCheckedDay = today;
    for (int i = 0; i < WEATHER_SLOTS; i++) weatherDone[i] = false;
  }

  // 匹配时间点
  for (int i = 0; i < WEATHER_SLOTS; i++) {
    if (!weatherDone[i] &&
        ti->tm_hour == WEATHER_HOURS[i] &&
        ti->tm_min  == WEATHER_MINUTES[i]) {
      weatherDone[i] = true;
      Serial.printf("[Weather] Scheduled %02d:%02d\n", ti->tm_hour, ti->tm_min);
      fetchWeather();
    }
  }
}

// ================= setup =================

void setup() {
  Serial.begin(115200);
  delay(200);

  // 初始化颜色（RGB565）
  C_BG      = tft.color565(12, 16, 24);
  C_HEADER  = tft.color565(20, 28, 42);
  C_CARD    = tft.color565(22, 32, 48);
  C_CARD_IN = tft.color565(35, 48, 68);
  C_BLUE    = tft.color565(56, 189, 248);
  C_YELLOW  = tft.color565(250, 204, 21);
  C_GREEN   = tft.color565(52, 211, 153);
  C_TEXT    = tft.color565(241, 245, 249);
  C_MUTED   = tft.color565(148, 163, 184);
  C_RED     = tft.color565(239, 68, 68);

  // 初始化屏幕
  // 注意：不启用 initDMA()，局部 Sprite 直接推送更稳定，避免部分 ST7789 撕裂/闪烁
  tft.init();
  tft.setRotation(1); // 横屏 320x240
  drawStaticUI();

  // 创建局部 Sprite（每个只覆盖对应区域，防止内存不足）
  sprHeader.setColorDepth(16);
  if (!sprHeader.createSprite(320, 26)) Serial.println("[ERR] sprHeader");

  sprClock.setColorDepth(16);
  if (!sprClock.createSprite(260, 40)) Serial.println("[ERR] sprClock");

  sprCountdown.setColorDepth(16);
  if (!sprCountdown.createSprite(136, 84)) Serial.println("[ERR] sprCountdown");

  sprWeather.setColorDepth(16);
  if (!sprWeather.createSprite(136, 84)) Serial.println("[ERR] sprWeather");

  Serial.printf("Free heap: %u\n", ESP.getFreeHeap());

  // 连接 WiFi
  connectWiFiBlocking(15000);

  // 首次 NTP 校时 + 首次天气查询
  if (WiFi.status() == WL_CONNECTED) {
    configTime(gmtOffset_sec, daylightOffset, ntpServer);

    struct tm ti;
    if (getLocalTime(&ti, 5000)) {
      Serial.println("[NTP] First sync OK");
    }
    lastNtpSyncMs = millis();

    // 上电先查一次天气，避免屏幕一直显示 Loading
    fetchWeather();
  }

  // 初始化各动态区域显示
  struct tm now_tm;
  if (getCurrentTime(&now_tm)) {
    updateHeader(&now_tm, true);
    updateCountdownData(&now_tm);
    updateClock(&now_tm);
    updateCountdownUI(true);
  }
  updateWeatherUI(true);
}

// ================= loop =================

void loop() {
  unsigned long nowMs = millis();

  // WiFi 断开时后台重连
  checkWiFiReconnect();

  // 每小时 NTP 校时一次；其余时间完全依赖内部 RTC 走时
  if (WiFi.status() == WL_CONNECTED &&
      nowMs - lastNtpSyncMs >= NTP_SYNC_INTERVAL_MS) {
    requestNtpSync();
  }

  // 每 200ms 检查一次时间，但实际只有在秒/分/数据变化时才刷新对应区域
  if (nowMs - lastDisplayUpdate >= 200UL) {
    lastDisplayUpdate = nowMs;

    struct tm now_tm;
    if (getCurrentTime(&now_tm)) {
      updateHeader(&now_tm);
      updateCountdownData(&now_tm);
      updateClock(&now_tm);
      updateCountdownUI();
      updateWeatherUI();
      checkScheduledWeather(&now_tm);
    } else {
      // 时间尚未有效时仅尝试刷新时钟占位
      updateClock(&now_tm);
    }
  }

#if DEBUG_WEATHER
  // 调试模式：每 60 秒刷新一次天气，方便观察显示效果
  if (WiFi.status() == WL_CONNECTED &&
      nowMs - lastDebugWeatherMs >= 60000UL) {
    lastDebugWeatherMs = nowMs;
    fetchWeather();
  }
#endif
}