#include "timeHelpers.h"

//--------------------------------------------------
// Returns true if the given UTC epoch is inside US Central Daylight Time
bool isChicagoDST(unsigned long utc_epoch)
{
    static const int8_t dst_month[13] = {
        /*N.A.*/ -1, /*Jan*/ -1, /*Feb*/ -1, /*Mar*/ 0,
        /*Apr*/ 1, /*May*/ 1, /*Jun*/ 1, /*Jul*/ 1, /*Aug*/ 1,
        /*Sep*/ 1, /*Oct*/ 1, /*Nov*/ 0, /*Dec*/ -1};
    

    // DST-check cache
    static int dst_Mar_Year = -1;
    static int dst_Nov_Year = -1;
    static int dst_Mar_2ndSunday = 0;
    static int dst_Nov_1stSunday = 0;

    time_t raw = utc_epoch;
    struct tm *utc = gmtime(&raw);
    if (!utc)
        return false;

    int year = utc->tm_year + 1900;
    int month = utc->tm_mon + 1; // 1-12

    int8_t month_type = dst_month[month];
    if (month_type == -1)
        return false;
    if (month_type == 1)
        return true;

    // Transition months only
    int day = utc->tm_mday;
    int hour = utc->tm_hour;

    if (month == 3)
    {
        if (dst_Mar_Year != year)
        {
            struct tm mar1 = {0};
            mar1.tm_year = year - 1900;
            mar1.tm_mon = 2; // March
            mar1.tm_mday = 1;
            mktime(&mar1);

            dst_Mar_2ndSunday = (mar1.tm_wday == 0) ? 8 : 14 - mar1.tm_wday;
            dst_Mar_Year = year;
        }

        if (day > dst_Mar_2ndSunday)
            return true;
        if (day == dst_Mar_2ndSunday && hour >= 8)
            return true; // 02:00 CST = 08:00 UTC
        return false;
    }

    if (month == 11)
    {
        if (dst_Nov_Year != year)
        {
            struct tm nov1 = {0};
            nov1.tm_year = year - 1900;
            nov1.tm_mon = 10; // November
            nov1.tm_mday = 1;
            mktime(&nov1);

            dst_Nov_1stSunday = (nov1.tm_wday == 0) ? 1 : 7 - nov1.tm_wday;
            dst_Nov_Year = year;
        }

        if (day < dst_Nov_1stSunday)
            return true;
        if (day == dst_Nov_1stSunday && hour < 7)
            return true; // 02:00 CDT = 07:00 UTC
        return false;
    }

    return false; // unreachable
}

//--------------------------------------------------
// Returns the correct Chicago offset in seconds (negative)
long getChicagoOffsetSeconds(unsigned long utc_epoch)
{
    return isChicagoDST(utc_epoch) ? -5L * 3600 : -6L * 3600;
}

//--------------------------------------------------
// RTC / NTP SUPPORT
//--------------------------------------------------

long makeDateStamp(const RTCTime &t)
{
    return (long)t.getYear() * 10000L + (long)Month2int(t.getMonth()) * 100L + (long)t.getDayOfMonth();
}
