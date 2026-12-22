#include <TFT_eSPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h> // ติดตั้งผ่าน Arduino Library Manager (ArduinoJson by Benoit Blanchon)

TFT_eSPI tft = TFT_eSPI();

// Wi-Fi Config
const char* ssid = "H101-2.4GHz";
const char* password = "0817115775";

// ตั้งค่า IP ของเครื่องคอมพิวเตอร์ที่รัน bridge_server.js
const char* apiUrl = "http://192.168.10.99:5000/api/quota";

// กำหนดรอบการดึงข้อมูล (ทุกๆ 10 วินาที)
const unsigned long refreshInterval = 10000;
unsigned long lastFetchTime = 0;

bool isFirstDraw = true;
bool lastWiFiConnected = false;

// =========================================================================
// Layout 320x240:
// แผง 0: ANTIGRAVITY (Gemini / Claude & GPT / Argon) (กรอบบนสุด)
// แผง 1: CLAUDE CODE (Plan Limits Weekly / 5H)
// แผง 2: OPENAI CODEX (Weekly Limit & Plan)
// แผง 3: SPARK x2 (DGX Spark 2 เครื่อง S1/S2 + โมเดล Qwen3.8 และ Typhoon OCR)
// แผง 4: AI9700 (llama-server บน Radeon AI PRO R9700: Host, GPU/VRAM, Model & Slots)
// ทุกแผงเว้นห่างกัน 2px และแผงสุดท้ายจบที่แถว 238
// =========================================================================
const int PANELS = 5;
const int HEADER_H[PANELS] = { 14, 14, 14, 14, 14 };
const int PANEL_Y[PANELS]  = { 1, 59, 91, 123, 187 };
const int PANEL_H[PANELS]  = { 56, 30, 30, 62, 52 };

const uint16_t HEADER_BG[PANELS]      = { 0x19CD, 0x6162, 0x1208, 0x1204, 0x3809 }; // แถบหัวแผงสีประจำค่าย: น้ำเงินสเลท (Antigravity) / น้ำตาลอิฐส้ม (Claude) / เขียวอมฟ้าทีล (Codex) / มรกตไซเบอร์ (Spark) / แดงเลือดหมู Radeon (AI9700)
const uint16_t PANEL_BG[PANELS]        = { TFT_BLACK, TFT_BLACK, TFT_BLACK, TFT_BLACK, TFT_BLACK }; // ตัวกรอบเนื้อหาข้อมูลสีดำสนิท คมชัดสูงสุด
const uint16_t PANEL_BORDER[PANELS]    = { 0x4B0D, 0x6A06, 0x3CB1, 0x2D86, 0x7012 };
const uint16_t PANEL_TAG_COLOR[PANELS] = { TFT_WHITE, TFT_WHITE, TFT_WHITE, TFT_WHITE, TFT_WHITE }; // ตัวหนังสือชื่อบริการสีขาวคมชัด
const char* PANEL_TAG[PANELS]          = { "ANTIGRAVITY", "CLAUDE CODE", "OPENAI CODEX", "SPARK x2", "AI9700" };
const char* PANEL_HOST_IP[PANELS]      = { "", "", "", ".1.23/.1.26", "10.104.1.24" };

const int LABEL_X = 8;

// -------------------------------------------------------------------------
// 1. ข้อมูล Antigravity IDE (แผง 0)
// -------------------------------------------------------------------------
bool ideRunning = true;
int geminiWeekly = 100, gemini5Hr = 100;
String geminiWeeklyReset = "", gemini5HrReset = "";
int claudeWeekly = 100, claude5Hr = 100;
String claudeWeeklyReset = "", claude5HrReset = "";
int argonWeekly = -1;            // -1 = IDE ไม่มีกลุ่ม Gemini 4 Argon
String argonWeeklyReset = "";

// -------------------------------------------------------------------------
// 2. ข้อมูล Claude Code (แผง 1)
// -------------------------------------------------------------------------
int ccWeekly = 100, cc5Hr = 100;
String ccWeeklyReset = "", cc5HrReset = "";
String ccPlanType = "";
bool ccStale = false; // bridge ดึงโควต้าไม่สำเร็จ ค่า % เป็นค่าเก่า

// -------------------------------------------------------------------------
// 3. ข้อมูล OpenAI Codex (แผง 2)
// -------------------------------------------------------------------------
bool codexConnected = false;
String codexPlanType = "";
int codexPrimaryPercent = -1;
String codexPrimaryReset = "";

// -------------------------------------------------------------------------
// 4. ข้อมูล SPARK x2 (แผง 3) เหมือนจอ eInk
//    คีย์ spark* = Spark-01 + Qwen3.8, spark2* = Spark-02, typhoon* = Typhoon OCR บน Spark-02
// -------------------------------------------------------------------------
struct SparkNode {
  bool connected = false;
  int cpu = 0, ram = 0, gpu = 0;
  String ramRatio = "0G/0G";
};

struct SparkModel {
  String name = "";
  String status = "Offline"; // Active / Ready / Offline
  String nodes = "";         // เครื่องที่รันโมเดลนี้ เช่น "S1+S2"
  String todayTokens = "0";
  String speed = "";
  int kvCache = 0;           // % KV cache ที่ใช้อยู่ (แถบสถานะการใช้งานของโมเดล)
};

SparkNode sparkS1, sparkS2;
SparkModel sparkQwen, sparkTyphoon;
String sparkClusterStatus = "Offline";
String sparkAllTokens = "0";

// -------------------------------------------------------------------------
// 5. ข้อมูล AI9700 Local AI (แผง 4)
// -------------------------------------------------------------------------
bool ai9700Connected = false;
String ai9700Model = "Local AI";
String ai9700Status = "Offline";
int ai9700Cpu = 0, ai9700Ram = 0, ai9700Gpu = 0, ai9700Vram = 0;
String ai9700RamRatio = "0G/0G", ai9700VramRatio = "0G/0G";
int ai9700SlotsBusy = 0, ai9700SlotsTotal = 0;
String ai9700TotalTokens = "0", ai9700TodayTokens = "0", ai9700Speed = "";

// -------------------------------------------------------------------------
// ข้อมูล Header รวม
// -------------------------------------------------------------------------
String panelLastUpdated[PANELS] = { "", "", "", "", "" };
bool panelRateLimited[PANELS] = { false, false, false, false, false };       // [1]=Claude Code(แผง1), [2]=Codex(แผง2)
String panelRateLimitReset[PANELS] = { "", "", "", "", "" };
String dataSource = "local";

// ประกาศฟังก์ชันล่วงหน้า
void drawWiFiIcon(int x, int y, bool connected, uint16_t bg);
void drawMiniBar(int x, int y, int w, int h, int percent, uint16_t borderCol, uint16_t fillCol, uint16_t bg);
void drawDashboardFull();
void updateDashboardValues();
void fetchAndDisplayQuota();
void drawPanelHeader(int g);
void drawAntigravityBody();
void drawClaudeCodeBody();
void drawCodexBody();
void drawSparkRowFull();
void drawAI9700Body();
void drawHostTokenRow(int rowY, int ram, const String &ramRatio, int cpu,
                      const String &todayTokens, const String &speed, uint16_t bg);
uint16_t quotaColor(int percent);
uint16_t cpuColor(int percent);

// =========================================================================
// Setup
// =========================================================================
void setup() {
  Serial.begin(115200);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  delay(500);

  String mac = WiFi.macAddress();

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextSize(2);
  tft.drawString("Connecting to Wi-Fi...", tft.width() / 2, (tft.height() / 2) - 20);

  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextSize(2);
  tft.drawString("MAC: " + mac, tft.width() / 2, (tft.height() / 2) + 15);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi Connected! IP: " + WiFi.localIP().toString());
    fetchAndDisplayQuota(); // โหลดและวาดข้อมูลจริงทันที
  } else {
    drawDashboardFull();
  }
}

void loop() {
  if (millis() - lastFetchTime >= refreshInterval) {
    lastFetchTime = millis();
    fetchAndDisplayQuota();
  }
}

// =========================================================================
// ฟังก์ชันยิง HTTP GET ไปดึงข้อมูล Quota จาก Bridge Server
// =========================================================================
void fetchAndDisplayQuota() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected. Retrying connection...");
    WiFi.reconnect();
    if (lastWiFiConnected) {
      drawWiFiIcon(290, 1, false, HEADER_BG[0]);
      lastWiFiConnected = false;
    }
    return;
  }

  HTTPClient http;
  http.begin(apiUrl);
  http.setTimeout(4000);

  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    Serial.println("Received payload: " + payload);

    DynamicJsonDocument doc(6144);
    DeserializationError error = deserializeJson(doc, payload);

    if (!error) {
      auto formatSubtext = [](String s) -> String {
        s.trim();
        if (s.equalsIgnoreCase("null")) return "";
        s.replace("Resets in ", "");
        s.replace(" days", "d");
        s.replace(" day", "d");
        s.replace(" hours", "h");
        s.replace(" hour", "h");
        s.replace(" minutes", "m");
        s.replace(" minute", "m");
        return s;
      };

      // 1. Antigravity IDE (แผง 0)
      ideRunning = doc.containsKey("ideRunning") ? doc["ideRunning"].as<bool>() : true;
      geminiWeekly = doc["geminiWeekly"] | 100;
      gemini5Hr = doc["gemini5Hr"] | 100;
      geminiWeeklyReset = formatSubtext(doc["geminiWeeklyReset"] | doc["geminiWeeklySubtext"] | "");
      gemini5HrReset = formatSubtext(doc["gemini5HrReset"] | doc["gemini5HrSubtext"] | "");
      claudeWeekly = doc["claudeWeekly"] | 100;
      claude5Hr = doc["claude5Hr"] | 100;
      claudeWeeklyReset = formatSubtext(doc["claudeWeeklyReset"] | doc["claudeWeeklySubtext"] | "");
      argonWeekly = doc["argonWeekly"] | -1;
      argonWeeklyReset = formatSubtext(doc["argonWeeklyReset"] | "");
      claude5HrReset = formatSubtext(doc["claude5HrReset"] | doc["claude5HrSubtext"] | "");
      panelLastUpdated[0] = doc["lastUpdated"] | "";

      // 2. Claude Code (แผง 1)
      ccWeekly = doc["ccWeekly"] | 100;
      cc5Hr = doc["cc5Hr"] | 100;
      ccWeeklyReset = formatSubtext(doc["ccWeeklyReset"] | doc["ccWeeklySubtext"] | "");
      cc5HrReset = formatSubtext(doc["cc5HrReset"] | doc["cc5HrSubtext"] | "");
      ccPlanType = doc["ccPlanType"] | "";
      ccStale = doc["ccStale"] | false;
      panelRateLimited[1] = doc["ccRateLimited"] | false;
      panelRateLimitReset[1] = doc["ccRateLimitReset"] | "";
      panelLastUpdated[1] = doc["ccLastUpdated"] | "";

      // 3. OpenAI Codex (แผง 2)
      codexConnected = doc["codexConnected"] | false;
      codexPlanType = doc["codexPlanType"] | "";
      codexPrimaryPercent = doc["codexPrimaryPercent"] | -1;
      codexPrimaryReset = formatSubtext(doc["codexPrimaryReset"] | "");
      panelRateLimited[2] = doc["codexRateLimited"] | false;
      panelRateLimitReset[2] = doc["codexRateLimitReset"] | "";
      panelLastUpdated[2] = doc["codexLastUpdated"] | "";

      // 4. SPARK x2 (แผง 3)
      sparkS1.connected = doc["sparkConnected"] | false;
      sparkS1.cpu = doc["sparkCpu"] | 0;
      sparkS1.ram = doc["sparkRam"] | 0;
      sparkS1.gpu = doc["sparkGpu"] | 0;
      sparkS1.ramRatio = doc["sparkRamRatio"] | "0G/0G";
      sparkS2.connected = doc["spark2Connected"] | false;
      sparkS2.cpu = doc["spark2Cpu"] | 0;
      sparkS2.ram = doc["spark2Ram"] | 0;
      sparkS2.gpu = doc["spark2Gpu"] | 0;
      sparkS2.ramRatio = doc["spark2RamRatio"] | "0G/0G";

      sparkQwen.name = doc["sparkModel"] | "Qwen3.8";
      sparkQwen.status = doc["sparkStatus"] | "Offline";
      sparkQwen.nodes = doc["qwenNodes"] | "S1+S2";
      sparkQwen.todayTokens = doc["sparkTodayTokens"] | "0";
      sparkQwen.speed = doc["sparkSpeed"] | "";
      sparkQwen.kvCache = doc["sparkKvCache"] | 0;

      sparkTyphoon.name = doc["typhoonModel"] | "typhoon-ocr";
      sparkTyphoon.status = doc["typhoonStatus"] | "Offline";
      sparkTyphoon.nodes = doc["typhoonNode"] | "S2";
      sparkTyphoon.todayTokens = doc["typhoonTodayTokens"] | "0";
      sparkTyphoon.speed = doc["typhoonSpeed"] | "";
      sparkTyphoon.kvCache = doc["typhoonKvCache"] | 0;

      sparkClusterStatus = doc["sparkClusterStatus"] | "Offline";
      sparkAllTokens = doc["sparkAllTokens"] | "0";
      panelLastUpdated[3] = doc["sparkLastUpdated"] | "";

      // 5. AI9700 Local AI (แผง 4)
      ai9700Connected = doc["ai9700Connected"] | false;
      ai9700Model = doc["ai9700Model"] | "Local AI";
      ai9700Status = doc["ai9700Status"] | "Offline";
      ai9700Cpu = doc["ai9700Cpu"] | 0;
      ai9700Ram = doc["ai9700Ram"] | 0;
      ai9700RamRatio = doc["ai9700RamRatio"] | "0G/0G";
      ai9700Gpu = doc["ai9700Gpu"] | 0;
      ai9700Vram = doc["ai9700Vram"] | 0;
      ai9700VramRatio = doc["ai9700VramRatio"] | "0G/0G";
      ai9700SlotsBusy = doc["ai9700SlotsBusy"] | 0;
      ai9700SlotsTotal = doc["ai9700SlotsTotal"] | 0;
      ai9700TotalTokens = doc["ai9700TotalTokens"] | "0";
      ai9700TodayTokens = doc["ai9700TodayTokens"] | "0";
      ai9700Speed = doc["ai9700Speed"] | "";
      panelLastUpdated[4] = doc["ai9700LastUpdated"] | "";

      dataSource = doc["dataSource"] | "local";

      if (isFirstDraw) {
        drawDashboardFull();
        isFirstDraw = false;
      } else {
        updateDashboardValues();
      }
    } else {
      Serial.print("JSON Parse error: ");
      Serial.println(error.c_str());
    }
  } else {
    Serial.printf("HTTP GET failed, error: %s (code: %d)\n", http.errorToString(httpCode).c_str(), httpCode);
  }

  http.end();
}

// =========================================================================
// ฟังก์ชันวาดไอคอน Wi-Fi ขนาดเล็ก
// =========================================================================
void drawWiFiIcon(int x, int y, bool connected, uint16_t bg) {
  uint16_t iconColor = connected ? TFT_LIGHTGREY : TFT_DARKGREY;
  int cx = x + 10;
  int cy = y + 12;

  tft.fillRect(x, y, 21, 14, bg);

  tft.drawCircle(cx, cy, 9, iconColor);
  tft.drawCircle(cx, cy, 8, iconColor);
  tft.drawCircle(cx, cy, 5, iconColor);
  tft.drawCircle(cx, cy, 4, iconColor);

  tft.fillTriangle(cx, cy, cx - 10, cy, cx - 10, cy - 10, bg);
  tft.fillTriangle(cx, cy, cx + 10, cy, cx + 10, cy - 10, bg);
  tft.fillRect(cx - 10, cy + 1, 21, 9, bg);

  tft.fillCircle(cx, cy - 1, 1, iconColor);

  if (!connected) {
    tft.drawLine(x + 3, y + 1, x + 17, y + 13, TFT_RED);
    tft.drawLine(x + 17, y + 1, x + 3, y + 13, TFT_RED);
  }
}

// =========================================================================
// ฟังก์ชันวาด Mini Bar สำหรับแถบ % (แทนวงแหวนโดนัททั้งหมด เหมือน AIToken-eInk)
// =========================================================================
void drawMiniBar(int x, int y, int w, int h, int percent, uint16_t borderCol, uint16_t fillCol, uint16_t bg) {
  percent = constrain(percent, 0, 100);
  tft.drawRect(x, y, w, h, borderCol);
  int fillW = (percent * (w - 2)) / 100;
  if (fillW > 0) {
    tft.fillRect(x + 1, y + 1, fillW, h - 2, fillCol);
  }
  if (fillW < w - 2) {
    tft.fillRect(x + 1 + fillW, y + 1, (w - 2) - fillW, h - 2, bg);
  }
}

// สีตามปริมาณโควต้าคงเหลือ (ยิ่งเยอะยิ่งดี)
uint16_t quotaColor(int percent) {
  if (percent <= 20) return TFT_RED;
  if (percent <= 50) return TFT_ORANGE;
  return TFT_GREEN;
}

// สีตาม % การใช้งาน CPU/RAM (ยิ่งน้อยยิ่งดี)
uint16_t cpuColor(int percent) {
  if (percent >= 85) return TFT_RED;
  if (percent >= 60) return TFT_ORANGE;
  return TFT_GREEN;
}

// =========================================================================
// หัวแผง: ชื่อบริการ + Plan Type + เวลาอัปเดต + Rate Limit / Wi-Fi
// =========================================================================
void drawPanelHeader(int g) {
  int y = PANEL_Y[g];
  uint16_t bg = HEADER_BG[g];
  int textY = y + (HEADER_H[g] - 8) / 2;

  int clearW = (g == 0) ? 275 : 304;
  tft.fillRect(LABEL_X, y + 1, clearW, HEADER_H[g] - 2, bg);
  tft.setTextSize(1);
  tft.setTextDatum(TL_DATUM);

  // 1. ชื่อบริการ
  tft.setTextColor(PANEL_TAG_COLOR[g], bg);
  tft.drawString(PANEL_TAG[g], LABEL_X, textY);
  int curX = LABEL_X + tft.textWidth(PANEL_TAG[g]);

  // 1.1 ป้าย Package / Plan Type / สถานะ [CLOSED]
  if (g == 0 && !ideRunning) {
    tft.setTextColor(TFT_RED, bg);
    tft.drawString("[CLOSED]", curX + 6, textY);
    curX += tft.textWidth("[CLOSED]") + 6;
  } else if (g == 1 && ccPlanType.length() > 0) {
    String plan = ccPlanType;
    plan.toUpperCase();
    String badge = "[" + plan + "]";
    tft.setTextColor(0xFFE0, bg); // สีทองสำหรับ Claude
    tft.drawString(badge, curX + 4, textY);
    curX += tft.textWidth(badge) + 4;
  } else if (g == 2 && codexPlanType.length() > 0) {
    String plan = codexPlanType;
    plan.toUpperCase();
    if (plan == "PROLITE") plan = "PRO";
    String badge = "[" + plan + "]";
    uint16_t badgeCol = (plan == "PRO" || plan == "PLUS") ? TFT_GREEN : 0x56F7;
    tft.setTextColor(badgeCol, bg);
    tft.drawString(badge, curX + 4, textY);
    curX += tft.textWidth(badge) + 4;
  }

  // 2. เวลา Last Update
  if (panelLastUpdated[g].length() > 0) {
    tft.setTextColor(0xCE79, bg); // สีเงินสว่างอ่านง่ายบนแถบสี
    tft.drawString(panelLastUpdated[g], curX + 5, textY);
    curX += tft.textWidth(panelLastUpdated[g]) + 5;
  }

  // 3. ป้ายเตือน Rate Limit หรือสถานะ Spark
  if (g == 1 && panelRateLimited[1]) {
    String msg = "RATE LIMIT " + panelRateLimitReset[1];
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(TFT_RED, bg);
    tft.drawString(msg, 310, textY);
  } else if (g == 1 && ccStale) {
    // bridge ดึงโควต้าไม่ได้ (เช่น token หมดอายุ) ค่าเป็นของเก่าตั้งแต่เวลาที่แสดงข้างหน้า
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(TFT_ORANGE, bg);
    tft.drawString("STALE", 310, textY);
  } else if (g == 2 && panelRateLimited[2]) {
    String msg = "RATE LIMIT " + panelRateLimitReset[2];
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(TFT_RED, bg);
    tft.drawString(msg, 310, textY);
  } else if (g == 3 || g == 4) {
    // แผง Local AI: สถานะ -A/-R/-X + Token รวม (All:) + IP ชิดขวา
    // Spark: สถานะรวมของคลัสเตอร์ / AI9700: SSH ได้แต่ llama-server ไม่ตอบก็ถือว่า -X
    bool conn = (g == 3) ? (sparkClusterStatus != "Offline")
                         : (ai9700Connected && ai9700Status != "Offline");
    const String &status = (g == 3) ? sparkClusterStatus : ai9700Status;
    const String &total = (g == 3) ? sparkAllTokens : ai9700TotalTokens;

    String statChar = "-R";
    uint16_t statCol = TFT_CYAN;
    if (!conn) {
      statChar = "-X";
      statCol = TFT_RED;
    } else if (status == "Active") {
      statChar = "-A";
      statCol = TFT_GREEN;
    }
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(statCol, bg);
    tft.drawString(statChar, curX + 6, textY);
    curX += tft.textWidth(statChar) + 6;

    if (conn && total.length() > 0 && total != "0") {
      tft.setTextColor(0x7FE0, bg);
      tft.drawString("All:", curX + 8, textY);
      tft.setTextColor(TFT_WHITE, bg);
      tft.drawString(total, curX + 8 + tft.textWidth("All:") + 4, textY);
    }

    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(0xCE79, bg);
    tft.drawString(PANEL_HOST_IP[g], 310, textY);
  }

  // แผง 0 (อยู่บนสุด) แสดง dataSource (-M / -L) หน้าไอคอน Wi-Fi
  if (g == 0) {
    tft.setTextDatum(TR_DATUM);
    if (dataSource == "mirror") {
      tft.setTextColor(0x7FFF, bg);
      tft.drawString("-M", 286, textY);
    } else {
      tft.setTextColor(0xCE79, bg);
      tft.drawString("-L", 286, textY);
    }
  }

  // เส้นแบ่งใต้ Header
  tft.drawFastHLine(2, y + HEADER_H[g], 316, PANEL_BORDER[g]);
}

// =========================================================================
// แผง 0: ANTIGRAVITY (Gemini & Claude/GPT Mini Bars)
// =========================================================================
void drawAntigravityBody() {
  int bodyTop = PANEL_Y[0] + HEADER_H[0] + 1;
  int bodyH = PANEL_H[0] - HEADER_H[0] - 2;
  uint16_t bg = PANEL_BG[0];
  uint16_t border = PANEL_BORDER[0];

  tft.fillRect(2, bodyTop, 316, bodyH, bg);

  if (!ideRunning) {
    tft.setTextDatum(MC_DATUM);
    tft.setTextSize(1);
    tft.setTextColor(0xFD20, bg); // ส้มอมเหลืองเตือน
    tft.drawString("IDE Not Running / Closed", 160, bodyTop + 13);
    tft.setTextColor(0xAD55, bg); // เทาสว่าง
    tft.drawString("Open Antigravity IDE to view live quota", 160, bodyTop + 27);
    return;
  }

  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);

  // Row 1: Gemini (y = bodyTop + 3)
  int r1Y = bodyTop + 3;
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("Gemini", LABEL_X, r1Y);

  drawMiniBar(50, r1Y, 40, 8, geminiWeekly, border, quotaColor(geminiWeekly), bg);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(geminiWeekly) + "%", 94, r1Y);
  tft.setTextColor(TFT_DARKGREY, bg);
  tft.drawString(geminiWeeklyReset, 122, r1Y);

  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("5H", 168, r1Y);
  drawMiniBar(188, r1Y, 40, 8, gemini5Hr, border, quotaColor(gemini5Hr), bg);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(gemini5Hr) + "%", 232, r1Y);
  tft.setTextColor(TFT_DARKGREY, bg);
  tft.drawString(gemini5HrReset, 260, r1Y);

  // Row 2: Claude & GPT (y = bodyTop + 16)
  int r2Y = bodyTop + 16;
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("Claude", LABEL_X, r2Y);

  drawMiniBar(50, r2Y, 40, 8, claudeWeekly, border, quotaColor(claudeWeekly), bg);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(claudeWeekly) + "%", 94, r2Y);
  tft.setTextColor(TFT_DARKGREY, bg);
  tft.drawString(claudeWeeklyReset, 122, r2Y);

  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("5H", 168, r2Y);
  drawMiniBar(188, r2Y, 40, 8, claude5Hr, border, quotaColor(claude5Hr), bg);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(claude5Hr) + "%", 232, r2Y);
  tft.setTextColor(TFT_DARKGREY, bg);
  tft.drawString(claude5HrReset, 260, r2Y);

  // Row 3: Gemini 4 Argon - มีแค่โควต้ารายสัปดาห์ (y = bodyTop + 29)
  int r3Y = bodyTop + 29;
  if (argonWeekly >= 0) {
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString("Argon", LABEL_X, r3Y);
    drawMiniBar(50, r3Y, 40, 8, argonWeekly, border, quotaColor(argonWeekly), bg);
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString(String(argonWeekly) + "%", 94, r3Y);
    tft.setTextColor(TFT_DARKGREY, bg);
    tft.drawString(argonWeeklyReset, 122, r3Y);
  }
}

// =========================================================================
// แผง 1: CLAUDE CODE (Plan Limits Weekly / 5H)
// =========================================================================
void drawClaudeCodeBody() {
  int y0 = PANEL_Y[1] + HEADER_H[1] + 1;
  int bodyH = PANEL_H[1] - HEADER_H[1] - 2;
  uint16_t bg = PANEL_BG[1];
  uint16_t border = PANEL_BORDER[1];

  tft.fillRect(2, y0, 316, bodyH, bg);
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);

  // Row 1: Plan Limits (y = y0 + 3)
  int r1Y = y0 + 3;
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("Limit", LABEL_X, r1Y);

  drawMiniBar(50, r1Y, 40, 8, ccWeekly, border, quotaColor(ccWeekly), bg);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(ccWeekly) + "%", 94, r1Y);
  tft.setTextColor(TFT_DARKGREY, bg);
  tft.drawString(ccWeeklyReset, 122, r1Y);

  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("5H", 168, r1Y);
  drawMiniBar(188, r1Y, 40, 8, cc5Hr, border, quotaColor(cc5Hr), bg);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(cc5Hr) + "%", 232, r1Y);
  tft.setTextColor(TFT_DARKGREY, bg);
  tft.drawString(cc5HrReset, 260, r1Y);
}

// =========================================================================
// แผง 2: OPENAI CODEX (Weekly Limit Mini Bar)
// =========================================================================
void drawCodexBody() {
  int y0 = PANEL_Y[2] + HEADER_H[2] + 1;
  int bodyH = PANEL_H[2] - HEADER_H[2] - 2;
  uint16_t bg = PANEL_BG[2];
  uint16_t border = PANEL_BORDER[2];

  tft.fillRect(2, y0, 316, bodyH, bg);
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);

  int rY = y0 + 3;
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("Weekly", LABEL_X, rY);

  if (!codexConnected) {
    tft.setTextColor(TFT_RED, bg);
    tft.drawString("Not Connected", 54, rY);
    return;
  }

  if (codexPrimaryPercent < 0) {
    tft.setTextColor(0x56F7, bg);
    tft.drawString("Syncing usage...", 54, rY);
    return;
  }

  String pctStr = String(codexPrimaryPercent) + "%";
  String rstStr = codexPrimaryReset;

  tft.setTextDatum(TR_DATUM);
  int rightX = 310;
  if (rstStr.length() > 0) {
    tft.setTextColor(TFT_DARKGREY, bg);
    tft.drawString(rstStr, rightX, rY);
    rightX -= tft.textWidth(rstStr) + 6;
  }

  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(pctStr, rightX, rY);
  rightX -= tft.textWidth(pctStr) + 6;

  int barX = 50;
  int barW = rightX - barX;
  if (barW < 30) barW = 30;

  drawMiniBar(barX, rY, barW, 8, codexPrimaryPercent, border, quotaColor(codexPrimaryPercent), bg);
  tft.setTextDatum(TL_DATUM);
}

// =========================================================================
// แถว Host ของ AI9700:
// "RAM: x% used/total CPU: y%" ชิดซ้าย และ "T: วันนี้ (ความเร็ว t/s)" ชิดขวา
// =========================================================================
void drawHostTokenRow(int rowY, int ram, const String &ramRatio, int cpu,
                      const String &todayTokens, const String &speed, uint16_t bg) {
  int rx = LABEL_X;
  auto drawField = [&](const String &text, uint16_t color) {
    tft.setTextColor(color, bg);
    tft.drawString(text, rx, rowY);
    rx += (int)text.length() * 6;
  };
  tft.setTextDatum(TL_DATUM);
  drawField("RAM:", 0xAD55);
  rx += 2;
  drawField(String(ram) + "%", TFT_WHITE);
  rx += 4;
  drawField(ramRatio, 0x9CD3);
  rx += 6;
  drawField("CPU:", 0xAD55);
  rx += 2;
  drawField(String(cpu) + "%", TFT_WHITE);

  String tokStr = (todayTokens.length() > 0) ? todayTokens : "0";
  String sp = speed;
  sp.trim();
  if (sp.length() == 0) sp = "0";
  if (!sp.endsWith("t/s")) sp += " t/s";
  String tokLine = "T: " + tokStr + " (" + sp + ")";
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(0x7FE0, bg);
  tft.drawString(tokLine, 310, rowY);
  tft.setTextDatum(TL_DATUM);
}

// =========================================================================
// แผง 3: SPARK x2 เหมือนจอ eInk
//   Row 1-2: เครื่อง S1 / S2  -> RAM, CPU และแถบ GPU
//   Row 3-4: โมเดล Qwen3.8 (S1+S2) / Typhoon OCR (S2) -> token วันนี้, แถบ KV cache, ความเร็ว
// ทุกแถวใช้คอลัมน์แถบเดียวกัน (x=196 กว้าง 40) และค่าชิดขวาที่ x=310
// =========================================================================
const int SPARK_BAR_X = 196;
const int SPARK_BAR_W = 40;

// แถวเครื่อง: S1 RAM: xx% used/total CPU: xx% ..... [แถบ GPU] GPU xx%
void drawSparkNodeRow(int y, const char *tag, const SparkNode &n, uint16_t bg, uint16_t border) {
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(0x7FE0, bg);
  tft.drawString(tag, LABEL_X, y);
  int rx = 26;
  if (!n.connected) {
    tft.setTextColor(TFT_RED, bg);
    tft.drawString("Offline / SSH unreachable", rx, y);
    return;
  }
  auto drawField = [&](const String &text, uint16_t color) {
    tft.setTextColor(color, bg);
    tft.drawString(text, rx, y);
    rx += (int)text.length() * 6;
  };
  drawField("RAM:", 0xAD55);
  rx += 2;
  drawField(String(n.ram) + "%", TFT_WHITE);
  rx += 4;
  drawField(n.ramRatio, 0x9CD3);
  rx += 6;
  drawField("CPU:", 0xAD55);
  rx += 2;
  drawField(String(n.cpu) + "%", TFT_WHITE);

  drawMiniBar(SPARK_BAR_X, y, SPARK_BAR_W, 8, n.gpu, border, cpuColor(n.gpu), bg);
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString("GPU " + String(n.gpu) + "%", 310, y);
  tft.setTextDatum(TL_DATUM);
}

// แถวโมเดล: [S1+S2] ชื่อโมเดล ..... token วันนี้ [แถบ KV cache] ความเร็ว
// โมเดลไม่ตอบ -> OFFLINE สีแดงชิดขวา ไม่วาดแถบ
void drawSparkModelRow(int y, const SparkModel &m, uint16_t bg, uint16_t border) {
  const int nameX = 44; // คอลัมน์ชื่อโมเดลตรงกันทุกแถว ("S1+S2" กว้าง 30px)
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(0x7FE0, bg);
  tft.drawString(m.nodes, LABEL_X, y);

  int nameEnd; // ชื่อโมเดลห้ามเกินจุดนี้
  tft.setTextDatum(TR_DATUM);
  if (m.status == "Offline") {
    tft.setTextColor(TFT_RED, bg);
    tft.drawString("OFFLINE", 310, y);
    nameEnd = 310 - tft.textWidth("OFFLINE");
  } else {
    // token วันนี้ ชิดขวาก่อนแถบ
    String tok = m.todayTokens.length() > 0 ? m.todayTokens : "0";
    tft.setTextColor(TFT_WHITE, bg);
    tft.drawString(tok, SPARK_BAR_X - 6, y);
    nameEnd = SPARK_BAR_X - 6 - tft.textWidth(tok);

    drawMiniBar(SPARK_BAR_X, y, SPARK_BAR_W, 8, m.kvCache, border, cpuColor(m.kvCache), bg);

    String sp = m.speed;
    sp.trim();
    if (sp.length() == 0) sp = "0 t/s";
    else if (!sp.endsWith("t/s")) sp += " t/s";
    tft.setTextColor(m.status == "Active" ? TFT_GREEN : 0x7FE0, bg);
    tft.drawString(sp, 310, y);
  }
  tft.setTextDatum(TL_DATUM);

  String name = m.name;
  int maxChars = (nameEnd - 6 - nameX) / 6;
  if ((int)name.length() > maxChars) name = name.substring(0, maxChars - 2) + "..";
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(name, nameX, y);
}

void drawSparkRowFull() {
  int y0 = PANEL_Y[3] + HEADER_H[3] + 1;
  int bodyH = PANEL_H[3] - HEADER_H[3] - 2;
  uint16_t bg = PANEL_BG[3];
  uint16_t border = PANEL_BORDER[3];

  tft.fillRect(2, y0, 316, bodyH, bg);
  tft.setTextSize(1);

  drawSparkNodeRow(y0 + 3, "S1", sparkS1, bg, border);
  drawSparkNodeRow(y0 + 14, "S2", sparkS2, bg, border);
  drawSparkModelRow(y0 + 25, sparkQwen, bg, border);
  drawSparkModelRow(y0 + 36, sparkTyphoon, bg, border);
}

// =========================================================================
// แผง 4: AI9700 (Host, GPU/VRAM, Model & Slots)
// =========================================================================
void drawAI9700Body() {
  int y0 = PANEL_Y[4] + HEADER_H[4] + 1;
  int bodyH = PANEL_H[4] - HEADER_H[4] - 2;
  uint16_t bg = PANEL_BG[4];
  uint16_t border = PANEL_BORDER[4];

  tft.fillRect(2, y0, 316, bodyH, bg);
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);

  if (!ai9700Connected) {
    tft.setTextColor(TFT_RED, bg);
    tft.drawString("Status: Offline / Host Unreachable", LABEL_X, y0 + 6);
    tft.setTextColor(TFT_DARKGREY, bg);
    tft.drawString("Check llama-server on AI9700", LABEL_X, y0 + 20);
    return;
  }

  // Row 1: Host RAM / CPU + Token วันนี้ (y = y0 + 3)
  drawHostTokenRow(y0 + 3, ai9700Ram, ai9700RamRatio, ai9700Cpu, ai9700TodayTokens, ai9700Speed, bg);

  // Row 2: GPU x% [bar]  |  VRAM x% used/total [bar] (y = y0 + 14)
  int r2Y = y0 + 14;
  tft.setTextColor(0xAD55, bg);
  tft.drawString("GPU:", LABEL_X, r2Y);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(ai9700Gpu) + "%", 34, r2Y);
  drawMiniBar(64, r2Y, 60, 8, ai9700Gpu, border, cpuColor(ai9700Gpu), bg);

  tft.setTextColor(0xAD55, bg);
  tft.drawString("VRAM:", 136, r2Y);
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(String(ai9700Vram) + "%", 168, r2Y);
  tft.setTextColor(0x9CD3, bg);
  tft.drawString(ai9700VramRatio, 198, r2Y);
  drawMiniBar(258, r2Y, 52, 8, ai9700Vram, border, cpuColor(ai9700Vram), bg);

  // Row 3: ชื่อโมเดล ชิดซ้าย / แถบ % slot ที่กำลังทำงาน + "Slots x/y" ชิดขวา (y = y0 + 25)
  // แถบอยู่คอลัมน์เดียวกับแถบในแผง SPARK x2
  int r3Y = y0 + 25;
  if (ai9700Status == "Offline") {
    tft.setTextColor(TFT_RED, bg);
    tft.drawString("llama-server not responding", LABEL_X, r3Y);
    return;
  }
  String mName = ai9700Model;
  if (mName.length() > 30) mName = mName.substring(0, 28) + "..";
  tft.setTextColor(TFT_WHITE, bg);
  tft.drawString(mName, LABEL_X, r3Y);

  if (ai9700SlotsTotal > 0) {
    int busyPct = (ai9700SlotsBusy * 100) / ai9700SlotsTotal;
    drawMiniBar(SPARK_BAR_X, r3Y, SPARK_BAR_W, 8, busyPct, border, cpuColor(busyPct), bg);
    String slots = "Slots " + String(ai9700SlotsBusy) + "/" + String(ai9700SlotsTotal);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(ai9700SlotsBusy > 0 ? TFT_GREEN : 0xAD55, bg);
    tft.drawString(slots, 310, r3Y);
    tft.setTextDatum(TL_DATUM);
  }
}

// =========================================================================
// วาดหน้าจอทั้งหมด (Full Render)
// =========================================================================
void drawDashboardFull() {
  tft.fillScreen(TFT_BLACK);

  for (int g = 0; g < PANELS; g++) {
    int y = PANEL_Y[g];
    // 1. วาดกรอบ Body เต็มใบ (ได้มุมโค้งล่าง 5px)
    tft.fillRoundRect(1, y, 318, PANEL_H[g], 5, PANEL_BG[g]);
    // 2. ระบายแถบ Header ด้านบนด้วยสีเข้มลึก (ได้มุมโค้งบน 5px)
    tft.fillRoundRect(1, y, 318, HEADER_H[g] + 5, 5, HEADER_BG[g]);
    // 3. ปรับส่วนเกินของ Header คืนเป็นสี Body ให้ขอบเส้นแบ่งเรียบตรง
    tft.fillRect(2, y + HEADER_H[g] + 1, 316, PANEL_H[g] - HEADER_H[g] - 2, PANEL_BG[g]);
    // 4. เส้นแบ่งระหว่าง Header กับ Body
    tft.drawFastHLine(2, y + HEADER_H[g], 316, PANEL_BORDER[g]);
    // 5. ขอบนอกสุดของการ์ด
    tft.drawRoundRect(1, y, 318, PANEL_H[g], 5, PANEL_BORDER[g]);
    drawPanelHeader(g);
  }

  bool isConnected = (WiFi.status() == WL_CONNECTED);
  drawWiFiIcon(290, 1, isConnected, HEADER_BG[0]);
  lastWiFiConnected = isConnected;

  drawAntigravityBody();
  drawClaudeCodeBody();
  drawCodexBody();
  drawSparkRowFull();
  drawAI9700Body();
}

// =========================================================================
// อัปเดตเฉพาะค่าที่เปลี่ยนแปลง ไม่ fillScreen ทั้งหน้า
// =========================================================================
void updateDashboardValues() {
  bool isConnected = (WiFi.status() == WL_CONNECTED);
  if (isConnected != lastWiFiConnected) {
    drawWiFiIcon(290, 1, isConnected, HEADER_BG[0]);
    lastWiFiConnected = isConnected;
  }

  for (int g = 0; g < PANELS; g++) {
    drawPanelHeader(g);
  }

  drawAntigravityBody();
  drawClaudeCodeBody();
  drawCodexBody();
  drawSparkRowFull();
  drawAI9700Body();
}
