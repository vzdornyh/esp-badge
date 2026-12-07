#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <DHT.h>
#include <Preferences.h>
#include <vector>
#include <mutex>
#include <SPI.h>
#include <SD.h>
#include <RF24.h>

// ================= НАСТРОЙКИ =================
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

#define BTN_CALL   27
#define BTN_CANCEL 14
#define BTN_DIAL   13

#define JOY_X      34
#define JOY_Y      35

// Buzzer на GPIO 2 (вместо 16, чтобы освободить для NRF24)
#define BUZZER_PIN 2
bool buzzerPassive = true;

// SD Card на GPIO 5 (CS)
#define SD_CS      5
#define SD_MOSI    23
#define SD_MISO    19
#define SD_SCK     18
bool sdReady = false;

// NRF24L01 на GPIO 17 (CE) и GPIO 4 (CSN)
RF24 radio(17, 4); // CE, CSN

U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

WebServer server(80);
Preferences prefs;

// ================= КОНСТАНТЫ =================
#define JOY_LOW          800
#define JOY_HIGH         3500
#define JOY_DEBOUNCE_MS  20
#define SNAKE_SPEED_MS   150
#define FLAPPY_FRAME_MS  50
#define FLAPPY_GRAVITY   1
#define FLAPPY_JUMP     -4
#define MAX_UPLOAD_BYTES (1024 * 1024)
#define EVENT_QUEUE_MAX  20

// ================= НАСТРОЙКИ ДЕВАЙСА =================
bool soundEnabled = true;
bool clickEnabled = true;
int screenBrightness = 255;

// ================= СОСТОЯНИЯ =================
enum AppState {
  STATE_HOME, STATE_MENU, STATE_SETTINGS,
  STATE_SNAKE, STATE_FLAPPY, STATE_2048,
  STATE_CLOCK, STATE_STOPWATCH, STATE_DIALER,
  STATE_CALC, STATE_NOTIFICATIONS,
  STATE_SD_MENU, STATE_SD_PHOTO_LIST, STATE_SD_MELODY_LIST,
  STATE_SD_PHOTO_VIEW, STATE_CONTROLS,
  STATE_SPUR_LIST, STATE_SPUR_VIEW,
  STATE_REMOTE, STATE_SMS_COMPOSE, STATE_SMS_PHRASE,
  STATE_CONTACT_LIST, STATE_CONTACT_ACTION,
  STATE_WIFI_MENU, STATE_WIFI_SCAN,
  STATE_RADIOS, STATE_RADIOS_CHAT, STATE_RADIOS_DEVICES, STATE_RADIOS_HISTORY,
  STATE_COUNT
};
AppState currentState = STATE_HOME;

int menuIndex = 0;
const int MENU_ITEMS = 13;
String menuNames[] = {
  "Змейка", "Флаппи", "2048", "Часы", "Секундомер",
  "Набор", "Кальк.", "SD Карта", "Контакты",
  "Пульт", "Поиск тел.", "Рации", "Настройки"
};

int sdMenuIndex = 0;
const int SD_MENU_ITEMS = 2;
String sdMenuNames[] = {"Фото", "Мелодии"};

String sdPhotos[64]; int sdPhotoCount = 0, sdPhotoIndex = 0;
String sdMelodies[64]; int sdMelodyCount = 0, sdMelodyIndex = 0;
String spurFiles[64]; int spurCount = 0, spurIndex = 0;
String currentSpurText = "";
int spurLine = 0;

// ================= WiFi =================
struct WifiNetwork { String ssid; int rssi; bool secured; };
WifiNetwork wifiNetworks[32];
int wifiCount = 0;
int wifiMenuIndex = 0;
int wifiScanIndex = 0;
int wifiSpamTarget = 0;
int wifiSpamCount = 10;
int wifiSpamInterval = 100;
bool wifiSpamRunning = false;
unsigned long wifiSpamLast = 0;
unsigned long wifiScanLast = 0;

// ================= NRF24L01 =================
struct Packet {
  uint32_t deviceId;
  uint8_t type;       // 0=чат, 1=фото, 2=мелодия, 3=статус, 4=перехват
  char text[64];
  char filename[32];
  uint8_t checksum;
};
Packet myPacket;
Packet lastPacket;
uint32_t myDeviceId = 0xAABBCCDD;
bool jammerActive = false;
unsigned long jammerStart = 0;
unsigned long lastNrfSend = 0;
int chatCount = 0;
int chatHistory[100][64];
String chatDevices[100];
int chatDeviceCount = 0;
bool jammerMode = false;
int jammerTimer = 10;

// ================= КОНТАКТЫ =================
struct Contact { String name; String number; };
Contact contacts[64];
int contactCount = 0;
int contactIndex = 0;
int contactActionIndex = 0;
const int CONTACT_ACTIONS = 2;
String contactActions[] = {"Позвонить", "Отпр. SMS"};

// ================= ЧАСЫ =================
int currentHour = 12, currentMinute = 0, currentDay = 1, currentMonth = 1, currentYear = 2026;
unsigned long lastTimeUpdate = 0;

// ================= ЗМЕЙКА =================
const int GRID_SIZE = 4, GRID_WIDTH = 32, GRID_HEIGHT = 16;
int snakeX[100], snakeY[100];
int snakeLength = 3, direction = 1, foodX, foodY, score = 0;
bool gameOver = false;
unsigned long lastMoveTime = 0;

// ================= FLAPPY =================
int flapY = 32, flapVel = 0, flapScore = 0;
int pipeX = 128, pipeGapY = 20, pipeGapH = 24;
bool flapGameOver = false;
unsigned long flapLastFrame = 0;

// ================= 2048 =================
int g2048[3][3];
int score2048 = 0;

// ================= СЕКУНДОМЕР =================
unsigned long stopwatchStart = 0;
bool stopwatchRunning = false;

// ================= ДАЙЛЕР =================
String dialedNumber = "";
int keyRow = 3, keyCol = 1;
const char* keyChars[4][3] = {
  {"1","2","3"}, {"4","5","6"}, {"7","8","9"}, {"*","0","#"}
};

// ================= КАЛЬКУЛЯТОР =================
String calcExpr = "";
String calcResult = "";
int calcRow = 0, calcCol = 0;
const char* calcKeys[5][4] = {
  {"7","8","9","/"},
  {"4","5","6","*"},
  {"1","2","3","-"},
  {"0",".","=","+"},
  {"C","<",">","OK"}
};

// ================= УВЕДОМЛЕНИЯ =================
const int MAX_NOTIFS = 15;
String notifications[MAX_NOTIFS];
int notifCount = 0, notifScroll = 0;

// ================= REMOTE =================
int remoteIndex = 0;
const int REMOTE_ITEMS = 11;
String remoteNames[] = {
  "Пауза/Плей", "След. трек", "Пред. трек",
  "Громче", "Тише", "Беззвучно",
  "Фонарик", "Вибрация", "Отпр. SMS",
  "Камера", "Видео"
};

// ================= SMS ЗАГОТОВКИ =================
const int PHRASE_COUNT = 5;
String smsPhrases[PHRASE_COUNT] = {
  "Я на месте", "Опаздываю", "Перезвони", "Всё ок", "Скоро буду"
};
int phraseIndex = 0;
String smsNumber = "";

// ================= МЕЛОДИИ =================
struct Note { int freq; int dur; };
Note melodyOk[]     = {{1500,80},{2000,120}};
Note melodyErr[]    = {{400,200},{300,300}};
Note melodyNotif[]  = {{1500,100},{1500,100},{2000,200}};
Note melodyRing[]   = {{1000,100},{1500,100},{2000,100},{2500,200},
                       {1000,100},{1500,100},{2000,100},{2500,200}};

// ================= ПРОТОТИПЫ =================
void drawHome();
void drawMenu();
void drawSettings();
void drawClock();
void drawSnake();
void drawFlappy();
void draw2048();
void drawStopwatch();
void drawDialer();
void drawCalc();
void drawNotifications();
void drawSdMenu();
void drawSdPhotoList();
void drawSdMelodyList();
void drawControls();
void drawSpurList();
void drawSpurView();
void drawRemote();
void drawSmsCompose();
void drawSmsPhrase();
void drawContactList();
void drawContactAction();
void resetSnake();
void moveSnake();
void resetFlappy();
void updateFlappy();
void reset2048();
void spawn2048();
bool move2048(int dir);
void buzz(int freq, int ms);
void beepClick();
void beepOk();
void beepErr();
void playMelody(Note* m, int count);
void enterMenu();
void handleInput(int dir, int press, int dialPress);
void scanSdPhotos();
void scanSdMelodies();
void scanSpurs();
void scanContacts();
void drawBmpFromSD(const String& path);
void playMelodyFromSD(const String& path);
void loadSpurText(const String& path);
float evalExpr(String s);
String urlDecode(const String& s);
void initEventQueue();
void pushEvent(String ev);
String peekEvent();
void ackEvent(uint32_t id);
void showPopup(const String& l1, const String& l2, uint32_t ms);
void drawPopup();
void tickPopup();
void wrapText(const String& src, String* lines, int maxLines, int& outCount, int maxWidthPx);
void scanWifiNetworks();
void drawWifiMenu();
void drawWifiScan();
void drawRadios();
void drawRadiosChat();
void drawRadiosDevices();
void drawRadiosHistory();
void sendNrfPacket();
void readNrfPacket();
void saveChatToSd();
void loadChatFromSd();
void jamDevices();
void handleChatSend();
void handleChatList();
void handleChatHistory();
void handleDeviceId();
void handleChatPage();
void handleChatClear();

// ================= ОЧЕРЕДЬ СОБЫТИЙ =================
struct PendingEvent {
  uint32_t id;
  String   payload;
  uint32_t created;
  bool     used;
};
PendingEvent eventSlots[EVENT_QUEUE_MAX];
uint32_t   eventSeq = 0;
std::mutex eventMutex;

void initEventQueue() {
  for (int i = 0; i < EVENT_QUEUE_MAX; i++) eventSlots[i].used = false;
}

void pushEvent(String ev) {
  std::lock_guard<std::mutex> lock(eventMutex);
  int slot = -1;
  for (int i = 0; i < EVENT_QUEUE_MAX; i++) if (!eventSlots[i].used) { slot = i; break; }
  if (slot < 0) {
    uint32_t oldest = 0xFFFFFFFF;
    for (int i = 0; i < EVENT_QUEUE_MAX; i++)
      if (eventSlots[i].created < oldest) { oldest = eventSlots[i].created; slot = i; }
  }
  eventSlots[slot].id      = ++eventSeq;
  eventSlots[slot].payload = ev;
  eventSlots[slot].created = millis();
  eventSlots[slot].used    = true;
}

String peekEvent() {
  std::lock_guard<std::mutex> lock(eventMutex);
  uint32_t bestId = 0xFFFFFFFF;
  int bestSlot = -1;
  for (int i = 0; i < EVENT_QUEUE_MAX; i++) {
    if (eventSlots[i].used && eventSlots[i].id < bestId) {
      bestId = eventSlots[i].id; bestSlot = i;
    }
  }
  if (bestSlot < 0) return "";
  return String(eventSlots[bestSlot].id) + "|" + eventSlots[bestSlot].payload;
}

void ackEvent(uint32_t id) {
  std::lock_guard<std::mutex> lock(eventMutex);
  for (int i = 0; i < EVENT_QUEUE_MAX; i++) {
    if (eventSlots[i].used && eventSlots[i].id == id) {
      eventSlots[i].used = false;
      return;
    }
  }
}

// ================= POPUP =================
struct Popup {
  String line1;
  String line2;
  uint32_t until;
  bool active;
};
Popup popup = {"", "", 0, false};

void wrapText(const String& src, String* lines, int maxLines, int& outCount, int maxWidthPx) {
  outCount = 0;
  String remaining = src;
  while (remaining.length() > 0 && outCount < maxLines) {
    int cut = remaining.length();
    for (int len = remaining.length(); len > 0; len--) {
      String test = remaining.substring(0, len);
      if (u8g2.getUTF8Width(test.c_str()) <= maxWidthPx) { cut = len; break; }
      cut = 1;
    }
    if (cut < remaining.length()) {
      int space = remaining.lastIndexOf(' ', cut);
      if (space > 0) cut = space + 1;
    }
    String lineStr = remaining.substring(0, cut);
    lineStr.trim();
    lines[outCount++] = lineStr;
    remaining = remaining.substring(cut);
    remaining.trim();
  }
}

void drawPopup() {
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.setCursor(0, 12);
  u8g2.print(popup.line1);
  u8g2.drawLine(0, 15, 128, 15);

  String lines[4];
  int count = 0;
  wrapText(popup.line2, lines, 4, count, 126);
  for (int i = 0; i < count; i++) {
    u8g2.setCursor(0, 28 + i * 11);
    u8g2.print(lines[i]);
  }
  u8g2.sendBuffer();
}

// ⚠️ ГЛАВНЫЙ ФИКС: рисуем СРАЗУ при вызове
void showPopup(const String& l1, const String& l2, uint32_t ms) {
  popup.line1 = l1;
  popup.line2 = l2;
  popup.until = millis() + ms;
  popup.active = true;
  drawPopup();
}

void tickPopup() {
  if (!popup.active) return;
  if ((int32_t)(millis() - popup.until) >= 0) {
    popup.active = false;
    if (currentState == STATE_HOME) drawHome();
    else drawMenu();
  }
}

// ================= ИНСТРУКЦИЯ =================
int controlsPage = 0;
const int CONTROLS_PAGES = 3;
int settingsIndex = 0;
const int SETTINGS_ITEMS = 3;

// ================= UTF-8 ДЕКОДЕР =================
String urlDecode(const String& s) {
  String out = "";
  int i = 0;
  while (i < (int)s.length()) {
    char c = s[i];
    if (c == '%' && i + 2 < (int)s.length()) {
      char hex[3] = { s[i+1], s[i+2], 0 };
      int v = (int)strtol(hex, NULL, 16);
      out += (char)v;
      i += 3;
    } else if (c == '+') { out += ' '; i++; }
    else { out += c; i++; }
  }
  return out;
}

// ================= ЗВУК =================
void buzz(int freq, int ms) {
  if (!soundEnabled) return;
  if (freq <= 0) { delay(ms); return; }
  if (buzzerPassive) {
    tone(BUZZER_PIN, freq, ms);
    delay(ms + 10);
    noTone(BUZZER_PIN);
  } else {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(ms);
    digitalWrite(BUZZER_PIN, LOW);
  }
}
void beepClick() { if (soundEnabled && clickEnabled) buzz(1200, 20); }
void beepOk()    { buzz(1800, 60); }
void beepErr()   { buzz(300, 150); }

void playMelody(Note* m, int count) {
  if (!soundEnabled) return;
  for (int i = 0; i < count; i++) { buzz(m[i].freq, m[i].dur); delay(20); }
}

// ================= HOME =================
void drawHome() {
  currentState = STATE_HOME;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "MyBadge");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setFont(u8g2_font_logisoso20_tn);
  char timeStr[10];
  sprintf(timeStr, "%02d:%02d", currentHour, currentMinute);
  u8g2.drawStr(20, 40, timeStr);
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  char dateStr[20];
  sprintf(dateStr, "%02d/%02d/%04d", currentDay, currentMonth, currentYear);
  u8g2.drawStr(30, 54, dateStr);
  u8g2.setFont(u8g2_font_5x7_tf);
  char status[30];
  sprintf(status, "%s %d", sdReady ? "SD OK" : "SD --", WiFi.softAPgetStationNum());
  u8g2.drawStr(0, 63, status);
  u8g2.sendBuffer();
}

// ================= МЕНЮ =================
void drawMenu() {
  currentState = STATE_MENU;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawLine(0, 0, 128, 0);
  int start = max(0, menuIndex - 2);
  int end = min(MENU_ITEMS, start + 4);
  for (int i = start; i < end; i++) {
    u8g2.setCursor(0, 14 + ((i - start) * 13));
    u8g2.print(i == menuIndex ? "> " : "  ");
    u8g2.print(menuNames[i]);
  }
  u8g2.sendBuffer();
}

// ================= НАСТРОЙКИ =================
void drawSettings() {
  currentState = STATE_SETTINGS;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Настройки");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setCursor(0, 27);
  u8g2.print(settingsIndex == 0 ? "> " : "  ");
  u8g2.print("Звук: ");
  u8g2.print(soundEnabled ? "ВКЛ" : "ВЫКЛ");
  u8g2.setCursor(0, 41);
  u8g2.print(settingsIndex == 1 ? "> " : "  ");
  u8g2.print("Клики: ");
  u8g2.print(clickEnabled ? "ВКЛ" : "ВЫКЛ");
  u8g2.setCursor(0, 55);
  u8g2.print(settingsIndex == 2 ? "> " : "  ");
  u8g2.print("Ярк: ");
  u8g2.print(screenBrightness);
  u8g2.sendBuffer();
}

// ================= ИНСТРУКЦИЯ =================
void drawControls() {
  currentState = STATE_CONTROLS;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.setCursor(0, 10);
  u8g2.print("Помощь ");
  u8g2.print(controlsPage + 1);
  u8g2.print("/");
  u8g2.print(CONTROLS_PAGES);
  u8g2.drawLine(0, 13, 128, 13);
  if (controlsPage == 0) {
    u8g2.drawStr(0, 27, "Джойстик:");
    u8g2.drawStr(0, 40, " Вверх/Вниз");
    u8g2.drawStr(0, 53, " Влево/Вправо");
    u8g2.drawStr(0, 64, " Центр - ОК");
  } else if (controlsPage == 1) {
    u8g2.drawStr(0, 27, "Кнопки:");
    u8g2.drawStr(0, 40, " CALL - ОК");
    u8g2.drawStr(0, 53, " CANCEL - Назад");
    u8g2.drawStr(0, 64, " DIAL - Звонок");
  } else {
    u8g2.drawStr(0, 27, "SD-карта:");
    u8g2.drawStr(0, 40, " /photo - фото");
    u8g2.drawStr(0, 53, " /music - мел.");
    u8g2.drawStr(0, 64, " /contacts - контакты");
  }
  u8g2.sendBuffer();
}

// ================= ШПОРЫ =================
void scanSpurs() {
  spurCount = 0;
  if (!sdReady || !SD.exists("/spurs")) return;
  File dir = SD.open("/spurs");
  while (true) {
    File e = dir.openNextFile();
    if (!e) break;
    String n = String(e.name());
    if (!e.isDirectory() && (n.endsWith(".txt") || n.endsWith(".TXT")))
      if (spurCount < 64) spurFiles[spurCount++] = "/spurs/" + n;
    e.close();
  }
  dir.close();
}

void loadSpurText(const String& path) {
  currentSpurText = "";
  File f = SD.open(path);
  if (!f) return;
  while (f.available()) currentSpurText += (char)f.read();
  f.close();
  spurLine = 0;
}

void drawSpurList() {
  currentState = STATE_SPUR_LIST;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Шпоры");
  u8g2.drawLine(0, 13, 128, 13);
  if (spurCount == 0) { u8g2.drawStr(0, 35, "Пусто"); u8g2.sendBuffer(); return; }
  for (int i = 0; i < spurCount && i < 4; i++) {
    int idx = (spurIndex + i) % spurCount;
    u8g2.setCursor(0, 27 + i * 13);
    u8g2.print(i == 0 ? "> " : "  ");
    String name = spurFiles[idx];
    name = name.substring(name.lastIndexOf('/') + 1);
    if (name.length() > 18) name = name.substring(0, 16) + "..";
    u8g2.print(name);
  }
  u8g2.sendBuffer();
}

void drawSpurView() {
  currentState = STATE_SPUR_VIEW;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);

  String allLines[200];
  int lineCount = 0;
  String cur = "";
  for (int i = 0; i < (int)currentSpurText.length() && lineCount < 200; i++) {
    char c = currentSpurText[i];
    if (c == '\r') continue;
    if (c == '\n') {
      String wrapped[4]; int n = 0;
      wrapText(cur, wrapped, 4, n, 126);
      for (int k = 0; k < n && lineCount < 200; k++) allLines[lineCount++] = wrapped[k];
      if (n == 0) allLines[lineCount++] = "";
      cur = "";
      continue;
    }
    cur += c;
    if (u8g2.getUTF8Width(cur.c_str()) >= 126) {
      String wrapped[4]; int n = 0;
      wrapText(cur, wrapped, 4, n, 126);
      for (int k = 0; k < n && lineCount < 200; k++) allLines[lineCount++] = wrapped[k];
      cur = "";
    }
  }
  if (cur.length() > 0 && lineCount < 200) allLines[lineCount++] = cur;

  if (lineCount == 0) { u8g2.sendBuffer(); return; }
  if (spurLine > lineCount - 1) spurLine = lineCount - 1;
  if (spurLine < 0) spurLine = 0;

  for (int i = 0; i < 4 && spurLine + i < lineCount; i++) {
    u8g2.setCursor(0, 12 + i * 13);
    u8g2.print(allLines[spurLine + i]);
  }
  u8g2.sendBuffer();
}

// ================= КОНТАКТЫ =================
void scanContacts() {
  contactCount = 0;
  if (!sdReady) return;
  if (!SD.exists("/contacts")) SD.mkdir("/contacts");
  if (!SD.exists("/contacts/contacts.txt")) return;
  File f = SD.open("/contacts/contacts.txt");
  if (!f) return;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;
    int sep = line.indexOf('|');
    if (sep < 0) continue;
    if (contactCount >= 64) break;
    contacts[contactCount].name = line.substring(0, sep);
    contacts[contactCount].number = line.substring(sep + 1);
    contacts[contactCount].name.trim();
    contacts[contactCount].number.trim();
    contactCount++;
  }
  f.close();
}

void drawContactList() {
  currentState = STATE_CONTACT_LIST;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Контакты");
  u8g2.drawLine(0, 13, 128, 13);
  if (contactCount == 0) {
    u8g2.drawStr(0, 35, "Пусто");
    u8g2.drawStr(0, 50, "Добавь на сайте");
    u8g2.sendBuffer(); return;
  }
  for (int i = 0; i < contactCount && i < 4; i++) {
    int idx = (contactIndex + i) % contactCount;
    u8g2.setCursor(0, 27 + i * 13);
    u8g2.print(i == 0 ? "> " : "  ");
    String name = contacts[idx].name;
    if (name.length() > 18) name = name.substring(0, 16) + "..";
    u8g2.print(name);
  }
  u8g2.sendBuffer();
}

void drawContactAction() {
  currentState = STATE_CONTACT_ACTION;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Действие");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setCursor(0, 27);
  String n = contacts[contactIndex].name;
  if (n.length() > 18) n = n.substring(0, 16) + "..";
  u8g2.print(n);
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.setCursor(0, 41);
  u8g2.print(contacts[contactIndex].number);
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawLine(0, 45, 128, 45);
  for (int i = 0; i < CONTACT_ACTIONS; i++) {
    if (i == 0) u8g2.setCursor(0, 60);
    else u8g2.setCursor(62, 60);
    u8g2.print(i == contactActionIndex ? "> " : "  ");
    u8g2.print(contactActions[i]);
  }
  u8g2.sendBuffer();
}

// ================= ЧАСЫ / СЕКУНДОМЕР =================
void drawClock() {
  currentState = STATE_CLOCK;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Часы");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setFont(u8g2_font_logisoso20_tn);
  char timeStr[10];
  sprintf(timeStr, "%02d:%02d", currentHour, currentMinute);
  u8g2.drawStr(20, 40, timeStr);
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  char dateStr[20];
  sprintf(dateStr, "%02d/%02d/%04d", currentDay, currentMonth, currentYear);
  u8g2.drawStr(30, 58, dateStr);
  u8g2.sendBuffer();
}

void drawStopwatch() {
  currentState = STATE_STOPWATCH;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Секундомер");
  u8g2.drawLine(0, 13, 128, 13);
  unsigned long elapsed = stopwatchRunning ? (millis()-stopwatchStart) : (stopwatchStart>0?stopwatchStart:0);
  unsigned long s=elapsed/1000, m=s/60, h=m/60;
  char buf[20];
  sprintf(buf, "%lu:%02lu:%02lu", h, m%60, s%60);
  u8g2.setFont(u8g2_font_logisoso16_tn);
  u8g2.drawStr(15, 40, buf);
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 58, stopwatchRunning ? "[OK] Пауза" : "[OK] Старт");
  u8g2.sendBuffer();
}

// ================= ЗМЕЙКА =================
void drawSnake() {
  currentState = STATE_SNAKE;
  u8g2.clearBuffer();
  if (gameOver) {
    u8g2.enableUTF8Print();
    u8g2.setFont(u8g2_font_unifont_t_cyrillic);
    u8g2.drawStr(10, 30, "ИГРА ОКОНЧЕНА");
    u8g2.setCursor(10, 50);
    u8g2.print("Очки: "); u8g2.print(score);
    u8g2.sendBuffer(); return;
  }
  u8g2.drawBox(foodX*GRID_SIZE, foodY*GRID_SIZE, GRID_SIZE, GRID_SIZE);
  for (int i=0; i<snakeLength; i++)
    u8g2.drawBox(snakeX[i]*GRID_SIZE, snakeY[i]*GRID_SIZE, GRID_SIZE, GRID_SIZE);
  u8g2.sendBuffer();
}

void resetSnake() {
  snakeLength=3;
  snakeX[0]=10; snakeY[0]=8;
  snakeX[1]=9; snakeY[1]=8;
  snakeX[2]=8; snakeY[2]=8;
  direction=1; score=0; gameOver=false;
  foodX=random(0,GRID_WIDTH);
  foodY=random(0,GRID_HEIGHT);
  lastMoveTime=millis();
}

void moveSnake() {
  if (gameOver || millis()-lastMoveTime < SNAKE_SPEED_MS) return;
  lastMoveTime = millis();
  for (int i=snakeLength-1; i>0; i--) { snakeX[i]=snakeX[i-1]; snakeY[i]=snakeY[i-1]; }
  if (direction==0) snakeY[0]--;
  else if (direction==1) snakeX[0]++;
  else if (direction==2) snakeY[0]++;
  else if (direction==3) snakeX[0]--;
  if (snakeX[0]<0 || snakeX[0]>=GRID_WIDTH || snakeY[0]<0 || snakeY[0]>=GRID_HEIGHT) {
    gameOver=true; beepErr(); return;
  }
  for (int i=1; i<snakeLength; i++)
    if (snakeX[0]==snakeX[i] && snakeY[0]==snakeY[i]) { gameOver=true; beepErr(); return; }
  if (snakeX[0]==foodX && snakeY[0]==foodY) {
    if (snakeLength<100) snakeLength++;
    score+=10; beepOk();
    foodX=random(0,GRID_WIDTH);
    foodY=random(0,GRID_HEIGHT);
  }
  drawSnake();
}

// ================= FLAPPY =================
void resetFlappy() {
  flapY = 32; flapVel = 0; flapScore = 0;
  pipeX = 128; pipeGapY = random(10, 40); flapGameOver = false;
  flapLastFrame = millis();
}

void drawFlappy() {
  currentState = STATE_FLAPPY;
  u8g2.clearBuffer();
  if (flapGameOver) {
    u8g2.enableUTF8Print();
    u8g2.setFont(u8g2_font_unifont_t_cyrillic);
    u8g2.drawStr(10, 30, "ИГРА ОКОНЧЕНА");
    u8g2.setCursor(10, 50);
    u8g2.print("Очки: "); u8g2.print(flapScore);
    u8g2.sendBuffer(); return;
  }
  u8g2.drawDisc(20, flapY, 3);
  u8g2.drawBox(pipeX, 0, 8, pipeGapY);
  u8g2.drawBox(pipeX, pipeGapY + pipeGapH, 8, 64 - (pipeGapY + pipeGapH));
  u8g2.setFont(u8g2_font_6x10_tf);
  char buf[10];
  sprintf(buf, "%d", flapScore);
  u8g2.drawStr(0, 8, buf);
  u8g2.sendBuffer();
}

void updateFlappy() {
  if (flapGameOver) return;
  if (millis() - flapLastFrame < FLAPPY_FRAME_MS) return;
  flapLastFrame = millis();
  flapVel += FLAPPY_GRAVITY;
  flapY += flapVel;
  if (flapY > 60) { flapY = 60; flapGameOver = true; beepErr(); return; }
  if (flapY < 0) { flapY = 0; flapVel = 0; }
  pipeX -= 4;
  if (pipeX < -8) { pipeX = 128; pipeGapY = random(10, 40); flapScore++; }
  if (pipeX < 26 && pipeX + 8 > 17) {
    if (flapY < pipeGapY || flapY > pipeGapY + pipeGapH) { flapGameOver = true; beepErr(); return; }
  }
  drawFlappy();
}

// ================= 2048 =================
void spawn2048() {
  int empty[9][2], n=0;
  for (int i=0;i<3;i++) for (int j=0;j<3;j++) if (g2048[i][j]==0) { empty[n][0]=i; empty[n][1]=j; n++; }
  if (n==0) return;
  int r = random(0,n);
  g2048[empty[r][0]][empty[r][1]] = (random(0,10)==0) ? 4 : 2;
}

void reset2048() {
  for (int i=0;i<3;i++) for (int j=0;j<3;j++) g2048[i][j]=0;
  score2048 = 0;
  spawn2048(); spawn2048();
}

void draw2048() {
  currentState = STATE_2048;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.setCursor(0, 10);
  u8g2.print("2048: "); u8g2.print(score2048);
  u8g2.drawLine(0, 12, 128, 12);
  for (int i=0;i<3;i++) for (int j=0;j<3;j++) {
    int x = j*42 + 1, y = i*17 + 15;
    u8g2.drawFrame(x, y, 40, 15);
    if (g2048[i][j] > 0) {
      int v = g2048[i][j];
      char vs[10]; sprintf(vs, "%d", v);
      int cx = x + (40 - strlen(vs)*6) / 2;
      u8g2.setFont(u8g2_font_6x10_tf);
      u8g2.drawStr(cx, y+11, vs);
    }
  }
  u8g2.sendBuffer();
}

bool slideLine(int line[3], int &gain) {
  int out[3] = {0,0,0};
  int idx = 0;
  for (int i=0;i<3;i++) if (line[i]!=0) out[idx++] = line[i];
  int merged[3] = {0,0,0};
  int mi = 0;
  for (int i=0;i<idx;i++) {
    if (i+1<idx && out[i]==out[i+1]) { merged[mi++] = out[i]*2; gain += out[i]*2; i++; }
    else merged[mi++] = out[i];
  }
  bool changed = false;
  for (int i=0;i<3;i++) { if (line[i]!=merged[i]) changed = true; line[i] = merged[i]; }
  return changed;
}

bool move2048(int dir) {
  bool changed = false;
  int gain = 0;
  if (dir == 3) {
    for (int i=0;i<3;i++) { int line[3] = {g2048[i][0], g2048[i][1], g2048[i][2]};
      if (slideLine(line, gain)) { g2048[i][0]=line[0]; g2048[i][1]=line[1]; g2048[i][2]=line[2]; changed=true; } }
  } else if (dir == 4) {
    for (int i=0;i<3;i++) { int line[3] = {g2048[i][2], g2048[i][1], g2048[i][0]};
      if (slideLine(line, gain)) { g2048[i][2]=line[0]; g2048[i][1]=line[1]; g2048[i][0]=line[2]; changed=true; } }
  } else if (dir == 1) {
    for (int j=0;j<3;j++) { int line[3] = {g2048[0][j], g2048[1][j], g2048[2][j]};
      if (slideLine(line, gain)) { g2048[0][j]=line[0]; g2048[1][j]=line[1]; g2048[2][j]=line[2]; changed=true; } }
  } else if (dir == 2) {
    for (int j=0;j<3;j++) { int line[3] = {g2048[2][j], g2048[1][j], g2048[0][j]};
      if (slideLine(line, gain)) { g2048[2][j]=line[0]; g2048[1][j]=line[1]; g2048[0][j]=line[2]; changed=true; } }
  }
  if (changed) { score2048 += gain; spawn2048(); beepClick(); }
  return changed;
}

// ================= ДАЙЛЕР =================
// ⚠️ ИСПРАВЛЕНО: номер на отдельной строке мелким шрифтом
void drawDialer() {
  currentState = STATE_DIALER;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Номер:");

  u8g2.setFont(u8g2_font_6x10_tf);
  String s = dialedNumber.length() == 0 ? "(пусто)" : dialedNumber;
  if (s.length() > 20) s = ".." + s.substring(s.length() - 18);
  u8g2.setCursor(0, 22);
  u8g2.print(s);

  const int kw=42, kh=10, sy=26;
  for (int r=0; r<4; r++) for (int c=0; c<3; c++) {
    int x=c*kw, y=sy+r*kh;
    bool sel=(r==keyRow && c==keyCol);
    if (sel) u8g2.drawBox(x+1, y+1, kw-2, kh-2);
    u8g2.setDrawColor(sel ? 0 : 1);
    u8g2.setCursor(x + kw/2 - 3, y + 8);
    u8g2.print(keyChars[r][c]);
    u8g2.setDrawColor(1);
  }
  u8g2.sendBuffer();
}

// ================= КАЛЬКУЛЯТОР =================
void drawCalc() {
  currentState = STATE_CALC;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Калькулятор");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.setCursor(0, 22);
  String e = calcExpr;
  if (e.length() > 21) e = ".." + e.substring(e.length()-19);
  u8g2.print(e);
  u8g2.setCursor(0, 32);
  u8g2.print(calcResult);
  const int kw=30, kh=8, sy=36;
  for (int r=0; r<5; r++) for (int c=0; c<4; c++) {
    int x=c*kw, y=sy+r*kh;
    bool sel=(r==calcRow && c==calcCol);
    if (sel) u8g2.drawBox(x+1, y+1, kw-2, kh-2);
    u8g2.setDrawColor(sel ? 0 : 1);
    u8g2.setCursor(x + kw/2 - 3, y + 7);
    u8g2.print(calcKeys[r][c]);
    u8g2.setDrawColor(1);
  }
  u8g2.sendBuffer();
}

float evalExpr(String s) {
  s.replace(" ", "");
  if (s.length() == 0) return 0;
  int pos = -1; char op = 0;
  for (int i = s.length()-1; i >= 0; i--) {
    if ((s[i]=='+'||s[i]=='-') && i>0) { pos=i; op=s[i]; break; }
  }
  if (pos >= 0) {
    float a = evalExpr(s.substring(0,pos));
    float b = evalExpr(s.substring(pos+1));
    if (isnan(a) || isnan(b)) return NAN;
    return op=='+' ? a+b : a-b;
  }
  for (int i = s.length()-1; i >= 0; i--) {
    if (s[i]=='*'||s[i]=='/') { pos=i; op=s[i]; break; }
  }
  if (pos >= 0) {
    float a = evalExpr(s.substring(0,pos));
    float b = evalExpr(s.substring(pos+1));
    if (isnan(a) || isnan(b)) return NAN;
    return op=='*' ? a*b : (b != 0 ? a/b : NAN);
  }
  char c = s[0];
  if (!(isdigit(c) || c == '.' || c == '-')) return NAN;
  return s.toFloat();
}

// ================= УВЕДОМЛЕНИЯ =================
void drawNotifications() {
  currentState = STATE_NOTIFICATIONS;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Уведомления");
  u8g2.drawLine(0, 13, 128, 13);
  if (notifCount == 0) {
    u8g2.drawStr(0, 35, "Пусто");
    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr(0, 50, "Vklyuchi dostup v prilozhenii");
  } else {
    int shownCount = min(notifCount, 3);
    for (int i = 0; i < shownCount; i++) {
      int idx = (notifScroll + i) % notifCount;
      u8g2.setCursor(0, 27 + i * 13);
      u8g2.print(i == 0 ? "> " : "  ");
      String msg = notifications[idx];
      if (msg.length() > 18) msg = msg.substring(0, 16) + "..";
      u8g2.print(msg);
    }
    u8g2.setFont(u8g2_font_5x7_tf);
    char cbuf[20];
    sprintf(cbuf, "Vsego: %d", notifCount);
    u8g2.drawStr(0, 63, cbuf);
  }
  u8g2.sendBuffer();
}

// ================= REMOTE =================
void drawRemote() {
  currentState = STATE_REMOTE;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Пульт");
  u8g2.drawLine(0, 13, 128, 13);
  int start = max(0, remoteIndex - 1);
  int end = min(REMOTE_ITEMS, start + 4);
  for (int i = start; i < end; i++) {
    u8g2.setCursor(0, 27 + (i - start) * 13);
    u8g2.print(i == remoteIndex ? "> " : "  ");
    u8g2.print(remoteNames[i]);
  }
  u8g2.sendBuffer();
}

// ================= SMS COMPOSE =================
void drawSmsCompose() {
  currentState = STATE_SMS_COMPOSE;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Отпр. SMS");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.drawStr(0, 27, "Номер:");
  if (smsNumber.length() == 0) u8g2.drawStr(0, 41, "(пусто)");
  else {
    u8g2.setFont(u8g2_font_6x10_tf);
    String s = smsNumber;
    if (s.length() > 20) s = ".." + s.substring(s.length()-18);
    u8g2.drawStr(0, 41, s.c_str());
  }
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 58, "OK - выбрать фразу");
  u8g2.sendBuffer();
}

// ================= SMS PHRASE =================
void drawSmsPhrase() {
  currentState = STATE_SMS_PHRASE;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Фраза");
  u8g2.drawLine(0, 13, 128, 13);
  int start = max(0, phraseIndex - 1);
  int end = min(PHRASE_COUNT, start + 4);
  for (int i = start; i < end; i++) {
    u8g2.setCursor(0, 27 + (i - start) * 13);
    u8g2.print(i == phraseIndex ? "> " : "  ");
    String p = smsPhrases[i];
    if (p.length() > 16) p = p.substring(0, 14) + "..";
    u8g2.print(p);
  }
  u8g2.sendBuffer();
}

// ================= SD =================
void scanSdPhotos() {
  sdPhotoCount = 0;
  if (!sdReady || !SD.exists("/photo")) return;
  File dir = SD.open("/photo");
  while (true) {
    File e = dir.openNextFile();
    if (!e) break;
    String n = String(e.name());
    if (!e.isDirectory())
      if (sdPhotoCount < 64) sdPhotos[sdPhotoCount++] = "/photo/" + n;
    e.close();
  }
  dir.close();
}

void scanSdMelodies() {
  sdMelodyCount = 0;
  if (!sdReady || !SD.exists("/music")) return;
  File dir = SD.open("/music");
  while (true) {
    File e = dir.openNextFile();
    if (!e) break;
    String n = String(e.name());
    if (!e.isDirectory() && (n.endsWith(".mel") || n.endsWith(".MEL")))
      if (sdMelodyCount < 64) sdMelodies[sdMelodyCount++] = "/music/" + n;
    e.close();
  }
  dir.close();
}

void drawSdMenu() {
  currentState = STATE_SD_MENU;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "SD-карта");
  u8g2.drawLine(0, 13, 128, 13);
  for (int i = 0; i < SD_MENU_ITEMS; i++) {
    u8g2.setCursor(0, 30 + i * 16);
    u8g2.print(i == sdMenuIndex ? "> " : "  ");
    u8g2.print(sdMenuNames[i]);
  }
  u8g2.sendBuffer();
}

void drawSdPhotoList() {
  currentState = STATE_SD_PHOTO_LIST;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Фото");
  u8g2.drawLine(0, 13, 128, 13);
  if (sdPhotoCount == 0) { u8g2.drawStr(0, 35, "Пусто"); u8g2.sendBuffer(); return; }
  for (int i = 0; i < sdPhotoCount && i < 4; i++) {
    int idx = (sdPhotoIndex + i) % sdPhotoCount;
    u8g2.setCursor(0, 27 + i * 13);
    u8g2.print(i == 0 ? "> " : "  ");
    String name = sdPhotos[idx];
    name = name.substring(name.lastIndexOf('/') + 1);
    if (name.length() > 18) name = name.substring(0, 16) + "..";
    u8g2.print(name);
  }
  u8g2.sendBuffer();
}

void drawSdMelodyList() {
  currentState = STATE_SD_MELODY_LIST;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Мелодии");
  u8g2.drawLine(0, 13, 128, 13);
  if (sdMelodyCount == 0) { u8g2.drawStr(0, 35, "Пусто"); u8g2.sendBuffer(); return; }
  for (int i = 0; i < sdMelodyCount && i < 4; i++) {
    int idx = (sdMelodyIndex + i) % sdMelodyCount;
    u8g2.setCursor(0, 27 + i * 13);
    u8g2.print(i == 0 ? "> " : "  ");
    String name = sdMelodies[idx];
    name = name.substring(name.lastIndexOf('/') + 1);
    if (name.length() > 18) name = name.substring(0, 16) + "..";
    u8g2.print(name);
  }
  u8g2.sendBuffer();
}

// ================= WiFi =================
void scanWifiNetworks() {
  wifiCount = WiFi.scanNetworks(true, true);
  for (int i = 0; i < wifiCount && i < 32; i++) {
    wifiNetworks[i].ssid = WiFi.SSID(i);
    wifiNetworks[i].rssi = WiFi.RSSI(i);
    wifiNetworks[i].secured = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
  }
}

void drawWifiMenu() {
  currentState = STATE_WIFI_MENU;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "WiFi");
  u8g2.drawLine(0, 13, 128, 13);
  const char* items[] = {"Сканировать", "Spammer"};
  const int itemsCount = 2;
  for (int i = 0; i < itemsCount; i++) {
    u8g2.setCursor(0, 30 + i * 16);
    u8g2.print(i == wifiMenuIndex ? "> " : "  ");
    u8g2.print(items[i]);
  }
  u8g2.sendBuffer();
}

void drawWifiScan() {
  currentState = STATE_WIFI_SCAN;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Сети WiFi");
  u8g2.drawLine(0, 13, 128, 13);
  if (wifiCount == 0) {
    u8g2.drawStr(0, 35, "Не найдено");
    u8g2.drawStr(0, 50, "Нажми OK");
  } else {
    int start = max(0, wifiScanIndex - 1);
    int end = min(wifiCount, start + 4);
    for (int i = start; i < end; i++) {
      u8g2.setCursor(0, 27 + (i - start) * 13);
      u8g2.print(i == wifiScanIndex ? "> " : "  ");
      String line = wifiNetworks[i].ssid;
      if (wifiNetworks[i].secured) line += "🔒";
      if (line.length() > 18) line = line.substring(0, 16) + "..";
      u8g2.print(line);
    }
  }
  u8g2.sendBuffer();
}

void drawRadios() {
  currentState = STATE_RADIOS;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Рации");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setCursor(0, 30);
  u8g2.print("Чат");
  u8g2.setCursor(0, 46);
  u8g2.print("Устр-ва");
  u8g2.setCursor(0, 58);
  u8g2.print("История");
  u8g2.sendBuffer();
}

void drawRadiosChat() {
  currentState = STATE_RADIOS_CHAT;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Чат");
  u8g2.drawLine(0, 13, 128, 13);
  int start = max(0, chatCount - 4);
  for (int i = start; i < chatCount && i < chatCount; i++) {
    u8g2.setCursor(0, 27 + (i - start) * 13);
    u8g2.print(chatDevices[i]);
    u8g2.print(": ");
    String msg = String((char*)chatHistory[i]);
    if (msg.length() > 18) msg = msg.substring(0, 16) + "..";
    u8g2.print(msg);
  }
  if (chatCount == 0) u8g2.drawStr(0, 40, "Нет сообщений");
  u8g2.sendBuffer();
}

void drawRadiosDevices() {
  currentState = STATE_RADIOS_DEVICES;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "Устр-ва");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setCursor(0, 30);
  u8g2.print("ID: ");
  u8g2.print(String(myDeviceId, HEX));
  u8g2.setCursor(0, 46);
  u8g2.print("Найдено: ");
  u8g2.print(chatDeviceCount);
  u8g2.setCursor(0, 58);
  u8g2.print("OK=джаммер");
  u8g2.sendBuffer();
}

void drawRadiosHistory() {
  currentState = STATE_RADIOS_HISTORY;
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(0, 10, "История");
  u8g2.drawLine(0, 13, 128, 13);
  u8g2.setCursor(0, 30);
  u8g2.print("Чатов: ");
  u8g2.print(chatCount);
  u8g2.setCursor(0, 46);
  u8g2.print("OK=сохр.наSD");
  u8g2.sendBuffer();
}

void sendNrfPacket() {
  myPacket.checksum = 0;
  for (int i = 0; i < 64; i++) myPacket.checksum += myPacket.text[i];
  myPacket.checksum += myPacket.deviceId & 0xFF;
  myPacket.checksum += (myPacket.deviceId >> 8) & 0xFF;
  myPacket.checksum += (myPacket.deviceId >> 16) & 0xFF;
  myPacket.checksum += (myPacket.deviceId >> 24) & 0xFF;
  radio.write(&myPacket, sizeof(Packet));
}

void readNrfPacket() {
  if (radio.available()) {
    radio.read(&lastPacket, sizeof(Packet));
    uint8_t cs = 0;
    for (int i = 0; i < 64; i++) cs += lastPacket.text[i];
    cs += lastPacket.deviceId & 0xFF;
    cs += (lastPacket.deviceId >> 8) & 0xFF;
    cs += (lastPacket.deviceId >> 16) & 0xFF;
    cs += (lastPacket.deviceId >> 24) & 0xFF;
    if (cs == lastPacket.checksum && lastPacket.deviceId != myDeviceId) {
      if (lastPacket.type == 0) {
        // Чат
        int idx = chatCount % 100;
        memcpy(chatHistory[idx], lastPacket.text, 64);
        String dev = String(lastPacket.deviceId, HEX);
        if (dev.length() > 8) dev = dev.substring(dev.length() - 8);
        chatDevices[idx] = dev;
        if (chatCount < 100) chatCount++;
        if (chatDeviceCount == 0 || chatDevices[0] != dev) chatDeviceCount++;
      }
      else if (lastPacket.type == 1 && sdReady) {
        // Фото — сохраняем на SD
        String fname = String(lastPacket.filename);
        if (fname.length() > 0) {
          String path = "/photo/" + fname;
          File f = SD.open(path.c_str(), FILE_WRITE);
          if (f) {
            // Текст содержит бинарные данные фото
            f.write((const uint8_t*)lastPacket.text, 64);
            f.close();
            Serial.print("Photo saved: "); Serial.println(path);
          }
        }
      }
      else if (lastPacket.type == 2 && sdReady) {
        // Мелодия — сохраняем на SD
        String fname = String(lastPacket.filename);
        if (fname.length() > 0) {
          String path = "/music/" + fname;
          File f = SD.open(path.c_str(), FILE_WRITE);
          if (f) {
            f.write((const uint8_t*)lastPacket.text, 64);
            f.close();
            Serial.print("Melody saved: "); Serial.println(path);
          }
        }
      }
    }
  }
}

void saveChatToSd() {
  if (!sdReady) return;
  if (!SD.exists("/chats")) SD.mkdir("/chats");
  String path = "/chats/" + String(myDeviceId, HEX) + ".txt";
  File f = SD.open(path, FILE_WRITE);
  if (!f) return;
  for (int i = 0; i < chatCount; i++) {
    f.print(chatDevices[i]);
    f.print(": ");
    f.println(String((char*)chatHistory[i]));
  }
  f.close();
  showPopup("Сохранено", "на SD-карту", 1500);
}

void loadChatFromSd() {
  if (!sdReady) return;
  chatCount = 0;
  String path = "/chats/" + String(myDeviceId, HEX) + ".txt";
  File f = SD.open(path);
  if (!f) return;
  while (f.available() && chatCount < 100) {
    String line = f.readStringUntil('\n');
    int sep = line.indexOf(':');
    if (sep > 0) {
      String dev = line.substring(0, sep);
      dev.trim();
      String msg = line.substring(sep + 1);
      msg.trim();
      int len = (int)msg.length();
      if (len > 63) len = 63;
      memcpy(chatHistory[chatCount], msg.c_str(), len);
      chatHistory[chatCount][len] = 0;
      chatCount++;
    }
  }
  f.close();
}

void jamDevices() {
  Serial.println("JAMMER START");
  for (int i = 0; i < 100; i++) {
    uint8_t broadcast[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t deauth[26] = {
      0xC0, 0x00, 0x00, 0x00,
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
      0x00, 0x00, 0x00, 0x00,
      0x01, 0x00
    };
    WiFiUDP udp;
    udp.beginPacket(broadcast, 1734);
    udp.write(deauth, 26);
    udp.endPacket();
    delay(50);
  }
  Serial.println("JAMMER END");
}

void drawBmpFromSD(const String& path) {
  File f = SD.open(path);
  if (!f) { showPopup("Ошибка файла", path, 1500); return; }
  if (f.size() < 128 * 64 * 2) {
    showPopup("Нужен RGB565", String(f.size()) + " байт", 2000);
    f.close(); return;
  }
  u8g2.clearBuffer();
  uint8_t row[256];
  for (int y = 0; y < 64; y++) {
    if (f.read(row, 256) != 256) break;
    for (int x = 0; x < 128; x++) {
      if (row[x*2] > 0x20) u8g2.drawPixel(x, y);
    }
  }
  f.close();
  u8g2.sendBuffer();
}

void playMelodyFromSD(const String& path) {
  File f = SD.open(path);
  if (!f) return;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;
    int comma = line.indexOf(',');
    if (comma < 0) continue;
    int freq = line.substring(0, comma).toInt();
    int dur = line.substring(comma + 1).toInt();
    if (dur > 0) buzz(freq, dur);
    delay(20);
  }
  f.close();
}

// ================= HTTP =================
void handleText() {
  String msg = urlDecode(server.arg("msg"));
  if (msg.length() > 0) {
    showPopup("Сообщение:", msg, 3000);
    playMelody(melodyNotif, 3);
  }
  server.send(200, "text/plain", "OK");
}

void handleMelody() {
  String name = server.arg("name");
  if (name == "ring") playMelody(melodyRing, 8);
  else if (name == "ok") playMelody(melodyOk, 2);
  else if (name == "err") playMelody(melodyErr, 2);
  else if (name == "notif") playMelody(melodyNotif, 3);
  server.send(200, "text/plain", "OK");
}

void handleTime() {
  String date = server.arg("date"), time = server.arg("time");
  if (date.length() < 10 || time.length() < 5) { server.send(400, "text/plain", "BAD"); return; }
  currentYear = date.substring(0,4).toInt();
  currentMonth = date.substring(5,7).toInt();
  currentDay = date.substring(8,10).toInt();
  currentHour = time.substring(0,2).toInt();
  currentMinute = time.substring(3,5).toInt();
  server.send(200, "text/plain", "OK");
}

void handleBuzzer() {
  int freq = server.arg("freq").toInt(), ms = server.arg("ms").toInt();
  if (server.hasArg("passive")) buzzerPassive = (server.arg("passive").toInt() == 1);
  buzz(freq > 0 ? freq : 1000, ms > 0 && ms <= 2000 ? ms : 100);
  server.send(200, "text/plain", "OK");
}

void handleReboot() { server.send(200, "text/plain", "Rebooting"); delay(200); ESP.restart(); }

void handleCheckEvents() {
  String ev = peekEvent();
  if (ev.length() == 0) server.send(200, "text/plain", "NONE");
  else server.send(200, "text/plain", ev);
}

void handleAckEvent() {
  uint32_t id = server.arg("id").toInt();
  if (id > 0) ackEvent(id);
  server.send(200, "text/plain", "OK");
}

// ⚠️ ГЛАВНОЕ: уведомления из мессенджеров
void handleNotify() {
  String app   = urlDecode(server.arg("app"));
  String title = urlDecode(server.arg("title"));
  String text  = urlDecode(server.arg("text"));
  if (text.length() == 0 && title.length() == 0) { server.send(400, "text/plain", "BAD"); return; }

  // Формат для списка: "[Telegram] Вася: привет"
  String full;
  if (app.length() > 0 && title.length() > 0 && text.length() > 0) full = "[" + app + "] " + title + ": " + text;
  else if (app.length() > 0 && text.length() > 0) full = "[" + app + "] " + text;
  else if (app.length() > 0 && title.length() > 0) full = "[" + app + "] " + title;
  else full = app + title + text;

  for (int i = min(notifCount, MAX_NOTIFS - 1); i > 0; i--) notifications[i] = notifications[i - 1];
  notifications[0] = full;
  if (notifCount < MAX_NOTIFS) notifCount++;

  // Popup — только текст (без app), чтобы влезло
  String popupLine1 = app.length() > 0 ? app : "Уведомление";
  if (popupLine1.length() > 18) popupLine1 = popupLine1.substring(0, 16) + "..";
  String popupLine2 = title;
  if (text.length() > 0) {
    if (popupLine2.length() > 0) popupLine2 += ": ";
    popupLine2 += text;
  }

  showPopup(popupLine1, popupLine2, 4000);
  if (soundEnabled) playMelody(melodyNotif, 3);
  server.send(200, "text/plain", "OK");
}

void handleNotifList() {
  String json = "{\"count\":" + String(notifCount) + ",\"items\":[";
  for (int i = 0; i < notifCount; i++) {
    if (i > 0) json += ",";
    String msg = notifications[i];
    msg.replace("\"", "\\\"");
    json += "{\"id\":" + String(i) + ",\"text\":\"" + msg + "\"}";
  }
  json += "]}";
  server.send(200, "application/json; charset=utf-8", json);
}

void handleNotifClear() {
  notifCount = 0;
  notifScroll = 0;
  server.send(200, "text/plain", "OK");
}

// ================= ЗАГРУЗКА ФАЙЛОВ =================
void handleSdUpload() {
  HTTPUpload& upload = server.upload();
  static File uploadFile;
  static bool uploadOk = false;
  static String destFolder = "/";
  static size_t uploadedBytes = 0;

  if (upload.status == UPLOAD_FILE_START) {
    destFolder = server.arg("path");
    if (destFolder == "") destFolder = "/";
    if (!destFolder.startsWith("/")) destFolder = "/" + destFolder;
    if (!destFolder.endsWith("/")) destFolder += "/";
    uploadedBytes = 0;
    uploadOk = false;
    if (!sdReady) return;
    if (!SD.exists(destFolder.c_str())) SD.mkdir(destFolder.c_str());
    String full = destFolder + String(upload.filename);
    if (SD.exists(full.c_str())) SD.remove(full.c_str());
    uploadFile = SD.open(full.c_str(), FILE_WRITE);
    if (uploadFile) uploadOk = true;
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadOk && uploadFile) {
      uploadedBytes += upload.currentSize;
      if (uploadedBytes > MAX_UPLOAD_BYTES) { uploadOk = false; return; }
      size_t w = uploadFile.write(upload.buf, upload.currentSize);
      if (w != upload.currentSize) uploadOk = false;
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) uploadFile.close();
    if (destFolder == "/photo") scanSdPhotos();
    else if (destFolder == "/music") scanSdMelodies();
    else if (destFolder == "/spurs") scanSpurs();
    else if (destFolder == "/contacts") scanContacts();
  }
}

void handleSaveText() {
  String path = urlDecode(server.arg("path"));
  String content = urlDecode(server.arg("content"));
  if (path == "") { server.send(400, "text/plain", "No path"); return; }
  if (!path.startsWith("/")) path = "/" + path;
  path.replace("..", "");
  int lastSlash = path.lastIndexOf('/');
  String folder = (lastSlash <= 0) ? "/" : path.substring(0, lastSlash);
  if (!SD.exists(folder.c_str())) SD.mkdir(folder.c_str());
  File f = SD.open(path.c_str(), FILE_WRITE);
  if (!f) { server.send(500, "text/plain", "Cannot open"); return; }
  f.print(content);
  f.close();
  if (path.startsWith("/contacts")) scanContacts();
  server.send(200, "text/plain", "OK");
}

// ================= ВВОД =================
void inHome(int dir,int press,int dial){ if(press==1){ menuIndex=0; drawMenu(); } }
void inMenu(int dir,int press,int dial){
  if(dir==1){ menuIndex--; if(menuIndex<0) menuIndex=MENU_ITEMS-1; beepClick(); drawMenu(); }
  if(dir==2){ menuIndex++; if(menuIndex>=MENU_ITEMS) menuIndex=0; beepClick(); drawMenu(); }
  if(press==1) enterMenu();
  if(press==2) drawHome();
}
void inSpurList(int dir,int press,int dial){
  if(dir==1){ spurIndex--; if(spurIndex<0) spurIndex=spurCount-1; beepClick(); drawSpurList(); }
  if(dir==2){ spurIndex++; if(spurIndex>=spurCount) spurIndex=0; beepClick(); drawSpurList(); }
  if(press==1 && spurCount>0){ loadSpurText(spurFiles[spurIndex]); drawSpurView(); }
  if(press==2) drawMenu();
}
void inSpurView(int dir,int press,int dial){
  if(dir==1){ spurLine--; if(spurLine<0) spurLine=0; beepClick(); drawSpurView(); }
  if(dir==2){ spurLine++; beepClick(); drawSpurView(); }
  if(press==2) drawSpurList();
}
void inContactList(int dir,int press,int dial){
  if(dir==1){ contactIndex--; if(contactIndex<0) contactIndex=contactCount-1; beepClick(); drawContactList(); }
  if(dir==2){ contactIndex++; if(contactIndex>=contactCount) contactIndex=0; beepClick(); drawContactList(); }
  if(press==1 && contactCount>0){ contactActionIndex=0; drawContactAction(); }
  if(press==2) drawMenu();
}
void inContactAction(int dir,int press,int dial){
  if(dir==1){ contactActionIndex--; if(contactActionIndex<0) contactActionIndex=CONTACT_ACTIONS-1; beepClick(); drawContactAction(); }
  if(dir==2){ contactActionIndex++; if(contactActionIndex>=CONTACT_ACTIONS) contactActionIndex=0; beepClick(); drawContactAction(); }
  if(press==1){
    if(contactActionIndex==0){
      pushEvent("CALL|" + contacts[contactIndex].number);
      beepOk();
      showPopup("Звоню...", contacts[contactIndex].number, 800);
    } else {
      smsNumber = contacts[contactIndex].number;
      beepClick(); drawSmsCompose();
    }
  }
  if(press==2) drawContactList();
}
void inControls(int dir,int press,int dial){
  if(dir==1){ controlsPage--; if(controlsPage<0) controlsPage=CONTROLS_PAGES-1; beepClick(); drawControls(); }
  if(dir==2){ controlsPage++; if(controlsPage>=CONTROLS_PAGES) controlsPage=0; beepClick(); drawControls(); }
  if(press==2) drawMenu();
}
void inSettings(int dir,int press,int dial){
  if(dir==1){ settingsIndex--; if(settingsIndex<0) settingsIndex=SETTINGS_ITEMS-1; beepClick(); drawSettings(); }
  if(dir==2){ settingsIndex++; if(settingsIndex>=SETTINGS_ITEMS) settingsIndex=0; beepClick(); drawSettings(); }
  if(dir==3 || dir==4){
    if(settingsIndex==0){ soundEnabled=!soundEnabled; prefs.putBool("sound",soundEnabled); }
    if(settingsIndex==1){ clickEnabled=!clickEnabled; prefs.putBool("clicks",clickEnabled); }
    if(settingsIndex==2){
      screenBrightness += (dir==4?32:-32);
      screenBrightness = constrain(screenBrightness,0,255);
      u8g2.setContrast(screenBrightness);
      prefs.putInt("bright",screenBrightness);
    }
    beepClick(); drawSettings();
  }
  if(press==2) drawMenu();
}
void inWifiMenu(int dir,int press,int dial){
  if(dir==1){ wifiMenuIndex--; if(wifiMenuIndex<0) wifiMenuIndex=0; beepClick(); drawWifiMenu(); }
  if(dir==2){ wifiMenuIndex++; if(wifiMenuIndex>0) wifiMenuIndex=0; beepClick(); drawWifiMenu(); }
  if(press==1){
    scanWifiNetworks(); wifiScanIndex=0; drawWifiScan();
  }
  if(press==2) drawMenu();
}
void inWifiScan(int dir,int press,int dial){
  if(dir==1){ wifiScanIndex--; if(wifiScanIndex<0) wifiScanIndex=wifiCount-1; beepClick(); drawWifiScan(); }
  if(dir==2){ wifiScanIndex++; if(wifiScanIndex>=wifiCount) wifiScanIndex=0; beepClick(); drawWifiScan(); }
  if(press==2) drawWifiMenu();
}
void inRadios(int dir,int press,int dial){
  if(press==1){
    if(dir==1){ drawRadiosChat(); }
    else if(dir==2){ drawRadiosDevices(); }
    else if(dir==3){ drawRadiosHistory(); }
  }
  if(press==2) drawMenu();
}
void inRadiosChat(int dir,int press,int dial){
  if(press==1){
    myPacket.deviceId = myDeviceId;
    myPacket.type = 0;
    memset(myPacket.text, 0, 64);
    strncpy(myPacket.text, "Hello!", 6);
    sendNrfPacket();
    int idx = chatCount % 100;
    memcpy(chatHistory[idx], "Hello!", 6);
    chatDevices[idx] = String(myDeviceId, HEX).substring(24);
    if (chatCount < 100) chatCount++;
    beepOk();
  }
  if(press==2) drawRadios();
}
void inRadiosDevices(int dir,int press,int dial){
  if(press==1){ jamDevices(); beepOk(); }
  if(press==2) drawRadios();
}
void inRadiosHistory(int dir,int press,int dial){
  if(press==1){ saveChatToSd(); }
  if(press==2) drawRadios();
}
void inSdMenu(int dir,int press,int dial){
  if(dir==1){ sdMenuIndex--; if(sdMenuIndex<0) sdMenuIndex=SD_MENU_ITEMS-1; beepClick(); drawSdMenu(); }
  if(dir==2){ sdMenuIndex++; if(sdMenuIndex>=SD_MENU_ITEMS) sdMenuIndex=0; beepClick(); drawSdMenu(); }
  if(press==1){
    if(sdMenuIndex==0){ scanSdPhotos(); sdPhotoIndex=0; drawSdPhotoList(); }
    else { scanSdMelodies(); sdMelodyIndex=0; drawSdMelodyList(); }
  }
  if(press==2) drawMenu();
}
void inSdPhotoList(int dir,int press,int dial){
  if(dir==1){ sdPhotoIndex=(sdPhotoIndex-1+max(1,sdPhotoCount))%max(1,sdPhotoCount); beepClick(); drawSdPhotoList(); }
  if(dir==2){ sdPhotoIndex=(sdPhotoIndex+1)%max(1,sdPhotoCount); beepClick(); drawSdPhotoList(); }
  if(press==1 && sdPhotoCount>0){ drawBmpFromSD(sdPhotos[sdPhotoIndex]); currentState=STATE_SD_PHOTO_VIEW; }
  if(press==2) drawSdMenu();
}
void inSdMelodyList(int dir,int press,int dial){
  if(dir==1){ sdMelodyIndex=(sdMelodyIndex-1+max(1,sdMelodyCount))%max(1,sdMelodyCount); beepClick(); drawSdMelodyList(); }
  if(dir==2){ sdMelodyIndex=(sdMelodyIndex+1)%max(1,sdMelodyCount); beepClick(); drawSdMelodyList(); }
  if(press==1 && sdMelodyCount>0) playMelodyFromSD(sdMelodies[sdMelodyIndex]);
  if(press==2) drawSdMenu();
}
void inSdPhotoView(int dir,int press,int dial){ if(press==2) drawSdPhotoList(); }
void inNotifications(int dir,int press,int dial){
  if(dir==1 && notifCount>0){ notifScroll=(notifScroll-1+notifCount)%notifCount; drawNotifications(); }
  if(dir==2 && notifCount>0){ notifScroll=(notifScroll+1)%notifCount; drawNotifications(); }
  if(press==2) drawMenu();
}
void inDialer(int dir,int press,int dial){
  if(dir==1){ keyRow--; if(keyRow<0) keyRow=3; beepClick(); drawDialer(); }
  if(dir==2){ keyRow++; if(keyRow>3) keyRow=0; beepClick(); drawDialer(); }
  if(dir==3){ keyCol--; if(keyCol<0) keyCol=2; beepClick(); drawDialer(); }
  if(dir==4){ keyCol++; if(keyCol>2) keyCol=0; beepClick(); drawDialer(); }
  if(press==1){ if(dialedNumber.length()<20){ dialedNumber+=keyChars[keyRow][keyCol]; beepClick(); drawDialer(); } }
  if(press==2){
    if(dialedNumber.length()>0){ dialedNumber.remove(dialedNumber.length()-1); beepClick(); drawDialer(); }
    else drawMenu();
  }
  if(dial==1 && dialedNumber.length()>0){
    pushEvent("CALL|" + dialedNumber);
    showPopup("Звоню...", dialedNumber, 1000);
    playMelody(melodyRing, 8);
  }
}
void inCalc(int dir,int press,int dial){
  if(dir==1){ calcRow--; if(calcRow<0) calcRow=4; beepClick(); drawCalc(); }
  if(dir==2){ calcRow++; if(calcRow>4) calcRow=0; beepClick(); drawCalc(); }
  if(dir==3){ calcCol--; if(calcCol<0) calcCol=3; beepClick(); drawCalc(); }
  if(dir==4){ calcCol++; if(calcCol>3) calcCol=0; beepClick(); drawCalc(); }
  if(press==1){
    String k = calcKeys[calcRow][calcCol];
    if(k=="="){ float v=evalExpr(calcExpr); calcResult = isnan(v)? "Ошибка" : String(v,2); }
    else if(k=="C"){ calcExpr=""; calcResult=""; }
    else if(k=="<"){ if(calcExpr.length()>0) calcExpr.remove(calcExpr.length()-1); }
    else if(k==">"||k=="OK"){ calcExpr=calcResult; }
    else calcExpr += k;
    beepClick(); drawCalc();
  }
  if(press==2) drawMenu();
}
void inRemote(int dir,int press,int dial){
  if(dir==1){ remoteIndex--; if(remoteIndex<0) remoteIndex=REMOTE_ITEMS-1; beepClick(); drawRemote(); }
  if(dir==2){ remoteIndex++; if(remoteIndex>=REMOTE_ITEMS) remoteIndex=0; beepClick(); drawRemote(); }
  if(press==1){
    switch(remoteIndex){
      case 0: pushEvent("MEDIA_PLAY_PAUSE"); break;
      case 1: pushEvent("MEDIA_NEXT"); break;
      case 2: pushEvent("MEDIA_PREV"); break;
      case 3: pushEvent("VOL_UP"); break;
      case 4: pushEvent("VOL_DOWN"); break;
      case 5: pushEvent("SILENT_TOGGLE"); break;
      case 6: pushEvent("FLASHLIGHT_TOGGLE"); break;
      case 7: pushEvent("VIBRATE"); break;
      case 8: {
        smsNumber = dialedNumber;
        if(smsNumber.length()==0) showPopup("Нет номера!", "Сначала набери", 1500);
        else { beepClick(); drawSmsCompose(); return; }
        break;
      }
      case 9: pushEvent("OPEN_CAMERA"); break;
      case 10: pushEvent("OPEN_VIDEO"); break;
    }
    beepOk();
    showPopup("Отправлено:", remoteNames[remoteIndex], 600);
  }
  if(press==2) drawMenu();
}
void inSmsCompose(int dir,int press,int dial){
  if(press==1){ phraseIndex=0; drawSmsPhrase(); }
  if(press==2) drawRemote();
}
void inSmsPhrase(int dir,int press,int dial){
  if(dir==1){ phraseIndex--; if(phraseIndex<0) phraseIndex=PHRASE_COUNT-1; beepClick(); drawSmsPhrase(); }
  if(dir==2){ phraseIndex++; if(phraseIndex>=PHRASE_COUNT) phraseIndex=0; beepClick(); drawSmsPhrase(); }
  if(press==1){
    pushEvent("SMS|" + smsNumber + "|" + smsPhrases[phraseIndex]);
    beepOk();
    showPopup("SMS готово:", smsPhrases[phraseIndex], 1500);
  }
  if(press==2) drawSmsCompose();
}
void inSnake(int dir,int press,int dial){
  if(dir==1 && direction!=2) direction=0;
  if(dir==2 && direction!=0) direction=2;
  if(dir==3 && direction!=1) direction=3;
  if(dir==4 && direction!=3) direction=1;
  if(press==1 && gameOver){ resetSnake(); drawSnake(); }
  if(press==2) drawMenu();
}
void inFlappy(int dir,int press,int dial){
  if(press==1 && !flapGameOver){ flapVel=FLAPPY_JUMP; beepClick(); }
  if(press==1 && flapGameOver){ resetFlappy(); drawFlappy(); }
  if(press==2) drawMenu();
}
void in2048(int dir,int press,int dial){
  if(dir>=1 && dir<=4){ move2048(dir); draw2048(); }
  if(press==2) drawMenu();
}
void inStopwatch(int dir,int press,int dial){
  if(press==1){
    if(stopwatchRunning) stopwatchRunning=false;
    else { stopwatchRunning=true; stopwatchStart=millis()-stopwatchStart; }
    drawStopwatch();
  }
  if(press==2) drawMenu();
}
void inClock(int dir,int press,int dial){ if(press==2) drawMenu(); }

typedef void (*InputHandler)(int,int,int);
InputHandler handlers[] = {
  inHome, inMenu, inSettings,
  inSnake, inFlappy, in2048,
  inClock, inStopwatch, inDialer,
  inCalc, inSdMenu, inSdPhotoList, inSdMelodyList,
  inSdPhotoView, inControls,
  inSpurList, inSpurView,
  inRemote, inSmsCompose, inSmsPhrase,
  inContactList, inContactAction,
  inWifiMenu, inWifiScan,
  inRadios, inRadiosChat, inRadiosDevices, inRadiosHistory
};

void handleInput(int dir, int press, int dialPress) {
  if (currentState < STATE_COUNT) handlers[currentState](dir, press, dialPress);
}

void enterMenu() {
  if (menuIndex == 0) { resetSnake(); drawSnake(); }
  else if (menuIndex == 1) { resetFlappy(); drawFlappy(); }
  else if (menuIndex == 2) { reset2048(); draw2048(); }
  else if (menuIndex == 3) drawClock();
  else if (menuIndex == 4) drawStopwatch();
  else if (menuIndex == 5) { dialedNumber = ""; keyRow = 3; keyCol = 1; drawDialer(); }
  else if (menuIndex == 6) { calcExpr = ""; calcResult = ""; calcRow = 0; calcCol = 0; drawCalc(); }
  else if (menuIndex == 7) { sdMenuIndex = 0; drawSdMenu(); }
  else if (menuIndex == 8) { scanContacts(); contactIndex = 0; drawContactList(); }
  else if (menuIndex == 9) { remoteIndex = 0; drawRemote(); }
  else if (menuIndex == 10) {
    pushEvent("FIND_PHONE");
    showPopup("Поиск...", "Телефон зазвонит", 1500);
    playMelody(melodyRing, 8);
  }
  else if (menuIndex == 11) { drawRadios(); }
  else if (menuIndex == 12) { settingsIndex = 0; drawSettings(); }
}

// ================= ВЕБ-ФАЙЛОВЫЙ МЕНЕДЖЕР =================
String urlEncode(const String& str) {
  String encoded = "";
  for (int i = 0; i < str.length(); i++) {
    char c = str.charAt(i);
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') encoded += c;
    else { char buf[4]; sprintf(buf, "%%%02X", (unsigned char)c); encoded += buf; }
  }
  return encoded;
}

String htmlEscape(const String& s) {
  String out = s;
  out.replace("&", "&amp;");
  out.replace("<", "&lt;");
  out.replace(">", "&gt;");
  out.replace("\"", "&quot;");
  return out;
}

void handleFileManager() {
  if (!sdReady) { server.send(200, "text/html; charset=utf-8", "<h1>SD не готов</h1>"); return; }
  String path = server.arg("path");
  if (path == "") path = "/";
  if (!path.startsWith("/")) path = "/" + path;
  path.replace("..", "");

  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<style>"
    "body{background:#1a1a2e;color:#e0e0e0;font-family:monospace;padding:10px;}"
    "a{color:#64b5f6;text-decoration:none;display:inline-block;padding:8px 0;}"
    ".file{display:flex;justify-content:space-between;align-items:center;padding:8px;border-bottom:1px solid #333;flex-wrap:wrap;gap:4px;}"
    ".btn{background:#2d2d44;color:#e0e0e0;border:1px solid #555;padding:4px 10px;border-radius:4px;cursor:pointer;margin-left:5px;text-decoration:none;display:inline-block;}"
    ".btn-green{background:#2d6a4f;}"
    ".btn-blue{background:#1f4068;}"
    ".name{flex:1;word-break:break-all;min-width:150px;}"
    "h2{margin:10px 0;border-bottom:1px solid #555;padding-bottom:5px;}"
    "textarea{width:100%;box-sizing:border-box;height:300px;background:#2d2d44;color:#e0e0e0;border:1px solid #555;padding:6px;font-family:monospace;font-size:13px;}"
    ".toolbar{margin:10px 0;display:flex;flex-wrap:wrap;gap:4px;}"
    "input[type=file]{background:#2d2d44;color:#e0e0e0;border:1px solid #555;padding:6px;border-radius:4px;}"
    "</style>"
    "<script>"
    "function renameFile(path){var n=prompt('Новое имя:');if(!n)return;var f=document.createElement('form');f.method='POST';f.action='/rename';var i1=document.createElement('input');i1.type='hidden';i1.name='old';i1.value=path;f.appendChild(i1);var i2=document.createElement('input');i2.type='hidden';i2.name='new';i2.value=n;f.appendChild(i2);document.body.appendChild(f);f.submit();}"
    "function deleteFile(path){if(!confirm('Удалить?'))return;var f=document.createElement('form');f.method='POST';f.action='/delete';var i=document.createElement('input');i.type='hidden';i.name='path';i.value=path;f.appendChild(i);document.body.appendChild(f);f.submit();}"
    "function newFile(dir){var n=prompt('Имя файла (напр. contacts.txt):');if(!n)return;var p=dir.endsWith('/')?dir+n:dir+'/'+n;saveText(p,'');}"
    "function saveText(path,content){var ta=document.getElementById('editor');var c=(typeof content==='string')?content:(ta?ta.value:'');var f=document.createElement('form');f.method='POST';f.action='/save_text';var i1=document.createElement('input');i1.type='hidden';i1.name='path';i1.value=path;f.appendChild(i1);var i2=document.createElement('input');i2.type='hidden';i2.name='content';i2.value=c;f.appendChild(i2);document.body.appendChild(f);f.submit();}"
    "function uploadFile(input,folder){var file=input.files[0];if(!file)return;var fd=new FormData();fd.append('file',file);var xhr=new XMLHttpRequest();xhr.open('POST','/sd_upload?path='+encodeURIComponent(folder));xhr.onload=function(){if(xhr.status==200){location.reload();}else{alert('Ошибка: '+xhr.status);}};xhr.send(fd);}"
    "</script></head><body>";

  html += "<h2>📁 " + htmlEscape(path) + "</h2>";
  if (path != "/") {
    int lastSlash = path.lastIndexOf('/');
    String parent = (lastSlash <= 0) ? "/" : path.substring(0, lastSlash);
    html += "<a href='/?path=" + urlEncode(parent) + "'>⬆ Назад</a><br>";
  }

  const char* dirs[] = {"/", "/photo", "/music", "/spurs", "/contacts"};
  const char* dirNames[] = {"Корень", "Фото", "Музыка", "Шпоры", "Контакты"};
  html += "<div class='toolbar'>";
  for (int i = 0; i < 5; i++)
    html += "<a class='btn' href='/?path=" + urlEncode(String(dirs[i])) + "'>" + dirNames[i] + "</a>";
  html += "<a class='btn btn-green' href='/reboot'>Перезагрузка</a>";
  html += "<button class='btn btn-blue' onclick=\"newFile('" + urlEncode(path) + "')\">+ Новый файл</button>";
  html += "<input type='file' onchange=\"uploadFile(this,'" + urlEncode(path) + "')\" style='max-width:200px;'/>";
  html += "</div>";

  File dir = SD.open(path);
  if (!dir) {
    html += "<p>Не могу открыть папку</p></body></html>";
    server.send(200, "text/html; charset=utf-8", html); return;
  }

  std::vector<String> fileNames;
  std::vector<bool> isDirs;
  while (true) {
    File e = dir.openNextFile();
    if (!e) break;
    fileNames.push_back(String(e.name()));
    isDirs.push_back(e.isDirectory());
    e.close();
  }
  dir.close();

  if (fileNames.empty()) html += "<p>Папка пуста</p>";
  else {
    html += "<div>";
    for (size_t i = 0; i < fileNames.size(); i++) {
      String fullPath = path;
      if (!fullPath.endsWith("/")) fullPath += "/";
      fullPath += fileNames[i];
      html += "<div class='file'>";
      if (isDirs[i]) {
        html += "<span class='name'>📁 <a href='/?path=" + urlEncode(fullPath) + "'>" + htmlEscape(fileNames[i]) + "</a></span>";
      } else {
        html += "<span class='name'>📄 " + htmlEscape(fileNames[i]) + "</span>";
        if (fileNames[i].endsWith(".txt") || fileNames[i].endsWith(".TXT"))
          html += "<a class='btn btn-blue' href='/?path=" + urlEncode(fullPath) + "'>✏ Ред.</a>";
        html += "<button class='btn' onclick=\"renameFile('" + fullPath + "')\">✏ Имя</button>";
        html += "<button class='btn' style='color:#ff8888;' onclick=\"deleteFile('" + fullPath + "')\">🗑 Удал.</button>";
      }
      html += "</div>";
    }
    html += "</div>";
  }

  if (path.endsWith(".txt") || path.endsWith(".TXT")) {
    File f = SD.open(path);
    String content = "";
    if (f) { while (f.available()) content += (char)f.read(); f.close(); }
    html += "<h2>✏ Редактор: " + htmlEscape(path) + "</h2>";
    html += "<textarea id='editor'>" + htmlEscape(content) + "</textarea><br>";
    html += "<button class='btn btn-green' onclick=\"saveText('" + path + "')\">💾 Сохранить</button> ";
    int ls = path.lastIndexOf('/');
    html += "<a class='btn' href='/?path=" + urlEncode((ls <= 0) ? "/" : path.substring(0, ls)) + "'>⬆ Назад</a>";
  }
  html += "</body></html>";
  server.send(200, "text/html; charset=utf-8", html);
}

void handleRename() {
  String oldPath = server.arg("old");
  String newName = server.arg("new");
  if (oldPath == "" || newName == "") { server.send(400, "text/plain", "Bad request"); return; }
  oldPath.replace("..", ""); newName.replace("..", "");
  if (!oldPath.startsWith("/")) oldPath = "/" + oldPath;
  int lastSlash = oldPath.lastIndexOf('/');
  String folder = (lastSlash <= 0) ? "/" : oldPath.substring(0, lastSlash);
  String newPath = folder + "/" + newName;
  if (SD.exists(newPath.c_str())) { server.send(400, "text/plain", "File exists"); return; }
  if (SD.rename(oldPath.c_str(), newPath.c_str())) {
    server.sendHeader("Location", "/?path=" + urlEncode(folder));
    server.send(303);
  } else server.send(500, "text/plain", "Rename failed");
}

void handleDelete() {
  String path = server.arg("path");
  if (path == "") { server.send(400, "text/plain", "Bad request"); return; }
  path.replace("..", "");
  if (!path.startsWith("/")) path = "/" + path;
  if (SD.remove(path.c_str())) {
    int lastSlash = path.lastIndexOf('/');
    String folder = (lastSlash <= 0) ? "/" : path.substring(0, lastSlash);
    server.sendHeader("Location", "/?path=" + urlEncode(folder));
    server.send(303);
  } else server.send(500, "text/plain", "Delete failed");
}

void handleChatSend() {
  String msg = server.arg("msg");
  if (msg.length() > 0) {
    myPacket.deviceId = myDeviceId;
    myPacket.type = 0;
    memset(myPacket.text, 0, 64);
    strncpy(myPacket.text, msg.c_str(), 63);
    sendNrfPacket();
    int idx = chatCount % 100;
    memcpy(chatHistory[idx], msg.c_str(), 63);
    chatDevices[idx] = String(myDeviceId, HEX).substring(24);
    if (chatCount < 100) chatCount++;
    saveChatToSd();
  }
  server.send(200, "text/plain", "OK");
}

void handleChatList() {
  String json = "[";
  for (int i = 0; i < chatCount; i++) {
    if (i > 0) json += ",";
    json += "{\"dev\":\"" + chatDevices[i] + "\",\"msg\":\"";
    String msg = String((char*)chatHistory[i]);
    msg.replace("\"", "\\\"");
    json += msg + "\"}";
  }
  json += "]";
  server.send(200, "application/json", json);
}

void handleChatClear() {
  chatCount = 0;
  chatDeviceCount = 0;
  server.send(200, "text/plain", "OK");
}

void handleFrame() {
  server.send(200, "text/plain", "OK");
}

// ================= WEB CHAT INTERFACE =================
void handleChatHistory() {
  String json = "{\"device\":\"" + String(myDeviceId, HEX) + "\",\"messages\":[";
  for (int i = 0; i < chatCount; i++) {
    if (i > 0) json += ",";
    json += "{\"dev\":\"" + chatDevices[i] + "\",\"msg\":\"";
    String msg = String((char*)chatHistory[i]);
    msg.replace("\"", "\\\"");
    msg.replace("\n", "\\n");
    msg.replace("\r", "");
    json += msg + "\"}";
  }
  json += "]}";
  server.send(200, "application/json; charset=utf-8", json);
}

void handleDeviceId() {
  String json = "{\"id\":\"" + String(myDeviceId, HEX) + "\"}";
  server.send(200, "application/json; charset=utf-8", json);
}

void handleChatPage() {
  String html = R"RAW(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP Badge Chat</title>
<style>
* { margin:0; padding:0; box-sizing:border-box; }
body { font-family:'Segoe UI',sans-serif; background:#0a0a1a; color:#e0e0e0; min-height:100vh; display:flex; flex-direction:column; }
.header { background:linear-gradient(135deg,#1a1a3e,#2d2d6e); padding:15px; text-align:center; border-bottom:2px solid #4a4aff; }
.header h1 { font-size:20px; color:#8888ff; }
.header .device-id { font-size:11px; color:#666; margin-top:4px; }
.chat-container { flex:1; overflow-y:auto; padding:10px; }
.message { margin:8px 0; padding:10px 14px; border-radius:12px; max-width:85%; word-wrap:break-word; animation:fadeIn 0.3s; }
@keyframes fadeIn { from{opacity:0;transform:translateY(10px)} to{opacity:1;transform:translateY(0)} }
.msg-incoming { background:#1a1a3e; border-left:3px solid #4a4aff; margin-right:auto; }
.msg-outgoing { background:#1a2e1a; border-right:3px solid #4aff4a; margin-left:auto; text-align:right; }
.msg-dev { font-size:10px; color:#888; margin-bottom:3px; }
.msg-text { font-size:14px; line-height:1.4; }
.msg-time { font-size:9px; color:#555; margin-top:3px; }
.input-area { background:#111122; padding:10px; border-top:1px solid #333; }
.input-row { display:flex; gap:8px; }
#msgInput { flex:1; padding:10px 14px; border:1px solid #333; border-radius:20px; background:#1a1a2e; color:#e0e0e0; font-size:14px; outline:none; }
#msgInput:focus { border-color:#4a4aff; }
#sendBtn { padding:10px 20px; border:none; border-radius:20px; background:linear-gradient(135deg,#4a4aff,#6a6aff); color:#fff; font-size:14px; font-weight:bold; cursor:pointer; }
#sendBtn:active { transform:scale(0.95); }
.status-bar { background:#0a0a1a; padding:6px 10px; font-size:11px; color:#666; text-align:center; border-top:1px solid #222; }
.status-dot { display:inline-block; width:8px; height:8px; border-radius:50%; margin-right:5px; }
.status-dot.online { background:#4aff4a; }
.status-dot.offline { background:#ff4a4a; }
.clear-btn { background:none; border:1px solid #ff4444; color:#ff4444; padding:4px 10px; border-radius:12px; cursor:pointer; font-size:10px; margin-top:5px; }
.clear-btn:hover { background:#ff4444; color:#fff; }
</style>
</head>
<body>
<div class="header">
  <h1>📡 ESP Badge Chat</h1>
  <div class="device-id" id="deviceId">Загрузка ID...</div>
  <button class="clear-btn" onclick="clearChat()">Очистить чат</button>
</div>
<div class="chat-container" id="chatContainer"></div>
<div class="input-area">
  <div class="input-row">
    <input type="text" id="msgInput" placeholder="Введите сообщение..." maxlength="60" onkeypress="if(event.key==='Enter')sendMessage()">
    <button id="sendBtn" onclick="sendMessage()">➤</button>
  </div>
</div>
<div class="status-bar">
  <span class="status-dot offline" id="statusDot"></span>
  <span id="statusText">Подключение...</span>
</div>

<script>
let myDeviceId = "";
let lastMsgCount = 0;
let lastMsgHash = "";

function generateHash(msgs) {
  let h = "";
  for (let i = msgs.length - Math.min(msgs.length, 20); i < msgs.length; i++) {
    h += msgs[i].dev + msgs[i].msg;
  }
  // Простой хеш
  for (let i = 0; i < h.length; i++) {
    let c = h.charCodeAt(i);
    lastMsgHash = ((lastMsgHash.charCodeAt(0)||0) * 31 + c).toString(16);
  }
}

async function loadDeviceId() {
  try {
    const r = await fetch("/device_id");
    const d = await r.json();
    myDeviceId = d.id;
    document.getElementById("deviceId").textContent = "ID: " + myDeviceId;
  } catch(e) {
    console.error("device_id error:", e);
  }
}

async function loadChat() {
  try {
    const r = await fetch("/chat_history");
    const data = await r.json();
    const msgs = data.messages;
    
    // Проверяем что сообщения реально изменились
    if (msgs.length === lastMsgCount && lastMsgCount > 0) return;
    lastMsgCount = msgs.length;
    
    const container = document.getElementById("chatContainer");
    
    // Добавляем только новые сообщения
    const existingCount = container.querySelectorAll(".message").length;
    const startIdx = Math.max(0, existingCount - msgs.length);
    
    for (let i = startIdx; i < msgs.length; i++) {
      const m = msgs[i];
      const div = document.createElement("div");
      div.className = "message " + (m.dev === myDeviceId ? "msg-outgoing" : "msg-incoming");
      
      const now = new Date();
      const time = now.getHours().toString().padStart(2,'0') + ":" + now.getMinutes().toString().padStart(2,'0');
      
      div.innerHTML = '<div class="msg-dev">' + escapeHtml(m.dev) + '</div>' +
                      '<div class="msg-text">' + escapeHtml(m.msg) + '</div>' +
                      '<div class="msg-time">' + time + '</div>';
      container.appendChild(div);
    }
    
    // Прокрутка вниз
    container.scrollTop = container.scrollHeight;
    updateStatus(true);
  } catch(e) {
    console.error("chat error:", e);
    updateStatus(false);
  }
}

function escapeHtml(s) {
  const d = document.createElement('div');
  d.textContent = s;
  return d.innerHTML;
}

function updateStatus(online) {
  document.getElementById("statusDot").className = "status-dot " + (online ? "online" : "offline");
  document.getElementById("statusText").textContent = online ? "Онлайн" : "Оффлайн";
}

async function sendMessage() {
  const input = document.getElementById("msgInput");
  const text = input.value.trim();
  if (!text) return;
  
  try {
    const body = "msg=" + encodeURIComponent(text);
    const r = await fetch("/chat_send", {
      method: "POST",
      headers: {"Content-Type": "application/x-www-form-urlencoded"},
      body: body
    });
    if (r.ok) {
      input.value = "";
      // Сразу показываем сообщение
      const container = document.getElementById("chatContainer");
      const div = document.createElement("div");
      div.className = "message msg-outgoing";
      const now = new Date();
      const time = now.getHours().toString().padStart(2,'0') + ":" + now.getMinutes().toString().padStart(2,'0');
      div.innerHTML = '<div class="msg-dev">' + escapeHtml(myDeviceId) + '</div>' +
                      '<div class="msg-text">' + escapeHtml(text) + '</div>' +
                      '<div class="msg-time">' + time + '</div>';
      container.appendChild(div);
      container.scrollTop = container.scrollHeight;
      lastMsgCount++;
      updateStatus(true);
    }
  } catch(e) {
    console.error("send error:", e);
  }
}

function clearChat() {
  if (!confirm("Очистить всю историю чата?")) return;
  const container = document.getElementById("chatContainer");
  container.innerHTML = "";
  lastMsgCount = 0;
  // Очищаем на ESP
  fetch("/chat_clear", { method: "POST" });
}

// Автообновление каждые 2 секунды
setInterval(loadChat, 2000);

// Загрузка при старте
loadDeviceId();
loadChat();
</script>
</body>
</html>
)RAW";
  server.send(200, "text/html; charset=utf-8", html);
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);
  Serial.println("=== MyBadge Start ===");
  delay(500); // даём Serial успеть инициализироваться
  
  // Кнопки
  pinMode(BTN_CALL, INPUT_PULLUP); pinMode(BTN_CANCEL, INPUT_PULLUP); pinMode(BTN_DIAL, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, LOW);
  analogSetAttenuation(ADC_11db); analogReadResolution(12);
  Serial.println("1. Pins OK");

  // Preferences
  prefs.begin("badge", false);
  buzzerPassive = prefs.getBool("bpass", true);
  soundEnabled = prefs.getBool("sound", true);
  clickEnabled = prefs.getBool("clicks", true);
  screenBrightness = prefs.getInt("bright", 255);
  Serial.println("2. Preferences OK");

  // Event queue
  initEventQueue();
  Serial.println("3. EventQueue OK");

  // NRF24L01 — инициализируем ДО SD, чтобы SPI не конфликтовал
  Serial.println("4. NRF24 init...");
  radio.begin();
  delay(50);
  radio.setDataRate(RF24_250KBPS);
  radio.setPALevel(RF24_PA_MIN);
  radio.openReadingPipe(1, 0xABCDABCDABCL);
  radio.startListening();
  delay(50);
  
  // Проверяем NRF24
  bool nrfPresent = radio.isChipConnected();
  Serial.print("NRF24 present: "); Serial.println(nrfPresent ? "YES" : "NO");
  
  // Отправляем тестовый пакет чтобы проверить
  myPacket.deviceId = myDeviceId;
  myPacket.type = 3;
  memset(myPacket.text, 0, 64);
  strncpy(myPacket.text, "BOOT", 5);
  radio.stopListening();
  sendNrfPacket();
  delay(10);
  radio.startListening();
  Serial.println("5. NRF24 OK");

  // SD Card — инициализируем после NRF24
  Serial.println("6. SD init...");
  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  delay(100);
  
  // Пробуем SD с разными настройками
  sdReady = SD.begin(SD_CS, SPI, 4000000, "/sd", 2);
  if (sdReady) {
    Serial.println("7. SD OK");
    if (!SD.exists("/contacts")) SD.mkdir("/contacts");
    if (!SD.exists("/chats")) SD.mkdir("/chats");
    if (!SD.exists("/photo")) SD.mkdir("/photo");
    if (!SD.exists("/music")) SD.mkdir("/music");
    if (!SD.exists("/spurs")) SD.mkdir("/spurs");
    
    // Проверяем содержимое
    File root = SD.open("/");
    Serial.print("SD root files: ");
    while (File f = root.openNextFile()) {
      Serial.print("  /"); Serial.print(f.name());
      Serial.print(" ("); Serial.print(f.size()); Serial.print(" bytes)");
      if (f.isDirectory()) Serial.print(" [DIR]");
      Serial.println();
      f.close();
    }
    root.close();
  } else {
    Serial.println("7. SD FAIL — пробуем с другим CS...");
    // Пробуем с другим подходом
    SPI.end();
    delay(100);
    SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    delay(100);
    sdReady = SD.begin(SD_CS);
    if (sdReady) Serial.println("7. SD OK (retry)");
    else Serial.println("7. SD FAIL (retry)");
  }

  // Загружаем чат с SD
  if (sdReady) {
    loadChatFromSd();
    Serial.print("8. Chat loaded: "); Serial.print(chatCount); Serial.println(" messages");
  }

  // OLED
  Serial.println("9. OLED init...");
  u8g2.begin();
  u8g2.setContrast(screenBrightness);
  u8g2.clearBuffer();
  u8g2.enableUTF8Print();
  u8g2.setFont(u8g2_font_unifont_t_cyrillic);
  u8g2.drawStr(20, 30, "MyBadge");
  u8g2.sendBuffer();
  Serial.println("10. OLED OK");

  // WiFi
  Serial.println("11. WiFi init...");
  WiFi.disconnect(true);
  delay(200);
  WiFi.softAP("MyBadge_WiFi", "12345678");
  delay(100);
  Serial.print("IP: "); Serial.println(WiFi.softAPIP());

  // Веб-роуты
  server.on("/text", handleText);
  server.on("/time", handleTime);
  server.on("/buzzer", handleBuzzer);
  server.on("/reboot", handleReboot);
  server.on("/melody", handleMelody);
  server.on("/check_events", handleCheckEvents);
  server.on("/ack_event", handleAckEvent);
  server.on("/notify", handleNotify);
  server.on("/notif_list", handleNotifList);
  server.on("/notif_clear", handleNotifClear);
  server.on("/sd_upload", HTTP_POST, []() { server.send(200, "text/plain", "OK"); }, handleSdUpload);
  server.on("/save_text", HTTP_POST, handleSaveText);
  server.on("/", handleFileManager);
  server.on("/rename", HTTP_POST, handleRename);
  server.on("/delete", HTTP_POST, handleDelete);
  
  server.on("/chat_send", HTTP_POST, handleChatSend);
  server.on("/chat_list", HTTP_GET, handleChatList);
  server.on("/chat_history", HTTP_GET, handleChatHistory);
  server.on("/device_id", HTTP_GET, handleDeviceId);
  server.on("/chat", HTTP_GET, handleChatPage);
  server.on("/chat_clear", HTTP_POST, handleChatClear);
  
  server.begin();
  Serial.println("12. WebServer OK");

  drawHome();
  Serial.println("=== SETUP COMPLETE - Ready! ===");
  Serial.print("SD: "); Serial.println(sdReady ? "OK" : "FAIL");
  Serial.print("NRF24: "); Serial.println(nrfPresent ? "OK" : "FAIL");
  Serial.print("Chat msgs: "); Serial.println(chatCount);
}

// ================= LOOP =================
void loop() {
  server.handleClient();
  readNrfPacket();
  tickPopup();
  if (popup.active) return;

  if (millis() - lastTimeUpdate >= 60000) {
    lastTimeUpdate = millis(); currentMinute++;
    if (currentMinute >= 60) { currentMinute = 0; currentHour++; }
    if (currentHour >= 24) { currentHour = 0; currentDay++; }
    if (currentState == STATE_HOME) drawHome();
    else if (currentState == STATE_CLOCK) drawClock();
  }

  static uint32_t lastJoyRead = 0; static bool joyArmed = true;
  if (millis() - lastJoyRead > JOY_DEBOUNCE_MS) {
    lastJoyRead = millis();
    int x = analogRead(JOY_X), y = analogRead(JOY_Y);
    int dir = 0;
    if (x < JOY_LOW) dir = 3; else if (x > JOY_HIGH) dir = 4;
    else if (y < JOY_LOW) dir = 1; else if (y > JOY_HIGH) dir = 2;
    if (dir == 0) joyArmed = true;
    else if (joyArmed) { handleInput(dir, 0, 0); joyArmed = false; }
  }

  static bool lastSw = false; static uint32_t lastSwTime = 0;
  bool sw = (digitalRead(BTN_DIAL) == LOW);
  if (sw && !lastSw && millis() - lastSwTime > 50) {
    lastSwTime = millis();
    if (currentState == STATE_DIALER) handleInput(0, 0, 1);
    else handleInput(0, 1, 0);
  }
  lastSw = sw;

  static bool lC=false, lX=false;
  bool c = !digitalRead(BTN_CALL), cx = !digitalRead(BTN_CANCEL);
  if (c && !lC) handleInput(0,1,0);
  if (cx && !lX) handleInput(0,2,0);
  lC=c; lX=cx;

  if (currentState == STATE_SNAKE && !gameOver) moveSnake();
  if (currentState == STATE_FLAPPY) updateFlappy();
  if (currentState == STATE_STOPWATCH && stopwatchRunning) {
    static unsigned long lastUpd = 0;
    if (millis() - lastUpd > 200) { lastUpd = millis(); drawStopwatch(); }
  }

  // NRF24L01 отправка статуса
  if (millis() - lastNrfSend > 500) {
    lastNrfSend = millis();
    myPacket.deviceId = myDeviceId;
    myPacket.type = 3;
    memset(myPacket.text, 0, 64);
    strncpy(myPacket.text, "STATUS", 6);
    sendNrfPacket();
  }
}