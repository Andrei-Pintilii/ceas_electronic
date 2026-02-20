#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <RTClib.h>
#include <DHT.h>
#include <EEPROM.h>

// ---------------------- CONFIG: Enable features stepwise -----------------
const bool ENABLE_CLOCK = true;   // core - must be true
const bool ENABLE_ALARM = false;   // flip to true to enable alarm features
const bool ENABLE_TEMP  = false;   // flip to true to enable temperature menu
// -------------------------------------------------------------------------

// Pins
#define DHT_PIN      2
#define BTN_INC      3  // Increase value
#define BTN_DEC      4  // Decrease value
#define BTN_NEXT     5  // Next main menu
#define BTN_NAV      6  // Navigate within current menu (cycle fields)
#define BUZZER_PIN   7  // passive buzzer

// OLED config
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// RTC
RTC_DS3231 rtc;

// DHT
#if defined(DHT_PIN)
  // Use DHT11 (blue one) - change to DHT22 if you have it
  #define DHTTYPE DHT11
  DHT dht(DHT_PIN, DHTTYPE);
#endif

// EEPROM addresses
const int EE_ALARM_H = 0;
const int EE_ALARM_M = 1;
const int EE_ALARM_EN = 2;
const int EE_24H     = 3;

// Menus
enum MainMenu { MENU_CLOCK = 0, MENU_ALARM = 1, MENU_ANALOG = 2, MENU_TEMP = 3 };
int menuCount = 4;
int currentMenu = MENU_CLOCK; // start on clock

// Edit field indexes per menu
enum ClockField { CF_HOUR=0, CF_MIN, CF_SEC, CF_DAY, CF_MONTH, CF_YEAR, CF_AMPM, CF_COUNT };
int clockFieldIndex = 0;
enum AlarmField { AF_HOUR=0, AF_MIN, AF_AMPM, AF_COUNT };
int alarmFieldIndex = 0;

// ------------------ State variables -------------------
bool is24Hour = true; // default (loaded from EEPROM)
bool alarmEnabled = false;
int alarmHour = 7;
int alarmMinute = 0;

// melody (non-blocking player)
const int melodyNotes[] = { 659, 659, 0, 659, 0, 523, 659, 0, 784 }; // small riff
const unsigned int melodyDurations[] = { 150,150,80,150,80,150,150,80,300 };
const int MELODY_LEN = sizeof(melodyNotes)/sizeof(melodyNotes[0]);
int melodyIndex = 0;
unsigned long melodyLastMillis = 0;
bool melodyPlaying = false;

// alarm ringing state
bool alarmRinging = false;
unsigned long alarmStartMillis = 0;
const unsigned long ALARM_MAX_MS = 3UL*60UL*1000UL; // auto-stop after 3 minutes

// debounce
unsigned long lastBtnMillis = 0;
const unsigned long DEBOUNCE_MS = 180;

// Helper for reading buttons with simple debounce
bool btnPressed(int pin) {
  if (digitalRead(pin) == LOW) {
    unsigned long t = millis();
    if (t - lastBtnMillis > DEBOUNCE_MS) {
      lastBtnMillis = t;
      return true;
    }
  }
  return false;
}

// ----------------- Utility: Save/Load prefs ----------------
void savePrefs() {
  EEPROM.update(EE_ALARM_H, (byte)alarmHour);
  EEPROM.update(EE_ALARM_M, (byte)alarmMinute);
  EEPROM.update(EE_ALARM_EN, alarmEnabled ? 1 : 0);
  EEPROM.update(EE_24H, is24Hour ? 1 : 0);
}
void loadPrefs() {
  byte ah = EEPROM.read(EE_ALARM_H);
  byte am = EEPROM.read(EE_ALARM_M);
  byte aen = EEPROM.read(EE_ALARM_EN);
  byte h24 = EEPROM.read(EE_24H);
  if (ah <= 23) alarmHour = ah;
  if (am <= 59) alarmMinute = am;
  alarmEnabled = (aen == 1);
  is24Hour = (h24 == 1);
}

// ----------------- RTC sync helpers --------------------
// Write a new DateTime to RTC (when user edits time/date)
void rtcSet(DateTime dt) {
  rtc.adjust(dt);
}

// ----------------- Drawing helpers ---------------------
void drawHeader(const char* title) {
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0,0);
  display.print(title);
  display.drawFastHLine(0, 10, SCREEN_WIDTH, SSD1306_WHITE);
}

void drawCenteredText(const char* txt, int y, int size=2) {
  display.setTextSize(size);
  int16_t x1,y1; uint16_t w,h;
  display.getTextBounds(txt, 0, 0, &x1, &y1, &w, &h);
  display.setCursor((SCREEN_WIDTH-w)/2, y);
  display.print(txt);
}

// Convert RTC DateTime to fields for editing
void dtToFields(DateTime dt, int &yr, int &mo, int &dy, int &hr, int &mi, int &se) {
  yr = dt.year();
  mo = dt.month();
  dy = dt.day();
  hr = dt.hour();
  mi = dt.minute();
  se = dt.second();
}

// ----------------- Analog clock drawing -----------------
void drawAnalogClock(int hour, int minute, int second) {
  int cx = 64, cy = 36, r = 26;
  display.drawCircle(cx, cy, r, SSD1306_WHITE);
  // draw ticks
  for (int angle=0; angle<360; angle+=30) {
    float a = radians(angle);
    int x1 = cx + (r-2) * sin(a);
    int y1 = cy - (r-2) * cos(a);
    int x2 = cx + (r) * sin(a);
    int y2 = cy - (r) * cos(a);
    display.drawLine(x1,y1,x2,y2, SSD1306_WHITE);
  }
  // hour hand
  float hourAngle = ((hour % 12) + minute / 60.0) * 30.0;
  float ha = radians(hourAngle);
  int hx = cx + (int)((r-12) * sin(ha));
  int hy = cy - (int)((r-12) * cos(ha));
  display.drawLine(cx,cy,hx,hy, SSD1306_WHITE);
  // minute hand
  float ma = radians((minute + second/60.0) * 6.0);
  int mx = cx + (int)((r-6) * sin(ma));
  int my = cy - (int)((r-6) * cos(ma));
  display.drawLine(cx,cy,mx,my, SSD1306_WHITE);
  // second hand
  float sa = radians(second * 6.0);
  int sx = cx + (int)((r-3) * sin(sa));
  int sy = cy - (int)((r-3) * cos(sa));
  display.drawLine(cx,cy,sx,sy, SSD1306_WHITE);
}

// ----------------- Weather icon choice -----------------
void drawWeatherIcon(float t, float h) {
  int x = 5, y = 18;
  if (isnan(t) || isnan(h)) {
    display.setCursor(x, y);
    display.setTextSize(1);
    display.print("--");
    return;
  }
  if (t < 5) {
    display.drawRect(x, y, 24, 16, SSD1306_WHITE);
    display.setCursor(x+2, y+18); display.setTextSize(1); display.print("* *");
  } else if (t < 18) {
    if (h > 75) {
      display.drawRect(x, y, 24, 16, SSD1306_WHITE);
      display.setCursor(x+2, y+18); display.setTextSize(1); display.print("///");
    } else {
      display.drawRect(x, y+2, 24, 12, SSD1306_WHITE);
    }
  } else {
    if (h < 60) {
      display.fillCircle(x+12, y+8, 6, SSD1306_WHITE);
    } else {
      display.fillCircle(x+10, y+6, 5, SSD1306_WHITE);
      display.drawRect(x+12, y+10, 10, 6, SSD1306_WHITE);
    }
  }
}

// ----------------- Melody player (non-blocking) -----------------
void melodyStart() {
  melodyIndex = 0;
  melodyLastMillis = millis();
  melodyPlaying = true;
}
void melodyStop() {
  noTone(BUZZER_PIN);
  melodyPlaying = false;
}
void melodyLoop() {
  if (!melodyPlaying) return;
  unsigned long now = millis();
  if (melodyIndex >= MELODY_LEN) {
    melodyIndex = 0;
  }
  if (now - melodyLastMillis >= melodyDurations[melodyIndex]) {
    melodyLastMillis = now;
    int note = melodyNotes[melodyIndex];
    if (note > 0) tone(BUZZER_PIN, note);
    else noTone(BUZZER_PIN);
    melodyIndex++;
  }
}

// ----------------- Alarm handling -----------------
void alarmStart() {
  if (alarmRinging) return;
  alarmRinging = true;
  alarmStartMillis = millis();
  melodyStart();
}
void alarmStop() {
  alarmRinging = false;
  melodyStop();
  noTone(BUZZER_PIN);
}

// ----------------- Display pages -----------------
void showClockPage() {
  DateTime now = rtc.now();
  display.clearDisplay();
  drawHeader("CLOCK");
  int hh = now.hour();
  int mm = now.minute();
  int ss = now.second();
  char buf[16];
  int shownH = hh;
  String ampm = "";
  if (!is24Hour) {
    if (hh == 0) { shownH = 12; ampm = " AM"; }
    else if (hh == 12) { shownH = 12; ampm = " PM"; }
    else if (hh > 12) { shownH = hh - 12; ampm = " PM"; }
    else ampm = " AM";
  }
  sprintf(buf, "%02d:%02d:%02d", shownH, mm, ss);
  display.setTextSize(2);
  display.setCursor(6, 14);
  display.print(buf);
  if (!is24Hour) {
    display.setTextSize(1);
    display.setCursor(6 + 6*6* (strlen(buf)/3), 34); // rough
    display.print(ampm);
  }
  char datebuf[24];
  const char* days[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
  int w = now.dayOfTheWeek();
  sprintf(datebuf, "%s %02d/%02d/%04d", days[w], now.day(), now.month(), now.year());
  display.setTextSize(1);
  display.setCursor(6, 48);
  display.print(datebuf);
  drawAnalogClock(hh, mm, ss);
  display.display();
}

void showAlarmPage(bool editing=false) {
  display.clearDisplay();
  drawHeader("ALARM");
  display.drawRect(6, 14, 18, 18, SSD1306_WHITE);
  display.setCursor(10, 18); display.setTextSize(1); display.print("BELL");
  char abuf[8];
  int ah = alarmHour;
  int am = alarmMinute;
  int shownH = ah;
  String ampm = "";
  if (!is24Hour) {
    if (ah == 0) { shownH = 12; ampm = " AM"; }
    else if (ah == 12) { shownH = 12; ampm = " PM"; }
    else if (ah > 12) { shownH = ah - 12; ampm = " PM"; }
    else ampm = " AM";
  }
  sprintf(abuf, "%02d:%02d", shownH, am);
  display.setTextSize(2);
  display.setCursor(36, 18);
  display.print(abuf);
  if (!is24Hour) {
    display.setTextSize(1);
    display.setCursor(36 + 12*6, 40);
    display.print(ampm);
  }
  display.setTextSize(1);
  display.setCursor(6, 46);
  display.print(alarmEnabled ? "ENABLED" : "DISABLED");
  display.setCursor(86, 46);
  display.print("Edit:");
  if (editing) display.print(" YES"); else display.print(" NO");
  display.display();
}

void showAnalogOnlyPage() {
  display.clearDisplay();
  drawHeader("ANALOG CLOCK");
  DateTime now = rtc.now();
  drawAnalogClock(now.hour(), now.minute(), now.second());
  display.display();
}

void showTempPage() {
  display.clearDisplay();
  drawHeader("TEMP / HUM");
  float t = NAN, h = NAN;
  #if defined(DHT_PIN)
    t = dht.readTemperature();
    h = dht.readHumidity();
  #endif
  drawWeatherIcon(t,h);
  display.setTextSize(2);
  display.setCursor(48, 20);
  if (!isnan(t)) {
    display.print(t,1); display.print(" C");
  } else {
    display.print("--.- C");
  }
  display.setTextSize(1);
  display.setCursor(48, 46);
  if (!isnan(h)) { display.print("Hum: "); display.print(h,0); display.print("%"); }
  else display.print("Hum: -- %");
  display.display();
}

// ----------------- Editing helpers -----------------
int clampInt(int v, int lo, int hi) { if (v<lo) return lo; if (v>hi) return hi; return v; }

// Edit clock routine - press NEXT to exit (writes to RTC)
void editClock() {
  DateTime now = rtc.now();
  int y,m,d,h,mi,s;
  dtToFields(now, y,m,d,h,mi,s);
  int field = CF_HOUR;
  while (true) {
    display.clearDisplay();
    drawHeader("EDIT CLOCK");
    display.setTextSize(1);
    display.setCursor(6,12);
    display.print("Field: ");
    const char* fldNames[CF_COUNT] = { "HOUR","MIN","SEC","DAY","MON","YEAR","AM/PM" };
    display.print(fldNames[field]);
    display.setTextSize(2);
    char buf[32];
    sprintf(buf, "%02d:%02d:%02d", h, mi, s);
    display.setCursor(6,26); display.print(buf);
    display.setTextSize(1);
    char datebuf[24];
    sprintf(datebuf, "%02d/%02d/%04d", d,m,y);
    display.setCursor(6,52); display.print(datebuf);
    display.display();

    if (btnPressed(BTN_NAV)) {
      field = (field + 1) % CF_COUNT;
      delay(120);
    }

    if (btnPressed(BTN_INC)) {
      switch (field) {
        case CF_HOUR: h = (h+1) % 24; break;
        case CF_MIN: mi = (mi+1) % 60; break;
        case CF_SEC: s = (s+1) % 60; break;
        case CF_DAY: {
          int mdays = 31;
          if (m==4||m==6||m==9||m==11) mdays = 30;
          else if (m==2) {
            bool leap = ((y%4==0 && y%100!=0) || (y%400==0));
            mdays = leap ? 29 : 28;
          }
          d = d % mdays + 1;
        } break;
        case CF_MONTH: m = m % 12 + 1; break;
        case CF_YEAR: y = clampInt(y+1, 2000, 2099); break;
        case CF_AMPM:
          // NEW BEHAVIOR: toggle 12/24 mode when INC pressed on AM/PM field
          is24Hour = !is24Hour;
          savePrefs();
          break;
      }
      delay(120);
    }

    if (btnPressed(BTN_DEC)) {
      switch (field) {
        case CF_HOUR: h = (h+23) % 24; break;
        case CF_MIN: mi = (mi+59) % 60; break;
        case CF_SEC: s = (s+59) % 60; break;
        case CF_DAY: {
          int mdays = 31;
          if (m==4||m==6||m==9||m==11) mdays = 30;
          else if (m==2) {
            bool leap = ((y%4==0 && y%100!=0) || (y%400==0));
            mdays = leap ? 29 : 28;
          }
          d = (d + mdays - 2) % mdays + 1;
        } break;
        case CF_MONTH: m = (m+10) % 12 + 1; break;
        case CF_YEAR: y = clampInt(y-1, 2000, 2099); break;
        case CF_AMPM:
          // NEW BEHAVIOR: toggle 12/24 mode when DEC pressed on AM/PM field
          is24Hour = !is24Hour;
          savePrefs();
          break;
      }
      delay(120);
    }

    if (btnPressed(BTN_NEXT)) {
      DateTime newdt(y,m,d,h,mi,s);
      rtcSet(newdt);
      break;
    }
    delay(30);
  }
}

// Edit alarm fields (hour/min/am) - press NEXT to exit and save to EEPROM
void editAlarm() {
  int field = AF_HOUR;
  while (true) {
    display.clearDisplay();
    drawHeader("EDIT ALARM");
    display.setTextSize(1);
    display.setCursor(6,12);
    display.print("Field: ");
    const char* fldNames[AF_COUNT] = { "HOUR","MIN","AM/PM" };
    display.print(fldNames[field]);
    char abuf[8];
    int shownH = alarmHour;
    if (!is24Hour) {
      if (alarmHour==0) shownH = 12;
      else if (alarmHour>12) shownH = alarmHour-12;
    }
    sprintf(abuf, "%02d:%02d", shownH, alarmMinute);
    display.setTextSize(2);
    display.setCursor(36, 24); display.print(abuf);
    display.setTextSize(1);
    display.setCursor(6,52);
    display.print(alarmEnabled ? "ENABLED" : "DISABLED");
    display.display();

    if (btnPressed(BTN_NAV)) {
      field = (field + 1) % AF_COUNT; delay(120);
    }
    if (btnPressed(BTN_INC)) {
      if (field == AF_HOUR) alarmHour = (alarmHour + 1) % 24;
      else if (field == AF_MIN) alarmMinute = (alarmMinute + 1) % 60;
      else if (field == AF_AMPM) {
        if (!is24Hour) { if (alarmHour>=12) alarmHour -= 12; else alarmHour += 12; }
      }
      delay(120);
    }
    if (btnPressed(BTN_DEC)) {
      if (field == AF_HOUR) alarmHour = (alarmHour + 23) % 24;
      else if (field == AF_MIN) alarmMinute = (alarmMinute + 59) % 60;
      else if (field == AF_AMPM) {
        if (!is24Hour) { if (alarmHour>=12) alarmHour -= 12; else alarmHour += 12; }
      }
      delay(120);
    }
    if (btnPressed(BTN_NEXT)) {
      savePrefs();
      break;
    }
    delay(30);
  }
}

// ----------------- Setup -----------------
void setup() {
  pinMode(BTN_INC, INPUT_PULLUP);
  pinMode(BTN_DEC, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);
  pinMode(BTN_NAV, INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  Serial.begin(115200);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("SSD1306 failed");
    while (1);
  }
  display.clearDisplay();
  display.display();

  if (!rtc.begin()) {
    Serial.println("Couldn't find RTC");
  } else {
    if (rtc.lostPower()) {
      rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
    }
  }

  #if defined(DHT_PIN)
    dht.begin();
  #endif

  loadPrefs();
}

// ----------------- Main loop -----------------
unsigned long lastDisplayMillis = 0;
void loop() {
  if (alarmRinging) {
    melodyLoop();
    if (btnPressed(BTN_INC) || btnPressed(BTN_DEC) || btnPressed(BTN_NEXT) || btnPressed(BTN_NAV)) {
      alarmStop();
    }
    if (millis() - alarmStartMillis > ALARM_MAX_MS) alarmStop();
  }

  if (btnPressed(BTN_NEXT)) {
    currentMenu = (currentMenu + 1) % menuCount;
  }

  if (btnPressed(BTN_NAV)) {
    if (currentMenu == MENU_CLOCK && ENABLE_CLOCK) {
      editClock();
    } else if (currentMenu == MENU_ALARM && ENABLE_ALARM) {
      editAlarm();
    }
  }

  if (btnPressed(BTN_INC)) {
    if (currentMenu == MENU_ALARM && ENABLE_ALARM) {
      alarmEnabled = !alarmEnabled;
      savePrefs();
    }
  }
  if (btnPressed(BTN_DEC)) {
    if (currentMenu == MENU_CLOCK && ENABLE_CLOCK) {
      is24Hour = !is24Hour;
      savePrefs();
    }
  }

  if (ENABLE_ALARM && alarmEnabled && !alarmRinging) {
    DateTime now = rtc.now();
    if (now.hour() == alarmHour && now.minute() == alarmMinute && now.second() == 0) {
      alarmStartMillis = millis();
      alarmStart();
    }
  }

  if (millis() - lastDisplayMillis > 120) {
    lastDisplayMillis = millis();
    if (currentMenu == MENU_CLOCK && ENABLE_CLOCK) {
      showClockPage();
    } else if (currentMenu == MENU_ALARM && ENABLE_ALARM) {
      showAlarmPage(false);
    } else if (currentMenu == MENU_ANALOG && ENABLE_CLOCK) {
      showAnalogOnlyPage();
    } else if (currentMenu == MENU_TEMP && ENABLE_TEMP) {
      showTempPage();
    } else {
      display.clearDisplay();
      drawHeader("NO PAGE");
      display.display();
    }
  }

  melodyLoop();
  delay(10);
}
