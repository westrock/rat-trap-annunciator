#ifndef DISPLAY_HELPERS_H
#define DISPLAY_HELPERS_H

#include <Adafruit_GFX.h>     // Core graphics library
#include <Adafruit_SSD1306.h> // OLED driver
#include <RTC.h>              // UNO R4 built-in RTC

#if defined(RTC_ZERO_H)
#define RTC_Client RTCZero
#elif defined(ARDUINO_REAL_TIME_CLOCK)
#define RTC_Client RTCTime
#else
// Neither detected
#endif

void drawBatteryIcon(Adafruit_SSD1306 &display, int y, float voltage, uint8_t levelPercent);
void drawRSSI(Adafruit_SSD1306 &display, int y, long rssiDbm);
void drawClientStatus(Adafruit_SSD1306 &display, int y, const char *state, RTC_Client &t);
void drawIPAddress(Adafruit_SSD1306 &display, int y, IPAddress &ipAddress);

#endif