// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// EPW weather files (card 40D), read from the public format description in the EnergyPlus "Auxiliary Programs"
// documentation: eight header lines (LOCATION first: city, state, country, source, WMO number, latitude, longitude,
// time zone, elevation), then one comma-separated line a record: year, month, day, hour (1-24, the hour ending then,
// local standard time), minute, data source flags, dry bulb (C), dew point (C), relative humidity (%), pressure (Pa),
// extraterrestrial horizontal, extraterrestrial direct normal, horizontal infrared, global horizontal, direct normal,
// diffuse horizontal radiation (Wh/m2 over the hour), four illuminance fields, wind direction (degrees), wind speed (m/s),
// total and opaque sky cover ... Missing values are written as 9999 (radiation), 99.9 (temperature), 999 (humidity,
// wind) and 999999 (pressure).

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace sfenv {

struct EpwRecord {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
    double dryBulb = 0, dewPoint = 0, humidity = 0, pressure = 0;
    double globalHorizontal = 0, directNormal = 0, diffuseHorizontal = 0;
    double windDirection = 0, windSpeed = 0, skyCover = 0;
};

struct Epw {
    std::string city, state, country, source, wmo;
    double latitude = 0, longitude = 0, timeZone = 0, elevation = 0;
    std::vector<EpwRecord> records;
    int missing = 0;  // fields that were the "missing" marker (given as 0)
};

inline std::vector<std::string> splitCsv(const std::string& line)
{
    std::vector<std::string> f;
    std::string cur;
    for (char c : line) {
        if (c == ',') f.push_back(cur), cur.clear();
        else if (c != '\r' && c != '\n') cur += c;
    }
    f.push_back(cur);
    return f;
}

inline bool number(const std::string& s, double& out)
{
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    while (end && (*end == ' ' || *end == '\t')) ++end;
    return end && *end == 0 && std::isfinite(out);
}

// Reads an EPW file; false and `why` when it is not one. At most `maxBytes` are read (a bigger file is refused).
inline bool readEpw(const std::string& path, Epw& epw, std::string& why, long long maxBytes = 64LL * 1024 * 1024)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return why = "could not open " + path, false;
    f.seekg(0, std::ios::end);
    const long long size = static_cast<long long>(f.tellg());
    if (size < 0 || size > maxBytes) return why = "the file is larger than 64 MB; it is not an EPW weather file", false;
    f.seekg(0);
    std::string line;
    int lineNo = 0;
    bool located = false;
    while (std::getline(f, line)) {
        ++lineNo;
        const std::vector<std::string> v = splitCsv(line);
        if (v.empty()) continue;
        if (v[0] == "LOCATION") {
            if (v.size() < 10) return why = "the LOCATION line has fewer than 10 fields", false;
            epw.city = v[1], epw.state = v[2], epw.country = v[3], epw.source = v[4], epw.wmo = v[5];
            if (!number(v[6], epw.latitude) || !number(v[7], epw.longitude) || !number(v[8], epw.timeZone) || !number(v[9], epw.elevation))
                return why = "the LOCATION line's latitude, longitude, time zone or elevation is not a number", false;
            if (epw.latitude < -90 || epw.latitude > 90 || epw.longitude < -180 || epw.longitude > 180 || epw.timeZone < -14 || epw.timeZone > 14)
                return why = "the LOCATION line's latitude, longitude or time zone is out of range", false;
            located = true;
            continue;
        }
        if (lineNo <= 8 || v.size() < 22) continue;  // the other header lines
        double n[23] = {};
        for (int i = 0; i < 23 && i < int(v.size()); ++i)
            if (i != 5 && !number(v[i], n[i])) n[i] = 0;
        EpwRecord r;
        r.year = int(n[0]), r.month = int(n[1]), r.day = int(n[2]), r.hour = int(n[3]), r.minute = int(n[4]);
        if (r.month < 1 || r.month > 12 || r.day < 1 || r.day > 31 || r.hour < 0 || r.hour > 24)
            return why = "line " + std::to_string(lineNo) + ": the month, day or hour is out of range", false;
        auto field = [&](int i, double missingAt, double& out) {
            out = n[i];
            if (out >= missingAt) out = 0, ++epw.missing;
        };
        field(6, 99.9, r.dryBulb), field(7, 99.9, r.dewPoint), field(8, 999, r.humidity), field(9, 999999, r.pressure);
        field(13, 9999, r.globalHorizontal), field(14, 9999, r.directNormal), field(15, 9999, r.diffuseHorizontal);
        field(20, 999, r.windDirection), field(21, 999, r.windSpeed);
        if (v.size() > 22) field(22, 99, r.skyCover);
        r.globalHorizontal = std::max(0.0, r.globalHorizontal), r.directNormal = std::max(0.0, r.directNormal), r.diffuseHorizontal = std::max(0.0, r.diffuseHorizontal);
        epw.records.push_back(r);
        if (epw.records.size() > 8784u * 60u) return why = "more than a year of one-minute records", false;
    }
    if (!located) return why = "no LOCATION line: not an EPW weather file", false;
    if (epw.records.empty()) return why = "no hourly records", false;
    return true;
}

}  // namespace sfenv
