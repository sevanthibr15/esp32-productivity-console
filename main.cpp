/*
 * ESP32 + ILI9341 Productivity Console
 * Black & Sage Green Theme — Quiet Luxury Edition  (WiFi Task Manager rev)
 *
 * Pin Configuration:
 *   TFT_CS   -> GPIO 15
 *   TFT_DC   -> GPIO 2
 *   TFT_RST  -> GPIO 4
 *   BTN_HOME  -> GPIO 16 (INPUT_PULLUP) — always returns to HOME screen
 *   BTN_BACK  -> GPIO 17 (INPUT_PULLUP) — goes one level back in navigation
 *   BTN_UP    -> GPIO 33 (INPUT_PULLUP)
 *   BTN_DOWN  -> GPIO 25 (INPUT_PULLUP)
 *   BTN_LEFT  -> GPIO 26 (INPUT_PULLUP)
 *   BTN_RIGHT -> GPIO 27 (INPUT_PULLUP)
 *   BTN_OK    -> GPIO 14 (INPUT_PULLUP)
 *   DS1307 SDA -> GPIO 21
 *   DS1307 SCL -> GPIO 22
 *   BUZZER     -> GPIO 32
 *   LED        -> GPIO 12
 *
 * WiFi Task Entry:
 *   ESP32 creates a soft AP: SSID "ProdConsole", password "tasks1234"
 *   Connect phone to that network, open http://192.168.4.1
 *   Add / delete tasks from the web UI — changes reflect on device instantly.
 *
 * Required libraries:
 *   RTClib by Adafruit
 *   WiFi (built-in ESP32)
 *   WebServer (built-in ESP32)
 */

#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <SPI.h>
#include <Wire.h>
#include <RTClib.h>
#include <WiFi.h>
#include <WebServer.h>

// ─── DS1307 RTC ─────────────────────────────────────────────────────────────
RTC_DS1307 ds1307;

// ─── Pin Definitions ────────────────────────────────────────────────────────
#define TFT_CS    15
#define TFT_DC     2
#define TFT_RST    4

#define BTN_HOME  16   // Always → SCR_HOME
#define BTN_BACK  17   // Always → one level back
#define BTN_UP    33
#define BTN_DOWN  25
#define BTN_LEFT  26
#define BTN_RIGHT 27
#define BTN_OK    14

#define PIN_BUZZER 32
#define PIN_LED    12

// ─── WiFi Soft-AP ────────────────────────────────────────────────────────────
#define WIFI_SSID     "ProdConsole"
#define WIFI_PASSWORD "tasks1234"
WebServer webServer(80);

// ─── Black & Sage Green — Quiet Luxury Palette ──────────────────────────────
#define COLOR_NAVY_DEEP    0x0000
#define COLOR_NAVY         0x0841
#define COLOR_NAVY_MID     0x10A2
#define COLOR_ROYAL        0x18C3
#define COLOR_SAPPHIRE     0x0882
#define COLOR_WHITE        0xFFFF
#define COLOR_IVORY        0xF7FF
#define COLOR_SILVER       0xB596
#define COLOR_MUTED        0x632C
#define COLOR_GOLD         0x5D4B
#define COLOR_GOLD_LIGHT   0x8E8F
#define COLOR_EMERALD      0x4D4A
#define COLOR_RUBY         0xA000
#define COLOR_TEAL         0x3D8E
#define COLOR_NAVY_CARD    0x10A2
#define COLOR_NAVY_HOVER   0x18E3
#define COLOR_BORDER       0x2124

#define SCR_W 320
#define SCR_H 240

Adafruit_ILI9341 tft = Adafruit_ILI9341(TFT_CS, TFT_DC, TFT_RST);

// ═══════════════════════════════════════════════════════════════════════════
//  SCREEN / STATE ENUM
// ═══════════════════════════════════════════════════════════════════════════
enum Screen {
  SCR_HOME,
  SCR_MENU,
  SCR_TASKS,
  SCR_TASKS_VIEW,     // renamed: was SCR_TASKS_OPEN — shows task list + WiFi info
  SCR_POMODORO,
  SCR_POMODORO_NEW,
  SCR_POMODORO_CONTINUE,
  SCR_STOPWATCH,
  SCR_TIMER,
  SCR_ALARM,
  SCR_ALARM_SET,
  SCR_CALENDAR,
  SCR_SETTINGS,
  SCR_SET_TIME,
  SCR_SET_TIME_24,
  SCR_SET_TIME_12,
  SCR_SET_DATE
};

Screen currentScreen = SCR_HOME;

// ═══════════════════════════════════════════════════════════════════════════
//  RTC / TIME STATE
// ═══════════════════════════════════════════════════════════════════════════
struct RtcData {
  int hour   = 0;
  int minute = 0;
  int second = 0;
  int day    = 1;
  int month  = 1;
  int year   = 2024;
  int dow    = 0;
};
RtcData rtc;

bool use24hr = false;

void syncFromDS1307() {
  DateTime now = ds1307.now();
  rtc.hour   = now.hour();
  rtc.minute = now.minute();
  rtc.second = now.second();
  rtc.day    = now.day();
  rtc.month  = now.month();
  rtc.year   = now.year();
  rtc.dow    = now.dayOfTheWeek();
}

void syncToDS1307() {
  ds1307.adjust(DateTime(rtc.year, rtc.month, rtc.day,
                         rtc.hour, rtc.minute, rtc.second));
}

unsigned long lastRTCUpdate = 0;

void tickRTC() {
  if (millis() - lastRTCUpdate >= 1000) {
    lastRTCUpdate = millis();
    syncFromDS1307();
  }
}

const char* dowName[]   = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
const char* monthName[] = {"","Jan","Feb","Mar","Apr","May","Jun",
                               "Jul","Aug","Sep","Oct","Nov","Dec"};
const char* monthFull[] = {"","January","February","March","April","May","June",
                               "July","August","September","October","November","December"};

// ═══════════════════════════════════════════════════════════════════════════
//  FORWARD DECLARATIONS
// ═══════════════════════════════════════════════════════════════════════════
void triggerAlert(const char* label);
int  daysInMonth(int m, int y);
void showTasksView();

// ═══════════════════════════════════════════════════════════════════════════
//  BUTTON DEBOUNCE
//  HOME and BACK are strictly single-purpose:
//    HOME → always navigates to SCR_HOME
//    BACK → always navigates one level back (handled per-screen)
//  They are NOT re-used for any in-screen interaction.
// ═══════════════════════════════════════════════════════════════════════════
struct Button {
  uint8_t  pin;
  bool     activeLow;
  bool     lastState;
  bool     pressed;
  unsigned long lastChange;
};

Button buttons[] = {
  {BTN_HOME,  true,  false, false, 0},
  {BTN_BACK,  true,  false, false, 0},
  {BTN_UP,    true,  false, false, 0},
  {BTN_DOWN,  true,  false, false, 0},
  {BTN_LEFT,  true,  false, false, 0},
  {BTN_RIGHT, true,  false, false, 0},
  {BTN_OK,    true,  false, false, 0},
};

#define BTN_COUNT 7
#define IDX_HOME  0
#define IDX_BACK  1
#define IDX_UP    2
#define IDX_DOWN  3
#define IDX_LEFT  4
#define IDX_RIGHT 5
#define IDX_OK    6

#define DEBOUNCE_MS 80

void readButtons() {
  for (int i = 0; i < BTN_COUNT; i++) {
    bool raw    = digitalRead(buttons[i].pin);
    bool active = buttons[i].activeLow ? (raw == LOW) : (raw == HIGH);
    buttons[i].pressed = false;
    if (active != buttons[i].lastState) {
      if (millis() - buttons[i].lastChange > DEBOUNCE_MS) {
        buttons[i].lastChange = millis();
        if (active) buttons[i].pressed = true;
        buttons[i].lastState = active;
      }
    }
  }
}

bool btnPressed(int idx) { return buttons[idx].pressed; }

// ─── Global HOME handler ─────────────────────────────────────────────────────
// Called in the main loop BEFORE per-screen handlers so HOME always wins.
void handleGlobalHome() {
  if (btnPressed(IDX_HOME) && currentScreen != SCR_HOME) {
    currentScreen = SCR_HOME;
    // Clear the flag so the per-screen handler never sees it
    buttons[IDX_HOME].pressed = false;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ALERT / BUZZER STATE
// ═══════════════════════════════════════════════════════════════════════════
bool buzzerEnabled = true;

// ═══════════════════════════════════════════════════════════════════════════
//  TASK STATE  (populated / deleted via WiFi web UI)
// ═══════════════════════════════════════════════════════════════════════════
#define MAX_TASKS    8
#define MAX_TASK_LEN 32

char  taskList[MAX_TASKS][MAX_TASK_LEN] = {};
bool  taskDone[MAX_TASKS]               = {};
int   taskCount                         = 0;
int   taskViewSel                       = 0;

// Set whenever the web server modifies the task list — causes a redraw on
// the task view screen without waiting for a button press.
volatile bool tasksDirty = false;

// ═══════════════════════════════════════════════════════════════════════════
//  WiFi / WEB SERVER
// ═══════════════════════════════════════════════════════════════════════════

// Minimal HTML page served at http://192.168.4.1
// Uses vanilla JS fetch() — no dependencies.
const char WEB_PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Task Manager</title>
<style>
  *{box-sizing:border-box;margin:0;padding:0}
  body{font-family:system-ui,sans-serif;background:#0d0d0d;color:#e0e0e0;padding:20px;max-width:480px;margin:auto}
  h1{font-size:1.2rem;font-weight:500;color:#7db88a;margin-bottom:18px;letter-spacing:.05em}
  .status{font-size:.75rem;color:#555;margin-bottom:16px}
  #task-list{list-style:none;margin-bottom:20px}
  #task-list li{display:flex;align-items:center;gap:10px;padding:10px 12px;background:#1a1a1a;border-radius:8px;margin-bottom:8px;border:1px solid #2a2a2a}
  #task-list li.done span{text-decoration:line-through;color:#555}
  #task-list li span{flex:1;font-size:.9rem}
  .btn-del{background:none;border:1px solid #5a1a1a;color:#c04444;border-radius:6px;padding:4px 10px;cursor:pointer;font-size:.8rem}
  .btn-del:hover{background:#5a1a1a}
  .add-row{display:flex;gap:8px}
  input[type=text]{flex:1;background:#1a1a1a;border:1px solid #333;color:#e0e0e0;border-radius:8px;padding:10px 12px;font-size:.9rem;outline:none}
  input[type=text]:focus{border-color:#5d7a63}
  .btn-add{background:#4a6a50;border:none;color:#d0ecd4;border-radius:8px;padding:10px 18px;cursor:pointer;font-size:.9rem;font-weight:500}
  .btn-add:hover{background:#5d7a63}
  .empty{color:#444;font-size:.85rem;padding:12px 0}
</style>
</head>
<body>
<h1>&#9679; Task Manager</h1>
<div class="status" id="status">Connected to ProdConsole</div>
<ul id="task-list"></ul>
<div class="add-row">
  <input type="text" id="new-task" placeholder="Add a task..." maxlength="31">
  <button class="btn-add" onclick="addTask()">Add</button>
</div>
<script>
async function load(){
  const r=await fetch('/tasks');
  const d=await r.json();
  const ul=document.getElementById('task-list');
  ul.innerHTML='';
  if(d.tasks.length===0){ul.innerHTML='<li class="empty">No tasks yet — add one below.</li>';return;}
  d.tasks.forEach((t,i)=>{
    const li=document.createElement('li');
    if(t.done)li.classList.add('done');
    li.innerHTML=`<span>${t.text}</span><button class="btn-del" onclick="del(${i})">Remove</button>`;
    ul.appendChild(li);
  });
}
async function addTask(){
  const inp=document.getElementById('new-task');
  const txt=inp.value.trim();
  if(!txt)return;
  await fetch('/add?text='+encodeURIComponent(txt),{method:'POST'});
  inp.value='';
  load();
}
async function del(i){
  await fetch('/delete?index='+i,{method:'POST'});
  load();
}
document.getElementById('new-task').addEventListener('keydown',e=>{if(e.key==='Enter')addTask();});
load();
setInterval(load,5000);
</script>
</body>
</html>
)rawliteral";

void handleWebRoot() {
  webServer.send(200, "text/html", WEB_PAGE);
}

void handleWebTasks() {
  String json = "{\"tasks\":[";
  for (int i = 0; i < taskCount; i++) {
    if (i > 0) json += ",";
    json += "{\"text\":\"";
    // Escape quotes in task text
    for (int j = 0; taskList[i][j]; j++) {
      char c = taskList[i][j];
      if (c == '"' || c == '\\') json += '\\';
      json += c;
    }
    json += "\",\"done\":";
    json += taskDone[i] ? "true" : "false";
    json += "}";
  }
  json += "]}";
  webServer.send(200, "application/json", json);
}

void handleWebAdd() {
  if (!webServer.hasArg("text")) { webServer.send(400, "text/plain", "Missing text"); return; }
  if (taskCount >= MAX_TASKS)    { webServer.send(503, "text/plain", "Task list full"); return; }
  String text = webServer.arg("text");
  text.trim();
  if (text.length() == 0)        { webServer.send(400, "text/plain", "Empty task"); return; }
  strncpy(taskList[taskCount], text.c_str(), MAX_TASK_LEN - 1);
  taskList[taskCount][MAX_TASK_LEN - 1] = '\0';
  taskDone[taskCount] = false;
  taskCount++;
  tasksDirty = true;
  webServer.send(200, "text/plain", "OK");
}

void handleWebDelete() {
  if (!webServer.hasArg("index")) { webServer.send(400, "text/plain", "Missing index"); return; }
  int idx = webServer.arg("index").toInt();
  if (idx < 0 || idx >= taskCount) { webServer.send(400, "text/plain", "Bad index"); return; }
  // Shift remaining tasks down
  for (int i = idx; i < taskCount - 1; i++) {
    strncpy(taskList[i], taskList[i + 1], MAX_TASK_LEN);
    taskDone[i] = taskDone[i + 1];
  }
  memset(taskList[taskCount - 1], 0, MAX_TASK_LEN);
  taskDone[taskCount - 1] = false;
  taskCount--;
  if (taskViewSel >= taskCount && taskViewSel > 0) taskViewSel = taskCount - 1;
  tasksDirty = true;
  webServer.send(200, "text/plain", "OK");
}

void setupWiFi() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(WIFI_SSID, WIFI_PASSWORD);

  webServer.on("/",       HTTP_GET,  handleWebRoot);
  webServer.on("/tasks",  HTTP_GET,  handleWebTasks);
  webServer.on("/add",    HTTP_POST, handleWebAdd);
  webServer.on("/delete", HTTP_POST, handleWebDelete);
  webServer.begin();
}

// Returns true if at least one station is connected to the AP
bool wifiClientConnected() {
  return WiFi.softAPgetStationNum() > 0;
}

// ═══════════════════════════════════════════════════════════════════════════
//  HELPER DRAWING UTILITIES
// ═══════════════════════════════════════════════════════════════════════════
void drawStatusBar() {
  tft.fillRect(0, 0, SCR_W, 16, COLOR_NAVY_DEEP);
  tft.drawLine(0, 16, SCR_W, 16, COLOR_BORDER);
  tft.setTextColor(COLOR_SILVER);
  tft.setTextSize(1);
  char buf[20];
  if (use24hr) {
    sprintf(buf, "%02d:%02d", rtc.hour, rtc.minute);
  } else {
    int h = rtc.hour % 12;
    if (h == 0) h = 12;
    sprintf(buf, "%02d:%02d %s", h, rtc.minute, rtc.hour < 12 ? "AM" : "PM");
  }
  tft.setCursor(4, 4);
  tft.print(buf);

  // WiFi indicator (small dot — green if client connected, grey otherwise)
  uint16_t wifiColor = wifiClientConnected() ? COLOR_EMERALD : COLOR_MUTED;
  tft.fillCircle(SCR_W - 28, 8, 4, wifiColor);

  // Battery icon (static placeholder)
  tft.drawRect(SCR_W - 20, 4, 14, 8, COLOR_SILVER);
  tft.fillRect(SCR_W - 6, 6, 2, 4, COLOR_SILVER);
  tft.fillRect(SCR_W - 18, 6, 10, 4, COLOR_EMERALD);
}

void drawPageHeader(const char* title) {
  drawStatusBar();
  tft.fillRect(0, 17, SCR_W, 23, COLOR_NAVY);
  tft.drawLine(0, 17, SCR_W, 17, COLOR_BORDER);
  tft.drawLine(0, 39, SCR_W, 39, COLOR_BORDER);
  tft.fillRect(0, 17, 3, 23, COLOR_GOLD);
  tft.setTextColor(COLOR_IVORY);
  tft.setTextSize(2);
  tft.setCursor(10, 22);
  tft.print(title);
}

void printCentered(const char* text, int y, uint16_t color, uint8_t size) {
  tft.setTextSize(size);
  tft.setTextColor(color);
  int16_t x1, y1;
  uint16_t w, h;
  tft.getTextBounds(text, 0, y, &x1, &y1, &w, &h);
  tft.setCursor((SCR_W - w) / 2, y);
  tft.print(text);
}

void drawList(const char** items, int count, int selected,
              int startX, int startY, int spacing,
              uint8_t textSize = 2) {
  tft.setTextSize(textSize);
  for (int i = 0; i < count; i++) {
    int y = startY + i * spacing;
    if (i == selected) {
      tft.fillRect(0, y - 3, SCR_W, spacing - 1, COLOR_NAVY_CARD);
      tft.drawRect(0, y - 3, SCR_W, spacing - 1, COLOR_BORDER);
      tft.fillRect(0, y - 3, 3, spacing - 1, COLOR_GOLD);
      tft.setTextColor(COLOR_GOLD);
      tft.setCursor(startX, y);
      tft.print("> ");
    } else {
      tft.setTextColor(COLOR_SILVER);
      tft.setCursor(startX, y);
      tft.print("  ");
    }
    tft.print(items[i]);
  }
}

void pad2(char* buf, int val) { sprintf(buf, "%02d", val); }

// ═══════════════════════════════════════════════════════════════════════════
//  ── MENU ──
// ═══════════════════════════════════════════════════════════════════════════
const char* menuItems[] = {"Tasks","Pomodoro","Stopclock","Timer","Alarm","Calendar","Settings"};
#define MENU_COUNT 7
int menuSel = 0;

void showMenu() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("MENU");
  drawList(menuItems, MENU_COUNT, menuSel, 10, 46, 27, 2);
}

void handleMenu() {
  if (btnPressed(IDX_UP))   { if (menuSel > 0) menuSel--; showMenu(); }
  if (btnPressed(IDX_DOWN)) { if (menuSel < MENU_COUNT-1) menuSel++; showMenu(); }
  // BACK returns to home from menu
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_HOME; }
  if (btnPressed(IDX_OK)) {
    switch (menuSel) {
      case 0: currentScreen = SCR_TASKS;     break;
      case 1: currentScreen = SCR_POMODORO;  break;
      case 2: currentScreen = SCR_STOPWATCH; break;
      case 3: currentScreen = SCR_TIMER;     break;
      case 4: currentScreen = SCR_ALARM;     break;
      case 5: currentScreen = SCR_CALENDAR;  break;
      case 6: currentScreen = SCR_SETTINGS;  break;
    }
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── HOME PAGE ──
// ═══════════════════════════════════════════════════════════════════════════
int homeLastMinute  = -1;
int homeLastSecond  = -1;
int homeLastHour    = -1;

void showHomePage() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  homeLastMinute = -1;
  homeLastSecond = -1;
  homeLastHour   = -1;
}

void _homeDrawTime() {
  char timeBuf[10];
  if (use24hr) {
    sprintf(timeBuf, "%02d:%02d", rtc.hour, rtc.minute);
  } else {
    int h = rtc.hour % 12;
    if (h == 0) h = 12;
    sprintf(timeBuf, "%02d:%02d", h, rtc.minute);
  }
  tft.fillRect(0, 25, SCR_W, 60, COLOR_NAVY_DEEP);
  tft.setTextSize(5);
  tft.setTextColor(COLOR_WHITE);
  int16_t tx, ty; uint16_t tw, th;
  tft.getTextBounds(timeBuf, 0, 30, &tx, &ty, &tw, &th);
  tft.setCursor((SCR_W - tw) / 2, 28);
  tft.print(timeBuf);
  if (!use24hr) {
    tft.setTextSize(2);
    tft.setTextColor(COLOR_GOLD);
    tft.setCursor((SCR_W + tw) / 2 + 6, 34);
    tft.print(rtc.hour < 12 ? "AM" : "PM");
  }
}

void _homeDrawSeconds() {
  tft.fillRect(SCR_W/2 - 24, 82, 48, 12, COLOR_NAVY_DEEP);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  char secBuf[5];
  sprintf(secBuf, ":%02d", rtc.second);
  tft.setCursor(SCR_W/2 - 10, 83);
  tft.print(secBuf);
}

void _homeDrawStatic() {
  drawStatusBar();
  tft.drawLine(20, 20, SCR_W - 20, 20, COLOR_BORDER);
  char dateBuf[28];
  sprintf(dateBuf, "%s  %d %s %d",
          dowName[rtc.dow], rtc.day, monthName[rtc.month], rtc.year);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  int16_t dx, dy; uint16_t dw, dh;
  tft.getTextBounds(dateBuf, 0, 100, &dx, &dy, &dw, &dh);
  tft.setCursor((SCR_W - dw) / 2, 100);
  tft.print(dateBuf);
  tft.drawLine(20, 115, SCR_W/2 - 8, 115, COLOR_BORDER);
  tft.drawLine(SCR_W/2 + 8, 115, SCR_W - 20, 115, COLOR_BORDER);
  tft.fillRect(SCR_W/2 - 4, 113, 4, 4, COLOR_GOLD);
  tft.fillRect(SCR_W/2,     113, 4, 4, COLOR_GOLD);
  tft.setTextSize(2);
  tft.setTextColor(COLOR_SILVER);
  const char* hint = "> MENU";
  int16_t hx, hy; uint16_t hw, hh;
  tft.getTextBounds(hint, 0, 128, &hx, &hy, &hw, &hh);
  tft.setCursor((SCR_W - hw) / 2, 128);
  tft.print(hint);
  tft.drawLine(20, SCR_H - 12, SCR_W - 20, SCR_H - 12, COLOR_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 8);
  tft.print("OK / DOWN = open menu");
}

void updateHomePage() {
  bool secondChanged = (rtc.second != homeLastSecond);
  bool minuteChanged = (rtc.minute != homeLastMinute);
  bool hourChanged   = (rtc.hour   != homeLastHour);
  if (!secondChanged) return;
  homeLastSecond = rtc.second;
  if (minuteChanged || hourChanged) {
    homeLastMinute = rtc.minute;
    homeLastHour   = rtc.hour;
    _homeDrawStatic();
    _homeDrawTime();
  }
  _homeDrawSeconds();
}

void handleHomePage() {
  updateHomePage();
  // HOME button on the home screen does nothing (already home)
  if (btnPressed(IDX_OK) || btnPressed(IDX_DOWN)) {
    menuSel = 0;
    currentScreen = SCR_MENU;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── TASKS ──
//  Entry point from the menu.  Immediately shows the task list with WiFi
//  connection info.  No sub-menu needed since entry/deletion moved to phone.
// ═══════════════════════════════════════════════════════════════════════════

// Draw the WiFi connection badge at the top of the task view
void _drawWifiBadge() {
  bool connected = wifiClientConnected();
  uint16_t badgeColor  = connected ? COLOR_EMERALD : COLOR_RUBY;
  uint16_t badgeBorder = connected ? COLOR_EMERALD : COLOR_RUBY;

  tft.fillRoundRect(4, 41, SCR_W - 10, 24, 4, COLOR_NAVY_DEEP);
  tft.drawRoundRect(4, 41, SCR_W - 10, 24, 4, badgeBorder);
  tft.fillRect(4, 41, 3, 18, badgeColor);

  tft.setTextSize(1);
  tft.setTextColor(connected ? COLOR_EMERALD : COLOR_RUBY);
  tft.setCursor(12, 47);
  if (connected) {
    tft.print("Device connected  |  http://192.168.4.1  |  Add/remove tasks from phone");
  } else {
    tft.print("No device  |  Join WiFi \"ProdConsole\" (pass: tasks1234)  |  http://192.168.4.1");
  }
}

void showTasksView() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("MY TASKS");
  _drawWifiBadge();

  if (taskCount == 0) {
    tft.setTextColor(COLOR_SILVER);
    tft.setTextSize(1);
    tft.setCursor(20, 72);
    tft.print("No tasks yet.");
    tft.setCursor(20, 86);
    tft.print("Connect your phone and add tasks via the web UI.");
    tft.setTextSize(1);
    tft.setTextColor(COLOR_MUTED);
    tft.setCursor(4, SCR_H - 12);
    tft.print("BACK = menu");
    return;
  }

  // Progress bar
  int done = 0;
  for (int i = 0; i < taskCount; i++) if (taskDone[i]) done++;
  int barW = (int)((float)done / taskCount * (SCR_W - 20));
  tft.fillRect(10, 61, SCR_W - 20, 4, COLOR_NAVY);
  tft.fillRect(10, 61, barW, 4, COLOR_EMERALD);

  // Task rows
  for (int i = 0; i < taskCount; i++) {
    int y = 70 + i * 21;
    if (y > SCR_H - 24) break;   // clamp to screen
    if (i == taskViewSel) {
      tft.fillRect(0, y - 2, SCR_W, 19, COLOR_NAVY_CARD);
      tft.fillRect(0, y - 2, 3, 19, COLOR_GOLD);
    }
    if (taskDone[i]) {
      tft.fillRoundRect(6, y, 13, 13, 2, COLOR_EMERALD);
      tft.setTextColor(COLOR_NAVY_DEEP);
      tft.setTextSize(1);
      tft.setCursor(8, y + 3);
      tft.print("v");
      tft.setTextColor(COLOR_MUTED);
    } else {
      tft.drawRoundRect(6, y, 13, 13, 2, COLOR_SILVER);
      tft.setTextColor(COLOR_WHITE);
    }
    tft.setTextSize(1);
    tft.setCursor(26, y + 3);
    // Clip long task names to available width
    char disp[28];
    strncpy(disp, taskList[i], 27);
    disp[27] = '\0';
    tft.print(disp);
  }

  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("UP/DN=select  OK=toggle done  BACK=menu");
}

void handleTasks() {
  // Handle live updates pushed from the web server
  if (tasksDirty && currentScreen == SCR_TASKS_VIEW) {
    tasksDirty = false;
    showTasksView();
    return;
  }

  if (btnPressed(IDX_UP))   { if (taskViewSel > 0) { taskViewSel--; showTasksView(); } }
  if (btnPressed(IDX_DOWN)) { if (taskViewSel < taskCount - 1) { taskViewSel++; showTasksView(); } }
  if (btnPressed(IDX_OK)  && taskCount > 0) {
    taskDone[taskViewSel] = !taskDone[taskViewSel];
    showTasksView();
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_MENU; }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── SETTINGS ──
// ═══════════════════════════════════════════════════════════════════════════
const char* settingsItems[] = {"Set time", "Set date", "Buzzer"};
int settingsSel = 0;

void showSettings() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("SETTINGS");
  for (int i = 0; i < 3; i++) {
    int y = 48 + i * 34;
    if (i == settingsSel) {
      tft.fillRect(0, y - 3, SCR_W, 30, COLOR_NAVY_CARD);
      tft.drawRect(0, y - 3, SCR_W, 30, COLOR_BORDER);
      tft.fillRect(0, y - 3, 3, 30, COLOR_GOLD);
      tft.setTextColor(COLOR_GOLD);
    } else {
      tft.setTextColor(COLOR_SILVER);
    }
    tft.setTextSize(2);
    tft.setCursor(10, y + 4);
    tft.print(i == settingsSel ? "> " : "  ");
    tft.print(settingsItems[i]);
  }
  int ry = 48 + 2 * 34;
  uint16_t pillBg  = buzzerEnabled ? COLOR_EMERALD : COLOR_NAVY;
  uint16_t pillBdr = buzzerEnabled ? COLOR_EMERALD : COLOR_BORDER;
  tft.fillRoundRect(SCR_W - 58, ry + 4, 50, 20, 7, pillBg);
  tft.drawRoundRect(SCR_W - 58, ry + 4, 50, 20, 7, pillBdr);
  tft.setTextColor(COLOR_WHITE);
  tft.setTextSize(1);
  tft.setCursor(SCR_W - 50, ry + 10);
  tft.print(buzzerEnabled ? " ON " : " OFF");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("UP/DN=select  OK=open  L/R/OK=toggle buzzer");
}

void handleSettings() {
  if (btnPressed(IDX_UP))   { if (settingsSel > 0) settingsSel--; showSettings(); }
  if (btnPressed(IDX_DOWN)) { if (settingsSel < 2) settingsSel++; showSettings(); }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_MENU; }
  if (settingsSel == 2) {
    if (btnPressed(IDX_LEFT) || btnPressed(IDX_RIGHT) || btnPressed(IDX_OK)) {
      buzzerEnabled = !buzzerEnabled;
      showSettings();
    }
  } else if (btnPressed(IDX_OK)) {
    if (settingsSel == 0) currentScreen = SCR_SET_TIME;
    else                  currentScreen = SCR_SET_DATE;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── SET TIME (choose 12/24) ──
// ═══════════════════════════════════════════════════════════════════════════
const char* setTimeItems[] = {"> 24 hrs", "> 12 hrs"};
int setTimeSel = 0;

void showSetTime() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("TIME FORMAT");
  for (int i = 0; i < 2; i++) {
    int y = 60 + i * 40;
    if (i == setTimeSel) {
      tft.fillRect(0, y - 4, SCR_W, 34, COLOR_NAVY_CARD);
      tft.drawRect(0, y - 4, SCR_W, 34, COLOR_BORDER);
      tft.fillRect(0, y - 4, 3, 34, COLOR_GOLD);
      tft.setTextColor(COLOR_GOLD);
    } else {
      tft.setTextColor(COLOR_SILVER);
    }
    tft.setTextSize(2);
    tft.setCursor(20, y + 4);
    tft.print(setTimeItems[i]);
  }
}

void handleSetTime() {
  if (btnPressed(IDX_UP))   { setTimeSel = 0; showSetTime(); }
  if (btnPressed(IDX_DOWN)) { setTimeSel = 1; showSetTime(); }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_SETTINGS; }
  if (btnPressed(IDX_OK)) {
    if (setTimeSel == 0) { use24hr = true;  currentScreen = SCR_SET_TIME_24; }
    else                 { use24hr = false; currentScreen = SCR_SET_TIME_12; }
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── SET TIME 24h / 12h ──
// ═══════════════════════════════════════════════════════════════════════════
int stField = 0;
int stHour  = 0;
int stMin   = 0;
int stSec   = 0;
int stAmPm  = 0;

void drawSetTime24() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("SET TIME  24h");
  const int colX[3] = {36, 126, 216};
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  const char* labels[3] = {"HH", "MM", "SS"};
  for (int i = 0; i < 3; i++) {
    tft.setCursor(colX[i] + 4, 52);
    tft.print(labels[i]);
  }
  char buf[4];
  tft.setTextSize(4);
  for (int i = 0; i < 3; i++) {
    int val = (i == 0) ? stHour : (i == 1) ? stMin : stSec;
    sprintf(buf, "%02d", val);
    if (i == stField) {
      tft.fillRect(colX[i] - 2, 66, 52, 44, COLOR_NAVY_CARD);
      tft.drawRect(colX[i] - 2, 66, 52, 44, COLOR_GOLD);
      tft.setTextColor(COLOR_GOLD);
    } else {
      tft.fillRect(colX[i] - 2, 66, 52, 44, COLOR_NAVY);
      tft.drawRect(colX[i] - 2, 66, 52, 44, COLOR_BORDER);
      tft.setTextColor(COLOR_WHITE);
    }
    tft.setCursor(colX[i], 72);
    tft.print(buf);
    if (i < 2) {
      tft.setTextColor(COLOR_SILVER);
      tft.setCursor(colX[i] + 54, 76);
      tft.print(":");
    }
  }
  tft.setTextSize(1);
  tft.setTextColor(COLOR_GOLD);
  tft.setCursor(colX[stField] + 16, 60); tft.print("^");
  tft.setCursor(colX[stField] + 16, 114); tft.print("v");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("L/R=field  UP/DN=change  OK=save  BACK=cancel");
}

void drawSetTime12() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("SET TIME  12h");
  const int colX[3] = {36, 126, 216};
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  const char* labels[3] = {"HH", "MM", "SS"};
  for (int i = 0; i < 3; i++) {
    tft.setCursor(colX[i] + 4, 52);
    tft.print(labels[i]);
  }
  char buf[4];
  tft.setTextSize(4);
  for (int i = 0; i < 3; i++) {
    int val = (i == 0) ? stHour : (i == 1) ? stMin : stSec;
    sprintf(buf, "%02d", val);
    if (i == stField) {
      tft.fillRect(colX[i] - 2, 66, 52, 44, COLOR_NAVY_CARD);
      tft.drawRect(colX[i] - 2, 66, 52, 44, COLOR_GOLD);
      tft.setTextColor(COLOR_GOLD);
    } else {
      tft.fillRect(colX[i] - 2, 66, 52, 44, COLOR_NAVY);
      tft.drawRect(colX[i] - 2, 66, 52, 44, COLOR_BORDER);
      tft.setTextColor(COLOR_WHITE);
    }
    tft.setCursor(colX[i], 72);
    tft.print(buf);
    if (i < 2) {
      tft.setTextColor(COLOR_SILVER);
      tft.setCursor(colX[i] + 54, 76);
      tft.print(":");
    }
  }
  tft.setTextSize(2);
  if (stField == 3) {
    tft.fillRect(280, 66, 34, 44, COLOR_NAVY_CARD);
    tft.drawRect(280, 66, 34, 44, COLOR_GOLD);
    tft.setTextColor(COLOR_GOLD);
  } else {
    tft.fillRect(280, 66, 34, 44, COLOR_NAVY);
    tft.drawRect(280, 66, 34, 44, COLOR_BORDER);
    tft.setTextColor(COLOR_SILVER);
  }
  tft.setCursor(282, 80);
  tft.print(stAmPm == 0 ? "AM" : "PM");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_GOLD);
  tft.setCursor(colX[stField == 3 ? 2 : stField] + 16, 60); tft.print("^");
  tft.setCursor(colX[stField == 3 ? 2 : stField] + 16, 114); tft.print("v");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("L/R=field  UP/DN=change  OK=save  BACK=cancel");
}

void handleSetTime24() {
  if (btnPressed(IDX_LEFT))  { if (stField > 0) stField--; drawSetTime24(); }
  if (btnPressed(IDX_RIGHT)) { if (stField < 2) stField++; drawSetTime24(); }
  if (btnPressed(IDX_UP)) {
    if (stField == 0) stHour = (stHour + 1) % 24;
    if (stField == 1) stMin  = (stMin  + 1) % 60;
    if (stField == 2) stSec  = (stSec  + 1) % 60;
    drawSetTime24();
  }
  if (btnPressed(IDX_DOWN)) {
    if (stField == 0) stHour = (stHour - 1 + 24) % 24;
    if (stField == 1) stMin  = (stMin  - 1 + 60) % 60;
    if (stField == 2) stSec  = (stSec  - 1 + 60) % 60;
    drawSetTime24();
  }
  if (btnPressed(IDX_OK)) {
    rtc.hour = stHour; rtc.minute = stMin; rtc.second = stSec;
    syncToDS1307();
    currentScreen = SCR_HOME;
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_SET_TIME; }
}

void handleSetTime12() {
  if (btnPressed(IDX_LEFT))  { if (stField > 0) stField--; drawSetTime12(); }
  if (btnPressed(IDX_RIGHT)) { if (stField < 3) stField++; drawSetTime12(); }
  if (btnPressed(IDX_UP)) {
    if (stField == 0) stHour = (stHour % 12) + 1;
    if (stField == 1) stMin  = (stMin  + 1) % 60;
    if (stField == 2) stSec  = (stSec  + 1) % 60;
    if (stField == 3) stAmPm = 1 - stAmPm;
    drawSetTime12();
  }
  if (btnPressed(IDX_DOWN)) {
    if (stField == 0) { stHour--; if (stHour < 1) stHour = 12; }
    if (stField == 1) stMin  = (stMin  - 1 + 60) % 60;
    if (stField == 2) stSec  = (stSec  - 1 + 60) % 60;
    if (stField == 3) stAmPm = 1 - stAmPm;
    drawSetTime12();
  }
  if (btnPressed(IDX_OK)) {
    rtc.hour   = stHour % 12 + (stAmPm == 1 ? 12 : 0);
    rtc.minute = stMin;
    rtc.second = stSec;
    syncToDS1307();
    currentScreen = SCR_HOME;
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_SET_TIME; }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── SET DATE ──
// ═══════════════════════════════════════════════════════════════════════════
int sdField = 0;
int sdYear  = 2024;
int sdMonth = 1;
int sdDay   = 1;

int daysInMonth(int m, int y) {
  if (m == 2) return (y % 4 == 0) ? 29 : 28;
  if (m == 4 || m == 6 || m == 9 || m == 11) return 30;
  return 31;
}

void drawSetDate() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("SET DATE");
  char yearBuf[8];
  sprintf(yearBuf, "%d", sdYear);
  tft.setTextSize(2);
  if (sdField == 0) {
    tft.fillRect(8, 46, 70, 22, COLOR_NAVY_CARD);
    tft.drawRect(8, 46, 70, 22, COLOR_GOLD);
    tft.setTextColor(COLOR_GOLD);
  } else {
    tft.fillRect(8, 46, 70, 22, COLOR_NAVY);
    tft.drawRect(8, 46, 70, 22, COLOR_BORDER);
    tft.setTextColor(COLOR_SILVER);
  }
  tft.setCursor(12, 50);
  tft.print(yearBuf);
  tft.setTextSize(2);
  if (sdField == 1) {
    tft.fillRect(85, 46, 90, 22, COLOR_NAVY_CARD);
    tft.drawRect(85, 46, 90, 22, COLOR_GOLD);
    tft.setTextColor(COLOR_GOLD);
  } else {
    tft.fillRect(85, 46, 90, 22, COLOR_NAVY);
    tft.drawRect(85, 46, 90, 22, COLOR_BORDER);
    tft.setTextColor(COLOR_SILVER);
  }
  tft.setCursor(90, 50);
  tft.print(monthFull[sdMonth]);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, 72);
  if (sdField == 0)      tft.print("^ L/R to switch fields");
  else if (sdField == 1) tft.print("Month selected — UP/DN to change");
  else                   tft.print("Day selected — UP/DN to change");
  const char* dh[] = {"M","T","W","T","F","S","S"};
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  for (int i = 0; i < 7; i++) {
    tft.setCursor(10 + i * 43, 82);
    tft.print(dh[i]);
  }
  tft.drawLine(0, 92, SCR_W, 92, COLOR_BORDER);
  int dim = daysInMonth(sdMonth, sdYear);
  tft.setTextSize(1);
  for (int d = 1; d <= dim; d++) {
    int row = (d - 1) / 7;
    int col = (d - 1) % 7;
    int x   = 8 + col * 43;
    int y   = 96 + row * 22;
    if (d == sdDay && sdField == 2) {
      tft.fillRoundRect(x - 1, y - 1, 20, 14, 3, COLOR_GOLD);
      tft.setTextColor(COLOR_NAVY_DEEP);
    } else if (col == 5 || col == 6) {
      tft.setTextColor(COLOR_RUBY);
    } else {
      tft.setTextColor(COLOR_SILVER);
    }
    char db[4];
    sprintf(db, "%2d", d);
    tft.setCursor(x, y);
    tft.print(db);
  }
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("L/R=field  UP/DN=change  OK=save");
}

void handleSetDate() {
  if (btnPressed(IDX_LEFT))  { if (sdField > 0) sdField--; drawSetDate(); }
  if (btnPressed(IDX_RIGHT)) { if (sdField < 2) sdField++; drawSetDate(); }
  if (btnPressed(IDX_UP)) {
    if (sdField == 0) sdYear++;
    if (sdField == 1) { sdMonth = sdMonth % 12 + 1; }
    if (sdField == 2) { sdDay++; if (sdDay > daysInMonth(sdMonth, sdYear)) sdDay = 1; }
    drawSetDate();
  }
  if (btnPressed(IDX_DOWN)) {
    if (sdField == 0) sdYear--;
    if (sdField == 1) { sdMonth--; if (sdMonth < 1) sdMonth = 12; }
    if (sdField == 2) { sdDay--; if (sdDay < 1) sdDay = daysInMonth(sdMonth, sdYear); }
    drawSetDate();
  }
  if (btnPressed(IDX_OK)) {
    rtc.year = sdYear; rtc.month = sdMonth; rtc.day = sdDay;
    syncToDS1307();
    currentScreen = SCR_HOME;
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_SETTINGS; }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── STOPWATCH ──
// ═══════════════════════════════════════════════════════════════════════════
bool     swRunning  = false;
bool     swStarted  = false;
unsigned long swStart   = 0;
unsigned long swElapsed = 0;

static unsigned long swPrevH  = 99, swPrevM  = 99, swPrevS  = 99;
static unsigned long swPrevCs = 99;
static bool          swPrevRunning = false;
static unsigned long swLastPatch   = 0;

void _swDrawChrome() {
  drawPageHeader("STOPWATCH");
  tft.fillRect(0, SCR_H - 22, SCR_W, 22, COLOR_NAVY);
  tft.drawLine(0, SCR_H - 22, SCR_W, SCR_H - 22, COLOR_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  tft.setCursor(4, SCR_H - 14);
  tft.print("OK=Start/Pause   LEFT=Reset   BACK=menu");
}

void _swPatchNumbers(unsigned long hr, unsigned long mn, unsigned long sec,
                     unsigned long cs, bool running) {
  char buf[20];
  sprintf(buf, "%02lu:%02lu:%02lu", hr, mn, sec);
  tft.fillRect(0, 58, SCR_W, 80, COLOR_NAVY_DEEP);
  tft.setTextSize(4);
  tft.setTextColor(running ? COLOR_EMERALD : COLOR_WHITE);
  int16_t x1, y1; uint16_t w, h;
  tft.getTextBounds(buf, 0, 70, &x1, &y1, &w, &h);
  tft.setCursor((SCR_W - w) / 2, 72);
  tft.print(buf);
  char cs_buf[8];
  sprintf(cs_buf, ".%02lu", cs);
  tft.setTextSize(2);
  tft.setTextColor(COLOR_GOLD);
  tft.setCursor((SCR_W + w) / 2 + 4, 88);
  tft.print(cs_buf);
  tft.fillCircle(SCR_W/2, 148, 7, COLOR_NAVY_DEEP);
  tft.fillCircle(SCR_W/2, 148, 5, running ? COLOR_EMERALD : COLOR_MUTED);
}

void showStopwatch() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  swPrevH = swPrevM = swPrevS = swPrevCs = 99;
  swPrevRunning = !swRunning;
  swLastPatch   = 0;
  _swDrawChrome();
}

void updateStopwatch() {
  unsigned long now     = millis();
  unsigned long elapsed = swElapsed + (swRunning ? (now - swStart) : 0);
  unsigned long cs  = (elapsed % 1000) / 10;
  unsigned long sec = (elapsed / 1000) % 60;
  unsigned long mn  = (elapsed / 60000) % 60;
  unsigned long hr  = elapsed / 3600000;
  bool changed = (hr != swPrevH || mn != swPrevM || sec != swPrevS ||
                  cs != swPrevCs || swRunning != swPrevRunning);
  if (!changed)                        return;
  if (now - swLastPatch < 100)         return;
  swLastPatch = now;
  swPrevH = hr; swPrevM = mn; swPrevS = sec;
  swPrevCs = cs; swPrevRunning = swRunning;
  _swPatchNumbers(hr, mn, sec, cs, swRunning);
}

void handleStopwatch() {
  updateStopwatch();
  if (btnPressed(IDX_OK)) {
    if (!swRunning) {
      swStart   = millis();
      swRunning = true;
      swStarted = true;
    } else {
      swElapsed += millis() - swStart;
      swRunning  = false;
    }
    swPrevRunning = !swRunning;
  }
  if (btnPressed(IDX_LEFT) && !swRunning) {
    swElapsed = 0; swRunning = false; swStarted = false;
    swPrevH = swPrevM = swPrevS = swPrevCs = 99;
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_MENU; }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── TIMER ──
// ═══════════════════════════════════════════════════════════════════════════
int  tmField   = 2;
int  tmHours   = 0;
int  tmMins    = 0;
int  tmSecs    = 0;
bool tmRunning = false;
bool tmDone    = false;
unsigned long tmEnd = 0;

static int  tmPrevH = -1, tmPrevM = -1, tmPrevS = -1;
static bool tmPrevDone    = false;
static bool tmPrevRunning = false;
static int  tmPrevField   = -1;
static unsigned long tmLastPatch = 0;

void _tmDrawChrome() {
  drawPageHeader("TIMER");
  const int colX[3] = {36, 126, 216};
  tft.setTextColor(COLOR_BORDER);
  tft.setTextSize(3);
  tft.setCursor(colX[0] + 54, 72); tft.print(":");
  tft.setCursor(colX[1] + 54, 72); tft.print(":");
  const char* fieldLabels[3] = {"HH", "MM", "SS"};
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  for (int i = 0; i < 3; i++) {
    tft.setCursor(colX[i] + 14, 128);
    tft.print(fieldLabels[i]);
  }
  tft.fillRect(0, SCR_H - 22, SCR_W, 22, COLOR_NAVY);
  tft.drawLine(0, SCR_H - 22, SCR_W, SCR_H - 22, COLOR_BORDER);
}

void _tmPatchDigits(bool forceFull) {
  const int colX[3] = {36, 126, 216};
  char buf[4];
  int vals[3] = {tmHours, tmMins, tmSecs};
  for (int i = 0; i < 3; i++) {
    bool fieldChanged = (vals[i] != (i==0?tmPrevH:i==1?tmPrevM:tmPrevS));
    bool selChanged   = (i == tmField || i == tmPrevField);
    if (!forceFull && !fieldChanged && !selChanged) continue;
    bool sel = (i == tmField);
    uint16_t boxColor = tmDone ? COLOR_RUBY    : (sel ? COLOR_NAVY_CARD : COLOR_NAVY);
    uint16_t borderC  = tmDone ? COLOR_RUBY    : (sel ? COLOR_GOLD      : COLOR_BORDER);
    uint16_t textC    = tmDone ? COLOR_RUBY    : (sel ? COLOR_GOLD      : COLOR_WHITE);
    tft.fillRect(colX[i] - 2, 54, 52, 80, COLOR_NAVY_DEEP);
    tft.fillRect(colX[i] - 2, 62, 52, 52, boxColor);
    tft.drawRect(colX[i] - 2, 62, 52, 52, borderC);
    if (sel && !tmRunning) {
      tft.setTextColor(COLOR_GOLD);
      tft.setTextSize(1);
      tft.setCursor(colX[i] + 18, 54); tft.print("^");
      tft.setCursor(colX[i] + 18, 118); tft.print("v");
    }
    sprintf(buf, "%02d", vals[i]);
    tft.setTextSize(3);
    tft.setTextColor(textC);
    tft.setCursor(colX[i], 72);
    tft.print(buf);
  }
  tmPrevH = tmHours; tmPrevM = tmMins; tmPrevS = tmSecs;
  tmPrevField   = tmField;
  tmPrevDone    = tmDone;
  tmPrevRunning = tmRunning;
  tft.fillRect(0, SCR_H - 22, SCR_W, 22, COLOR_NAVY);
  tft.drawLine(0, SCR_H - 22, SCR_W, SCR_H - 22, COLOR_BORDER);
  tft.setTextSize(1);
  if (tmDone) {
    tft.setTextColor(COLOR_RUBY);
    tft.setCursor(8, SCR_H - 14);
    tft.print("DONE!  Press OK to reset.");
  } else {
    tft.setTextColor(COLOR_SILVER);
    tft.setCursor(4, SCR_H - 14);
    tft.print("L/R=field  UP/DN=set  OK=start/pause  BACK=menu");
  }
}

void showTimer() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  tmPrevH = tmPrevM = tmPrevS = -1;
  tmPrevField   = -1;
  tmPrevDone    = !tmDone;
  tmPrevRunning = !tmRunning;
  tmLastPatch   = 0;
  _tmDrawChrome();
  _tmPatchDigits(true);
}

void updateTimer() {
  if (tmRunning) {
    long remaining = (long)(tmEnd - millis());
    if (remaining <= 0) {
      remaining  = 0;
      tmRunning  = false;
      if (!tmDone) {
        tmDone = true;
        triggerAlert("TIMER DONE!");
      }
    }
    int newH = remaining / 3600000;
    int newM = (remaining % 3600000) / 60000;
    int newS = (remaining % 60000) / 1000;
    bool changed = (newH != tmPrevH || newM != tmPrevM || newS != tmPrevS ||
                    tmDone != tmPrevDone);
    if (!changed) return;
    if (millis() - tmLastPatch < 200) return;
    tmLastPatch = millis();
    tmHours = newH; tmMins = newM; tmSecs = newS;
    _tmPatchDigits(false);
  }
}

void handleTimer() {
  updateTimer();
  bool redraw = false;
  if (btnPressed(IDX_LEFT))  { if (tmField > 0) { tmField--; redraw = true; } }
  if (btnPressed(IDX_RIGHT)) { if (tmField < 2) { tmField++; redraw = true; } }
  if (btnPressed(IDX_UP) && !tmRunning) {
    if (tmField == 0) tmHours = (tmHours + 1) % 24;
    if (tmField == 1) tmMins  = (tmMins  + 1) % 60;
    if (tmField == 2) tmSecs  = (tmSecs  + 1) % 60;
    redraw = true;
  }
  if (btnPressed(IDX_DOWN) && !tmRunning) {
    if (tmField == 0) tmHours = (tmHours - 1 + 24) % 24;
    if (tmField == 1) tmMins  = (tmMins  - 1 + 60) % 60;
    if (tmField == 2) tmSecs  = (tmSecs  - 1 + 60) % 60;
    redraw = true;
  }
  if (redraw) _tmPatchDigits(true);
  if (btnPressed(IDX_OK)) {
    if (tmDone) {
      tmDone = false; tmHours = 0; tmMins = 0; tmSecs = 0;
      tmPrevH = tmPrevM = tmPrevS = -1;
      _tmDrawChrome();
      _tmPatchDigits(true);
      return;
    }
    if (!tmRunning) {
      unsigned long total = ((unsigned long)tmHours * 3600
                            + (unsigned long)tmMins  * 60
                            + (unsigned long)tmSecs) * 1000UL;
      if (total > 0) { tmEnd = millis() + total; tmRunning = true; }
    } else {
      long rem = (long)(tmEnd - millis());
      if (rem < 0) rem = 0;
      tmRunning = false;
      tmHours   = rem / 3600000;
      tmMins    = (rem % 3600000) / 60000;
      tmSecs    = (rem % 60000) / 1000;
    }
    tmPrevRunning = !tmRunning;
    _tmPatchDigits(true);
  }
  if (btnPressed(IDX_BACK)) {
    tmRunning = false; tmDone = false;
    tmHours = 0; tmMins = 0; tmSecs = 0;
    currentScreen = SCR_MENU;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── ALARM ──
// ═══════════════════════════════════════════════════════════════════════════
#define MAX_ALARMS 3
struct Alarm {
  int  hour    = 5;
  int  minute  = 0;
  bool ampm    = false;
  bool enabled = false;
};
Alarm alarms[MAX_ALARMS];
int alarmSel = 0;

void showAlarm() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("ALARMS");
  for (int i = 0; i < MAX_ALARMS; i++) {
    int y = 46 + i * 58;
    if (i == alarmSel) {
      tft.fillRect(0, y - 2, SCR_W - 60, 52, COLOR_NAVY_CARD);
      tft.drawRect(0, y - 2, SCR_W - 60, 52, COLOR_BORDER);
      tft.fillRect(0, y - 2, 3, 52, COLOR_GOLD);
    }
    tft.setTextColor(i == alarmSel ? COLOR_GOLD : COLOR_SILVER);
    tft.setTextSize(3);
    char buf[12];
    sprintf(buf, "%02d:%02d", alarms[i].hour, alarms[i].minute);
    tft.setCursor(10, y + 10);
    tft.print(buf);
    tft.setTextSize(1);
    tft.setTextColor(COLOR_MUTED);
    tft.setCursor(10, y + 36);
    tft.print(alarms[i].ampm ? "PM" : "AM");
    uint16_t pillColor  = alarms[i].enabled ? COLOR_EMERALD : COLOR_NAVY;
    uint16_t pillBorder = alarms[i].enabled ? COLOR_EMERALD : COLOR_BORDER;
    tft.fillRoundRect(SCR_W - 52, y + 12, 44, 22, 8, pillColor);
    tft.drawRoundRect(SCR_W - 52, y + 12, 44, 22, 8, pillBorder);
    tft.setTextColor(COLOR_WHITE);
    tft.setTextSize(1);
    tft.setCursor(SCR_W - 44, y + 19);
    tft.print(alarms[i].enabled ? " ON " : " OFF");
  }
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("UP/DN=select  OK=edit  RIGHT=toggle  BACK=menu");
}

int alarmEditField = 0;

void showAlarmSet() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  char title[20];
  sprintf(title, "ALARM %d", alarmSel + 1);
  drawPageHeader(title);
  const int colX[3] = {36, 126, 216};
  const char* labels[3] = {"HH", "MM", "AM/PM"};
  for (int i = 0; i < 3; i++) {
    tft.setTextSize(1);
    tft.setTextColor(COLOR_SILVER);
    tft.setCursor(colX[i] + 4, 50);
    tft.print(labels[i]);
    bool sel = (i == alarmEditField);
    tft.fillRect(colX[i] - 2, 62, 52, 44, sel ? COLOR_NAVY_CARD : COLOR_NAVY);
    tft.drawRect(colX[i] - 2, 62, 52, 44, sel ? COLOR_GOLD : COLOR_BORDER);
    tft.setTextSize(i < 2 ? 3 : 2);
    tft.setTextColor(sel ? COLOR_GOLD : COLOR_WHITE);
    if (i == 0) {
      char buf[4]; sprintf(buf, "%02d", alarms[alarmSel].hour);
      tft.setCursor(colX[i], 72); tft.print(buf);
    } else if (i == 1) {
      char buf[4]; sprintf(buf, "%02d", alarms[alarmSel].minute);
      tft.setCursor(colX[i], 72); tft.print(buf);
      tft.setTextColor(COLOR_BORDER);
      tft.setTextSize(3);
      tft.setCursor(colX[0] + 54, 72); tft.print(":");
    } else {
      tft.setCursor(colX[i], 76);
      tft.print(alarms[alarmSel].ampm ? "PM" : "AM");
    }
    if (sel) {
      tft.setTextColor(COLOR_GOLD);
      tft.setTextSize(1);
      tft.setCursor(colX[i] + 18, 56); tft.print("^");
      tft.setCursor(colX[i] + 18, 110); tft.print("v");
    }
  }
  tft.fillRoundRect(SCR_W/2 - 40, 140, 80, 28, 6, COLOR_GOLD);
  tft.setTextColor(COLOR_NAVY_DEEP);
  tft.setTextSize(2);
  tft.setCursor(SCR_W/2 - 20, 147);
  tft.print("SAVE");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("L/R=field  UP/DN=change  OK=save  BACK=cancel");
}

void handleAlarm() {
  if (btnPressed(IDX_UP))    { if (alarmSel > 0) alarmSel--; showAlarm(); }
  if (btnPressed(IDX_DOWN))  { if (alarmSel < MAX_ALARMS - 1) alarmSel++; showAlarm(); }
  if (btnPressed(IDX_RIGHT)) { alarms[alarmSel].enabled = !alarms[alarmSel].enabled; showAlarm(); }
  if (btnPressed(IDX_OK))    { alarmEditField = 0; currentScreen = SCR_ALARM_SET; }
  if (btnPressed(IDX_BACK))  { currentScreen = SCR_MENU; }
}

void handleAlarmSet() {
  if (btnPressed(IDX_LEFT))  { if (alarmEditField > 0) alarmEditField--; showAlarmSet(); }
  if (btnPressed(IDX_RIGHT)) { if (alarmEditField < 2) alarmEditField++; showAlarmSet(); }
  if (btnPressed(IDX_UP)) {
    if (alarmEditField == 0) { alarms[alarmSel].hour++; if (alarms[alarmSel].hour > 12) alarms[alarmSel].hour = 1; }
    if (alarmEditField == 1) alarms[alarmSel].minute = (alarms[alarmSel].minute + 1) % 60;
    if (alarmEditField == 2) alarms[alarmSel].ampm   = !alarms[alarmSel].ampm;
    showAlarmSet();
  }
  if (btnPressed(IDX_DOWN)) {
    if (alarmEditField == 0) { alarms[alarmSel].hour--; if (alarms[alarmSel].hour < 1) alarms[alarmSel].hour = 12; }
    if (alarmEditField == 1) alarms[alarmSel].minute = (alarms[alarmSel].minute - 1 + 60) % 60;
    if (alarmEditField == 2) alarms[alarmSel].ampm   = !alarms[alarmSel].ampm;
    showAlarmSet();
  }
  if (btnPressed(IDX_OK)) {
    alarms[alarmSel].enabled = true;
    currentScreen = SCR_ALARM;
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_ALARM; }
}

void checkAlarms() {
  static int lastAlarmSec = -1;
  if (rtc.second == lastAlarmSec) return;
  lastAlarmSec = rtc.second;
  for (int i = 0; i < MAX_ALARMS; i++) {
    if (!alarms[i].enabled) continue;
    int alarmH = alarms[i].hour % 12 + (alarms[i].ampm ? 12 : 0);
    if (rtc.hour == alarmH && rtc.minute == alarms[i].minute && rtc.second == 0) {
      alarms[i].enabled = false;
      triggerAlert("ALARM!");
    }
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── POMODORO ──
// ═══════════════════════════════════════════════════════════════════════════
const char* pomItems[] = {"Continue", "New"};
int pomMenuSel = 0;

bool pomRunning      = false;
bool pomOnBreak      = false;
bool pomPaused       = false;
long pomPausedRemain = 0;
unsigned long pomEnd = 0;
int pomWorkMins  = 25;
int pomBreakMins = 5;

void showPomodoro() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("POMODORO");
  drawList(pomItems, 2, pomMenuSel, 10, 60, 40, 2);
}

void handlePomodoro() {
  if (btnPressed(IDX_UP))   { if (pomMenuSel > 0) pomMenuSel--; showPomodoro(); }
  if (btnPressed(IDX_DOWN)) { if (pomMenuSel < 1) pomMenuSel++; showPomodoro(); }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_MENU; }
  if (btnPressed(IDX_OK)) {
    if (pomMenuSel == 0) {
      currentScreen = SCR_POMODORO_CONTINUE;
    } else {
      pomRunning = false; pomOnBreak = false; pomPaused = false;
      pomEnd = 0; pomPausedRemain = 0;
      currentScreen = SCR_POMODORO_NEW;
    }
  }
}

void showPomodoroNew() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("NEW POMODORO");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  tft.setCursor(SCR_W/2 - 16, 52);
  tft.print("FOCUS  MINS");
  tft.setTextSize(5);
  tft.setTextColor(COLOR_WHITE);
  char buf[8];
  sprintf(buf, "%02d:00", pomWorkMins);
  int16_t x1, y1; uint16_t w, h;
  tft.getTextBounds(buf, 0, 80, &x1, &y1, &w, &h);
  tft.setCursor((SCR_W - w) / 2, 78);
  tft.print(buf);
  printCentered("^", 62, COLOR_GOLD, 2);
  printCentered("v", 152, COLOR_GOLD, 2);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(8, 172);
  tft.print("Break will be ");
  tft.setTextColor(COLOR_TEAL);
  tft.print(pomBreakMins);
  tft.setTextColor(COLOR_MUTED);
  tft.print(" min");
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("UP/DN=change  OK=start  BACK=cancel");
}

void handlePomodoroNew() {
  if (btnPressed(IDX_UP))   { pomWorkMins++; if (pomWorkMins > 60) pomWorkMins = 1; showPomodoroNew(); }
  if (btnPressed(IDX_DOWN)) { pomWorkMins--; if (pomWorkMins < 1)  pomWorkMins = 60; showPomodoroNew(); }
  if (btnPressed(IDX_OK)) {
    pomEnd = millis() + (unsigned long)pomWorkMins * 60000UL;
    pomRunning = true; pomOnBreak = false; pomPaused = false; pomPausedRemain = 0;
    currentScreen = SCR_POMODORO_CONTINUE;
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_POMODORO; }
}

static int  pomPrevMn = -1, pomPrevSc = -1;
static bool pomPrevOnBreak = false, pomPrevPaused = false;
static unsigned long pomLastPatch = 0;

void _pomDrawChrome() {
  drawPageHeader("POMODORO");
  tft.fillRect(0, SCR_H - 22, SCR_W, 22, COLOR_NAVY);
  tft.drawLine(0, SCR_H - 22, SCR_W, SCR_H - 22, COLOR_BORDER);
}

void _pomPatch(int mn, int sc, long remaining, bool onBreak, bool paused, bool running) {
  uint16_t badgeColor = onBreak ? COLOR_TEAL : COLOR_EMERALD;
  tft.fillRoundRect(SCR_W/2 - 40, 44, 80, 18, 6, COLOR_NAVY_DEEP);
  tft.fillRoundRect(SCR_W/2 - 40, 44, 80, 18, 6, badgeColor);
  tft.setTextColor(COLOR_NAVY_DEEP);
  tft.setTextSize(1);
  tft.setCursor(SCR_W/2 - 36, 49);
  tft.print(onBreak ? "  BREAK TIME  " : " FOCUS TIME  ");
  tft.fillRect(0, 64, SCR_W, 12, COLOR_NAVY_DEEP);
  if (paused) {
    printCentered("PAUSED", 66, COLOR_GOLD, 1);
  }
  tft.fillRect(0, 74, SCR_W, 78, COLOR_NAVY_DEEP);
  char buf[8];
  sprintf(buf, "%02d:%02d", mn, sc);
  tft.setTextSize(5);
  tft.setTextColor(paused ? COLOR_GOLD : COLOR_WHITE);
  int16_t x1, y1; uint16_t w, h;
  tft.getTextBounds(buf, 0, 76, &x1, &y1, &w, &h);
  tft.setCursor((SCR_W - w) / 2, 78);
  tft.print(buf);
  long totalMs = (long)(onBreak ? pomBreakMins : pomWorkMins) * 60000L;
  int  progW   = totalMs > 0 ? (int)((float)(totalMs - remaining) / totalMs * (SCR_W - 20)) : 0;
  tft.fillRect(10, 160, SCR_W - 20, 6, COLOR_NAVY);
  tft.fillRect(10, 160, progW, 6, onBreak ? COLOR_TEAL : COLOR_EMERALD);
  tft.drawRect(10, 160, SCR_W - 20, 6, COLOR_BORDER);
  tft.fillRect(0, SCR_H - 22, SCR_W, 22, COLOR_NAVY);
  tft.drawLine(0, SCR_H - 22, SCR_W, SCR_H - 22, COLOR_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_SILVER);
  tft.setCursor(4, SCR_H - 14);
  if (!running && !paused) {
    tft.setTextColor(COLOR_RUBY);
    tft.print("Session done!  OK=new  BACK=menu");
  } else {
    tft.print("OK=pause/resume   BACK=stop+menu");
  }
}

void showPomodoroContinue() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  pomPrevMn = pomPrevSc = -1;
  pomPrevOnBreak = !pomOnBreak;
  pomPrevPaused  = !pomPaused;
  pomLastPatch   = 0;
  _pomDrawChrome();
}

void updatePomodoroContinue() {
  long remaining = 0;
  if (pomPaused) {
    remaining = pomPausedRemain;
  } else if (pomRunning) {
    remaining = (long)(pomEnd - millis());
    if (remaining < 0) remaining = 0;
  }
  if (pomRunning && !pomPaused && remaining == 0) {
    pomRunning = false;
    if (!pomOnBreak) {
      triggerAlert("FOCUS DONE!");
      pomOnBreak = true;
      pomEnd = millis() + (unsigned long)pomBreakMins * 60000UL;
      pomRunning = true;
      remaining  = (long)(pomBreakMins * 60000L);
    } else {
      triggerAlert("BREAK DONE!");
    }
  }
  int mn = (int)(remaining / 60000);
  int sc = (int)((remaining % 60000) / 1000);
  bool changed = (mn != pomPrevMn || sc != pomPrevSc ||
                  pomOnBreak != pomPrevOnBreak ||
                  pomPaused  != pomPrevPaused);
  if (!changed) return;
  if (millis() - pomLastPatch < 500) return;
  pomLastPatch   = millis();
  pomPrevMn      = mn;
  pomPrevSc      = sc;
  pomPrevOnBreak = pomOnBreak;
  pomPrevPaused  = pomPaused;
  _pomPatch(mn, sc, remaining, pomOnBreak, pomPaused, pomRunning || pomPaused);
}

void handlePomodoroContinue() {
  updatePomodoroContinue();
  if (btnPressed(IDX_OK)) {
    if (!pomRunning && !pomPaused) {
      pomOnBreak = false; pomPaused = false; pomPausedRemain = 0;
      pomEnd = millis() + (unsigned long)pomWorkMins * 60000UL;
      pomRunning = true;
    } else if (pomRunning && !pomPaused) {
      pomPausedRemain = (long)(pomEnd - millis());
      if (pomPausedRemain < 0) pomPausedRemain = 0;
      pomPaused  = true;
      pomRunning = false;
    } else if (pomPaused) {
      pomEnd    = millis() + pomPausedRemain;
      pomPaused = false;
      pomRunning = true;
      pomPausedRemain = 0;
    }
    pomPrevPaused = !pomPaused;
  }
  if (btnPressed(IDX_BACK)) {
    pomRunning = false; pomPaused = false;
    currentScreen = SCR_MENU;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── CALENDAR ──
// ═══════════════════════════════════════════════════════════════════════════
int calMonth = 1;
int calYear  = 2024;

void showCalendar() {
  tft.fillScreen(COLOR_NAVY_DEEP);
  drawPageHeader("CALENDAR");
  char header[24];
  sprintf(header, "< %s %d >", monthFull[calMonth], calYear);
  tft.setTextSize(1);
  tft.setTextColor(COLOR_IVORY);
  int16_t hx, hy; uint16_t hw, hh;
  tft.getTextBounds(header, 0, 44, &hx, &hy, &hw, &hh);
  tft.setCursor((SCR_W - hw) / 2, 44);
  tft.print(header);
  const char* dh[] = {"Mo","Tu","We","Th","Fr","Sa","Su"};
  tft.setTextSize(1);
  for (int i = 0; i < 7; i++) {
    uint16_t col = (i >= 5) ? COLOR_RUBY : COLOR_SILVER;
    tft.setTextColor(col);
    tft.setCursor(6 + i * 44, 58);
    tft.print(dh[i]);
  }
  tft.drawLine(0, 68, SCR_W, 68, COLOR_BORDER);
  int m = calMonth, y = calYear;
  if (m < 3) { m += 12; y--; }
  int h = (1 + (13*(m+1))/5 + y + y/4 - y/100 + y/400) % 7;
  int startCol = (h + 5) % 7;
  int dim = daysInMonth(calMonth, calYear);
  tft.setTextSize(1);
  for (int d = 1; d <= dim; d++) {
    int pos  = startCol + d - 1;
    int row  = pos / 7;
    int col  = pos % 7;
    int x    = 6 + col * 44;
    int y2   = 74 + row * 22;
    bool isToday = (d == rtc.day && calMonth == rtc.month && calYear == rtc.year);
    if (isToday) {
      tft.fillRoundRect(x - 1, y2 - 2, 20, 16, 3, COLOR_GOLD);
      tft.setTextColor(COLOR_NAVY_DEEP);
    } else if (col >= 5) {
      tft.setTextColor(COLOR_RUBY);
    } else {
      tft.setTextColor(COLOR_WHITE);
    }
    char db[4];
    sprintf(db, "%2d", d);
    tft.setCursor(x, y2);
    tft.print(db);
  }
  tft.setTextSize(1);
  tft.setTextColor(COLOR_MUTED);
  tft.setCursor(4, SCR_H - 12);
  tft.print("LEFT/RIGHT=prev/next month   BACK=menu");
}

void handleCalendar() {
  if (btnPressed(IDX_LEFT)) {
    calMonth--;
    if (calMonth < 1) { calMonth = 12; calYear--; }
    showCalendar();
  }
  if (btnPressed(IDX_RIGHT)) {
    calMonth++;
    if (calMonth > 12) { calMonth = 1; calYear++; }
    showCalendar();
  }
  if (btnPressed(IDX_BACK)) { currentScreen = SCR_MENU; }
}

// ═══════════════════════════════════════════════════════════════════════════
//  ── ALERT ──
// ═══════════════════════════════════════════════════════════════════════════
Screen lastScreen = (Screen)-1;

void triggerAlert(const char* label) {
  for (int i = 0; i < 6; i++) {
    digitalWrite(PIN_LED, HIGH);
    tft.invertDisplay(true);
    if (buzzerEnabled) { digitalWrite(PIN_BUZZER, HIGH); }
    delay(150);
    digitalWrite(PIN_LED, LOW);
    tft.invertDisplay(false);
    if (buzzerEnabled) { digitalWrite(PIN_BUZZER, LOW); }
    delay(150);
  }
  tft.fillScreen(COLOR_NAVY_DEEP);
  tft.drawRect(4, 4, SCR_W-8, SCR_H-8, COLOR_GOLD);
  tft.drawRect(6, 6, SCR_W-12, SCR_H-12, COLOR_GOLD_LIGHT);
  printCentered("! ALERT !", 60, COLOR_GOLD, 1);
  tft.setTextSize(3);
  int16_t x1, y1; uint16_t w, h;
  tft.getTextBounds(label, 0, 100, &x1, &y1, &w, &h);
  tft.setTextColor(COLOR_WHITE);
  tft.setCursor((SCR_W - w) / 2, 100);
  tft.print(label);
  delay(2000);
  tft.fillScreen(COLOR_NAVY_DEEP);
  lastScreen = (Screen)-1;  // force full redraw on return
}

// ═══════════════════════════════════════════════════════════════════════════
//  SCREEN TRANSITION HANDLER
// ═══════════════════════════════════════════════════════════════════════════
void onScreenChange() {
  if (currentScreen == lastScreen) return;
  lastScreen = currentScreen;

  switch (currentScreen) {
    case SCR_HOME:               showHomePage();         break;
    case SCR_MENU:               showMenu();             break;
    case SCR_TASKS:              /* fall through */
    case SCR_TASKS_VIEW:         showTasksView();        break;
    case SCR_POMODORO:           showPomodoro();         break;
    case SCR_POMODORO_NEW:       showPomodoroNew();      break;
    case SCR_POMODORO_CONTINUE:  showPomodoroContinue(); break;
    case SCR_STOPWATCH:          showStopwatch();        break;
    case SCR_TIMER:              showTimer();            break;
    case SCR_ALARM:              showAlarm();            break;
    case SCR_ALARM_SET:          showAlarmSet();         break;
    case SCR_CALENDAR:           showCalendar();         break;
    case SCR_SETTINGS:           showSettings();         break;
    case SCR_SET_TIME:
      setTimeSel = 0;
      showSetTime();
      break;
    case SCR_SET_TIME_24:
      stHour = rtc.hour; stMin = rtc.minute; stSec = rtc.second; stField = 0;
      drawSetTime24();
      break;
    case SCR_SET_TIME_12: {
      int h12 = rtc.hour % 12;
      if (h12 == 0) h12 = 12;
      stHour = h12; stMin = rtc.minute; stSec = rtc.second;
      stAmPm = (rtc.hour >= 12) ? 1 : 0;
      stField = 0;
      drawSetTime12();
      break;
    }
    case SCR_SET_DATE:
      sdYear = rtc.year; sdMonth = rtc.month; sdDay = rtc.day; sdField = 0;
      drawSetDate();
      break;
  }
}

// ═══════════════════════════════════════════════════════════════════════════
//  SETUP
// ═══════════════════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);

  Wire.begin(21, 22);
  if (!ds1307.begin()) {
    Serial.println("DS1307 not found!");
    while (true) { delay(1000); }
  }
  if (!ds1307.isrunning()) {
    Serial.println("DS1307 not running — setting to compile time.");
    ds1307.adjust(DateTime(F(__DATE__), F(__TIME__)));
  }
  syncFromDS1307();

  pinMode(BTN_HOME,  INPUT_PULLUP);
  pinMode(BTN_BACK,  INPUT_PULLUP);
  pinMode(BTN_UP,    INPUT_PULLUP);
  pinMode(BTN_DOWN,  INPUT_PULLUP);
  pinMode(BTN_LEFT,  INPUT_PULLUP);
  pinMode(BTN_RIGHT, INPUT_PULLUP);
  pinMode(BTN_OK,    INPUT_PULLUP);

  pinMode(PIN_BUZZER, OUTPUT); digitalWrite(PIN_BUZZER, LOW);
  pinMode(PIN_LED,    OUTPUT); digitalWrite(PIN_LED,    LOW);

  tft.begin();
  tft.setRotation(1);

  calMonth = rtc.month;
  calYear  = rtc.year;

  // Start WiFi soft-AP and web server
  setupWiFi();
  Serial.println("AP started: " WIFI_SSID);
  Serial.print("IP: ");
  Serial.println(WiFi.softAPIP());

  currentScreen = SCR_HOME;
  lastRTCUpdate = millis();
  onScreenChange();
}

// ═══════════════════════════════════════════════════════════════════════════
//  LOOP
// ═══════════════════════════════════════════════════════════════════════════
void loop() {
  // Service the web server on every iteration — keeps HTTP responsive
  webServer.handleClient();

  tickRTC();
  readButtons();

  // ── Global HOME button: always returns to the home screen ─────────────
  handleGlobalHome();

  onScreenChange();

  switch (currentScreen) {
    case SCR_HOME:               handleHomePage();         break;
    case SCR_MENU:               handleMenu();             break;
    case SCR_TASKS:              /* fall-through */
    case SCR_TASKS_VIEW:         handleTasks();            break;
    case SCR_POMODORO:           handlePomodoro();         break;
    case SCR_POMODORO_NEW:       handlePomodoroNew();      break;
    case SCR_POMODORO_CONTINUE:  handlePomodoroContinue(); break;
    case SCR_STOPWATCH:          handleStopwatch();        break;
    case SCR_TIMER:              handleTimer();            break;
    case SCR_ALARM:              handleAlarm();            break;
    case SCR_ALARM_SET:          handleAlarmSet();         break;
    case SCR_CALENDAR:           handleCalendar();         break;
    case SCR_SETTINGS:           handleSettings();         break;
    case SCR_SET_TIME:           handleSetTime();          break;
    case SCR_SET_TIME_24:        handleSetTime24();        break;
    case SCR_SET_TIME_12:        handleSetTime12();        break;
    case SCR_SET_DATE:           handleSetDate();          break;
  }

  checkAlarms();

  // Refresh task screen if web server pushed a change
  if (tasksDirty && currentScreen == SCR_TASKS_VIEW) {
    tasksDirty = false;
    showTasksView();
  }
}
