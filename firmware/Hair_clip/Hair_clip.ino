/* This is a Christmas gift for my love; this firmware was written with both
my heart and my mind. You might find it quite extensive—perhaps a bit more than 
what’s typically needed for a decorative piece—but as an engineer, I prioritize 
stability and safety, especially since this is a gift for the one I love. Merry Christmas!
   Explanation: "192.168.13.14". In romantic slang, 1314 means "forever and always" or 
   "for a lifetime."
   • Origin: It comes from Chinese internet slang, where the numbers 1314 (yī sān yī sì)
   sound like the phrase 一生一世 (yī shēng yī shì), which translates to "one life, one world" 
   (or "forever").
   • Common Usage: Couples often text 1314 on its own, or combine it with 520 ("I love you")
  to write 5201314, meaning "I love you forever."
   Author: Chu Xuan Hong (Chu Xuân Hồng)
   dd/mm/yy: 14/12/2026
*/
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <vector>
#include <algorithm>
#include <math.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <Arduino_GFX_Library.h>
#include <JPEGDEC.h>
#if __has_include(<Fonts/FreeSansBold12pt7b.h>)
  #include <Fonts/FreeSans9pt7b.h>
  #include <Fonts/FreeSansBold9pt7b.h>
  #include <Fonts/FreeSansBold12pt7b.h>
  #define HAS_SMOOTH_FONTS 1
#else
  #define HAS_SMOOTH_FONTS 0
#endif
#define BLACK 0x0000
#define WHITE 0xFFFF
// Palette matching the White & Soft Pink Web UI (RGB565)
#define UI_BG          0xFF3E // #FCE7F3 (Soft blush background)
#define UI_CARD        0xFFFF // #FFFFFF (Pure white card)
#define UI_SHADOW      0xF69C // #F3D2E2 (Soft rose drop shadow)
#define UI_BORDER      0xF6BC // #F3DCE7 (Hairline pink border)
#define UI_PINK_MID    0xF396 // #F472B6 (Accent mid pink)
#define UI_PINK_DARK   0xD92E // #DB2777 (Deep rose pink)
#define UI_TEXT_DARK   0x18A4 // #1F1720 (Charcoal)
#define UI_TEXT_MUTED  0x7B4E // #7E6B75 (Muted mauve)
// ================= HARDWARE & WI-FI CONFIG =================
#define TFT_SCK   4
#define TFT_MOSI  6
#define TFT_RST   3
#define TFT_DC    5
#define TFT_CS    7
#define TFT_BLK   10
#define BTN_PIN   9    // Built-in BOOT button
#define LED_PIN   8    // Onboard LED (active LOW)
const char* AP_SSID = "YOUR_AP_SSID";
const char* AP_PASS = "YOUR_AP_PASSWORD";
const char* TMP_UPLOAD_PATH = "/.tmp_up";
constexpr uint32_t ESD_REFRESH_MS       = 60000UL;  // Refresh the screen orientation register every 60 seconds
constexpr size_t   LITTLEFS_RESERVE_B   = 32768UL;  // Leave 32KB of safety margin for LittleFS metadata
// ================= CORE OBJECTS =================
Arduino_DataBus *bus = new Arduino_ESP32SPI(TFT_DC, TFT_CS, TFT_SCK, TFT_MOSI, GFX_NOT_DEFINED, FSPI);
Arduino_GFX *gfx = new Arduino_GC9A01(bus, TFT_RST, 0, true);
JPEGDEC jpeg;
WebServer server(80);
Preferences prefs;
// ================= STATE =================
std::vector<String> mediaFiles;
String currentFile = "";
String wifiNote = "";
int brightness = 55;        // 10 - 100 (%)
int playMode = 0;           // 0: Single, 1: Slideshow
int slideSec = 15;          // Slideshow interval (seconds)
int screenRotation = 0;     // 0, 1, 2, 3 (0, 90, 180, 270 deg)
bool wifiActive = false;
bool serverInitialized = false;
bool isUploading = false;
bool uploadError = false;
bool hasPendingAction = false;
bool pendingCloseWifi = false;
String pendingPlayFile = "";
uint32_t lastSlideTime = 0;
uint32_t lastEsdRefresh = 0;
// MJPEG playback state
bool mjpegOpen = false;
File mjpegFile;
uint16_t mjpegFrameDelay = 83;
uint16_t mjpegFrameCount = 0;
uint16_t mjpegCurrentFrame = 0;
uint32_t lastMjpegFrameTime = 0;
uint8_t *mjpegBuf = nullptr;
size_t mjpegBufCap = 0;
File jpegFile;
File uploadFile;
String uploadFilename = "";
size_t uploadBytesReceived = 0;
// ================= CPU & BACKLIGHT =================
void updateCpuFreq() {
  uint32_t targetMHz = (wifiActive || mjpegOpen) ? 160 : 80;
  if (getCpuFrequencyMhz() != targetMHz) {
    setCpuFrequencyMhz(targetMHz);
  }
}
void applyBacklightDuty(int pct) {
  pct = constrain(pct, 0, 100);
  uint8_t duty = (pct == 0) ? 0 : (uint8_t)map(pct, 0, 100, 0, 255);
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(TFT_BLK, duty);
  #else
    ledcWrite(0, duty);
  #endif
}
void setBacklight(int pct) {
  brightness = constrain(pct, 10, 100);
  applyBacklightDuty(brightness);
}
void fadeInBacklight(int targetPct) {
  targetPct = constrain(targetPct, 10, 100);
  for (int b = 0; b <= targetPct; b += 5) {
    applyBacklightDuty(b);
    delay(10);
  }
  setBacklight(targetPct);
}
// ================= JPEG CALLBACKS =================
void * JPEGOpenFile(const char *fname, int32_t *pSize) {
  jpegFile = LittleFS.open(fname, "r");
  if (jpegFile) {
    *pSize = jpegFile.size();
    return (void *)&jpegFile;
  }
  return NULL;
}
void JPEGCloseFile(void *pHandle) {
  File *f = static_cast<File *>(pHandle);
  if (f != NULL) f->close();
}
int32_t JPEGReadFile(JPEGFILE *pFile, uint8_t *pBuf, int32_t iLen) {
  int32_t iBytesRead = iLen;
  File *f = static_cast<File *>(pFile->fHandle);
  if ((pFile->iSize - pFile->iPos) < iLen)
    iBytesRead = pFile->iSize - pFile->iPos;
  if (iBytesRead <= 0) return 0;
  iBytesRead = (int32_t)f->read(pBuf, iBytesRead);
  pFile->iPos = f->position();
  return iBytesRead;
}
int32_t JPEGSeekFile(JPEGFILE *pFile, int32_t iPosition) {
  File *f = static_cast<File *>(pFile->fHandle);
  f->seek(iPosition);
  pFile->iPos = (int32_t)f->position();
  return pFile->iPos;
}
int JPEGDraw(JPEGDRAW *pDraw) {
  if (pDraw->x >= 240 || pDraw->y >= 240) return 1;
  int w = pDraw->iWidth;
  int h = pDraw->iHeight;
  if (pDraw->x + w <= 240 && pDraw->y + h <= 240) {
    gfx->draw16bitRGBBitmap(pDraw->x, pDraw->y, pDraw->pPixels, w, h);
  } else {
    int clipW = min(w, 240 - pDraw->x);
    int clipH = min(h, 240 - pDraw->y);
    for (int row = 0; row < clipH; row++) {
      gfx->draw16bitRGBBitmap(pDraw->x, pDraw->y + row, pDraw->pPixels + row * w, clipW, 1);
    }
  }
  return 1;
}
// ================= VECTOR UI RENDERING =================
void drawCenteredText(const char* txt, int centerY, uint16_t color, const GFXfont *font = NULL, uint8_t size = 1, int *outCursorX = nullptr, int *outBaselineY = nullptr) {
  gfx->setFont(font);
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  int16_t x1, y1;
  uint16_t w, h;
  gfx->getTextBounds(txt, 0, 100, &x1, &y1, &w, &h);
  int cx = (240 - (int)w) / 2 - x1;
  int cy = centerY - ((y1 - 100) + (int)h / 2);
  gfx->setCursor(cx, cy);
  gfx->print(txt);
  if (outCursorX) *outCursorX = cx;
  if (outBaselineY) *outBaselineY = cy;
}
void drawSmoothWifiIcon(int cx, int cy, uint16_t color) {
  gfx->fillCircle(cx, cy, 2, color);
  int radii[3] = {7, 12, 17};
  for (int i = 0; i < 3; i++) {
    int r = radii[i];
    for (float a = -2.30f; a <= -0.84f; a += 0.03f) {
      int px = cx + (int)roundf(cosf(a) * r);
      int py = cy + (int)roundf(sinf(a) * r);
      gfx->fillCircle(px, py, 1, color);
    }
  }
}
void drawBaseLayout() {
  gfx->fillScreen(UI_BG);
  gfx->drawCircle(120, 120, 117, UI_PINK_MID);
  gfx->drawCircle(120, 120, 116, UI_PINK_MID);
  // Soft shadow + white rounded card
  gfx->fillRoundRect(24, 62, 194, 112, 18, UI_SHADOW);
  gfx->fillRoundRect(22, 58, 194, 112, 18, UI_CARD);
  gfx->drawRoundRect(22, 58, 194, 112, 18, UI_BORDER);
}
void drawCreditFooter() {
  gfx->setFont(NULL);
  drawCenteredText("Developed by", 188, UI_TEXT_MUTED, NULL, 1);
  int fx = 0, fy = 0;
  #if HAS_SMOOTH_FONTS
    drawCenteredText("Chu Xuan Hong", 204, UI_TEXT_DARK, &FreeSans9pt7b, 1, &fx, &fy);
    int16_t x1, y1; uint16_t w1, h1, w2, h2, wa, ha, wo, ho;
    gfx->setFont(&FreeSans9pt7b);
    gfx->getTextBounds("Chu Xu", 0, 100, &x1, &y1, &w1, &h1);
    gfx->getTextBounds("a", 0, 100, &x1, &y1, &wa, &ha);
    int ax = fx + w1 + wa / 2 + 1;
    int ay = fy - ha - 2;
    gfx->drawLine(ax - 3, ay + 2, ax, ay, UI_TEXT_DARK);
    gfx->drawLine(ax, ay, ax + 3, ay + 2, UI_TEXT_DARK);
    gfx->getTextBounds("Chu Xuan H", 0, 100, &x1, &y1, &w2, &h2);
    gfx->getTextBounds("o", 0, 100, &x1, &y1, &wo, &ho);
    int ox = fx + w2 + wo / 2 + 1;
    int oy = fy - ho - 2;
    gfx->drawLine(ox - 3, oy + 2, ox, oy, UI_TEXT_DARK);
    gfx->drawLine(ox, oy, ox + 3, oy + 2, UI_TEXT_DARK);
    gfx->drawLine(ox - 2, oy - 3, ox + 1, oy - 1, UI_TEXT_DARK);
  #else
    drawCenteredText("Chu Xuan Hong", 202, UI_TEXT_DARK, NULL, 1, &fx, &fy);
    int ax = fx + 6 * 6;
    gfx->drawPixel(ax + 1, fy + 1, UI_TEXT_DARK);
    gfx->drawPixel(ax + 2, fy, UI_TEXT_DARK);
    gfx->drawPixel(ax + 3, fy + 1, UI_TEXT_DARK);
    int ox = fx + 10 * 6;
    gfx->drawPixel(ox + 1, fy + 1, UI_TEXT_DARK);
    gfx->drawPixel(ox + 2, fy, UI_TEXT_DARK);
    gfx->drawPixel(ox + 3, fy + 1, UI_TEXT_DARK);
    gfx->drawPixel(ox, fy - 1, UI_TEXT_DARK);
  #endif
  gfx->setFont(NULL);
}
void showStatusScreen(const char* title, const char* sub1, const char* sub2 = "") {
  drawBaseLayout();
  #if HAS_SMOOTH_FONTS
    drawCenteredText(title, 86, UI_PINK_DARK, &FreeSansBold9pt7b, 1);
    drawCenteredText(sub1, 118, UI_TEXT_DARK, &FreeSans9pt7b, 1);
    if (strlen(sub2) > 0) drawCenteredText(sub2, 144, UI_TEXT_MUTED, NULL, 1);
  #else
    drawCenteredText(title, 86, UI_PINK_DARK, NULL, 2);
    drawCenteredText(sub1, 118, UI_TEXT_DARK, NULL, 1);
    if (strlen(sub2) > 0) drawCenteredText(sub2, 136, UI_TEXT_MUTED, NULL, 1);
  #endif
  drawCreditFooter();
}
void showWiFiScreen() {
  drawBaseLayout();
  drawSmoothWifiIcon(120, 44, UI_PINK_DARK);
  String ipStr = WiFi.softAPIP().toString();
  #if HAS_SMOOTH_FONTS
    drawCenteredText("WI-FI", 72, UI_TEXT_MUTED, NULL, 1);
    drawCenteredText(AP_SSID, 92, UI_TEXT_DARK, &FreeSansBold9pt7b, 1);
    gfx->drawFastHLine(44, 111, 150, UI_BORDER);
    drawCenteredText("IP ADDRESS", 124, UI_TEXT_MUTED, NULL, 1);
    drawCenteredText(ipStr.c_str(), 146, UI_PINK_DARK, &FreeSansBold12pt7b, 1);
  #else
    drawCenteredText("WI-FI", 72, UI_TEXT_MUTED, NULL, 1);
    drawCenteredText(AP_SSID, 90, UI_TEXT_DARK, NULL, 2);
    gfx->drawFastHLine(44, 111, 150, UI_BORDER);
    drawCenteredText("IP ADDRESS", 124, UI_TEXT_MUTED, NULL, 1);
    drawCenteredText(ipStr.c_str(), 144, UI_PINK_DARK, NULL, 2);
  #endif
  if (wifiNote.length() > 0) {
    drawCenteredText(wifiNote.c_str(), 178, UI_PINK_DARK, NULL, 1);
  }
  drawCreditFooter();
}
// ================= MEDIA & MJPEG PLAYBACK =================
void scanMediaFiles() {
  mediaFiles.clear();
  File root = LittleFS.open("/");
  if (!root) return;
  File file = root.openNextFile();
  while (file) {
    if (!file.isDirectory()) {
      String name = String(file.name());
      if (!name.startsWith("/")) name = "/" + name;
      if (name.endsWith(".jpg") || name.endsWith(".mjpeg") || name.endsWith(".rgb")) {
        mediaFiles.push_back(name);
      }
    }
    file = root.openNextFile();
  }
  std::sort(mediaFiles.begin(), mediaFiles.end());
}
void closeMjpeg() {
  if (mjpegOpen) {
    if (mjpegFile) mjpegFile.close();
    mjpegOpen = false;
    updateCpuFreq();
  }
  if (mjpegBuf) {
    free(mjpegBuf);
    mjpegBuf = nullptr;
    mjpegBufCap = 0;
  }
}
bool playNextMjpegFrame() {
  if (!mjpegOpen || !mjpegFile) return false;
  if (mjpegCurrentFrame >= mjpegFrameCount) {
    mjpegFile.seek(8);
    mjpegCurrentFrame = 0;
  }
  uint8_t szBuf[4];
  if (mjpegFile.read(szBuf, 4) != 4) {
    mjpegFile.seek(8);
    mjpegCurrentFrame = 0;
    if (mjpegFile.read(szBuf, 4) != 4) {
      closeMjpeg();
      showStatusScreen("READ ERR", currentFile.c_str());
      return false;
    }
  }
  uint32_t frameSize = (uint32_t)szBuf[0] | ((uint32_t)szBuf[1] << 8) |
                       ((uint32_t)szBuf[2] << 16) | ((uint32_t)szBuf[3] << 24);
  if (frameSize == 0 || frameSize > 85000) {
    if (mjpegCurrentFrame > 0) {
      mjpegFile.seek(8);
      mjpegCurrentFrame = 0;
      return false;
    }
    closeMjpeg();
    showStatusScreen("FRAME ERR", currentFile.c_str());
    return false;
  }
  if (frameSize > mjpegBufCap) {
    uint8_t *newBuf = (uint8_t *)realloc(mjpegBuf, frameSize);
    if (!newBuf) {
      free(mjpegBuf);
      mjpegBuf = nullptr;
      mjpegBufCap = 0;
      newBuf = (uint8_t *)malloc(frameSize);
      if (!newBuf) {
        closeMjpeg();
        showStatusScreen("RAM ERR", "Frame too big");
        return false;
      }
    }
    mjpegBuf = newBuf;
    mjpegBufCap = frameSize;
  }
  size_t got = mjpegFile.read(mjpegBuf, frameSize);
  if (got != frameSize) {
    mjpegFile.seek(8);
    mjpegCurrentFrame = 0;
    return false;
  }
  if (jpeg.openRAM(mjpegBuf, (int)frameSize, JPEGDraw)) {
    jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
    int xOff = (240 - jpeg.getWidth()) / 2;
    int yOff = (240 - jpeg.getHeight()) / 2;
    jpeg.decode(max(0, xOff), max(0, yOff), 0);
    jpeg.close();
  }
  mjpegCurrentFrame++;
  return true;
}
void playMedia(String path, bool saveToPrefs = true) {
  closeMjpeg();
  if (path == "" || !LittleFS.exists(path)) {
    if (mediaFiles.size() > 0) {
      path = mediaFiles[0];
    } else {
      currentFile = "";
      if (!wifiActive) showStatusScreen("NO MEDIA", "Hold BOOT 1.2s", "to open Wi-Fi");
      return;
    }
  }
  currentFile = path;
  if (saveToPrefs && prefs.getString("active", "") != currentFile) {
    prefs.putString("active", currentFile);
  }
  lastSlideTime = millis();
  if (wifiActive) {
    wifiNote = "Active: " + currentFile.substring(1);
    showWiFiScreen();
    return;
  }
  gfx->setRotation(screenRotation);
  if (path.endsWith(".jpg")) {
    if (jpeg.open(path.c_str(), JPEGOpenFile, JPEGCloseFile, JPEGReadFile, JPEGSeekFile, JPEGDraw)) {
      jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
      int xOff = (240 - jpeg.getWidth()) / 2;
      int yOff = (240 - jpeg.getHeight()) / 2;
      if (xOff != 0 || yOff != 0) gfx->fillScreen(BLACK);
      jpeg.decode(max(0, xOff), max(0, yOff), 0);
      jpeg.close();
    } else {
      showStatusScreen("DECODE ERR", path.c_str());
    }
  }
  else if (path.endsWith(".rgb")) {
    File f = LittleFS.open(path, "r");
    if (!f || f.size() < 115200) {
      if (f) f.close();
      showStatusScreen("FILE ERROR", path.c_str());
      return;
    }
    static uint16_t lineBuf[240 * 4];
    for (int y = 0; y < 240; y += 4) {
      int lines = min(4, 240 - y);
      f.read((uint8_t*)lineBuf, lines * 240 * 2);
      gfx->draw16bitRGBBitmap(0, y, lineBuf, 240, lines);
    }
    f.close();
  }
  else if (path.endsWith(".mjpeg")) {
    mjpegFile = LittleFS.open(path, "r");
    if (!mjpegFile || mjpegFile.size() < 12) {
      if (mjpegFile) mjpegFile.close();
      showStatusScreen("MJPEG ERR", path.c_str());
      return;
    }
    uint8_t hdr[8];
    if (mjpegFile.read(hdr, 8) != 8 || memcmp(hdr, "MJPK", 4) != 0) {
      mjpegFile.close();
      showStatusScreen("BAD FORMAT", path.c_str());
      return;
    }
    mjpegFrameDelay = (uint16_t)hdr[4] | ((uint16_t)hdr[5] << 8);
    if (mjpegFrameDelay < 25) mjpegFrameDelay = 25;
    mjpegFrameCount = (uint16_t)hdr[6] | ((uint16_t)hdr[7] << 8);
    if (mjpegFrameCount == 0) {
      mjpegFile.close();
      showStatusScreen("EMPTY CLIP", path.c_str());
      return;
    }
    mjpegCurrentFrame = 0;
    mjpegOpen = true;
    updateCpuFreq();
    gfx->fillScreen(BLACK);
    lastMjpegFrameTime = millis();
    playNextMjpegFrame();
  }
}
void nextMedia(bool saveToPrefs) {
  if (mediaFiles.size() == 0) return;
  int idx = 0;
  for (size_t i = 0; i < mediaFiles.size(); i++) {
    if (mediaFiles[i] == currentFile) {
      idx = (i + 1) % mediaFiles.size();
      break;
    }
  }
  playMedia(mediaFiles[idx], saveToPrefs);
}
// ================= SAFE FILENAME HELPER =================
String sanitizeFilename(const String& raw) {
  String clean = raw;
  int slash = clean.lastIndexOf('/');
  if (slash >= 0) clean = clean.substring(slash + 1);
  int bslash = clean.lastIndexOf('\\');
  if (bslash >= 0) clean = clean.substring(bslash + 1);
  String out = "";
  for (size_t i = 0; i < clean.length(); i++) {
    char c = clean[i];
    if (isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.') {
      out += c;
    }
  }
  if (out.length() > 24) out = out.substring(out.length() - 24);
  if (out == "" || out == ".") out = "clip.mjpeg";
  return "/" + out;
}
// ================= WEB APP =================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Clip Display</title>
<style>
  :root{
    --bg:#FFF9FB;
    --bg2:#FDF2F8;
    --card:#FFFFFF;
    --border:#F3DCE7;
    --accent:#DB2777;
    --accent-soft:#F472B6;
    --soft-bg:#FDF2F8;
    --soft-text:#9D174D;
    --text:#1F1720;
    --muted:#7E6B75;
    --danger-bg:#FFF1F2;
    --danger-text:#BE123C;
  }
  *{box-sizing:border-box;margin:0;padding:0;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;}
  body{background:linear-gradient(160deg,var(--bg),var(--bg2) 65%,#FCE7F3);color:var(--text);min-height:100vh;padding:18px 16px 36px;}
  .wrap{max-width:440px;margin:0 auto;display:flex;flex-direction:column;gap:14px;}
  .hdr{display:flex;justify-content:space-between;align-items:center;padding:4px 2px;gap:8px;}
  .hdr h1{font-size:1.25rem;font-weight:700;letter-spacing:-0.02em;color:var(--text);}
  .hdr h1 span{color:var(--accent);}
  .hdr-r{display:flex;align-items:center;gap:6px;}
  .pill{font-size:0.74rem;font-weight:600;background:var(--card);border:1px solid var(--border);padding:5px 11px;border-radius:99px;color:var(--muted);}
  .card{background:var(--card);border:1px solid var(--border);border-radius:20px;padding:18px;box-shadow:0 8px 28px rgba(190,24,93,0.06);}
  .card-title{font-size:0.74rem;font-weight:700;text-transform:uppercase;letter-spacing:0.08em;margin-bottom:14px;color:var(--muted);display:flex;justify-content:space-between;align-items:center;}
  .field{display:flex;flex-direction:column;gap:7px;margin-bottom:14px;}
  .field:last-child{margin-bottom:0;}
  .field-hdr{display:flex;justify-content:space-between;align-items:center;}
  .lbl{font-size:0.83rem;font-weight:600;color:var(--text);}
  .val-tag{font-size:0.78rem;font-weight:700;color:var(--accent);}
  .row{display:flex;align-items:center;gap:10px;}
  input[type=range]{flex:1;width:100%;accent-color:var(--accent);height:5px;border-radius:4px;cursor:pointer;}
  input[type=text]{background:#FFFBFD;color:var(--text);border:1px solid var(--border);padding:10px 12px;border-radius:12px;font-size:0.85rem;outline:none;transition:border-color .15s;}
  input[type=text]:focus{border-color:var(--accent-soft);}
  .seg{display:flex;gap:6px;background:var(--soft-bg);border:1px solid var(--border);padding:4px;border-radius:13px;}
  .seg button{flex:1;border:none;background:transparent;color:var(--muted);font-size:0.78rem;font-weight:600;padding:7px 4px;border-radius:9px;cursor:pointer;transition:all .15s;}
  .seg button.active{background:#FFFFFF;color:var(--accent);box-shadow:0 2px 8px rgba(219,39,119,0.12);}
  .btn{border:none;border-radius:12px;padding:10px 15px;font-weight:600;font-size:0.85rem;cursor:pointer;transition:transform .12s,opacity .15s;display:inline-flex;align-items:center;justify-content:center;}
  .btn:active{transform:scale(0.97);}
  .btn:disabled{opacity:0.55;cursor:not-allowed;}
  .btn-primary{background:linear-gradient(135deg,var(--accent-soft),var(--accent));color:#fff;box-shadow:0 4px 14px rgba(219,39,119,0.22);}
  .btn-soft{background:var(--soft-bg);color:var(--soft-text);border:1px solid #FBCFE8;font-size:0.78rem;padding:7px 11px;border-radius:10px;}
  .btn-danger{background:var(--danger-bg);color:var(--danger-text);border:1px solid #FECDD3;font-size:0.78rem;padding:7px 11px;border-radius:10px;}
  .file-label{display:flex;align-items:center;justify-content:center;padding:14px;border:1.5px dashed var(--accent-soft);border-radius:14px;cursor:pointer;color:var(--accent);font-weight:600;font-size:0.88rem;background:var(--soft-bg);transition:background .15s;}
  .file-label:hover{background:#FCE7F3;}
  #fileInput{display:none;}
  .crop-box{display:none;flex-direction:column;align-items:center;gap:12px;margin-top:14px;}
  .circle-frame{width:240px;height:240px;border-radius:50%;overflow:hidden;position:relative;border:3px solid var(--accent-soft);box-shadow:0 10px 26px rgba(219,39,119,0.16);background:#000;touch-action:none;}
  #cropCanvas{width:240px;height:240px;display:block;cursor:grab;}
  #mjpPreview{width:240px;height:240px;object-fit:cover;display:none;}
  .hint{font-size:0.76rem;color:var(--muted);text-align:center;line-height:1.4;}
  .ctrl-grid{width:100%;display:flex;flex-direction:column;gap:12px;background:#FFFBFD;border:1px solid var(--border);border-radius:15px;padding:13px;}
  .prog-wrap{width:100%;height:6px;background:#FCE7F3;border-radius:99px;overflow:hidden;display:none;}
  .prog-bar{height:100%;width:0%;background:linear-gradient(90deg,var(--accent-soft),var(--accent));transition:width .1s;}
  .list{display:flex;flex-direction:column;gap:8px;}
  .item{display:flex;justify-content:space-between;align-items:center;background:#FFFBFD;border:1px solid var(--border);padding:10px 12px;border-radius:13px;}
  .item.active{border-color:var(--accent-soft);background:var(--soft-bg);}
  .item-info{display:flex;flex-direction:column;gap:3px;overflow:hidden;max-width:58%;}
  .item-name{font-size:0.85rem;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;color:var(--text);}
  .item-meta{font-size:0.72rem;color:var(--muted);}
  .badge{font-size:0.64rem;padding:2px 6px;border-radius:6px;font-weight:700;margin-right:6px;text-transform:uppercase;}
  .b-jpg{background:#FCE7F3;color:#9D174D;}
  .b-mjp{background:#F3E8FF;color:#7E22CE;}
  .b-rgb{background:#F1F5F9;color:#475569;}
  .footer{text-align:center;font-size:0.75rem;color:var(--muted);padding:10px 0 6px;letter-spacing:0.02em;}
  .footer strong{color:var(--soft-text);font-weight:600;}
  .toast{position:fixed;bottom:20px;left:50%;transform:translateX(-50%);background:#1F1720;color:#fff;padding:10px 18px;border-radius:99px;font-size:0.82rem;font-weight:500;display:none;z-index:99;box-shadow:0 8px 24px rgba(31,23,32,0.25);}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <h1>Clip <span>Display</span></h1>
    <div class="hdr-r">
      <div class="pill" id="storageInfo">-- / -- KB</div>
      <button class="btn btn-primary" style="padding:6px 11px;font-size:0.74rem;border-radius:99px" onclick="doneAndShow()">Show on Clip</button>
    </div>
  </div>
  <div class="card">
    <div class="card-title"><span>Display Settings</span></div>
    <div class="field">
      <div class="field-hdr"><span class="lbl">Brightness</span><span class="val-tag" id="brightVal">55%</span></div>
      <input type="range" id="brightSlider" min="10" max="100" value="55">
    </div>
    <div class="field">
      <div class="field-hdr"><span class="lbl">Screen Rotation</span></div>
      <div class="seg" id="hwRotSeg">
        <button type="button" data-val="0">0 deg</button>
        <button type="button" data-val="1">90 deg</button>
        <button type="button" data-val="2">180 deg</button>
        <button type="button" data-val="3">270 deg</button>
      </div>
    </div>
    <div class="field">
      <div class="field-hdr"><span class="lbl">Playback</span></div>
      <div class="seg" id="playModeSeg">
        <button type="button" data-val="0">Single Item</button>
        <button type="button" data-val="1">Slideshow</button>
      </div>
      <div class="seg" id="slideSecSeg" style="display:none;margin-top:4px;">
        <button type="button" data-val="10">10s</button>
        <button type="button" data-val="20">20s</button>
        <button type="button" data-val="30">30s</button>
        <button type="button" data-val="60">1m</button>
        <button type="button" data-val="300">5m</button>
      </div>
    </div>
  </div>
  <div class="card">
    <div class="card-title"><span>Add Photo or Video</span></div>
    <label class="file-label" for="fileInput">Choose Photo or Video</label>
    <input type="file" id="fileInput" accept="image/*,video/*">
    <video id="vidEl" playsinline muted preload="auto" style="display:none"></video>
    <div class="crop-box" id="cropBox">
      <div class="circle-frame">
        <canvas id="cropCanvas" width="240" height="240"></canvas>
        <img id="mjpPreview" alt="Preview">
      </div>
      <div class="ctrl-grid" id="transformCtrls">
        <div class="field" style="margin-bottom:0">
          <div class="field-hdr"><span class="lbl">Zoom</span><span class="val-tag" id="zoomVal">1.00x</span></div>
          <input type="range" id="zoomSlider" min="0.5" max="3" step="0.02" value="1">
        </div>
        <div class="field" style="margin-bottom:0">
          <div class="field-hdr"><span class="lbl">Rotate</span><span class="val-tag" id="rotVal">0 deg</span></div>
          <input type="range" id="rotSlider" min="0" max="360" step="1" value="0">
          <div class="seg" id="rotPresetSeg" style="margin-top:4px">
            <button type="button" data-val="0">0</button>
            <button type="button" data-val="90">90</button>
            <button type="button" data-val="180">180</button>
            <button type="button" data-val="270">270</button>
          </div>
        </div>
        <div id="videoCtrls" style="display:none;flex-direction:column;gap:10px;border-top:1px solid var(--border);padding-top:10px;">
          <div class="field" style="margin-bottom:0">
            <div class="field-hdr"><span class="lbl">Start Time</span><span class="val-tag" id="vidStartVal">0.0s</span></div>
            <input type="range" id="vidStart" min="0" max="10" step="0.1" value="0">
          </div>
          <div class="field" style="margin-bottom:0">
            <div class="field-hdr"><span class="lbl">Duration</span></div>
            <div class="seg" id="vidDurSeg">
              <button type="button" data-val="2.0" class="active">2.0s</button>
              <button type="button" data-val="3.0">3.0s</button>
              <button type="button" data-val="4.0">4.0s</button>
              <button type="button" data-val="5.0">5.0s</button>
            </div>
          </div>
          <div class="field" style="margin-bottom:0">
            <div class="field-hdr"><span class="lbl">FPS & Quality</span></div>
            <div class="seg" id="vidFpsSeg">
              <button type="button" data-val="10">10 fps</button>
              <button type="button" data-val="12" class="active">12 fps</button>
              <button type="button" data-val="15">15 fps</button>
            </div>
            <div class="seg" id="vidQualSeg" style="margin-top:4px">
              <button type="button" data-val="0.72">Compact (72%)</button>
              <button type="button" data-val="0.82" class="active">High (82%)</button>
            </div>
          </div>
          <button class="btn btn-soft" id="encodeMjpBtn" type="button" style="width:100%">Create MJPEG Preview</button>
        </div>
      </div>
      <div class="prog-wrap" id="progWrap"><div class="prog-bar" id="progBar"></div></div>
      <div class="hint" id="cropHint">Drag to position inside the circle</div>
      <div class="row" style="width:100%">
        <input type="text" id="fileNameInput" placeholder="File name..." maxlength="16" style="flex:1">
        <button class="btn btn-primary" id="uploadBtn" type="button">Save to Clip</button>
      </div>
    </div>
  </div>
  <div class="card">
    <div class="card-title">
      <span>Saved Library</span>
      <button class="btn btn-soft" onclick="loadState()">Refresh</button>
    </div>
    <div class="list" id="mediaList"></div>
  </div>
  <div class="footer">Developed by <strong>Chu Xuân Hồng</strong></div>
</div>
<div class="toast" id="toast"></div>
<script>
const $ = id => document.getElementById(id);
let state = { brightness: 55, rotation: 0, playMode: 0, slideSec: 15, freeBytes: 0 };
let mode = '';
let loadedImg = null, encodedMjpBlob = null;
let dx = 0, dy = 0, baseScale = 1, zoom = 1, rotDeg = 0;
let dragging = false, lastX = 0, lastY = 0;
let vidDuration = 0, vidDur = 2.0, vidFps = 12, vidQual = 0.82;
let previewTimer = null, previewUrls = [];

function showToast(msg) {
  const t = $('toast'); t.textContent = msg; t.style.display = 'block';
  clearTimeout(window._tt); window._tt = setTimeout(() => t.style.display = 'none', 2800);
}
function setProgress(pct, show = true) {
  $('progWrap').style.display = show ? 'block' : 'none';
  $('progBar').style.width = pct + '%';
}
function stopMjpPreview() {
  if (previewTimer) { clearInterval(previewTimer); previewTimer = null; }
  previewUrls.forEach(u => URL.revokeObjectURL(u));
  previewUrls = [];
}
function setSegActive(segId, val) {
  $(segId).querySelectorAll('button').forEach(b => b.classList.toggle('active', String(b.dataset.val) === String(val)));
}
function bindSeg(segId, cb) {
  $(segId).querySelectorAll('button').forEach(b => {
    b.onclick = () => {
      setSegActive(segId, b.dataset.val);
      cb(b.dataset.val);
    };
  });
}
async function doneAndShow() {
  try {
    await fetch('/api/closewifi');
    showToast('Closing Wi-Fi & displaying on clip!');
  } catch (e) {
    showToast('Wi-Fi closed');
  }
}
async function loadState() {
  try {
    const r = await fetch('/api/state', { cache: 'no-store' });
    const d = await r.json();
    state.brightness = d.brightness;
    state.rotation = d.rotation;
    state.playMode = d.playMode;
    state.slideSec = d.slideSec;
    state.freeBytes = Math.max(0, d.total - d.used - 32768);
    $('brightSlider').value = d.brightness;
    $('brightVal').textContent = d.brightness + '%';
    setSegActive('hwRotSeg', d.rotation);
    setSegActive('playModeSeg', d.playMode);
    setSegActive('slideSecSeg', d.slideSec);
    $('slideSecSeg').style.display = d.playMode == 1 ? 'flex' : 'none';
    $('storageInfo').textContent = `${Math.round(d.used/1024)} / ${Math.round(d.total/1024)} KB`;
    const list = $('mediaList');
    list.innerHTML = '';
    if (!d.files.length) {
      list.innerHTML = '<div class="hint">No saved items yet</div>';
      return;
    }
    d.files.forEach(f => {
      const isCur = f.name === d.current;
      const ext = f.name.split('.').pop().toLowerCase();
      const bCls = ext === 'mjpeg' ? 'b-mjp' : (ext === 'jpg' ? 'b-jpg' : 'b-rgb');
      const bLbl = ext === 'mjpeg' ? 'MJP' : ext;
      const div = document.createElement('div');
      div.className = 'item' + (isCur ? ' active' : '');
      div.innerHTML = `
        <div class="item-info">
          <div class="item-name"><span class="badge ${bCls}">${bLbl}</span>${f.name.replace('/','')}</div>
          <div class="item-meta">${Math.round(f.size/1024)} KB${isCur ? ' - Selected' : ''}</div>
        </div>
        <div style="display:flex;gap:6px">
          ${!isCur ? `<button class="btn btn-soft" onclick="playFile('${f.name}')">Select</button>` : ''}
          <button class="btn btn-danger" onclick="delFile('${f.name}')">Delete</button>
        </div>`;
      list.appendChild(div);
    });
  } catch (e) { showToast('Failed to load state'); }
}
let setTimer;
$('brightSlider').oninput = e => {
  state.brightness = parseInt(e.target.value, 10);
  $('brightVal').textContent = state.brightness + '%';
  clearTimeout(setTimer);
  setTimer = setTimeout(saveSettings, 130);
};
bindSeg('hwRotSeg', v => { state.rotation = parseInt(v, 10); saveSettings(); });
bindSeg('playModeSeg', v => {
  state.playMode = parseInt(v, 10);
  $('slideSecSeg').style.display = state.playMode === 1 ? 'flex' : 'none';
  saveSettings();
});
bindSeg('slideSecSeg', v => { state.slideSec = parseInt(v, 10); saveSettings(); });
bindSeg('vidDurSeg', v => { vidDur = parseFloat(v); invalidateVidMjp(); });
bindSeg('vidFpsSeg', v => { vidFps = parseInt(v, 10); invalidateVidMjp(); });
bindSeg('vidQualSeg', v => { vidQual = parseFloat(v); invalidateVidMjp(); });
bindSeg('rotPresetSeg', v => {
  rotDeg = parseInt(v, 10);
  $('rotSlider').value = rotDeg;
  $('rotVal').textContent = rotDeg + ' deg';
  invalidateVidMjp();
  redrawPreview();
});
async function saveSettings() {
  await fetch(`/api/settings?b=${state.brightness}&m=${state.playMode}&s=${state.slideSec}&r=${state.rotation}`);
}
async function playFile(n) {
  await fetch('/api/play?f=' + encodeURIComponent(n));
  showToast('Selected ' + n.replace('/',''));
  loadState();
}
async function delFile(n) {
  if (!confirm('Delete ' + n.replace('/','') + '?')) return;
  await fetch('/api/delete?f=' + encodeURIComponent(n));
  showToast('Deleted');
  loadState();
}
function invalidateVidMjp() {
  if (mode === 'vid' && encodedMjpBlob) {
    encodedMjpBlob = null;
    stopMjpPreview();
    $('uploadBtn').disabled = true;
    $('mjpPreview').style.display = 'none';
    $('cropCanvas').style.display = 'block';
  }
}
function drawTransformed(ctx, src, sw, sh, size, maskCircle = true) {
  const k = size / 240;
  const s = baseScale * zoom * k;
  ctx.save();
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, size, size);
  if (maskCircle) {
    ctx.beginPath();
    ctx.arc(size / 2, size / 2, size / 2, 0, Math.PI * 2);
    ctx.clip();
  }
  ctx.translate(size / 2 + dx * k, size / 2 + dy * k);
  ctx.rotate(rotDeg * Math.PI / 180);
  ctx.drawImage(src, -sw * s / 2, -sh * s / 2, sw * s, sh * s);
  ctx.restore();
}
function redrawPreview() {
  const ctx = $('cropCanvas').getContext('2d');
  if (mode === 'img' && loadedImg) {
    drawTransformed(ctx, loadedImg, loadedImg.width, loadedImg.height, 240, true);
  } else if (mode === 'vid') {
    const v = $('vidEl');
    if (v.videoWidth) drawTransformed(ctx, v, v.videoWidth, v.videoHeight, 240, true);
  }
}
function buildMjpegBlob(frameBuffers, fps) {
  const delayMs = Math.round(1000 / fps);
  const frameCount = frameBuffers.length;
  let totalBytes = 8;
  for (const buf of frameBuffers) totalBytes += 4 + buf.byteLength;
  const out = new Uint8Array(totalBytes);
  const dv = new DataView(out.buffer);
  out[0] = 0x4D; out[1] = 0x4A; out[2] = 0x50; out[3] = 0x4B; // "MJPK"
  dv.setUint16(4, delayMs, true);
  dv.setUint16(6, frameCount, true);
  let offset = 8;
  for (const buf of frameBuffers) {
    dv.setUint32(offset, buf.byteLength, true);
    offset += 4;
    out.set(new Uint8Array(buf), offset);
    offset += buf.byteLength;
  }
  return new Blob([out], { type: 'application/octet-stream' });
}
function startMjpPreviewLoop(blobs, fps) {
  stopMjpPreview();
  previewUrls = blobs.map(b => URL.createObjectURL(b));
  let idx = 0;
  $('cropCanvas').style.display = 'none';
  $('mjpPreview').style.display = 'block';
  $('mjpPreview').src = previewUrls[0];
  previewTimer = setInterval(() => {
    idx = (idx + 1) % previewUrls.length;
    $('mjpPreview').src = previewUrls[idx];
  }, Math.round(1000 / fps));
}
async function convertAnimatedGifToMjpeg(file) {
  if (!('ImageDecoder' in window)) return false;
  let dec;
  try {
    dec = new ImageDecoder({ data: file.stream(), type: 'image/gif' });
    await dec.tracks.ready;
    const track = dec.tracks.selectedTrack;
    if (!track || track.frameCount <= 1) { dec.close(); return false; }
    mode = 'gif_mjp';
    $('mjpPreview').style.display = 'none';
    $('cropCanvas').style.display = 'block';
    $('transformCtrls').style.display = 'none';
    $('uploadBtn').disabled = true;
    $('cropHint').textContent = 'Converting GIF to MJPEG...';
    setProgress(5, true);
    const oc = document.createElement('canvas');
    oc.width = 240; oc.height = 240;
    const octx = oc.getContext('2d');
    const count = Math.min(track.frameCount, 80);
    const frameBlobs = [];
    const frameBuffers = [];
    let totalDurUs = 0;
    for (let i = 0; i < count; i++) {
      const res = await dec.decode({ frameIndex: i });
      const vf = res.image;
      const sw = vf.displayWidth || vf.codedWidth;
      const sh = vf.displayHeight || vf.codedHeight;
      totalDurUs += (vf.duration || 80000);
      const s = Math.max(240 / sw, 240 / sh);
      octx.save();
      octx.fillStyle = '#000';
      octx.fillRect(0, 0, 240, 240);
      octx.beginPath();
      octx.arc(120, 120, 120, 0, Math.PI * 2);
      octx.clip();
      octx.drawImage(vf, (240 - sw * s) / 2, (240 - sh * s) / 2, sw * s, sh * s);
      octx.restore();
      vf.close();
      const blob = await new Promise(r => oc.toBlob(r, 'image/jpeg', 0.82));
      frameBlobs.push(blob);
      frameBuffers.push(await blob.arrayBuffer());
      setProgress(Math.round(10 + ((i + 1) / count) * 85), true);
    }
    dec.close();
    const avgDelayMs = Math.max(40, Math.round((totalDurUs / count) / 1000));
    const fps = Math.max(5, Math.min(25, Math.round(1000 / avgDelayMs)));
    encodedMjpBlob = buildMjpegBlob(frameBuffers, fps);
    setProgress(100, true);
    startMjpPreviewLoop(frameBlobs, fps);
    $('uploadBtn').disabled = false;
    $('cropHint').textContent = `MJPEG ready: ${count} frames @ ${fps}fps, ${Math.round(encodedMjpBlob.size/1024)} KB`;
    return true;
  } catch (e) {
    if (dec) try { dec.close(); } catch (_) {}
    return false;
  }
}
$('fileInput').onchange = async e => {
  const file = e.target.files[0];
  if (!file) return;
  stopMjpPreview();
  const cleanName = file.name.replace(/\.[^/.]+$/, "").replace(/[^a-zA-Z0-9_-]/g, "").slice(0, 14) || ("clip" + Math.floor(Math.random()*900+100));
  $('fileNameInput').value = cleanName;
  $('cropBox').style.display = 'flex';
  setProgress(0, false);
  encodedMjpBlob = null;
  dx = 0; dy = 0; zoom = 1; rotDeg = 0;
  $('zoomSlider').value = 1;
  $('zoomVal').textContent = '1.00x';
  $('rotSlider').value = 0;
  $('rotVal').textContent = '0 deg';
  setSegActive('rotPresetSeg', 0);
  const isGif = file.type === 'image/gif' || file.name.toLowerCase().endsWith('.gif');
  const isVid = file.type.startsWith('video/') || /\.(mp4|mov|webm|m4v)$/i.test(file.name);
  if (isGif) {
    const ok = await convertAnimatedGifToMjpeg(file);
    if (ok) return;
  }
  if (isVid) {
    mode = 'vid';
    $('mjpPreview').style.display = 'none';
    $('cropCanvas').style.display = 'block';
    $('transformCtrls').style.display = 'flex';
    $('videoCtrls').style.display = 'flex';
    $('uploadBtn').disabled = true;
    $('cropHint').textContent = 'Adjust framing and click "Create MJPEG Preview"';
    const v = $('vidEl');
    v.src = URL.createObjectURL(file);
    v.load();
    v.onloadedmetadata = () => {
      vidDuration = v.duration || 3;
      baseScale = Math.max(240 / v.videoWidth, 240 / v.videoHeight);
      $('vidStart').max = Math.max(0, vidDuration - 0.5).toFixed(1);
      $('vidStart').value = 0;
      $('vidStartVal').textContent = '0.0s';
      v.currentTime = 0.05;
    };
    v.onseeked = () => {
      if (!$('encodeMjpBtn').disabled) redrawPreview();
    };
  } else {
    mode = 'img';
    $('mjpPreview').style.display = 'none';
    $('cropCanvas').style.display = 'block';
    $('transformCtrls').style.display = 'flex';
    $('videoCtrls').style.display = 'none';
    $('uploadBtn').disabled = false;
    $('cropHint').textContent = 'Drag to position inside the circle';
    const img = new Image();
    img.onload = () => {
      loadedImg = img;
      baseScale = Math.max(240 / img.width, 240 / img.height);
      redrawPreview();
    };
    img.src = URL.createObjectURL(file);
  }
};
$('zoomSlider').oninput = e => {
  const newZ = parseFloat(e.target.value);
  dx *= (newZ / zoom);
  dy *= (newZ / zoom);
  zoom = newZ;
  $('zoomVal').textContent = zoom.toFixed(2) + 'x';
  invalidateVidMjp();
  redrawPreview();
};
$('rotSlider').oninput = e => {
  rotDeg = parseInt(e.target.value, 10);
  $('rotVal').textContent = rotDeg + ' deg';
  setSegActive('rotPresetSeg', (rotDeg === 360 ? 0 : rotDeg));
  invalidateVidMjp();
  redrawPreview();
};
$('vidStart').oninput = e => {
  const t = parseFloat(e.target.value);
  $('vidStartVal').textContent = t.toFixed(1) + 's';
  invalidateVidMjp();
  $('vidEl').currentTime = t;
};
const cv = $('cropCanvas');
const startDrag = (x, y) => { dragging = true; lastX = x; lastY = y; };
const moveDrag = (x, y) => {
  if (!dragging) return;
  dx += x - lastX; dy += y - lastY;
  lastX = x; lastY = y;
  redrawPreview();
};
cv.onmousedown = e => startDrag(e.clientX, e.clientY);
window.onmousemove = e => moveDrag(e.clientX, e.clientY);
window.onmouseup = () => dragging = false;
cv.ontouchstart = e => { if (e.touches.length === 1) startDrag(e.touches[0].clientX, e.touches[0].clientY); };
cv.ontouchmove = e => { if (e.touches.length === 1) { e.preventDefault(); moveDrag(e.touches[0].clientX, e.touches[0].clientY); } };
cv.ontouchend = () => dragging = false;
// ================= VIDEO TO MJPEG EXPORTER =================
function seekVideo(v, t) {
  return new Promise(resolve => {
    if (Math.abs(v.currentTime - t) < 0.005) { resolve(); return; }
    let done = false;
    const finish = () => { if (!done) { done = true; v.removeEventListener('seeked', finish); resolve(); } };
    v.addEventListener('seeked', finish);
    v.currentTime = t;
    setTimeout(finish, 900);
  });
}
$('encodeMjpBtn').onclick = async () => {
  const v = $('vidEl');
  if (!v.videoWidth) return;
  const btn = $('encodeMjpBtn');
  btn.disabled = true;
  $('uploadBtn').disabled = true;
  btn.textContent = 'Encoding MJPEG...';
  setProgress(5, true);
  try {
    const start = parseFloat($('vidStart').value);
    const dur = Math.min(vidDur, Math.max(0.5, vidDuration - start));
    const totalFrames = Math.max(2, Math.round(dur * vidFps));
    const oc = document.createElement('canvas');
    oc.width = 240; oc.height = 240;
    const octx = oc.getContext('2d');
    const frameBlobs = [];
    const frameBuffers = [];
    for (let i = 0; i < totalFrames; i++) {
      const t = start + (i / vidFps);
      await seekVideo(v, Math.min(t, Math.max(0, vidDuration - 0.05)));
      drawTransformed(octx, v, v.videoWidth, v.videoHeight, 240, true);
      const blob = await new Promise(res => oc.toBlob(res, 'image/jpeg', vidQual));
      frameBlobs.push(blob);
      frameBuffers.push(await blob.arrayBuffer());
      setProgress(Math.round(5 + ((i + 1) / totalFrames) * 90), true);
    }
    encodedMjpBlob = buildMjpegBlob(frameBuffers, vidFps);
    setProgress(100, true);
    startMjpPreviewLoop(frameBlobs, vidFps);
    $('uploadBtn').disabled = false;
    const kb = Math.round(encodedMjpBlob.size / 1024);
    if (state.freeBytes > 0 && encodedMjpBlob.size > state.freeBytes) {
      $('cropHint').innerHTML = `<span style="color:#BE123C">Clip is ${kb} KB (free space ~${Math.round(state.freeBytes/1024)} KB). Lower duration/quality or delete old files.</span>`;
    } else {
      $('cropHint').textContent = `MJPEG ready: 240x240px, ${totalFrames} frames @ ${vidFps}fps, ${kb} KB`;
    }
  } catch (err) {
    showToast('Video encoding failed');
    $('cropHint').textContent = 'Could not process this video';
  }
  btn.disabled = false;
  btn.textContent = 'Create MJPEG Preview';
};
// ================= UPLOAD =================
$('uploadBtn').onclick = async () => {
  const name = ($('fileNameInput').value.replace(/[^a-zA-Z0-9_-]/g, "") || "clip").slice(0, 16);
  const btn = $('uploadBtn');
  btn.disabled = true; btn.textContent = 'Uploading...';
  setProgress(30, true);
  try {
    const fd = new FormData();
    if ((mode === 'vid' || mode === 'gif_mjp') && encodedMjpBlob) {
      fd.append('file', encodedMjpBlob, name + '.mjpeg');
    } else if (mode === 'img') {
      const blob = await new Promise(res => $('cropCanvas').toBlob(res, 'image/jpeg', 0.88));
      fd.append('file', blob, name + '.jpg');
    } else {
      throw new Error('No media');
    }
    const res = await fetch('/upload', { method: 'POST', body: fd });
    setProgress(100, true);
    if (res.ok) {
      stopMjpPreview();
      showToast('Saved! Tap "Show on Clip" to view');
      $('cropBox').style.display = 'none';
      $('fileInput').value = '';
      setProgress(0, false);
      loadState();
    } else {
      const msg = await res.text();
      showToast(msg || 'Upload failed');
    }
  } catch (e) { showToast('Connection lost'); }
  btn.disabled = false; btn.textContent = 'Save to Clip';
};
loadState();
</script>
</body>
</html>
)rawliteral";
// ================= WEB SERVER =================
void setupWebServer() {
  if (serverInitialized) return;
  serverInitialized = true;
  server.on("/", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html", INDEX_HTML);
  });
  server.on("/api/state", HTTP_GET, []() {
    String json;
    json.reserve(1024);
    json += "{";
    json += "\"brightness\":" + String(brightness) + ",";
    json += "\"playMode\":" + String(playMode) + ",";
    json += "\"slideSec\":" + String(slideSec) + ",";
    json += "\"rotation\":" + String(screenRotation) + ",";
    json += "\"current\":\"" + currentFile + "\",";
    json += "\"used\":" + String(LittleFS.usedBytes()) + ",";
    json += "\"total\":" + String(LittleFS.totalBytes()) + ",";
    json += "\"files\":[";
    for (size_t i = 0; i < mediaFiles.size(); i++) {
      File f = LittleFS.open(mediaFiles[i], "r");
      size_t sz = f ? f.size() : 0;
      if (f) f.close();
      json += "{\"name\":\"" + mediaFiles[i] + "\",\"size\":" + String(sz) + "}";
      if (i < mediaFiles.size() - 1) json += ",";
    }
    json += "]}";
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", json);
  });
  server.on("/api/settings", HTTP_GET, []() {
    if (server.hasArg("b")) {
      int nb = constrain(server.arg("b").toInt(), 10, 100);
      if (nb != brightness) {
        setBacklight(nb);
        prefs.putInt("bright", brightness);
      }
    }
    if (server.hasArg("m")) {
      int nm = server.arg("m").toInt() ? 1 : 0;
      if (nm != playMode) {
        playMode = nm;
        prefs.putInt("mode", playMode);
      }
    }
    if (server.hasArg("s")) {
      int ns = max(5, (int)server.arg("s").toInt());
      if (ns != slideSec) {
        slideSec = ns;
        prefs.putInt("slide", slideSec);
      }
    }
    if (server.hasArg("r")) {
      int nr = constrain(server.arg("r").toInt(), 0, 3);
      if (nr != screenRotation) {
        screenRotation = nr;
        prefs.putInt("rot", screenRotation);
        gfx->setRotation(screenRotation);
        if (wifiActive) showWiFiScreen();
        else {
          pendingPlayFile = currentFile;
          hasPendingAction = true;
        }
      }
    }
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/plain", "OK");
  });
  server.on("/api/play", HTTP_GET, []() {
    if (server.hasArg("f")) {
      pendingPlayFile = server.arg("f");
      hasPendingAction = true;
    }
    server.send(200, "text/plain", "OK");
  });
  server.on("/api/delete", HTTP_GET, []() {
    if (server.hasArg("f")) {
      String target = server.arg("f");
      if (target == currentFile) closeMjpeg();
      LittleFS.remove(target);
      scanMediaFiles();
      if (target == currentFile) {
        pendingPlayFile = (mediaFiles.size() > 0 ? mediaFiles[0] : "");
        hasPendingAction = true;
      }
    }
    server.send(200, "text/plain", "OK");
  });
  server.on("/api/closewifi", HTTP_GET, []() {
    server.send(200, "text/plain", "OK");
    pendingCloseWifi = true;
  });
  server.on("/upload", HTTP_POST, []() {
    if (uploadError) {
      server.send(500, "text/plain", "Storage full or write error");
    } else {
      server.send(200, "text/plain", "OK");
    }
  }, []() {
    esp_task_wdt_reset();
    HTTPUpload& upload = server.upload();
    if (upload.status == UPLOAD_FILE_START) {
      isUploading = true;
      uploadError = false;
      uploadBytesReceived = 0;
      closeMjpeg();
      uploadFilename = sanitizeFilename(upload.filename);
      LittleFS.remove(TMP_UPLOAD_PATH);
      uploadFile = LittleFS.open(TMP_UPLOAD_PATH, "w");
      if (!uploadFile) {
        uploadError = true;
      } else {
        wifiNote = "Saving " + uploadFilename.substring(1) + "...";
        showWiFiScreen();
      }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
      if (uploadFile && !uploadError) {
        if (LittleFS.usedBytes() + upload.currentSize + LITTLEFS_RESERVE_B >= LittleFS.totalBytes()) {
          uploadError = true;
        } else {
          size_t written = uploadFile.write(upload.buf, upload.currentSize);
          uploadBytesReceived += written;
          if (written != upload.currentSize) {
            uploadError = true;
          }
        }
      }
    } else if (upload.status == UPLOAD_FILE_END) {
      if (uploadFile) uploadFile.close();
      isUploading = false;
      if (uploadError || uploadBytesReceived == 0) {
        LittleFS.remove(TMP_UPLOAD_PATH);
        uploadError = true;
        wifiNote = "Storage full / failed!";
        showWiFiScreen();
      } else {
        if (LittleFS.exists(uploadFilename)) LittleFS.remove(uploadFilename);
        if (!LittleFS.rename(TMP_UPLOAD_PATH, uploadFilename)) {
          LittleFS.remove(TMP_UPLOAD_PATH);
          uploadError = true;
          wifiNote = "Save failed!";
          showWiFiScreen();
        } else {
          scanMediaFiles();
          pendingPlayFile = uploadFilename;
          hasPendingAction = true;
        }
      }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
      if (uploadFile) uploadFile.close();
      LittleFS.remove(TMP_UPLOAD_PATH);
      isUploading = false;
      uploadError = true;
      wifiNote = "Upload aborted";
      showWiFiScreen();
    }
  });
}
// ================= WI-FI & BUTTON =================
void toggleWiFi() {
  wifiActive = !wifiActive;
  if (wifiActive) {
    closeMjpeg();
    updateCpuFreq();
    WiFi.mode(WIFI_AP);
    IPAddress apIP(192, 168, 13, 14); // 1314 - trọn đời trọn kiếp
    WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
    WiFi.softAP(AP_SSID, AP_PASS);
    WiFi.setTxPower(WIFI_POWER_15dBm);
    WiFi.setSleep(false);
    setupWebServer();
    server.begin();
    digitalWrite(LED_PIN, LOW);
    wifiNote = "";
    showWiFiScreen();
    Serial.printf("[WIFI] AP ON: %s | IP: %s\n", AP_SSID, WiFi.softAPIP().toString().c_str());
  } else {
    wifiNote = "";
    server.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    digitalWrite(LED_PIN, HIGH);
    updateCpuFreq();
    Serial.println("[WIFI] AP OFF -> Resuming display");
    playMedia(currentFile, false);
  }
}
void handleButton() {
  static bool lastBtn = HIGH;
  static uint32_t pressStart = 0;
  static bool longHandled = false;
  bool curBtn = digitalRead(BTN_PIN);
  uint32_t now = millis();
  if (curBtn == LOW && lastBtn == HIGH) {
    pressStart = now;
    longHandled = false;
  } else if (curBtn == LOW && !longHandled) {
    if ((uint32_t)(now - pressStart) > 1200) {
      longHandled = true;
      toggleWiFi();
    }
  } else if (curBtn == HIGH && lastBtn == LOW) {
    if (!longHandled && ((uint32_t)(now - pressStart) > 40)) {
      if (!wifiActive) nextMedia(true);
      else toggleWiFi();
    }
  }
  lastBtn = curBtn;
}
// ================= SETUP & LOOP =================
void setup() {
  pinMode(TFT_BLK, OUTPUT);
  digitalWrite(TFT_BLK, LOW);
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(TFT_BLK, 5000, 8);
    ledcWrite(TFT_BLK, 0);
  #else
    ledcSetup(0, 5000, 8);
    ledcAttachPin(TFT_BLK, 0);
    ledcWrite(0, 0);
  #endif
  Serial.begin(115200);
  delay(150);
  Serial.printf("\n=== CLIP DISPLAY BOOT (Reset reason: %d) ===\n", (int)esp_reset_reason());
  setCpuFrequencyMhz(80);
  pinMode(BTN_PIN, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);
  if (LittleFS.begin(true)) {
    if (LittleFS.exists(TMP_UPLOAD_PATH)) LittleFS.remove(TMP_UPLOAD_PATH);
  }
  prefs.begin("keptoc", false);
  brightness     = prefs.getInt("bright", 55);
  playMode       = prefs.getInt("mode", 0);
  slideSec       = prefs.getInt("slide", 15);
  screenRotation = constrain(prefs.getInt("rot", 0), 0, 3);
  String savedFile = prefs.getString("active", "");
  gfx->begin(40000000);
  gfx->setRotation(screenRotation);
  gfx->fillScreen(BLACK);
  scanMediaFiles();
  playMedia(savedFile, false);
  fadeInBacklight(brightness);
  lastEsdRefresh = millis();
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    esp_task_wdt_config_t twdt_cfg = { .timeout_ms = 10000, .idle_core_mask = 0, .trigger_panic = true };
    if (esp_task_wdt_init(&twdt_cfg) == ESP_ERR_INVALID_STATE) {
      esp_task_wdt_reconfigure(&twdt_cfg);
    }
  #else
    esp_task_wdt_init(10, true);
  #endif
  esp_task_wdt_add(NULL);
}
void loop() {
  esp_task_wdt_reset();
  handleButton();
  uint32_t now = millis();
  if (wifiActive) {
    server.handleClient();
  }
  if (!isUploading && hasPendingAction) {
    hasPendingAction = false;
    playMedia(pendingPlayFile, true);
  }
  if (!isUploading && pendingCloseWifi) {
    pendingCloseWifi = false;
    delay(80);
    if (wifiActive) toggleWiFi();
  }
  if (!isUploading && !wifiActive) {
    if (mjpegOpen && ((uint32_t)(now - lastMjpegFrameTime) >= (uint32_t)mjpegFrameDelay)) {
      lastMjpegFrameTime += mjpegFrameDelay;
      if ((uint32_t)(now - lastMjpegFrameTime) >= (uint32_t)(mjpegFrameDelay * 2)) {
        lastMjpegFrameTime = now;
      }
      playNextMjpegFrame();
    }
    if (playMode == 1 && mediaFiles.size() > 1 && ((uint32_t)(now - lastSlideTime) >= (uint32_t)slideSec * 1000UL)) {
      nextMedia(false);
    }
    if ((uint32_t)(now - lastEsdRefresh) >= ESD_REFRESH_MS) {
      lastEsdRefresh = now;
      gfx->setRotation(screenRotation);
    }
  }
  delay((mjpegOpen || wifiActive) ? 1 : 20);
}