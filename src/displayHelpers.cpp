#include "displayHelpers.h"

//------------------------------------------------
// Helper: draw a simple battery icon at (0,y) with level 0‑100%
void drawBatteryIcon(Adafruit_SSD1306 &display, int y, float voltage, uint8_t levelPercent)
{
    // Draw outline
    display.drawRect(0, y + 0, 60, 15, WHITE);
    display.drawRect(60, y + 2, 2, 11, WHITE);

    int barWidth = map(levelPercent, 0, 100, 0, 58); // min/max width in pixels

    if (barWidth > 0)
    {
        display.fillRect(1, y + 1, barWidth, 13, WHITE);
    }
    else
    {
        display.drawLine(1, y + 1, 58, y + 13, WHITE);
        display.drawLine(1, y + 13, 58, y + 1, WHITE);
    }

    // Show voltage text below the icon (right‑aligned)
    display.setTextSize(2);
    display.setTextColor(WHITE);
    display.setCursor(65, y + 0);
    display.print(voltage);
}

//------------------------------------------------
// Helper: draw a WiFi signal strength icon at (0,y) based on RSSI dBm (-40 … -100)
void drawRSSI(Adafruit_SSD1306 &display, int y, long rssiDbm)
{
    char rssiBuffer[10];
    int ip_written = snprintf(rssiBuffer, 10, "RSSI %ld", rssiDbm);

    display.setTextSize(2);
    display.setTextColor(WHITE);
    display.setCursor(0, y);
    display.print(rssiBuffer);
    display.setTextSize(1);
    display.setCursor(ip_written * 12 + 1, y + 7);
    display.print("dBm");
}

//------------------------------------------------
// Helper: draw client status (SET / TRIPPED / WAITING) with timestamp
void drawClientStatus(Adafruit_SSD1306 &display, int y, const char *state, RTC_Client &t)
{
    // State text
    display.setTextSize(2);
    display.setCursor(0, y);
    if (strcmp(state, "TRIPPED") == 0)
    {
        display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    }
    else
    {
        display.setTextColor(WHITE);
    }
    display.print(state);

    display.setTextSize(1);
    display.setCursor(display.getCursorX() + 1, y + 7);
    display.setTextColor(WHITE);

    // Timestamp (HH:MM:SS)
    char buf[16];

#if defined(RTC_ZERO_H)
    snprintf(buf, sizeof(buf), "%02d:%02d", t.getHours(), t.getMinutes());
#elif defined(ARDUINO_REAL_TIME_CLOCK)
    snprintf(buf, sizeof(buf), "%02d:%02d", t.getHour(), t.getMinutes());
#else
    strncpy(buf, "**:**", sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
#endif

    display.print(buf);
}

//------------------------------------------------
// Helper: draw IP address at (0,y)
// Display format: "IP: xxx.xxx.xxx.xxx"
void drawIPAddress(Adafruit_SSD1306 &display, int y, IPAddress &ipAddress)
{
    char ipBuffer[22];
    int ip_written = snprintf(ipBuffer, sizeof(ipBuffer), "IP: %s", ipAddress.toString().c_str());
    int padding = (126 - ip_written*6) / 2; // approximate pixel padding for center alignment based on 6 pixel monspaced characters
    
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(padding + 1, y+7);
    display.print("IP: ");
    display.print(ipAddress);
}
