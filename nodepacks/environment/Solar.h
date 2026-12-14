// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Sun position for the Environment node pack (card 40D). Own code written from the published equations: the NOAA
// Global Monitoring Laboratory's solar calculator equations, which follow Jean Meeus, "Astronomical Algorithms"
// (2nd ed., 1998), chapters 7 (Julian day), 25 (low-accuracy solar coordinates) and 28 (equation of time), with NOAA's
// approximate atmospheric refraction correction. Accuracy: about 0.01 degrees for years 1800-2100.

#include <cmath>

namespace sfenv {

constexpr double kPi = 3.14159265358979323846;
inline double rad(double d) { return d * kPi / 180.0; }
inline double deg(double r) { return r * 180.0 / kPi; }
inline double wrap360(double a)
{
    a = std::fmod(a, 360.0);
    return a < 0 ? a + 360.0 : a;
}

inline bool leapYear(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
inline int daysInMonth(int y, int m)
{
    static const int d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leapYear(y) ? 29 : d[(m - 1) % 12];
}

// Julian day at 0h UT of a Gregorian calendar date (Meeus 7.1), plus `hourUT` hours (may be negative or past 24).
inline double julianDay(int year, int month, int day, double hourUT)
{
    int y = year, m = month;
    if (m <= 2) y -= 1, m += 12;
    const double a = std::floor(y / 100.0);
    const double b = 2 - a + std::floor(a / 4.0);
    return std::floor(365.25 * (y + 4716)) + std::floor(30.6001 * (m + 1)) + day + b - 1524.5 + hourUT / 24.0;
}

struct SunPosition {
    double altitude = 0;     // degrees above the horizon (refraction applied when asked)
    double azimuth = 0;      // degrees clockwise from north
    double zenith = 0;       // 90 - altitude
    double declination = 0;  // degrees
    double equationOfTime = 0;  // minutes
    double hourAngle = 0;    // degrees
    // Unit vector towards the sun: x east, y north, z up.
    double x = 0, y = 0, z = 0;
};

// The sun seen from (latitude, longitude: degrees, east and north positive) at a local standard time (hours, 0-24, of
// the given date) in a time zone (hours east of UTC: -7 for US Mountain Standard Time).
inline SunPosition sunAtJulianDay(double jd, double latitude, double longitude, double timeZone, double localHour, bool refraction)
{
    SunPosition s;
    const double jc = (jd - 2451545.0) / 36525.0;  // Julian centuries from J2000.0
    const double l0 = wrap360(280.46646 + jc * (36000.76983 + jc * 0.0003032));  // geometric mean longitude
    const double m = 357.52911 + jc * (35999.05029 - 0.0001537 * jc);           // mean anomaly
    const double e = 0.016708634 - jc * (0.000042037 + 0.0000001267 * jc);       // orbit eccentricity
    const double c = std::sin(rad(m)) * (1.914602 - jc * (0.004817 + 0.000014 * jc)) + std::sin(rad(2 * m)) * (0.019993 - 0.000101 * jc) +
                     std::sin(rad(3 * m)) * 0.000289;  // equation of the centre
    const double trueLong = l0 + c;
    const double omega = 125.04 - 1934.136 * jc;
    const double appLong = trueLong - 0.00569 - 0.00478 * std::sin(rad(omega));
    const double meanObliq = 23.0 + (26.0 + (21.448 - jc * (46.815 + jc * (0.00059 - jc * 0.001813))) / 60.0) / 60.0;
    const double obliq = meanObliq + 0.00256 * std::cos(rad(omega));
    s.declination = deg(std::asin(std::sin(rad(obliq)) * std::sin(rad(appLong))));
    const double yy = std::pow(std::tan(rad(obliq / 2)), 2);
    s.equationOfTime = 4 * deg(yy * std::sin(2 * rad(l0)) - 2 * e * std::sin(rad(m)) + 4 * e * yy * std::sin(rad(m)) * std::cos(2 * rad(l0)) -
                               0.5 * yy * yy * std::sin(4 * rad(l0)) - 1.25 * e * e * std::sin(2 * rad(m)));
    double tst = std::fmod(localHour * 60.0 + s.equationOfTime + 4 * longitude - 60 * timeZone, 1440.0);  // true solar time, minutes
    if (tst < 0) tst += 1440.0;
    s.hourAngle = tst / 4 < 0 ? tst / 4 + 180 : tst / 4 - 180;
    const double lat = rad(latitude), dec = rad(s.declination);
    double cz = std::sin(lat) * std::sin(dec) + std::cos(lat) * std::cos(dec) * std::cos(rad(s.hourAngle));
    cz = std::fmax(-1.0, std::fmin(1.0, cz));
    const double zen = deg(std::acos(cz));
    double az;
    {
        const double den = std::cos(lat) * std::sin(rad(zen));
        double a = den == 0 ? 0 : ((std::sin(lat) * std::cos(rad(zen))) - std::sin(dec)) / den;
        a = std::fmax(-1.0, std::fmin(1.0, a));
        az = s.hourAngle > 0 ? wrap360(deg(std::acos(a)) + 180) : wrap360(540 - deg(std::acos(a)));
    }
    double elev = 90 - zen;
    if (refraction) {
        double r = 0;
        const double te = std::tan(rad(elev));
        if (elev > 85) r = 0;
        else if (elev > 5) r = 58.1 / te - 0.07 / std::pow(te, 3) + 0.000086 / std::pow(te, 5);
        else if (elev > -0.575) r = 1735 + elev * (-518.2 + elev * (103.4 + elev * (-12.79 + elev * 0.711)));
        else r = -20.772 / te;
        elev += r / 3600.0;
    }
    s.altitude = elev;
    s.zenith = 90 - elev;
    s.azimuth = az;
    const double ca = std::cos(rad(elev));
    s.x = ca * std::sin(rad(az));
    s.y = ca * std::cos(rad(az));
    s.z = std::sin(rad(elev));
    return s;
}

inline SunPosition sunPosition(double latitude, double longitude, double timeZone, int year, int month, int day, double localHour, bool refraction = true)
{
    const double jd = julianDay(year, month, day, localHour - timeZone);
    return sunAtJulianDay(jd, latitude, longitude, timeZone, localHour, refraction);
}

// Day of year (1 ...) to month and day.
inline void monthDay(int year, int dayOfYear, int& month, int& day)
{
    month = 1;
    while (month < 12 && dayOfYear > daysInMonth(year, month)) dayOfYear -= daysInMonth(year, month), ++month;
    day = dayOfYear;
}
inline int dayOfYear(int year, int month, int day)
{
    int n = day;
    for (int m = 1; m < month; ++m) n += daysInMonth(year, m);
    return n;
}

}  // namespace sfenv
