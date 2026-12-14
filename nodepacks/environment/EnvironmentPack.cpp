// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Environment node pack (card 40D, docs/commands/nodes.md, "环境分析包"): sun position and sun path, shadows,
// sunlight hours, solar radiation from EPW weather data, and sight lines. Built as a native node pack against
// include/sophicfire/NodePlugin.h only (no app headers), so it doubles as the example of how a pack is written.
//
// Conventions: x east, y north, z up (North turns north anticlockwise from +y, in degrees). Times are local standard
// time. EPW records are hourly; record h covers the hour ending at h:00, so the sun is taken at its middle (h - 0.5).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "Epw.h"
#include "Rays.h"
#include "Solar.h"
#include "DiagramKinds.h"
#include "WindKinds.h"
#include "sophicfire/NodePlugin.h"

using namespace sfenv;

namespace {

const SfHost* g_host = nullptr;

// ---------------------------------------------------------------- reading inputs, giving outputs

double num(const SfInput* in, uint32_t i, size_t k = 0)
{
    if (k >= in[i].count) return NAN;
    const SfValue& v = in[i].values[k];
    switch (v.type) {
    case SF_NUMBER: return v.num[0];
    case SF_INTEGER:
    case SF_BOOLEAN: return double(v.integer);
    default: return NAN;
    }
}
long long integer(const SfInput* in, uint32_t i, long long fallback)
{
    const double d = num(in, i);
    return std::isfinite(d) ? (long long)std::llround(std::clamp(d, -1e15, 1e15)) : fallback;
}
bool point(const SfInput* in, uint32_t i, size_t k, V3& p)
{
    if (k >= in[i].count) return false;
    const SfValue& v = in[i].values[k];
    if (v.type != SF_POINT && v.type != SF_VECTOR) return false;
    p = {v.num[0], v.num[1], v.num[2]};
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
std::string text(const SfInput* in, uint32_t i)
{
    if (!in[i].count || in[i].values[0].type != SF_TEXT || !in[i].values[0].text) return {};
    return in[i].values[0].text;
}

int fail(SfRun* run, const std::string& why)
{
    g_host->fail(run, why.c_str());
    return 0;
}
bool stopped(SfRun* run) { return g_host->stopped(run) != 0; }

void emitNumber(SfRun* run, uint32_t o, double d)
{
    SfValue v{};
    v.type = SF_NUMBER, v.num[0] = d;
    g_host->emit(run, o, &v);
}
void emitInteger(SfRun* run, uint32_t o, long long i)
{
    SfValue v{};
    v.type = SF_INTEGER, v.integer = i;
    g_host->emit(run, o, &v);
}
void emitBoolean(SfRun* run, uint32_t o, bool b)
{
    SfValue v{};
    v.type = SF_BOOLEAN, v.integer = b ? 1 : 0;
    g_host->emit(run, o, &v);
}
void emitText(SfRun* run, uint32_t o, const std::string& s)
{
    SfValue v{};
    v.type = SF_TEXT, v.text = s.c_str();
    g_host->emit(run, o, &v);
}
void emitVec(SfRun* run, uint32_t o, V3 p, int32_t type)
{
    SfValue v{};
    v.type = type, v.num[0] = p.x, v.num[1] = p.y, v.num[2] = p.z;
    g_host->emit(run, o, &v);
}
void emitPolyline(SfRun* run, uint32_t o, const std::vector<V3>& pts, bool closed)
{
    if (pts.size() < 2) return;
    std::vector<double> xyz;
    xyz.reserve(pts.size() * 3);
    for (const V3& p : pts) xyz.insert(xyz.end(), {p.x, p.y, p.z});
    SfValue v{};
    v.type = SF_POLYLINE, v.integer = closed ? 1 : 0, v.points = xyz.data(), v.point_count = pts.size();
    g_host->emit(run, o, &v);
}

// ---------------------------------------------------------------- meshes

struct Mesh {
    std::vector<V3> v;
    std::vector<std::array<int32_t, 4>> f;
};

bool readMesh(const SfValue& in, Mesh& m)
{
    if (in.type != SF_MESH || !in.points || !in.faces) return false;
    m.v.resize(in.point_count);
    for (size_t i = 0; i < in.point_count; ++i) {
        m.v[i] = {in.points[3 * i], in.points[3 * i + 1], in.points[3 * i + 2]};
        if (!std::isfinite(m.v[i].x) || !std::isfinite(m.v[i].y) || !std::isfinite(m.v[i].z)) return false;  // 40G
    }
    m.f.resize(in.face_count);
    for (size_t i = 0; i < in.face_count; ++i) {
        for (int k = 0; k < 4; ++k) {
            m.f[i][k] = in.faces[4 * i + k];
            if (m.f[i][k] < 0 || size_t(m.f[i][k]) >= in.point_count) return false;
        }
    }
    return true;
}

void addTris(const Mesh& m, std::vector<Tri>& out)
{
    for (const auto& f : m.f) {
        out.push_back({m.v[f[0]], m.v[f[1]], m.v[f[2]]});
        if (f[2] != f[3]) out.push_back({m.v[f[0]], m.v[f[2]], m.v[f[3]]});
    }
}

struct Face {
    V3 centre, normal;
    double area = 0;
};
Face faceOf(const Mesh& m, const std::array<int32_t, 4>& f)
{
    const int n = f[2] == f[3] ? 3 : 4;
    Face out;
    V3 nn{};
    for (int i = 0; i < n; ++i) {
        const V3 a = m.v[f[i]], b = m.v[f[(i + 1) % n]];
        nn = nn + V3{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};  // Newell
        out.centre = out.centre + a;
    }
    out.centre = out.centre * (1.0 / n);
    out.area = length(nn) / 2;
    out.normal = unit(nn);
    return out;
}

// A colour along our own blue - cyan - green - yellow - red scale (t in 0..1).
std::array<float, 4> scaleColour(double t)
{
    static const double stops[5][3] = {{0.16, 0.24, 0.72}, {0.10, 0.66, 0.80}, {0.30, 0.76, 0.32}, {0.97, 0.84, 0.22}, {0.88, 0.20, 0.14}};
    t = std::clamp(std::isfinite(t) ? t : 0.0, 0.0, 1.0) * 4;
    const int i = std::min(3, int(t));
    const double u = t - i;
    std::array<float, 4> c{};
    for (int k = 0; k < 3; ++k) c[k] = float(stops[i][k] * (1 - u) + stops[i + 1][k] * u);
    c[3] = 1;
    return c;
}

// The mesh again with each face its own colour by its value (min .. max of the values).
void emitColouredMesh(SfRun* run, uint32_t o, const Mesh& m, const std::vector<double>& values)
{
    double lo = 1e300, hi = -1e300;
    for (double d : values) lo = std::min(lo, d), hi = std::max(hi, d);
    std::vector<double> xyz;
    std::vector<int32_t> faces;
    std::vector<float> colours;
    for (size_t i = 0; i < m.f.size(); ++i) {
        const auto& f = m.f[i];
        const int n = f[2] == f[3] ? 3 : 4;
        const auto c = scaleColour(hi > lo ? (values[i] - lo) / (hi - lo) : 0.5);
        const int32_t base = int32_t(xyz.size() / 3);
        for (int k = 0; k < n; ++k) {
            const V3 p = m.v[f[k]];
            xyz.insert(xyz.end(), {p.x, p.y, p.z});
            colours.insert(colours.end(), c.begin(), c.end());
        }
        faces.insert(faces.end(), {base, base + 1, base + 2, n == 3 ? base + 2 : base + 3});
    }
    SfValue v{};
    v.type = SF_MESH, v.points = xyz.data(), v.point_count = xyz.size() / 3, v.faces = faces.data(), v.face_count = faces.size() / 4;
    v.colours = colours.data();
    g_host->emit(run, o, &v);
}

// Turns a vector given with north along +y into one with north `north` degrees anticlockwise from +y.
V3 turnNorth(V3 d, double north)
{
    const double a = rad(north), c = std::cos(a), s = std::sin(a);
    return {d.x * c - d.y * s, d.x * s + d.y * c, d.z};
}

bool checkLocation(SfRun* run, double lat, double lon, double tz)
{
    if (!std::isfinite(lat) || lat < -90 || lat > 90) return fail(run, "Latitude must be a number from -90 to 90 degrees."), false;
    if (!std::isfinite(lon) || lon < -180 || lon > 180) return fail(run, "Longitude must be a number from -180 to 180 degrees."), false;
    if (!std::isfinite(tz) || tz < -14 || tz > 14) return fail(run, "Time Zone must be hours from -14 to 14."), false;
    return true;
}

// ---------------------------------------------------------------- Sun Position

int sunPositionRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    const double lat = num(in, 0), lon = num(in, 1), tz = num(in, 2), hour = num(in, 6), north = num(in, 7);
    const long long year = integer(in, 3, 2026), month = integer(in, 4, 1), day = integer(in, 5, 1);
    if (!checkLocation(run, lat, lon, tz)) return 0;
    if (year < -4000 || year > 10000) return fail(run, "Year must be from -4000 to 10000.");
    if (month < 1 || month > 12) return fail(run, "Month must be from 1 to 12.");
    if (day < 1 || day > daysInMonth(int(year), int(month))) return fail(run, "That month has no such day.");
    if (!std::isfinite(hour) || hour < 0 || hour > 24) return fail(run, "Hour must be from 0 to 24 (local standard time).");
    if (!std::isfinite(north)) return fail(run, "North must be a finite number of degrees.");
    const SunPosition s = sunPosition(lat, lon, tz, int(year), int(month), int(day), hour);
    emitVec(run, 0, turnNorth({s.x, s.y, s.z}, north), SF_VECTOR);
    emitNumber(run, 1, s.altitude);
    emitNumber(run, 2, s.azimuth);
    return 1;
}

// ---------------------------------------------------------------- Sun Path

int sunPathRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    const double lat = num(in, 0), lon = num(in, 1), tz = num(in, 2);
    const long long year = integer(in, 3, 2026);
    const long long m0 = integer(in, 4, 1), d0 = integer(in, 5, 1), m1 = integer(in, 6, 12), d1 = integer(in, 7, 31);
    const double h0 = num(in, 8), h1 = num(in, 9), step = num(in, 10);
    const long long dayStep = integer(in, 11, 1);
    V3 centre;
    if (!point(in, 12, 0, centre)) centre = {};
    const double radius = num(in, 13), north = num(in, 14);
    if (!checkLocation(run, lat, lon, tz)) return 0;
    if (year < 1 || year > 9999) return fail(run, "Year must be from 1 to 9999.");
    if (m0 < 1 || m0 > 12 || m1 < 1 || m1 > 12) return fail(run, "Months must be from 1 to 12.");
    if (d0 < 1 || d0 > daysInMonth(int(year), int(m0)) || d1 < 1 || d1 > daysInMonth(int(year), int(m1))) return fail(run, "A month has no such day.");
    if (!std::isfinite(h0) || !std::isfinite(h1) || h0 < 0 || h1 > 24 || h1 < h0) return fail(run, "Hours must be from 0 to 24, Start Hour no later than End Hour.");
    if (!std::isfinite(step) || step < 1.0 / 60) return fail(run, "Hour Step must be at least one minute (1/60).");
    if (dayStep < 1 || dayStep > 366) return fail(run, "Day Step must be from 1 to 366.");
    if (!std::isfinite(radius) || radius <= 0 || radius > 1e12) return fail(run, "Radius must be a positive finite number.");
    if (!std::isfinite(north)) return fail(run, "North must be a finite number of degrees.");
    const int yearDays = leapYear(int(year)) ? 366 : 365;
    const int first = dayOfYear(int(year), int(m0), int(d0)), last = dayOfYear(int(year), int(m1), int(d1));
    const int span = last >= first ? last - first + 1 : yearDays - first + 1 + last;  // wraps round the new year
    const long long days = (span + dayStep - 1) / dayStep;
    const double perDay = std::floor((h1 - h0) / step + 1e-9) + 1;
    if (double(days) * perDay > 200000) return fail(run, "That is more than 200,000 sun positions; use a larger Hour Step or Day Step.");
    auto place = [&](const SunPosition& s) {
        const V3 d = turnNorth({s.x, s.y, s.z}, north);
        return std::pair{d, centre + d * radius};
    };
    for (long long k = 0; k < days; ++k) {
        if (stopped(run)) return fail(run, "Stopped.");
        const int doy = (first - 1 + int(k * dayStep)) % yearDays + 1;
        int month, day;
        monthDay(int(year), doy, month, day);
        for (double h = h0; h <= h1 + 1e-9; h += step) {
            const SunPosition s = sunPosition(lat, lon, tz, int(year), month, day, h);
            if (s.altitude <= 0) continue;
            const auto [d, p] = place(s);
            emitVec(run, 0, d, SF_VECTOR);
            emitVec(run, 1, p, SF_POINT);
            emitNumber(run, 2, s.altitude);
            emitNumber(run, 3, s.azimuth);
            const int hh = int(std::floor(h + 1e-9)), mm = int(std::lround((h - hh) * 60));
            char t[64];
            std::snprintf(t, sizeof t, "%04d-%02d-%02d %02d:%02d", int(year), month, day, std::min(hh + mm / 60, 24), mm % 60);
            emitText(run, 4, t);
        }
        // The day's arc above the horizon, every 10 minutes.
        std::vector<V3> arc;
        for (int i = 0; i <= 144; ++i) {
            const SunPosition s = sunPosition(lat, lon, tz, int(year), month, day, i / 6.0);
            if (s.altitude > 0) arc.push_back(place(s).second);
            else if (arc.size() >= 2) break;
            else arc.clear();
        }
        emitPolyline(run, 5, arc, false);
    }
    std::vector<V3> circle;
    for (int i = 0; i < 72; ++i) circle.push_back(centre + V3{std::cos(i * kPi / 36), std::sin(i * kPi / 36), 0} * radius);
    emitPolyline(run, 6, circle, true);
    return 1;
}

// ---------------------------------------------------------------- Read EPW

int readEpwRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    const std::string path = text(in, 0);
    if (path.empty()) return fail(run, "Give the path of an EPW weather file.");
    Epw epw;
    std::string why;
    if (!readEpw(path, epw, why)) return fail(run, "Not read: " + why + ".");
    std::string where = epw.city;
    if (!epw.state.empty() && epw.state != "-") where += ", " + epw.state;
    if (!epw.country.empty()) where += ", " + epw.country;
    emitText(run, 0, where);
    emitNumber(run, 1, epw.latitude);
    emitNumber(run, 2, epw.longitude);
    emitNumber(run, 3, epw.timeZone);
    emitNumber(run, 4, epw.elevation);
    for (const EpwRecord& r : epw.records) {
        emitInteger(run, 5, r.month);
        emitInteger(run, 6, r.day);
        emitInteger(run, 7, r.hour);
        emitNumber(run, 8, r.dryBulb);
        emitNumber(run, 9, r.humidity);
        emitNumber(run, 10, r.windSpeed);
        emitNumber(run, 11, r.windDirection);
        emitNumber(run, 12, r.globalHorizontal);
        emitNumber(run, 13, r.directNormal);
        emitNumber(run, 14, r.diffuseHorizontal);
    }
    if (epw.missing) {
        const std::string w = std::to_string(epw.missing) + " values were marked missing in the file and are given as 0.";
        g_host->warn(run, w.c_str());
    }
    return 1;
}

// ---------------------------------------------------------------- Shadow

// Positions within a small distance count as one vertex (meshes of polysurfaces repeat each edge's points per face).
struct Weld {
    double cell;
    std::map<std::tuple<long long, long long, long long>, int> at;
    std::vector<V3> pts;
    int of(V3 p)
    {
        const auto key = std::make_tuple(std::llround(p.x / cell), std::llround(p.y / cell), std::llround(p.z / cell));
        const auto it = at.find(key);
        if (it != at.end()) return it->second;
        at[key] = int(pts.size());
        pts.push_back(p);
        return int(pts.size()) - 1;
    }
};

// Card 41A: the area covered by closed loops, overlaps counted once (the nonzero rule): what a concave object's
// silhouette loops cover, and several objects' shadows together. Each loop is a set of directed segments in the plane's
// coordinates. Cut into vertical strips at every end point (and at every crossing found inside a strip), the segments in a
// strip do not cross, so the covered length changes linearly across it and its value in the middle times the width is the
// strip's area exactly.
struct Seg2 {
    double x0, y0, x1, y1;  // x0 < x1
    int w;                  // +1 going right, -1 going left
    double yAt(double x) const { return y0 + (y1 - y0) * (x - x0) / (x1 - x0); }
};

double coveredLength(const std::vector<const Seg2*>& active, double x)
{
    std::vector<std::pair<double, int>> ys;
    ys.reserve(active.size());
    for (const Seg2* s : active) ys.push_back({s->yAt(x), s->w});
    std::sort(ys.begin(), ys.end());
    double len = 0;
    int wind = 0;
    for (size_t i = 0; i < ys.size(); ++i) {
        wind += ys[i].second;
        if (wind != 0 && i + 1 < ys.size()) len += ys[i + 1].first - ys[i].first;
    }
    return len;
}

double stripArea(const std::vector<const Seg2*>& active, double xa, double xb, int depth)
{
    if (xb <= xa || active.size() < 2) return 0;
    // In the order at the left side, a neighbour pair in the other order at the right side crosses inside the strip.
    std::vector<const Seg2*> order = active;
    std::sort(order.begin(), order.end(), [&](const Seg2* a, const Seg2* b) {
        const double ya = a->yAt(xa), yb = b->yAt(xa);
        return ya != yb ? ya < yb : a->yAt(xb) < b->yAt(xb);
    });
    for (size_t i = 0; depth < 60 && i + 1 < order.size(); ++i) {
        const Seg2* a = order[i];
        const Seg2* b = order[i + 1];
        const double d0 = a->yAt(xa) - b->yAt(xa), d1 = a->yAt(xb) - b->yAt(xb);
        if (d1 <= 1e-12 * (1 + std::fabs(a->yAt(xb)))) continue;
        double xc = xa + (xb - xa) * (d0 / (d0 - d1));  // where they cross
        if (!(xc > xa + (xb - xa) * 1e-9 && xc < xb - (xb - xa) * 1e-9)) xc = (xa + xb) / 2;
        return stripArea(active, xa, xc, depth + 1) + stripArea(active, xc, xb, depth + 1);
    }
    return (xb - xa) * coveredLength(active, (xa + xb) / 2);
}

// NaN when stopped.
double nonzeroArea(std::vector<Seg2> segs, SfRun* run)
{
    std::vector<double> xs;
    for (const Seg2& s : segs) xs.push_back(s.x0), xs.push_back(s.x1);
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(segs.begin(), segs.end(), [](const Seg2& a, const Seg2& b) { return a.x0 < b.x0; });
    std::vector<const Seg2*> active;
    size_t next = 0;
    double area = 0;
    for (size_t i = 0; i + 1 < xs.size(); ++i) {
        if ((i & 1023) == 0 && stopped(run)) return NAN;
        const double xa = xs[i], xb = xs[i + 1];
        while (next < segs.size() && segs[next].x0 <= xa) active.push_back(&segs[next++]);
        active.erase(std::remove_if(active.begin(), active.end(), [&](const Seg2* s) { return s->x1 <= xa; }), active.end());
        area += stripArea(active, xa, xb, 0);
    }
    return area;
}

int shadowRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    V3 sun;
    if (!point(in, 1, 0, sun) || length(sun) < 1e-12) return fail(run, "Sun must be a vector towards the sun (not zero).");
    sun = unit(sun);
    V3 o{}, xa{1, 0, 0}, ya{0, 1, 0};
    if (in[2].count && in[2].values[0].type == SF_PLANE) {
        const double* p = in[2].values[0].num;
        o = {p[0], p[1], p[2]}, xa = unit({p[3], p[4], p[5]}), ya = unit({p[6], p[7], p[8]});
    }
    const V3 n = unit(cross(xa, ya));
    if (length(n) < 0.5) return fail(run, "Plane is not valid.");
    const V3 light = sun * -1.0;  // the way light travels
    const double ln = dot(light, n);
    if (ln >= -1e-9) {
        g_host->warn(run, "The sun is not above the plane: no shadow.");
        emitNumber(run, 1, 0);
        return 1;
    }
    std::vector<Seg2> segs;  // card 41A: every closed loop's edges in the plane, for the area they cover together
    long long faces = 0;
    for (size_t gi = 0; gi < in[0].count; ++gi) faces += (long long)in[0].values[gi].face_count;
    if (faces > 2000000) return fail(run, "More than 2 million mesh faces; mesh more coarsely.");
    for (size_t gi = 0; gi < in[0].count; ++gi) {
        if (stopped(run)) return fail(run, "Stopped.");
        Mesh m;
        if (!readMesh(in[0].values[gi], m)) continue;
        // weld, then each face lit or not
        double ext = 0;
        for (const V3& p : m.v) ext = std::max({ext, std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)});
        Weld w{std::max(1e-9, ext * 1e-9), {}, {}};
        std::vector<std::array<int, 3>> tris;
        for (const auto& f : m.f) {
            const int a = w.of(m.v[f[0]]), b = w.of(m.v[f[1]]), c = w.of(m.v[f[2]]), d = w.of(m.v[f[3]]);
            if (a != b && b != c && a != c) tris.push_back({a, b, c});
            if (f[2] != f[3] && a != c && c != d && a != d) tris.push_back({a, c, d});
        }
        std::vector<char> lit(tris.size());
        for (size_t i = 0; i < tris.size(); ++i) {
            const V3 nn = cross(w.pts[tris[i][1]] - w.pts[tris[i][0]], w.pts[tris[i][2]] - w.pts[tris[i][0]]);
            lit[i] = dot(nn, sun) > 0;
        }
        // edges: undirected -> the faces on it with its direction there
        std::map<std::pair<int, int>, std::vector<std::pair<size_t, bool>>> edges;
        for (size_t i = 0; i < tris.size(); ++i)
            for (int k = 0; k < 3; ++k) {
                const int a = tris[i][k], b = tris[i][(k + 1) % 3];
                edges[{std::min(a, b), std::max(a, b)}].push_back({i, a < b});
            }
        // silhouette edges, directed as in a lit face (or reversed from an unlit one)
        std::multimap<int, int> next;
        for (const auto& [e, fs] : edges) {
            bool anyLit = false, anyDark = false;
            for (const auto& [fi, fwd] : fs) (lit[fi] ? anyLit : anyDark) = true;
            if (fs.size() >= 2 && !(anyLit && anyDark)) continue;
            // one face (an open border) or both kinds: take the direction of a lit face, else the reverse of a dark one
            bool fwd = true;
            bool found = false;
            for (const auto& [fi, f] : fs)
                if (lit[fi]) fwd = f, found = true;
            if (!found) fwd = !fs.front().second;
            if (fwd) next.insert({e.first, e.second});
            else next.insert({e.second, e.first});
        }
        auto project = [&](V3 p) {
            const double t = dot(o - p, n) / ln;
            return p + light * t;
        };
        while (!next.empty()) {
            auto it = next.begin();
            const int start = it->first;
            std::vector<int> loop{start};
            int cur = it->second;
            next.erase(it);
            while (cur != start && loop.size() <= edges.size()) {
                loop.push_back(cur);
                auto nx = next.find(cur);
                if (nx == next.end()) break;
                cur = nx->second;
                next.erase(nx);
            }
            const bool closed = cur == start;
            std::vector<V3> pts;
            for (int i : loop) pts.push_back(project(w.pts[i]));
            if (closed && pts.size() >= 3) {
                for (size_t i = 0; i < pts.size(); ++i) {
                    const V3 p = pts[i] - o, q = pts[(i + 1) % pts.size()] - o;
                    const double px = dot(p, xa), py = dot(p, ya), qx = dot(q, xa), qy = dot(q, ya);
                    if (px < qx) segs.push_back({px, py, qx, qy, 1});
                    else if (qx < px) segs.push_back({qx, qy, px, py, -1});
                }
            } else if (!closed) {
                pts.push_back(project(w.pts[cur]));
            }
            emitPolyline(run, 0, pts, closed);
        }
    }
    const double total = nonzeroArea(std::move(segs), run);
    if (std::isnan(total)) return fail(run, "Stopped.");
    emitNumber(run, 1, total);
    return 1;
}

// ---------------------------------------------------------------- occlusion helpers

bool readMeshes(const SfInput& in, std::vector<Tri>& tris, long long& faces)
{
    for (size_t i = 0; i < in.count; ++i) {
        Mesh m;
        if (!readMesh(in.values[i], m)) continue;
        faces += (long long)m.f.size();
        if (faces > 4000000) return false;
        addTris(m, tris);
    }
    return true;
}

// ---------------------------------------------------------------- Sunlight Hours

int sunHoursRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    Mesh m;
    if (!in[0].count || !readMesh(in[0].values[0], m)) return fail(run, "Mesh must be a mesh, surface or polysurface.");
    const double perVector = num(in, 3), offset = num(in, 4);
    if (!std::isfinite(perVector) || perVector < 0) return fail(run, "Hours Per Vector must be a finite number, 0 or more.");
    if (!std::isfinite(offset) || offset < 0 || offset > 1e9) return fail(run, "Offset must be a finite number, 0 or more.");
    std::vector<V3> suns;
    for (size_t i = 0; i < in[2].count; ++i) {
        V3 s;
        if (point(in, 2, i, s) && length(s) > 1e-12) suns.push_back(unit(s));
    }
    if (suns.size() > 100000) return fail(run, "More than 100,000 sun vectors.");
    long long faces = (long long)m.f.size();
    std::vector<Tri> tris;
    addTris(m, tris);
    if (!readMeshes(in[1], tris, faces) || faces > 4000000) return fail(run, "More than 4 million mesh faces; mesh more coarsely.");
    if (double(m.f.size()) * double(suns.size()) > 5e8) return fail(run, "Faces x sun vectors is more than 500 million rays.");
    const Bvh bvh(std::move(tris));
    std::vector<double> hours(m.f.size());
    for (size_t i = 0; i < m.f.size(); ++i) {
        if ((i & 63) == 0 && stopped(run)) return fail(run, "Stopped.");
        const Face f = faceOf(m, m.f[i]);
        const V3 o = f.centre + f.normal * offset;
        double h = 0;
        for (const V3& s : suns)
            if (dot(s, f.normal) > 0 && !bvh.occluded(o, s, 1e-9, 1e30)) h += perVector;
        hours[i] = h;
        emitNumber(run, 0, h);
    }
    emitColouredMesh(run, 1, m, hours);
    return 1;
}

// ---------------------------------------------------------------- Solar Radiation

struct Patch {
    V3 dir;
    double solidAngle = 0, altitude = 0;
};
struct Sky {
    int rings = 8;
    std::vector<int> count, first;
    std::vector<Patch> patches;
    explicit Sky(int density)
    {
        rings = 8 * density;
        const double band = 90.0 / rings;
        for (int r = 0; r < rings; ++r) {
            const double a1 = r * band, a2 = (r + 1) * band, mid = (a1 + a2) / 2;
            const int n = std::max(1, int(std::lround(4 * rings * std::cos(rad(mid)))));
            first.push_back(int(patches.size()));
            count.push_back(n);
            const double omega = 2 * kPi * (std::sin(rad(a2)) - std::sin(rad(a1))) / n;
            for (int j = 0; j < n; ++j) {
                const double az = (j + 0.5) * 360.0 / n;
                patches.push_back({{std::cos(rad(mid)) * std::sin(rad(az)), std::cos(rad(mid)) * std::cos(rad(az)), std::sin(rad(mid))}, omega, mid});
            }
        }
    }
    int patchOf(double altitude, double azimuth) const
    {
        const int r = std::clamp(int(altitude / (90.0 / rings)), 0, rings - 1);
        const int j = std::clamp(int(wrap360(azimuth) / (360.0 / count[r])), 0, count[r] - 1);
        return first[r] + j;
    }
};

int radiationRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    Mesh m;
    if (!in[0].count || !readMesh(in[0].values[0], m)) return fail(run, "Mesh must be a mesh, surface or polysurface.");
    const double lat = num(in, 2), lon = num(in, 3), tz = num(in, 4);
    if (!checkLocation(run, lat, lon, tz)) return 0;
    const size_t rows = in[5].count;
    if (rows != 8760 && rows != 8784) return fail(run, "Direct Normal must have one value an hour for a year (8760 or 8784 values; Read EPW gives them).");
    if (in[6].count != rows) return fail(run, "Diffuse Horizontal must have as many values as Direct Normal.");
    const long long h0 = integer(in, 7, 1), h1 = integer(in, 8, (long long)rows);
    if (h0 < 1 || h1 > (long long)rows || h1 < h0) return fail(run, "Start Hour and End Hour must be hours of the year from 1 to " + std::to_string(rows) + ", in order.");
    const long long density = integer(in, 9, 2);
    if (density < 1 || density > 6) return fail(run, "Sky Density must be from 1 to 6.");
    const double offset = num(in, 10), north = num(in, 11);
    if (!std::isfinite(offset) || offset < 0 || offset > 1e9) return fail(run, "Offset must be a finite number, 0 or more.");
    if (!std::isfinite(north)) return fail(run, "North must be a finite number of degrees.");
    const double albedo = in[12].count ? num(in, 12) : 0.2;  // card 41A: how much the ground reflects
    if (!std::isfinite(albedo) || albedo < 0 || albedo > 1) return fail(run, "Albedo must be from 0 to 1.");
    const int year = rows == 8784 ? 2024 : 2026;  // a typical year: its dates only (a leap year when it has 29 February)
    const Sky sky{static_cast<int>(density)};
    if (double(m.f.size()) * double(sky.patches.size()) * (albedo > 0 ? 2 : 1) > 5e8) return fail(run, "Faces x sky patches is more than 500 million rays; mesh more coarsely or lower Sky Density.");

    // The sky: each patch's direct sun (the sum of direct normal x sun direction over the hours the sun is in it) and
    // the diffuse horizontal sum (spread over the patches as an even sky).
    std::vector<V3> direct(sky.patches.size());
    double diffuse = 0;
    int bad = 0;
    for (long long r = h0 - 1; r < h1; ++r) {
        if ((r & 255) == 0 && stopped(run)) return fail(run, "Stopped.");
        double dni = num(in, 5, size_t(r)), dhi = num(in, 6, size_t(r));
        if (!std::isfinite(dni) || dni < 0) dni = 0, ++bad;
        if (!std::isfinite(dhi) || dhi < 0) dhi = 0, ++bad;
        diffuse += dhi;
        if (dni <= 0) continue;
        int month, day;
        monthDay(year, int(r / 24) + 1, month, day);
        const SunPosition s = sunPosition(lat, lon, tz, year, month, day, double(r % 24) + 0.5);
        if (s.altitude <= 0) continue;
        const int p = sky.patchOf(s.altitude, s.azimuth);
        direct[p] = direct[p] + V3{s.x, s.y, s.z} * dni;
    }
    if (bad) {
        const std::string w = std::to_string(bad) + " values were not finite or below 0 and count as 0.";
        g_host->warn(run, w.c_str());
    }
    // Card 41A: the ground reflects the global horizontal sum (direct on the horizontal plus diffuse) times the albedo,
    // evenly in every direction (a matt ground). The ground is the horizontal plane at the lowest point of the mesh and
    // the context; a face sees it through the sky patches mirrored below the horizon, unless something is in the way
    // before the ray gets down to that plane. Normalised like the sky: an open face looking straight down gets albedo x
    // global horizontal, an open vertical one half of that.
    double globalHorizontal = diffuse;
    for (const V3& d : direct) globalHorizontal += d.z;
    const double reflected = albedo * globalHorizontal;
    double horizontalWeight = 0;  // what an open horizontal face sees of the even sky
    for (const Patch& p : sky.patches) horizontalWeight += p.solidAngle * std::sin(rad(p.altitude));
    std::vector<V3> dirs(sky.patches.size());
    for (size_t i = 0; i < dirs.size(); ++i) dirs[i] = turnNorth(sky.patches[i].dir, north), direct[i] = turnNorth(direct[i], north);

    long long faces = (long long)m.f.size();
    std::vector<Tri> tris;
    addTris(m, tris);
    if (!readMeshes(in[1], tris, faces) || faces > 4000000) return fail(run, "More than 4 million mesh faces; mesh more coarsely.");
    double groundZ = 1e300;
    for (const Tri& t : tris) groundZ = std::min({groundZ, t.a.z, t.b.z, t.c.z});
    const Bvh bvh(std::move(tris));
    std::vector<double> values(m.f.size());
    double total = 0;
    for (size_t i = 0; i < m.f.size(); ++i) {
        if ((i & 15) == 0 && stopped(run)) return fail(run, "Stopped.");
        const Face f = faceOf(m, m.f[i]);
        const V3 o = f.centre + f.normal * offset;
        double wh = 0, seen = 0;
        for (size_t p = 0; p < dirs.size(); ++p) {
            const double cosD = dot(f.normal, dirs[p]);
            const double beam = dot(f.normal, direct[p]);
            if (cosD <= 0 && beam <= 0) continue;
            if (bvh.occluded(o, dirs[p], 1e-9, 1e30)) continue;
            if (cosD > 0) seen += sky.patches[p].solidAngle * cosD;
            if (beam > 0) wh += beam;
        }
        wh += diffuse * seen / horizontalWeight;
        if (reflected > 0) {  // card 41A: the ground
            double ground = 0;
            for (size_t p = 0; p < dirs.size(); ++p) {
                const V3 g{dirs[p].x, dirs[p].y, -dirs[p].z};
                const double cosG = dot(f.normal, g);
                if (cosG <= 0) continue;
                const double down = std::max(0.0, o.z - groundZ) / -g.z;  // how far until the ray is down at the ground
                if (down > 1e-9 && bvh.occluded(o, g, 1e-9, down * (1 - 1e-9))) continue;
                ground += sky.patches[p].solidAngle * cosG;
            }
            wh += reflected * ground / horizontalWeight;
        }
        values[i] = wh / 1000.0;  // kWh/m2
        total += values[i] * f.area;
        emitNumber(run, 0, values[i]);
    }
    emitColouredMesh(run, 1, m, values);
    emitNumber(run, 2, total);
    return 1;
}

// ---------------------------------------------------------------- Sight Lines

int sightLinesRun(const SfHost*, SfRun* run, const SfInput* in, uint32_t)
{
    std::vector<V3> from, to;
    for (size_t i = 0; i < in[0].count; ++i)
        if (V3 p; point(in, 0, i, p)) from.push_back(p);
    for (size_t i = 0; i < in[1].count; ++i)
        if (V3 p; point(in, 1, i, p)) to.push_back(p);
    if (from.empty() || to.empty()) return fail(run, "Give at least one point and one target (finite points).");
    if (double(from.size()) * double(to.size()) > 2e6) return fail(run, "Points x targets is more than 2 million sight lines.");
    std::vector<Tri> tris;
    long long faces = 0;
    if (!readMeshes(in[2], tris, faces)) return fail(run, "More than 4 million mesh faces; mesh more coarsely.");
    const Bvh bvh(std::move(tris));
    for (size_t i = 0; i < from.size(); ++i) {
        if (stopped(run)) return fail(run, "Stopped.");
        long long seen = 0;
        for (const V3& t : to) {
            const V3 d = t - from[i];
            const bool open = length(d) == 0 || !bvh.occluded(from[i], d, 1e-7, 1 - 1e-7);
            emitPolyline(run, open ? 0 : 1, {from[i], t}, false);
            emitBoolean(run, 2, open);
            seen += open;
        }
        emitInteger(run, 3, seen);
        emitNumber(run, 4, 100.0 * double(seen) / double(to.size()));
    }
    return 1;
}

// ---------------------------------------------------------------- the pack

constexpr uint32_t L = SF_PORT_WHOLE_LIST, O = SF_PORT_OPTIONAL;

const char* kSunIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><circle cx='12' cy='12' r='4.5' fill='#e8a317'/>"
    "<g stroke='#e8a317' stroke-width='1.6' stroke-linecap='round'><path d='M12 2.5v3M12 18.5v3M2.5 12h3M18.5 12h3M5.3 5.3l2.1 2.1M16.6 16.6l2.1 2.1M5.3 18.7l2.1-2.1M16.6 7.4l2.1-2.1'/></g></svg>";
const char* kPathIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><ellipse cx='12' cy='17' rx='9.5' ry='3.5' fill='none' stroke='#7a8794' stroke-width='1.2'/>"
    "<path d='M3.5 17C6 7 18 7 20.5 17' fill='none' stroke='#e8a317' stroke-width='1.6'/><circle cx='12' cy='9.6' r='2' fill='#e8a317'/></svg>";
const char* kShadowIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='M9 18l4-4h8l-4 4z' fill='#55606b' opacity='.6'/>"
    "<rect x='5' y='8' width='6' height='10' fill='none' stroke='#2f3a45' stroke-width='1.4'/><circle cx='4' cy='4' r='2' fill='#e8a317'/></svg>";
const char* kRadiationIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><rect x='3' y='13' width='6' height='6' fill='#2a3db8'/><rect x='9' y='13' width='6' height='6' fill='#4cbf52'/>"
    "<rect x='15' y='13' width='6' height='6' fill='#e0372a'/><path d='M7 3l3 7M12 3v7M17 3l-3 7' stroke='#e8a317' stroke-width='1.5'/></svg>";
const char* kSightIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='M2 12c3-5 7-7 10-7s7 2 10 7c-3 5-7 7-10 7s-7-2-10-7z' fill='none' stroke='#2f3a45' stroke-width='1.4'/>"
    "<circle cx='12' cy='12' r='3' fill='#1a85c9'/></svg>";
const char* kEpwIcon =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path d='M7 17h10a4 4 0 0 0 0-8 5 5 0 0 0-9.6-1.4A4.5 4.5 0 0 0 7 17z' fill='none' stroke='#1a85c9' stroke-width='1.5'/>"
    "<path d='M5 21h14' stroke='#7a8794' stroke-width='1.2'/></svg>";

const SfPortInfo kLocation[] = {
    {"Latitude", SF_NUMBER, 0, "40", "Degrees, north positive."},
    {"Longitude", SF_NUMBER, 0, "-105", "Degrees, east positive."},
    {"Time Zone", SF_NUMBER, 0, "-7", "Hours from UTC of local standard time (east positive)."},
};

const SfPortInfo kSunPositionIn[] = {
    kLocation[0], kLocation[1], kLocation[2],
    {"Year", SF_INTEGER, 0, "2026", nullptr},
    {"Month", SF_INTEGER, 0, "6", nullptr},
    {"Day", SF_INTEGER, 0, "21", nullptr},
    {"Hour", SF_NUMBER, 0, "12", "Local standard time, 0 to 24 (12.5 is half past twelve)."},
    {"North", SF_NUMBER, 0, "0", "Degrees north is turned anticlockwise from +Y."},
};
const SfPortInfo kSunPositionOut[] = {
    {"Vector", SF_VECTOR, 0, nullptr, "Unit vector towards the sun."},
    {"Altitude", SF_NUMBER, 0, nullptr, "Degrees above the horizon (with refraction)."},
    {"Azimuth", SF_NUMBER, 0, nullptr, "Degrees clockwise from north."},
};

const SfPortInfo kSunPathIn[] = {
    kLocation[0], kLocation[1], kLocation[2],
    {"Year", SF_INTEGER, 0, "2026", nullptr},
    {"Start Month", SF_INTEGER, 0, "1", nullptr},
    {"Start Day", SF_INTEGER, 0, "1", nullptr},
    {"End Month", SF_INTEGER, 0, "12", nullptr},
    {"End Day", SF_INTEGER, 0, "31", nullptr},
    {"Start Hour", SF_NUMBER, 0, "0", nullptr},
    {"End Hour", SF_NUMBER, 0, "24", nullptr},
    {"Hour Step", SF_NUMBER, 0, "1", "Hours between sun positions."},
    {"Day Step", SF_INTEGER, 0, "1", "Days between the days taken (7: one a week)."},
    {"Centre", SF_POINT, 0, "0,0,0", nullptr},
    {"Radius", SF_NUMBER, 0, "100", nullptr},
    {"North", SF_NUMBER, 0, "0", "Degrees north is turned anticlockwise from +Y."},
};
const SfPortInfo kSunPathOut[] = {
    {"Vectors", SF_VECTOR, L, nullptr, "Towards the sun, at each step while it is up."},
    {"Points", SF_POINT, L, nullptr, "The sun on the sphere of Radius round Centre."},
    {"Altitudes", SF_NUMBER, L, nullptr, nullptr},
    {"Azimuths", SF_NUMBER, L, nullptr, nullptr},
    {"Times", SF_TEXT, L, nullptr, "Date and local standard time of each position."},
    {"Day Arcs", SF_POLYLINE, L, nullptr, "Each day's path above the horizon."},
    {"Circle", SF_POLYLINE, 0, nullptr, "The horizon circle."},
};

const SfPortInfo kEpwIn[] = {{"Path", SF_TEXT, 0, nullptr, "An EPW weather file."}};
const SfPortInfo kEpwOut[] = {
    {"Location", SF_TEXT, 0, nullptr, nullptr},
    {"Latitude", SF_NUMBER, 0, nullptr, nullptr},
    {"Longitude", SF_NUMBER, 0, nullptr, nullptr},
    {"Time Zone", SF_NUMBER, 0, nullptr, nullptr},
    {"Elevation", SF_NUMBER, 0, nullptr, "Metres."},
    {"Month", SF_INTEGER, L, nullptr, nullptr},
    {"Day", SF_INTEGER, L, nullptr, nullptr},
    {"Hour", SF_INTEGER, L, nullptr, "1 to 24: the hour ending then."},
    {"Dry Bulb", SF_NUMBER, L, nullptr, "Degrees C."},
    {"Humidity", SF_NUMBER, L, nullptr, "Relative humidity, %."},
    {"Wind Speed", SF_NUMBER, L, nullptr, "m/s."},
    {"Wind Direction", SF_NUMBER, L, nullptr, "Degrees clockwise from north."},
    {"Global Horizontal", SF_NUMBER, L, nullptr, "Wh/m2 over the hour."},
    {"Direct Normal", SF_NUMBER, L, nullptr, "Wh/m2 over the hour."},
    {"Diffuse Horizontal", SF_NUMBER, L, nullptr, "Wh/m2 over the hour."},
};

const SfPortInfo kShadowIn[] = {
    {"Geometry", SF_MESH, L, nullptr, "Meshes, surfaces or polysurfaces that cast the shadow (closed ones work best)."},
    {"Sun", SF_VECTOR, 0, "0,-1,1", "Vector towards the sun."},
    {"Plane", SF_PLANE, O, nullptr, "The ground the shadow falls on (world XY when empty)."},
};
const SfPortInfo kShadowOut[] = {
    {"Outlines", SF_POLYLINE, L, nullptr, "The shadow's outline on the plane, one loop per silhouette."},
    {"Area", SF_NUMBER, 0, nullptr, "The area in shadow: what the closed outlines cover, overlaps counted once."},
};

const SfPortInfo kHoursIn[] = {
    {"Mesh", SF_MESH, 0, nullptr, "What is measured: a value per mesh face."},
    {"Context", SF_MESH, L | O, nullptr, "What casts shadows (the Mesh shades itself too)."},
    {"Sun", SF_VECTOR, L, nullptr, "Sun vectors (Sun Path's Vectors)."},
    {"Hours Per Vector", SF_NUMBER, 0, "1", "How long each vector stands for (Sun Path's Hour Step)."},
    {"Offset", SF_NUMBER, 0, "0.01", "Rays start this far off each face."},
};
const SfPortInfo kHoursOut[] = {
    {"Hours", SF_NUMBER, L, nullptr, "Hours of direct sun, one a face."},
    {"Mesh", SF_MESH, 0, nullptr, "The mesh coloured by hours."},
};

const SfPortInfo kRadIn[] = {
    {"Mesh", SF_MESH, 0, nullptr, "What is measured: a value per mesh face (the face's front side)."},
    {"Context", SF_MESH, L | O, nullptr, "What blocks the sky (the Mesh blocks too)."},
    kLocation[0], kLocation[1], kLocation[2],
    {"Direct Normal", SF_NUMBER, L, nullptr, "Hourly direct normal radiation, Wh/m2 (Read EPW)."},
    {"Diffuse Horizontal", SF_NUMBER, L, nullptr, "Hourly diffuse horizontal radiation, Wh/m2 (Read EPW)."},
    {"Start Hour", SF_INTEGER, 0, "1", "First hour of the year counted (1 = 1 January, 0:00-1:00)."},
    {"End Hour", SF_INTEGER, 0, "8760", "Last hour counted."},
    {"Sky Density", SF_INTEGER, 0, "2", "1 to 6: the sky is cut into 8 x this many rings of patches."},
    {"Offset", SF_NUMBER, 0, "0.01", "Rays start this far off each face."},
    {"North", SF_NUMBER, 0, "0", "Degrees north is turned anticlockwise from +Y."},
    {"Albedo", SF_NUMBER, 0, "0.2", "How much of the sun and sky the ground reflects, 0 to 1 (about 0.2 grass and earth, 0.3 light paving, 0.8 fresh snow; 0: no ground reflection)."},
};
const SfPortInfo kRadOut[] = {
    {"Values", SF_NUMBER, L, nullptr, "kWh/m2 over the period, one a face."},
    {"Mesh", SF_MESH, 0, nullptr, "The mesh coloured by value."},
    {"Total", SF_NUMBER, 0, nullptr, "Sum of value x face area (kWh when the model is in metres)."},
};

const SfPortInfo kSightIn[] = {
    {"Points", SF_POINT, L, nullptr, "Where people look from."},
    {"Targets", SF_POINT, L, nullptr, "What they look at."},
    {"Obstacles", SF_MESH, L | O, nullptr, "What blocks the view."},
};
const SfPortInfo kSightOut[] = {
    {"Visible", SF_POLYLINE, L, nullptr, "Sight lines that reach their target."},
    {"Blocked", SF_POLYLINE, L, nullptr, "Sight lines that are blocked."},
    {"Seen", SF_BOOLEAN, L, nullptr, "For each point, each target: seen or not."},
    {"Count", SF_INTEGER, L, nullptr, "How many targets the point sees."},
    {"Percent", SF_NUMBER, L, nullptr, "The share of targets the point sees, %."},
};

#define N(a) uint32_t(sizeof(a) / sizeof((a)[0]))
const SfKindInfo kKinds[] = {
    {sizeof(SfKindInfo), "sun.position", "Sun Position", "Environment", "Where the sun is at a place, date and time.",
     "NOAA solar calculator equations (after Meeus, Astronomical Algorithms), with atmospheric refraction. Accurate to about 0.01 degrees for 1800-2100.",
     kSunIcon, kSunPositionIn, N(kSunPositionIn), kSunPositionOut, N(kSunPositionOut), sunPositionRun},
    {sizeof(SfKindInfo), "sun.path", "Sun Path", "Environment", "Sun positions over a range of dates and hours, with each day's arc.",
     "Positions are given only while the sun is above the horizon. The arcs are sampled every 10 minutes.", kPathIcon, kSunPathIn, N(kSunPathIn),
     kSunPathOut, N(kSunPathOut), sunPathRun},
    {sizeof(SfKindInfo), "epw.read", "Read EPW", "Environment", "Reads an EPW weather file: location and hourly weather.",
     "Values marked missing in the file are given as 0, with a warning.", kEpwIcon, kEpwIn, N(kEpwIn), kEpwOut, N(kEpwOut), readEpwRun},
    {sizeof(SfKindInfo), "sun.shadow", "Shadow", "Environment", "The outline of the shadow geometry casts on a plane for a sun vector.",
     "The outline follows the silhouette edges (between faces towards and away from the sun), a loop each; for concave objects loops may "
     "overlap. The area is what the closed loops cover together, overlaps counted once (several objects' shadows too).",
     kShadowIcon, kShadowIn, N(kShadowIn), kShadowOut, N(kShadowOut), shadowRun},
    {sizeof(SfKindInfo), "sun.hours", "Sunlight Hours", "Environment", "Hours of direct sun on each face of a mesh, with shadows of the context.",
     nullptr, kSunIcon, kHoursIn, N(kHoursIn), kHoursOut, N(kHoursOut), sunHoursRun},
    {sizeof(SfKindInfo), "solar.radiation", "Solar Radiation", "Environment", "Solar radiation on each face of a mesh over a period, from EPW data.",
     "Direct sun is gathered into sky patches by where the sun was each hour; diffuse light is an even sky. Patches hidden by the context (ray "
     "casts from each face) give nothing. The ground (the level of the lowest point given) reflects Albedo x global horizontal evenly; what a face sees of it below the horizon, past the context, counts.",
     kRadiationIcon, kRadIn, N(kRadIn), kRadOut, N(kRadOut), radiationRun},
    {sizeof(SfKindInfo), "view.lines", "Sight Lines", "Environment", "Which targets each point can see past the obstacles.", nullptr, kSightIcon,
     kSightIn, N(kSightIn), kSightOut, N(kSightOut), sightLinesRun},
};

const SfDependency kDeps[] = {{"sophicfire", "0.0.1"}};

const SfPackInfo kPack = {sizeof(SfPackInfo), SF_NODE_API_VERSION, "Environment", "1.0.0",
                          "Sun path, shadows, sunlight hours, solar radiation from EPW weather data, and sight lines.", "Sophicfire", kDeps,
                          N(kDeps), kKinds, N(kKinds), nullptr};

}  // namespace

extern "C" SF_EXPORT uint32_t sophicfire_node_pack_api(void) { return SF_NODE_API_VERSION; }

extern "C" SF_EXPORT const SfPackInfo* sophicfire_node_pack(const SfHost* host)
{
    if (!host || host->struct_size < offsetof(SfHost, progress)) return nullptr;  // card 41E: progress is optional
    g_host = host;
    // Card 41E: the wind kinds (WindKinds.cpp) after the pack's own.
    static const SfPackInfo pack = [] {
        static std::vector<SfKindInfo> all(kKinds, kKinds + N(kKinds));
        uint32_t n = 0;
        const SfKindInfo* wind = sfenv::windKinds(&n);
        all.insert(all.end(), wind, wind + n);
        // Card 41D: the diagram kinds (DiagramKinds.cpp): results as layers for the Diagram command.
        const SfKindInfo* diagram = sfenv::diagramKinds(&n);
        all.insert(all.end(), diagram, diagram + n);
        SfPackInfo p = kPack;
        p.kinds = all.data(), p.kind_count = uint32_t(all.size());
        p.description = "Sun path, shadows, sunlight hours, solar radiation from EPW weather data, sight lines, a fast wind field, and diagram layers of them.";
        return p;
    }();
    return &pack;
}
