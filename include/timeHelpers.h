#ifndef TIME_HELPERS_H
#define TIME_HELPERS_H

//#include <Arduino.h>
#include <RTC.h> // UNO R4 built-in RTC
//#include <r_rtc.h>

// Returns true if the given UTC epoch is inside US Central Daylight Time
bool isChicagoDST(unsigned long utcEpoch);

// Returns the correct Chicago offset in seconds (negative)
long getChicagoOffsetSeconds(unsigned long utcEpoch);

long makeDateStamp(const RTCTime &t);

#endif
