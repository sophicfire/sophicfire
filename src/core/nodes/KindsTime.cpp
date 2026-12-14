// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card L, time (docs/commands/maths_sets_nodes.md): dates and time spans. There is no date value: a date is
// text "2026-11-18 09:30:00" (sorts as text in time order), a time span text "hh:mm:ss". Days are counted on the
// proleptic Gregorian calendar with our own day arithmetic (no time zones, no leap seconds).
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsMathsSets.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {
using namespace kindlib;

constexpr double kDay = 86400.0;

// Days since 1970-01-01 of a date, and back (the usual era-of-400-years arithmetic).
long long daysFrom(long long y, long long m, long long d)
{
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const long long yoe = y - era * 400;
    const long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
void civil(long long z, long long& y, long long& m, long long& d)
{
    z += 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const long long doe = z - era * 146097;
    const long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long long mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp + (mp < 10 ? 3 : -9);
    y = yoe + era * 400 + (m <= 2);
}
int monthDays(long long y, long long m)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return m == 2 && leap ? 29 : days[m - 1];
}

// "ss" or "ss.fff" (up to millisecond, trailing zeros dropped).
std::string secondsText(double s)
{
    const long long ms = std::llround(s * 1000);
    char buf[32];
    if (ms % 1000 == 0) std::snprintf(buf, sizeof buf, "%02lld", ms / 1000);
    else {
        std::snprintf(buf, sizeof buf, "%02lld.%03lld", ms / 1000, ms % 1000);
        std::string t = buf;
        while (t.back() == '0') t.pop_back();
        return t;
    }
    return buf;
}

// Whole numbers and a last part that may have decimals, split at `sep`.
bool parts(const std::string& t, char sep, std::vector<double>& out)
{
    out.clear();
    size_t s = 0;
    while (true) {
        const size_t c = t.find(sep, s);
        const std::string p = t.substr(s, c == std::string::npos ? std::string::npos : c - s);
        const auto v = readNumber(p);
        if (p.empty() || !v) return false;
        out.push_back(*v);
        if (c == std::string::npos) return true;
        s = c + 1;
    }
}

bool dateIn(const Data& d, double& t, std::string& error)
{
    const std::string s = words(d);
    const auto v = readDate(s);
    if (!v) {
        error = tr("\"%1\" is not a date; write it like 2026-11-18 09:30:00.", s);
        return false;
    }
    t = *v;
    return true;
}

// A date or a time span (Date Range and Interpolate Date take either); `span` says which it was.
bool momentIn(const Data& d, double& t, bool& span, std::string& error)
{
    const std::string s = words(d);
    if (const auto v = readDate(s)) {
        t = *v, span = false;
        return true;
    }
    if (const auto v = readSpan(s)) {
        t = *v, span = true;
        return true;
    }
    error = tr("\"%1\" is not a date (2026-11-18 09:30:00) or a time span (01:30:00).", s);
    return false;
}

NodeKind said(NodeKind k, const char* description)
{
    addKindDescription(k.key, description);
    return k;
}

std::vector<NodeKind> makeTimeKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("time.date", "Construct Date", "Time");
        k.inputs = {in("Year", Type::Integer, integer(2026)), in("Month", Type::Integer, integer(1)), in("Day", Type::Integer, integer(1)),
                    in("Hour", Type::Integer, integer(0)), in("Minute", Type::Integer, integer(0)), in("Second", Type::Number, num(0))};
        k.outputs = {out("Date", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long y = integerOf(a.in[0]), m = integerOf(a.in[1]), d = integerOf(a.in[2]);
            const long long h = integerOf(a.in[3]), mi = integerOf(a.in[4]);
            const double s = number(a.in[5]);
            if (y < 1 || y > 9999 || m < 1 || m > 12 || d < 1 || d > monthDays(y, m)) {
                error = tr("There is no such day.");
                return false;
            }
            if (h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s >= 60) {
                error = tr("Hour is 0 to 23, Minute 0 to 59, Second 0 to under 60.");
                return false;
            }
            a.out[0].push_back(Value::text(dateText(double(daysFrom(y, m, d)) * kDay + double(h * 3600 + mi * 60) + s)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A date and time written as text: 2026-11-18 09:30:00")));
    }
    {
        NodeKind k = kind("time.deconstruct", "Deconstruct Date", "Time");
        k.inputs = {in("Date", Type::Text, text("2026-11-18 09:30:00"))};
        k.outputs = {out("Year", Type::Integer), out("Month", Type::Integer), out("Day", Type::Integer), out("Hour", Type::Integer),
                     out("Minute", Type::Integer), out("Second", Type::Number), out("Weekday", Type::Integer), out("Day of Year", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            double t = 0;
            if (!dateIn(a.in[0], t, error)) return false;
            const long long days = (long long)std::floor(t / kDay);
            const double rest = t - double(days) * kDay;
            long long y, m, d;
            civil(days, y, m, d);
            const long long secs = (long long)std::floor(rest);
            a.out[0].push_back(Value::integer(y));
            a.out[1].push_back(Value::integer(m));
            a.out[2].push_back(Value::integer(d));
            a.out[3].push_back(Value::integer(secs / 3600));
            a.out[4].push_back(Value::integer(secs / 60 % 60));
            a.out[5].push_back(Value::number(rest - double(secs / 60 * 60)));
            // 1970-01-01 was a Thursday; Monday is 1, Sunday 7.
            a.out[6].push_back(Value::integer(((days % 7 + 7) % 7 + 3) % 7 + 1));
            a.out[7].push_back(Value::integer(days - daysFrom(y, 1, 1) + 1));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A date's year, month, day, hour, minute and second, its weekday (Monday 1) and day of the year")));
    }
    {
        NodeKind k = kind("time.time", "Construct Time", "Time");
        k.inputs = {in("Hour", Type::Integer, integer(0)), in("Minute", Type::Integer, integer(0)), in("Second", Type::Number, num(0))};
        k.outputs = {out("Time", Type::Text)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::text(spanText(double(integerOf(a.in[0]) * 3600 + integerOf(a.in[1]) * 60) + number(a.in[2]))));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A time span written as text: hh:mm:ss")));
    }
    {
        NodeKind k = kind("time.smooth", "Construct Smooth Time", "Time");
        k.inputs = {in("Days", Type::Number, num(0)), in("Hours", Type::Number, num(0)), in("Minutes", Type::Number, num(0)), in("Seconds", Type::Number, num(0))};
        k.outputs = {out("Time", Type::Text), out("Seconds", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double s = number(a.in[0]) * kDay + number(a.in[1]) * 3600 + number(a.in[2]) * 60 + number(a.in[3]);
            if (!finite(s, error)) return false;
            a.out[0].push_back(Value::text(spanText(s)));
            a.out[1].push_back(Value::number(s));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A time span from days, hours, minutes and seconds that may have decimals")));
    }
    {
        NodeKind k = kind("time.combine", "Combine Date and Time", "Time");
        k.inputs = {in("Date", Type::Text, text("2026-11-18")), in("Time", Type::Text, text("09:30:00"))};
        k.outputs = {out("Date", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            double t = 0;
            if (!dateIn(a.in[0], t, error)) return false;
            const auto s = readSpan(words(a.in[1]));
            if (!s) {
                error = tr("\"%1\" is not a time span; write it like 09:30:00.", words(a.in[1]));
                return false;
            }
            // The date's day, then the span on from its midnight.
            a.out[0].push_back(Value::text(dateText(std::floor(t / kDay) * kDay + *s)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A date's day at a time of day (the time span counted from midnight)")));
    }
    {
        NodeKind k = kind("time.add", "Add Time", "Time");
        k.inputs = {in("Date", Type::Text, text("2026-11-18 09:30:00")), in("Time", Type::Text, text("01:00:00"))};
        k.outputs = {out("Date", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            double t = 0;
            if (!dateIn(a.in[0], t, error)) return false;
            const auto s = readSpan(words(a.in[1]));
            if (!s) {
                error = tr("\"%1\" is not a time span; write it like 09:30:00.", words(a.in[1]));
                return false;
            }
            a.out[0].push_back(Value::text(dateText(t + *s)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A date moved on by a time span (back with a negative one)")));
    }
    {
        NodeKind k = kind("time.between", "Time Between", "Time");
        k.inputs = {in("A", Type::Text, text("2026-01-01")), in("B", Type::Text, text("2026-11-18"))};
        k.outputs = {out("Time", Type::Text), out("Days", Type::Number), out("Seconds", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            double x = 0, y = 0;
            bool sx = false, sy = false;
            if (!momentIn(a.in[0], x, sx, error) || !momentIn(a.in[1], y, sy, error)) return false;
            a.out[0].push_back(Value::text(spanText(y - x)));
            a.out[1].push_back(Value::number((y - x) / kDay));
            a.out[2].push_back(Value::number(y - x));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "How long from A to B: as a time span, in days and in seconds")));
    }
    {
        NodeKind k = kind("time.range", "Date Range", "Time");
        k.inputs = {in("Start", Type::Text, text("2026-01-01")), in("End", Type::Text, text("2026-12-31")), in("Count", Type::Integer, integer(12))};
        k.outputs = {out("Dates", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            double x = 0, y = 0;
            bool sx = false, sy = false;
            if (!momentIn(a.in[0], x, sx, error) || !momentIn(a.in[1], y, sy, error)) return false;
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 100000) {
                error = tr("Count must be between 1 and 100000.");
                return false;
            }
            for (long long i = 0; i < n; ++i) {
                const double t = n == 1 ? x : x + (y - x) * double(i) / double(n - 1);
                a.out[0].push_back(Value::text(sx && sy ? spanText(t) : dateText(t)));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Count dates (or time spans) evenly from Start to End, both ends included")));
    }
    {
        NodeKind k = kind("time.interpolate", "Interpolate Date", "Time");
        k.inputs = {in("A", Type::Text, text("2026-01-01")), in("B", Type::Text, text("2026-12-31")), in("Parameter", Type::Number, num(0.5))};
        k.outputs = {out("Date", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            double x = 0, y = 0;
            bool sx = false, sy = false;
            if (!momentIn(a.in[0], x, sx, error) || !momentIn(a.in[1], y, sy, error)) return false;
            const double t = x + (y - x) * number(a.in[2]);
            a.out[0].push_back(Value::text(sx && sy ? spanText(t) : dateText(t)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The date (or time span) at Parameter between A (0) and B (1)")));
    }
    return ks;
}

[[maybe_unused]] const bool kTimeAdded = addKindSource(makeTimeKinds);

}  // namespace

std::optional<double> readDate(const std::string& raw)
{
    std::string t = raw;
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.erase(t.begin());
    const size_t cut = t.find_first_of(" T");
    std::vector<double> d, h;
    if (!parts(t.substr(0, cut), '-', d) || d.size() != 3) return std::nullopt;
    for (double x : d)
        if (x != std::floor(x)) return std::nullopt;
    const long long y = (long long)d[0], m = (long long)d[1], dd = (long long)d[2];
    if (y < 1 || y > 9999 || m < 1 || m > 12 || dd < 1 || dd > monthDays(y, m)) return std::nullopt;
    double secs = 0;
    if (cut != std::string::npos) {
        std::string rest = t.substr(cut + 1);
        while (!rest.empty() && rest.front() == ' ') rest.erase(rest.begin());
        if (!parts(rest, ':', h) || h.size() < 2 || h.size() > 3) return std::nullopt;
        if (h[0] != std::floor(h[0]) || h[1] != std::floor(h[1]) || h[0] < 0 || h[0] > 23 || h[1] < 0 || h[1] > 59) return std::nullopt;
        const double s = h.size() == 3 ? h[2] : 0;
        if (s < 0 || s >= 60) return std::nullopt;
        secs = h[0] * 3600 + h[1] * 60 + s;
    }
    return double(daysFrom(y, m, dd)) * kDay + secs;
}

std::string dateText(double seconds)
{
    const double ms = std::round(seconds * 1000) / 1000;
    const long long days = (long long)std::floor(ms / kDay);
    const double rest = ms - double(days) * kDay;
    long long y, m, d;
    civil(days, y, m, d);
    const long long whole = (long long)std::floor(rest + 1e-9);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04lld-%02lld-%02lld %02lld:%02lld:", y, m, d, whole / 3600, whole / 60 % 60);
    return buf + secondsText(rest - double(whole / 60 * 60));
}

std::optional<double> readSpan(const std::string& raw)
{
    std::string t = raw;
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.erase(t.begin());
    if (t.find(':') == std::string::npos) return readNumber(t);  // plain seconds
    const bool negative = !t.empty() && t[0] == '-';
    if (negative) t.erase(t.begin());
    std::vector<double> h;
    if (!parts(t, ':', h) || h.size() < 2 || h.size() > 3) return std::nullopt;
    for (double x : h)
        if (x < 0) return std::nullopt;
    const double s = h[0] * 3600 + h[1] * 60 + (h.size() == 3 ? h[2] : 0);
    return negative ? -s : s;
}

std::string spanText(double seconds)
{
    const bool negative = seconds < 0;
    const double s = std::round(std::abs(seconds) * 1000) / 1000;
    const long long whole = (long long)std::floor(s + 1e-9);
    char buf[48];
    std::snprintf(buf, sizeof buf, "%s%02lld:%02lld:", negative ? "-" : "", whole / 3600, whole / 60 % 60);
    return buf + secondsText(s - double(whole / 60 * 60));
}

}  // namespace dn::nodes
