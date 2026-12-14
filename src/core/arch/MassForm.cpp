// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59A: masses that are not upright boxes (MassForm.h). Our own construction:
//
// A plan is loops of NURBS segments (lines, arcs, free curves) at the foot. Twist, lean, taper and bend are maps of the
// plane at each height h: for one h each is affine in the plan (a turn, a scale, a shift; a bend places the plan on
// a frame of a bent axis), so a side face over a plan segment is that segment's control points carried by the maps,
// height by height. Where every map is linear in h (lean, taper) a face is two rows (planar for a straight segment);
// where it is not (twist, bend) its rows are interpolated by a cubic through the sections, which the face then passes
// exactly (a twisted ruled surface for a straight segment). Heights where an op starts or stops part the faces. The
// side faces are joined and the planar ends capped. A ramp or pull cuts the solid with a plane; pixel and stack make
// boxes (cells, stacked boxes) carried by the same maps.
#include "core/arch/MassForm.h"
#include "core/SameRandom.h"
#include "core/arch/MassFlow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "core/Boolean.h"
#include "core/Contour.h"
#include "core/Offset.h"
#include "core/SurfaceTools.h"
#include "core/UrbanPlan.h"

namespace dn::arch::mass {

namespace urban = dn::urban;

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return b;
}

std::string metres(double modelLength, double m) { return num(modelLength / m) + " m"; }

std::string slopeText(double s)
{
    if (!(s > 0)) return "level";
    return "1:" + num(1 / s);
}

// "1:12" or "0.083" or "8%".
bool readRatio(const std::string& t, double& out)
{
    const size_t colon = t.find(':');
    char* end = nullptr;
    if (colon != std::string::npos) {
        const double a = std::strtod(t.substr(0, colon).c_str(), &end);
        const double b = std::strtod(t.substr(colon + 1).c_str(), &end);
        if (!(a > 0) || !(b > 0)) return false;
        out = a / b;
        return true;
    }
    if (!t.empty() && t.back() == '%') {
        out = std::strtod(t.substr(0, t.size() - 1).c_str(), &end) / 100;
        return std::isfinite(out);
    }
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end) return false;
    out = v;
    return std::isfinite(v);
}

bool readNumber(const std::string& t, double& out)
{
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end || !std::isfinite(v)) return false;
    out = v;
    return true;
}

const std::map<std::string, double>& compassWords()
{
    static const std::map<std::string, double> m{{"n", 0},   {"ne", 45},  {"e", 90},  {"se", 135}, {"s", 180},
                                                 {"sw", 225}, {"w", 270}, {"nw", 315}};
    return m;
}

bool isCompass(const std::string& w) { return compassWords().count(lower(w)) > 0; }

// Degrees clockwise from north (+y), from a compass word or a number; false when neither.
bool bearingOf(const std::string& t, double& b)
{
    const std::string l = lower(t);
    if (auto it = compassWords().find(l); it != compassWords().end()) return b = it->second, true;
    return readNumber(l, b);
}

ON_2dVector dirOf(double bearingDeg)
{
    const double r = bearingDeg * kPi / 180;
    return ON_2dVector(std::sin(r), std::cos(r));
}

// ---------------------------------------------------------------- reading ops

struct OpInfo {
    const char* name;
    const char* main;  // the field a bare number sets
    std::vector<std::string> keys;
};

const std::vector<OpInfo>& opInfos()
{
    static const std::vector<OpInfo> v{
        {"twist", "angle", {"angle", "per", "about", "from", "to", "mode"}},
        {"lean", "angle", {"angle", "toward", "from", "to", "mode"}},
        {"taper", "scale", {"scale", "about", "from", "to", "mode"}},
        {"pyramid", "scale", {"scale", "about", "from", "to", "mode"}},
        {"inverted", "scale", {"scale", "about", "from", "to", "mode"}},
        {"bend", "angle", {"angle", "radius", "toward", "from", "along", "mode"}},
        {"round", "radius", {"radius", "shape", "corners"}},
        {"ramp", "slope", {"slope", "toward", "low", "walkable"}},
        {"pull", "low", {"low", "toward", "walkable", "heights"}},
        {"pixel", "cell", {"cell", "across", "storeys", "rule", "share", "seed", "cells", "push", "shift", "toward", "colours", "colors", "by", "from", "to", "width"}},
        {"stack", "count", {"count", "storeys", "angle", "shift", "scale", "share", "mode", "tilt"}},
        {"path", "width", {"width", "shape", "radius", "length", "amplitude", "waves", "gap", "toward"}},
    };
    return v;
}

const OpInfo* infoOf(const std::string& op)
{
    for (const OpInfo& i : opInfos())
        if (op == i.name) return &i;
    return nullptr;
}

std::string keyList(const OpInfo& i)
{
    std::string s;
    for (size_t k = 0; k < i.keys.size(); ++k) s += (k ? ", " : "") + i.keys[k];
    return s;
}

bool isLengthKey(const std::string& k)
{
    return k == "radius" || k == "low" || k == "cell" || k == "across" || k == "push" || k == "shift" || k == "width" || k == "length" ||
           k == "amplitude" || k == "depth";
}

// Sets one field from text; lengths divided by `m` (model units to metres). False with why.
bool setField(Op& o, const std::string& key, const std::string& value, double m, std::string& why)
{
    double v = 0;
    auto number = [&](double& f) {
        if (!readNumber(value, v)) return why = o.op + ": " + key + " takes a number (not \"" + value + "\")", false;
        f = isLengthKey(key) ? v / m : v;
        return true;
    };
    auto integer = [&](int& f) {
        if (!readNumber(value, v)) return why = o.op + ": " + key + " takes a whole number (not \"" + value + "\")", false;
        f = int(std::lround(v));
        return true;
    };
    auto list = [&](std::string& f) {
        f = value;
        for (char& c : f)
            if (c == '/' || c == '|' || c == ',') c = ' ';
        return true;
    };
    if (key == "angle") return number(o.angle);
    if (key == "per") return o.per = lower(value), true;
    if (key == "about") return o.about = value, true;
    if (key == "toward") return o.toward = value, true;
    if (key == "from") return integer(o.from);
    if (key == "to") return integer(o.to);
    if (key == "mode") return o.mode = lower(value), true;
    if (key == "scale") return number(o.scale);
    if (key == "radius") return number(o.radius);
    if (key == "shape") return o.shape = lower(value), true;
    if (key == "corners") return list(o.sides);
    if (key == "slope" || key == "walkable") {
        double r = 0;
        if (!readRatio(value, r) || r < 0) return why = o.op + ": " + key + " is a rise over run: 1:12, 0.083 or 8% (not \"" + value + "\")", false;
        (key == "slope" ? o.slope : o.walkable) = r;
        return true;
    }
    if (key == "low") return number(o.low);
    if (key == "cell") return number(o.cell);
    if (key == "across") return number(o.across);
    if (key == "storeys") return integer(o.storeys);
    if (key == "rule") return list(o.rule);
    if (key == "share") return number(o.share);
    if (key == "seed") return integer(o.seed);
    if (key == "cells") return list(o.cells);
    if (key == "push") return number(o.push);
    if (key == "shift") return number(o.shift);
    if (key == "colours" || key == "colors") return list(o.colours);
    if (key == "by") return o.by = lower(value), true;
    if (key == "count") return integer(o.count);
    if (key == "width") return number(o.width);
    if (key == "length") return number(o.length);
    if (key == "amplitude") return number(o.amplitude);
    if (key == "waves") return number(o.waves);
    if (key == "gap") return number(o.gap);
    if (key == "along") return o.along = lower(value), true;
    if (key == "heights") return list(o.heights);
    if (key == "tilt") return number(o.tilt);
    return why = o.op + " has no setting \"" + key + "\"", false;
}

bool readOne(const std::string& text, double m, Op& o, std::string& why)
{
    std::vector<std::string> tokens;
    {
        std::istringstream is(text);
        std::string w;
        while (is >> w) tokens.push_back(w);
        if (tokens.size() == 1 && tokens[0].find(',') != std::string::npos) {  // "lean=8,toward=N"
            const std::string t = tokens[0];
            tokens.clear();
            std::string cur;
            for (char c : t) {
                if (c == ',') {
                    if (!cur.empty()) tokens.push_back(cur);
                    cur.clear();
                } else {
                    cur += c;
                }
            }
            if (!cur.empty()) tokens.push_back(cur);
        }
    }
    if (tokens.empty()) return false;
    std::string head = tokens[0], headValue;
    if (const size_t eq = head.find('='); eq != std::string::npos) headValue = head.substr(eq + 1), head = head.substr(0, eq);
    o = Op{};
    o.op = lower(head);
    const OpInfo* info = infoOf(o.op);
    if (!info) {
        std::string names;
        for (const OpInfo& i : opInfos()) names += std::string(names.empty() ? "" : ", ") + i.name;
        why = "\"" + head + "\" is not a mass operation (they are " + names + ")";
        return false;
    }
    auto bare = [&](const std::string& t) -> bool {
        double v = 0;
        const std::string l = lower(t);
        if (readNumber(t, v) || (o.op == "ramp" && readRatio(t, v))) return setField(o, info->main, t, m, why);
        if (isCompass(t)) {
            if (o.op == "twist" || o.op == "taper" || o.op == "pyramid" || o.op == "inverted") o.about = t;
            else o.toward = t;
            return true;
        }
        if (l == "stepped" || l == "true") return o.mode = l, true;
        if (o.op == "twist" && (l == "storey" || l == "total")) return o.per = l, true;
        if ((o.op == "round" && (l == "capsule" || l == "ellipse" || l == "curve" || l == "corners")) ||
            (o.op == "path" && (l == "ring" || l == "snake" || l == "curve")))
            return o.shape = l, true;
        if (o.op == "bend" && l == "path") return o.along = l, true;
        if (o.op == "pixel" && (l == "random" || l == "sun" || l == "view" || l == "cells" || l == "push"))
            return o.rule += (o.rule.empty() ? "" : " ") + l, true;
        why = o.op + ": \"" + t + "\" is not one of its values (settings: " + keyList(*info) + ")";
        return false;
    };
    if (!headValue.empty() && !bare(headValue)) return false;
    for (size_t i = 1; i < tokens.size(); ++i) {
        const std::string& t = tokens[i];
        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            if (!bare(t)) return false;
            continue;
        }
        const std::string key = lower(t.substr(0, eq)), value = t.substr(eq + 1);
        if (std::find(info->keys.begin(), info->keys.end(), key) == info->keys.end()) {
            why = o.op + " has no setting \"" + key + "\" (it takes " + keyList(*info) + ")";
            return false;
        }
        if (!setField(o, key, value, m, why)) return false;
    }
    return true;
}

// ---------------------------------------------------------------- plan loops

using Seg = ON_NurbsCurve;  // in the plane z = 0, x and y the plan's

struct Loop {
    std::vector<Seg> segs;
};
struct Shape {
    std::vector<Loop> loops;  // outer first (counterclockwise), then holes (clockwise)
};

Seg lineSeg(const Pt& a, const Pt& b)
{
    ON_NurbsCurve c;
    ON_LineCurve lc(ON_3dPoint(a.x, a.y, 0), ON_3dPoint(b.x, b.y, 0));
    lc.GetNurbForm(c);
    return c;
}

void flatten(ON_NurbsCurve& c)
{
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint p;
        c.GetCV(i, p);
        p.z = 0;
        c.SetCV(i, p);
    }
}

// A curve's length from points along it (fine enough for sampling and messages).
double curveLength(const ON_Curve& c, int n = 256)
{
    const ON_Interval d = c.Domain();
    double l = 0;
    ON_3dPoint prev = c.PointAt(d.Min());
    for (int i = 1; i <= n; ++i) {
        const ON_3dPoint q = c.PointAt(d.ParameterAt(double(i) / n));
        l += q.DistanceTo(prev);
        prev = q;
    }
    return l;
}

double segLength(const Seg& s) { return curveLength(s, 64); }

Ring ringOf(const Loop& loop, double m)
{
    Ring r;
    for (const Seg& s : loop.segs) {
        const ON_Interval d = s.Domain();
        const int n = s.Degree() == 1 && s.CVCount() == 2 ? 1 : std::clamp(int(std::ceil(segLength(s) / (0.75 * m))), 6, 96);
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint p = s.PointAt(d.ParameterAt(double(i) / n));
            r.push_back(Pt(p.x, p.y));
        }
    }
    return r;
}

Region regionOf(const Shape& sh, double m)
{
    Region g;
    for (size_t i = 0; i < sh.loops.size(); ++i) {
        Ring r = ringOf(sh.loops[i], m);
        if (i == 0) g.outer = r;
        else g.holes.push_back(r);
    }
    return g;
}

Loop loopOfRing(const Ring& r)
{
    Loop l;
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt a = r[i], b = r[(i + 1) % r.size()];
        if (a.DistanceTo(b) > 1e-9) l.segs.push_back(lineSeg(a, b));
    }
    return l;
}

Shape shapeOfRegion(const Region& g)
{
    Shape s;
    Ring o = g.outer;
    if (urban::signedArea(o) < 0) std::reverse(o.begin(), o.end());
    s.loops.push_back(loopOfRing(o));
    for (Ring h : g.holes) {
        if (urban::signedArea(h) > 0) std::reverse(h.begin(), h.end());
        s.loops.push_back(loopOfRing(h));
    }
    return s;
}

// A closed curve's pieces as NURBS segments: a polyline's sides, a polycurve's segments; a smooth closed curve in four.
bool loopOfCurve(const ON_Curve& c0, bool ccw, double tol, Loop& out)
{
    std::unique_ptr<ON_Curve> c(c0.DuplicateCurve());
    if (!c || !c->IsClosed()) return false;
    const int o = ON_ClosedCurveOrientation(*c, nullptr);
    if ((o < 0) == ccw) c->Reverse();
    out.segs.clear();
    ON_SimpleArray<ON_3dPoint> poly;
    if (c->IsPolyline(&poly) >= 4) {
        for (int i = 0; i + 1 < poly.Count(); ++i)
            if (poly[i].DistanceTo(poly[i + 1]) > tol) out.segs.push_back(lineSeg(Pt(poly[i].x, poly[i].y), Pt(poly[i + 1].x, poly[i + 1].y)));
        return out.segs.size() >= 3;
    }
    if (const ON_PolyCurve* pc = ON_PolyCurve::Cast(c.get()); pc && pc->Count() > 1) {
        for (int i = 0; i < pc->Count(); ++i) {
            Seg s;
            if (!pc->SegmentCurve(i) || !pc->SegmentCurve(i)->GetNurbForm(s)) return false;
            flatten(s);
            out.segs.push_back(s);
        }
        return true;
    }
    ON_NurbsCurve n;
    if (!c->GetNurbForm(n)) return false;
    flatten(n);
    // Kinks part it; else four equal pieces of the domain.
    std::vector<double> cuts;
    {
        double t = n.Domain().Min(), t1 = n.Domain().Max();
        double tk = 0;
        while (n.GetNextDiscontinuity(ON::continuity::G1_continuous, t, t1, &tk)) {
            if (tk >= t1 - 1e-12) break;
            cuts.push_back(tk);
            t = tk;
        }
    }
    const ON_Interval d = n.Domain();
    if (cuts.empty())
        for (int k = 1; k < 4; ++k) cuts.push_back(d.ParameterAt(k / 4.0));
    std::vector<double> at{d.Min()};
    at.insert(at.end(), cuts.begin(), cuts.end());
    at.push_back(d.Max());
    for (size_t k = 0; k + 1 < at.size(); ++k) {
        Seg s = n;
        if (!s.Trim(ON_Interval(at[k], at[k + 1]))) return false;
        out.segs.push_back(s);
    }
    return true;
}

ON_NurbsCurve arcSeg(const ON_3dPoint& centre, double r, double a0, double a1)
{
    ON_Circle circ(ON_Plane(centre, ON_3dVector::ZAxis), r);
    ON_Arc arc(circ, ON_Interval(a0, a1));
    ON_ArcCurve ac(arc);
    ON_NurbsCurve n;
    ac.GetNurbForm(n);
    return n;
}

// Arcs from a0 to a1 (radians, either way) in pieces of at most a quarter turn.
void addArcs(std::vector<Seg>& segs, const Pt& c, double r, double a0, double a1)
{
    const int k = std::max(1, int(std::ceil(std::fabs(a1 - a0) / (kPi / 2) - 1e-9)));
    for (int i = 0; i < k; ++i) {
        const double s = a0 + (a1 - a0) * i / k, e = a0 + (a1 - a0) * (i + 1) / k;
        if (e > s) {
            segs.push_back(arcSeg(ON_3dPoint(c.x, c.y, 0), r, s, e));
        } else {
            Seg a = arcSeg(ON_3dPoint(c.x, c.y, 0), r, e, s);
            a.Reverse();
            segs.push_back(a);
        }
    }
}

ON_2dVector perp(const ON_2dVector& v) { return ON_2dVector(-v.y, v.x); }

// ---------------------------------------------------------------- interpolation across sections

// A clamped B-spline (cubic, or lower for fewer points) through values at the parameters `t` (ascending): its
// openNURBS knots and the inverse of its collocation matrix (control points = inv x values).
struct Basis {
    int order = 2;
    std::vector<double> knots;
    std::vector<double> inv;  // n x n
    int n = 0;
};

double coxDeBoor(int j, int k, double t, const std::vector<double>& U)
{
    if (k == 1) return (U[size_t(j)] <= t && t < U[size_t(j) + 1]) ? 1.0 : 0.0;
    double a = 0, b = 0;
    const double d1 = U[size_t(j + k - 1)] - U[size_t(j)], d2 = U[size_t(j + k)] - U[size_t(j + 1)];
    if (d1 > 0) a = (t - U[size_t(j)]) / d1 * coxDeBoor(j, k - 1, t, U);
    if (d2 > 0) b = (U[size_t(j + k)] - t) / d2 * coxDeBoor(j + 1, k - 1, t, U);
    return a + b;
}

bool basisFor(const std::vector<double>& t, Basis& B)
{
    const int n = int(t.size());
    if (n < 2) return false;
    const int k = std::min(4, n);
    std::vector<double> U(size_t(n + k));
    for (int i = 0; i < k; ++i) U[size_t(i)] = t.front(), U[size_t(n + i)] = t.back();
    for (int j = 1; j <= n - k; ++j) {
        double s = 0;
        for (int i = j; i < j + k - 1; ++i) s += t[size_t(i)];
        U[size_t(j + k - 1)] = s / (k - 1);
    }
    std::vector<double> A(size_t(n * n), 0.0);
    for (int r = 0; r < n; ++r) {
        if (r == n - 1) {
            A[size_t(r * n + n - 1)] = 1;
            continue;
        }
        for (int j = 0; j < n; ++j) A[size_t(r * n + j)] = coxDeBoor(j, k, t[size_t(r)], U);
    }
    // Gauss-Jordan.
    std::vector<double> I(size_t(n * n), 0.0);
    for (int i = 0; i < n; ++i) I[size_t(i * n + i)] = 1;
    for (int c = 0; c < n; ++c) {
        int p = c;
        for (int r = c + 1; r < n; ++r)
            if (std::fabs(A[size_t(r * n + c)]) > std::fabs(A[size_t(p * n + c)])) p = r;
        if (std::fabs(A[size_t(p * n + c)]) < 1e-14) return false;
        if (p != c)
            for (int j = 0; j < n; ++j) std::swap(A[size_t(p * n + j)], A[size_t(c * n + j)]), std::swap(I[size_t(p * n + j)], I[size_t(c * n + j)]);
        const double d = A[size_t(c * n + c)];
        for (int j = 0; j < n; ++j) A[size_t(c * n + j)] /= d, I[size_t(c * n + j)] /= d;
        for (int r = 0; r < n; ++r) {
            if (r == c) continue;
            const double f = A[size_t(r * n + c)];
            if (f == 0) continue;
            for (int j = 0; j < n; ++j) A[size_t(r * n + j)] -= f * A[size_t(c * n + j)], I[size_t(r * n + j)] -= f * I[size_t(c * n + j)];
        }
    }
    B.order = k, B.n = n, B.inv = std::move(I);
    B.knots.assign(U.begin() + 1, U.end() - 1);
    return true;
}

std::unique_ptr<ON_NurbsCurve> interpolate(const std::vector<ON_3dPoint>& pts)
{
    std::vector<double> t(pts.size());
    double acc = 0;
    t[0] = 0;
    for (size_t i = 1; i < pts.size(); ++i) t[i] = acc += std::max(1e-9, pts[i].DistanceTo(pts[i - 1]));
    Basis B;
    if (!basisFor(t, B)) return nullptr;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, B.order, B.n);
    for (int i = 0; i < int(B.knots.size()); ++i) c->SetKnot(i, B.knots[size_t(i)]);
    for (int j = 0; j < B.n; ++j) {
        ON_3dPoint p(0, 0, 0);
        for (int r = 0; r < B.n; ++r) p += B.inv[size_t(j * B.n + r)] * pts[size_t(r)];
        c->SetCV(j, p);
    }
    return c;
}

// ---------------------------------------------------------------- the maps

struct Sec {
    enum Kind { Twist, Lean, Taper, Bend } kind = Twist;
    double h0 = 0, h1 = 0;   // where it works (above z0); above h1 it holds
    double amount = 0;       // twist: radians over h0..h1; lean: run per rise; taper: end scale; bend: radius
    Pt anchor;               // in the plan, before any map
    ON_2dVector dir{0, 1};   // lean, bend
    // bend along a curve: frames sampled by length from h0
    std::vector<ON_3dPoint> spineP;
    std::vector<ON_3dVector> spineT, spineN, spineB;
    double spineStep = 0;
    double ramp(double h) const { return h1 > h0 ? std::clamp((h - h0) / (h1 - h0), 0.0, 1.0) : (h >= h0 ? 1.0 : 0.0); }
};

struct Chain {
    std::vector<Sec> secs;
    bool linearIn(double a, double b) const
    {
        for (const Sec& s : secs) {
            if (s.kind == Sec::Twist && s.amount != 0 && b > s.h0 && a < s.h1) return false;
            if (s.kind == Sec::Bend && b > s.h0) return false;
        }
        return true;
    }
    // Turning (radians) between a and b: for how many rows a curved stretch needs.
    double turnIn(double a, double b) const
    {
        double t = 0;
        for (const Sec& s : secs) {
            if (s.kind == Sec::Twist) t += std::fabs(s.amount) * std::fabs(s.ramp(b) - s.ramp(a));
            if (s.kind == Sec::Bend && b > s.h0) {
                const double len = b - std::max(a, s.h0);
                t += s.spineP.empty() ? len / s.amount : len / std::max(1e-9, s.spineStep) * 0.05;
            }
        }
        return t;
    }
    // The plan point p at height h (the maps' amounts read at hp: hp = h for true geometry, the storey's middle when
    // stepped).
    ON_3dPoint place(const Pt& p, double h, double hp) const
    {
        Pt q = p;
        std::vector<Pt> an;
        for (const Sec& s : secs) an.push_back(s.anchor);
        for (size_t k = 0; k < secs.size(); ++k) {
            const Sec& s = secs[k];
            const Pt a = an[k];
            auto apply = [&](Pt& x) {
                if (s.kind == Sec::Twist) {
                    const double th = s.amount * s.ramp(hp), c = std::cos(th), sn = std::sin(th);
                    const ON_2dVector d = x - a;
                    x = a + ON_2dVector(c * d.x - sn * d.y, sn * d.x + c * d.y);
                } else if (s.kind == Sec::Taper) {
                    const double sc = 1 + (s.amount - 1) * s.ramp(hp);
                    x = a + (x - a) * sc;
                } else if (s.kind == Sec::Lean) {
                    const double rise = std::clamp(hp, s.h0, std::max(s.h0, s.h1)) - s.h0;
                    x = x + s.dir * (s.amount * std::max(0.0, rise));
                }
            };
            if (s.kind == Sec::Bend) {
                if (hp <= s.h0) break;
                const ON_2dVector l = q - a;
                const double al = l * s.dir, be = l * perp(s.dir);
                const ON_3dVector d3(s.dir.x, s.dir.y, 0), p3(-s.dir.y, s.dir.x, 0), z3(0, 0, 1);
                const double sArc = hp - s.h0;
                ON_3dPoint C;
                ON_3dVector T, N, Bv;
                if (s.spineP.empty()) {
                    const double R = s.amount, ph = sArc / R;
                    C = ON_3dPoint(a.x, a.y, s.h0) + R * (1 - std::cos(ph)) * d3 + R * std::sin(ph) * z3;
                    T = std::sin(ph) * d3 + std::cos(ph) * z3;
                    N = std::cos(ph) * d3 - std::sin(ph) * z3;
                    Bv = p3;
                } else {
                    const double f = std::clamp(sArc / s.spineStep, 0.0, double(s.spineP.size() - 1));
                    const size_t i = std::min(size_t(f), s.spineP.size() - 2);
                    const double w = f - double(i);
                    C = s.spineP[i] * (1 - w) + s.spineP[i + 1] * w;
                    T = s.spineT[i] * (1 - w) + s.spineT[i + 1] * w;
                    N = s.spineN[i] * (1 - w) + s.spineN[i + 1] * w;
                    T.Unitize(), N.Unitize();
                    Bv = ON_CrossProduct(T, N);
                    C = C + ON_3dVector(a.x, a.y, s.h0);
                }
                return C + al * N + be * Bv + (h - hp) * T;
            }
            apply(q);
            for (size_t j = k + 1; j < secs.size(); ++j) apply(an[j]);
        }
        return ON_3dPoint(q.x, q.y, h);
    }
};

// ---------------------------------------------------------------- building faces

std::unique_ptr<ON_Brep> faceOf(ON_NurbsSurface& s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_NurbsSurface* p = new ON_NurbsSurface(s);
    if (!b->Create(p)) {
        delete p;
        return nullptr;
    }
    return b;
}

// The side faces over [a, b] (rows at hs) of every loop segment.
void sideFaces(const Shape& sh, const Chain& ch, const std::vector<double>& hs, double hpFixed, std::vector<std::unique_ptr<ON_Brep>>& out, double tol,
               bool& apexMade)
{
    const bool frozen = hpFixed >= 0;
    const int K = int(hs.size());
    Basis B;
    if (K > 2 && !basisFor(hs, B)) return;
    auto at = [&](const Pt& p, double h) { return ch.place(p, h, frozen ? hpFixed : h); };
    for (const Loop& loop : sh.loops)
        for (const Seg& s : loop.segs) {
            const int nu = s.CVCount();
            // A row that comes to a point (a pyramid's top): triangles for straight segments.
            if (K == 2) {
                ON_3dPoint c0, c1;
                s.GetCV(0, c0), s.GetCV(nu - 1, c1);
                const ON_3dPoint e0 = at(Pt(c0.x, c0.y), hs[1]), e1 = at(Pt(c1.x, c1.y), hs[1]);
                if (e0.DistanceTo(e1) < tol && s.Degree() == 1) {
                    ON_Polyline pl;
                    pl.Append(at(Pt(c0.x, c0.y), hs[0]));
                    pl.Append(at(Pt(c1.x, c1.y), hs[0]));
                    pl.Append(e0);
                    pl.Append(pl[0]);
                    ON_PolylineCurve pc(pl);
                    PlanarSurfaces ps = planarSurfaces({&pc}, ON_3dVector::ZAxis, tol);
                    if (!ps.breps.empty()) out.push_back(std::move(ps.breps[0]));
                    apexMade = true;
                    continue;
                }
            }
            const int nv = K == 2 ? 2 : B.n;
            ON_NurbsSurface srf(3, s.IsRational(), s.Order(), K == 2 ? 2 : B.order, nu, nv);
            for (int i = 0; i < s.KnotCount(); ++i) srf.SetKnot(0, i, s.Knot(i));
            if (K == 2) {
                srf.SetKnot(1, 0, hs[0]), srf.SetKnot(1, 1, hs[1]);
            } else {
                for (int i = 0; i < int(B.knots.size()); ++i) srf.SetKnot(1, i, B.knots[size_t(i)]);
            }
            for (int i = 0; i < nu; ++i) {
                ON_3dPoint c;
                s.GetCV(i, c);
                const double w = s.IsRational() ? s.Weight(i) : 1.0;
                std::vector<ON_3dPoint> rows;
                for (double h : hs) rows.push_back(at(Pt(c.x, c.y), h));
                for (int j = 0; j < nv; ++j) {
                    ON_3dPoint q(0, 0, 0);
                    if (K == 2) {
                        q = rows[size_t(j)];
                    } else {
                        for (int r = 0; r < B.n; ++r) q += B.inv[size_t(j * B.n + r)] * rows[size_t(r)];
                    }
                    if (s.IsRational()) srf.SetCV(i, j, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
                    else srf.SetCV(i, j, q);
                }
            }
            if (auto f = faceOf(srf)) out.push_back(std::move(f));
        }
}

// A solid swept from lo to hi (true geometry), or with every map read at hpFixed (one stepped storey).
std::unique_ptr<ON_Brep> sweep(const Shape& sh, const Chain& ch, double lo, double hi, double hpFixed, double tol, std::string& why)
{
    std::vector<double> cuts{lo, hi};
    if (hpFixed < 0)
        for (const Sec& s : ch.secs)
            for (double h : {s.h0, s.h1})
                if (h > lo + tol && h < hi - tol) cuts.push_back(h);
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [tol](double x, double y) { return std::fabs(x - y) <= tol; }), cuts.end());
    std::vector<std::unique_ptr<ON_Brep>> faces;
    bool apex = false;
    for (size_t k = 0; k + 1 < cuts.size(); ++k) {
        const double a = cuts[k], b = cuts[k + 1];
        std::vector<double> hs{a, b};
        if (hpFixed < 0 && !ch.linearIn(a, b)) {
            const int K = std::clamp(int(std::ceil(ch.turnIn(a, b) / (7.5 * kPi / 180))), 3, 240);
            hs.clear();
            for (int r = 0; r <= K; ++r) hs.push_back(a + (b - a) * r / K);
        }
        sideFaces(sh, ch, hs, hpFixed, faces, tol, apex);
    }
    if (faces.empty()) return why = "no faces could be made", nullptr;
    std::vector<const ON_Brep*> ptrs;
    for (auto& f : faces) ptrs.push_back(f.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    // Every face joined: one shell per plan loop (a plan with holes has several until the ends are capped).
    size_t joined = 0;
    for (const auto& u : j.used) joined += u.size();
    if (j.breps.empty() || joined != faces.size() || j.breps.size() > sh.loops.size()) {
        if (std::getenv("DN59A_DEBUG"))
            std::fprintf(stderr, "join: %zu faces, %zu breps, %zu joined, partial %d\n", faces.size(), j.breps.size(), joined, j.partial);
        return why = "the side faces do not join into one (they cross or part)", nullptr;
    }
    ON_Brep shells = *j.breps[0];
    for (size_t k = 1; k < j.breps.size(); ++k) shells.Append(*j.breps[k]);
    CapResult cap = capPlanarHoles(shells, tol);
    std::unique_ptr<ON_Brep> b = cap.brep ? std::move(cap.brep) : std::make_unique<ON_Brep>(shells);
    if (!b->IsSolid()) return why = cap.nonPlanar ? "its top or foot is not flat, so it cannot be closed" : "it does not close into a solid", nullptr;
    if (!b->IsValid()) return why = "the solid made is not valid", nullptr;
    (void)apex;
    return b;
}

std::unique_ptr<ON_Brep> boxOf(const ON_3dPoint c[8])
{
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return b;
}

// Two rings' shared area (via the arrangement).
double overlapArea(const Ring& a, const Ring& b, double eps)
{
    std::vector<urban::Seg> segs;
    urban::addSegments(a, segs);
    urban::addSegments(b, segs);
    double s = 0;
    for (const Region& r : urban::regionWhere(segs, eps, [&](const Pt& p) { return urban::inRing(a, p) && urban::inRing(b, p); })) s += r.area();
    return s;
}

const std::vector<ON_Color>& palette(const std::string& name)
{
    // Our own sets: strong primaries for cells read from afar, soft ones, and greys.
    static const std::vector<ON_Color> bright{ON_Color(231, 76, 60),  ON_Color(243, 181, 32), ON_Color(41, 128, 214), ON_Color(39, 174, 96),
                                              ON_Color(240, 150, 170), ON_Color(142, 68, 173), ON_Color(245, 243, 236), ON_Color(26, 188, 156)};
    static const std::vector<ON_Color> pastel{ON_Color(244, 200, 190), ON_Color(250, 228, 170), ON_Color(186, 214, 238), ON_Color(196, 230, 200),
                                              ON_Color(225, 205, 235), ON_Color(240, 238, 230)};
    static const std::vector<ON_Color> mono{ON_Color(245, 245, 242), ON_Color(215, 215, 212), ON_Color(180, 180, 178), ON_Color(120, 120, 120)};
    if (name == "pastel") return pastel;
    if (name == "mono" || name == "grey" || name == "gray") return mono;
    return bright;
}

bool readColours(const std::string& text, std::vector<ON_Color>& out, bool& none, std::string& why)
{
    none = false;
    out.clear();
    std::istringstream is(text);
    std::string w;
    std::vector<std::string> words;
    while (is >> w) words.push_back(w);
    if (words.empty()) return out = palette("bright"), true;
    if (words.size() == 1 && words[0][0] != '#') {
        const std::string l = lower(words[0]);
        if (l == "none") return none = true, true;
        if (l != "bright" && l != "pastel" && l != "mono" && l != "grey" && l != "gray")
            return why = "pixel: colours are bright, pastel, mono, none or #rrggbb/#rrggbb (not \"" + words[0] + "\")", false;
        return out = palette(l), true;
    }
    for (const std::string& c : words) {
        if (c.size() != 7 || c[0] != '#') return why = "pixel: a colour is #rrggbb (not \"" + c + "\")", false;
        const unsigned long v = std::strtoul(c.c_str() + 1, nullptr, 16);
        out.push_back(ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255)));
    }
    return true;
}

Pt anchorOf(const Ring& r, const std::string& about, std::string& why)
{
    const Pt c = urban::centroid(r);
    const std::string l = lower(about);
    if (l.empty() || l == "centre" || l == "center" || l == "middle") return c;
    double b = 0;
    if (!bearingOf(l, b)) {
        why = "about is centre or a corner or side (NE, S ...), not \"" + about + "\"";
        return c;
    }
    const ON_2dVector d = dirOf(b);
    double best = -1e300;
    Pt far = c;
    for (const Pt& p : r)
        if ((p - c) * d > best) best = (p - c) * d, far = p;
    if (l.size() == 2) return far;          // a corner: the plan's point farthest that way
    return c + d * best;                    // a side: on it, opposite the centre
}

}  // namespace

// ================================================================ public

const std::vector<std::string>& formOps()
{
    static const std::vector<std::string> v = [] {
        std::vector<std::string> n;
        for (const OpInfo& i : opInfos()) n.push_back(i.name);
        return n;
    }();
    return v;
}

bool isFormOp(const std::string& op) { return infoOf(lower(op)) != nullptr; }

void readFormFields(const dn::json::Value& o, Op& m)
{
    auto str = [&](const char* k, std::string& f, bool low = false) {
        if (const auto* v = o.get(k); v && v->isString()) f = low ? lower(v->s) : v->s;
    };
    auto nm = [&](const char* k, double& f) {
        if (const auto* v = o.get(k); v && v->isNumber()) f = v->n;
    };
    auto it = [&](const char* k, int& f) {
        if (const auto* v = o.get(k); v && v->isNumber()) f = int(std::lround(v->n));
    };
    nm("angle", m.angle), str("per", m.per, true), str("about", m.about), str("toward", m.toward), nm("scale", m.scale), nm("radius", m.radius);
    str("shape", m.shape, true), nm("low", m.low), nm("cell", m.cell), nm("across", m.across), it("seed", m.seed), nm("share", m.share);
    str("rule", m.rule, true), str("cells", m.cells), nm("push", m.push), str("by", m.by, true), it("count", m.count), nm("length", m.length);
    nm("amplitude", m.amplitude), nm("waves", m.waves), nm("gap", m.gap), str("along", m.along, true), str("mode", m.mode, true);
    str("colours", m.colours);
    str("corners", m.sides);
    str("heights", m.heights), nm("tilt", m.tilt);  // card 59D
    for (const char* k : {"slope", "walkable"})
        if (const auto* v = o.get(k)) {
            double r = 0;
            if (v->isNumber()) r = v->n;
            else if (v->isString() && !readRatio(v->s, r)) continue;
            (std::string(k) == "slope" ? m.slope : m.walkable) = r;
        }
    for (std::string* s : {&m.rule, &m.cells, &m.colours, &m.heights})
        for (char& c : *s)
            if (c == '/' || c == '|' || c == ',') c = ' ';
}

bool parseOps(const std::string& text, double m, std::vector<Op>& out, std::string& why)
{
    out.clear();
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return true;
    if (text[first] == '[' || text[first] == '{') {
        std::string jwhy;
        auto v = dn::json::parse(text, &jwhy);
        if (!v) return why = "the operations are not valid JSON: " + jwhy, false;
        std::vector<dn::json::Value> items = v->isArray() ? v->items : std::vector<dn::json::Value>{*v};
        for (const auto& o : items) {
            if (!o.isObject()) return why = "each operation is an object with \"op\"", false;
            Op op;
            op.op = lower(o.str("op"));
            if (!isFormOp(op.op)) return why = "\"" + op.op + "\" is not a mass operation", false;
            op.storeys = int(std::lround(o.num("storeys", 1)));
            op.width = o.num("width", 0), op.shift = o.num("shift", 0), op.depth = o.num("depth", 0);
            op.from = int(std::lround(o.num("from", 0))), op.to = int(std::lround(o.num("to", -1)));
            op.sides = o.str("corners", "all");
            readFormFields(o, op);
            out.push_back(op);
        }
        return true;
    }
    std::string cur;
    std::vector<std::string> parts;
    for (char c : text) {
        if (c == ';' || c == '\n') parts.push_back(cur), cur.clear();
        else cur += c;
    }
    parts.push_back(cur);
    for (const std::string& p : parts) {
        if (p.find_first_not_of(" \t\r") == std::string::npos) continue;
        Op o;
        if (!readOne(p, m, o, why)) {
            if (why.empty()) why = "an operation could not be read";
            return false;
        }
        out.push_back(o);
    }
    return true;
}

std::string opText(const Op& o, double m)
{
    std::string s = o.op;
    auto add = [&](const std::string& k, const std::string& v) { s += " " + k + "=" + v; };
    auto len = [&](double v) { return num(v * m); };
    if (o.op == "twist") add("angle", num(o.angle)), add("per", o.per), add("about", o.about);
    if (o.op == "lean") add("angle", num(o.angle)), add("toward", o.toward.empty() ? "N" : o.toward);
    if (o.op == "taper" || o.op == "pyramid" || o.op == "inverted") {
        if (o.scale >= 0) add("scale", num(o.scale));
        add("about", o.about);
    }
    if (o.op == "bend") {
        add("angle", num(o.angle));
        if (o.radius > 0) add("radius", len(o.radius));
        if (!o.toward.empty()) add("toward", o.toward);
    }
    if (o.op == "round") {
        if (o.radius > 0) add("radius", len(o.radius));
        if (!o.shape.empty()) add("shape", o.shape);
    }
    if (o.op == "ramp" || o.op == "pull") {
        if (o.slope > 0) add("slope", "1:" + num(1 / o.slope));
        if (o.low >= 0) add("low", len(o.low));
        if (!o.toward.empty()) add("toward", o.toward);
        if (!o.heights.empty()) {
            std::string h = o.heights;
            for (char& c : h)
                if (c == ' ') c = '/';
            add("heights", h);
        }
    }
    if (o.op == "pixel") {
        if (o.cell > 0) add("cell", len(o.cell));
        if (!o.rule.empty()) {
            std::string r = o.rule;
            for (char& c : r)
                if (c == ' ') c = '/';
            add("rule", r);
        }
        if (o.share >= 0) add("share", num(o.share));
        add("seed", std::to_string(o.seed));
        if (o.by != "random") add("by", o.by);
    }
    if (o.op == "stack") {
        add("count", std::to_string(o.count)), add("angle", num(o.angle));
        if (o.tilt != 0) add("tilt", num(o.tilt));
    }
    if (o.op == "path") {
        if (!o.shape.empty()) add("shape", o.shape);
        if (o.width > 0) add("width", len(o.width));
    }
    if ((o.op == "twist" || o.op == "lean" || o.op == "taper" || o.op == "pixel") && o.from != 0) add("from", std::to_string(o.from));
    if (o.mode == "stepped") add("mode", "stepped");
    return s;
}

Region regionOfCurves(const std::vector<std::shared_ptr<const ON_Curve>>& curves, double m)
{
    Shape sh;
    for (size_t i = 0; i < curves.size(); ++i) {
        Loop l;
        if (curves[i] && loopOfCurve(*curves[i], i == 0, 1e-6 * m, l)) sh.loops.push_back(l);
    }
    return sh.loops.empty() ? Region{} : regionOf(sh, m);
}

bool planFromGeometry(const ON_Geometry& g, double tol, Request& rq, std::string& why)
{
    if (const ON_Curve* c = ON_Curve::Cast(&g)) {
        if (!c->IsClosed()) return why = "an open curve is no footprint", false;
        ON_Plane pl;
        if (!c->IsPlanar(&pl, std::max(tol, 1e-9)) || std::fabs(pl.zaxis.z) < 0.999) return why = "the footprint curve is not level", false;
        std::shared_ptr<ON_Curve> flat(c->DuplicateCurve());
        rq.z0 = c->PointAtStart().z;
        flat->Translate(ON_3dVector(0, 0, -rq.z0));
        rq.curves = {flat};
        rq.plan = Region{};
        return true;
    }
    std::unique_ptr<ON_Brep> own;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b) {
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) own.reset(e->BrepForm()), b = own.get();
    }
    if (!b) return why = "a footprint is a closed curve or a closed solid", false;
    const ON_BoundingBox bb = b->BoundingBox();
    const double h = bb.m_max.z - bb.m_min.z;
    if (!(h > tol)) return why = "the solid has no height", false;
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin.z = bb.m_min.z + std::min(0.01 * h, 10 * tol + 1e-3 * h);
    pl.UpdateEquation();
    PlaneCut cut = cutWithPlane({b}, pl, tol);
    std::vector<std::shared_ptr<const ON_Curve>> cs;
    for (auto& c : cut.curves)
        if (c && c->IsClosed()) {
            std::shared_ptr<ON_Curve> f(c->DuplicateCurve());
            f->Translate(ON_3dVector(0, 0, -pl.origin.z));
            cs.push_back(f);
        }
    if (cs.empty()) return why = "the solid has no closed outline at its foot", false;
    std::sort(cs.begin(), cs.end(), [](const auto& x, const auto& y) {
        double ax = 0, ay = 0;
        ON_BoundingBox bx = x->BoundingBox(), by = y->BoundingBox();
        ax = bx.Diagonal().Length(), ay = by.Diagonal().Length();
        return ax > ay;
    });
    rq.curves = cs;
    rq.plan = Region{};
    rq.z0 = bb.m_min.z;
    if (rq.height <= 0) rq.height = h;
    return true;
}

bool Form::planAt(double z, Region& out) const
{
    if (!cellRects.empty()) {
        std::vector<urban::Seg> segs;
        std::vector<const Ring*> on;
        for (const CellRect& c : cellRects)
            if (z > c.z0 && z < c.z1) on.push_back(&c.ring), urban::addSegments(c.ring, segs);
        if (on.empty()) return false;
        auto regs = urban::regionWhere(segs, std::max(tol, 1e-4 * m), [&](const Pt& p) {
            for (const Ring* r : on)
                if (urban::inRing(*r, p)) return true;
            return false;
        });
        if (regs.empty()) return false;
        out = *std::max_element(regs.begin(), regs.end(), [](const Region& a, const Region& b) { return a.area() < b.area(); });
        return true;
    }
    // Card 59D: a plane through a corner of a cut (a warped roof's low corner) can leave the section open: a hair above
    // and below are tried before saying there is none.
    static thread_local int retry = 0;
    if (retry == 0) {
        ++retry;
        bool ok = false;
        for (double dz : {0.0, 0.05, -0.05, 0.2, -0.2})
            if ((ok = planAt(z + dz * m, out))) break;
        --retry;
        return ok;
    }
    std::vector<const ON_Geometry*> gs;
    for (const Piece& p : pieces)
        if (p.brep && p.cut) gs.push_back(p.brep.get());
    if (gs.empty()) return false;
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin.z = z;
    pl.UpdateEquation();
    if (unionPlans && gs.size() > 1) {
        // Card 59D: pieces that overlap (shards): each one's section, then their union.
        std::vector<Region> parts;
        for (const ON_Geometry* g : gs) {
            Form one;
            one.tol = tol, one.m = m;
            Piece p;
            p.brep.reset(ON_Brep::Cast(g)->Duplicate());
            one.pieces.push_back(std::move(p));
            Region r;
            if (one.planAt(z, r)) parts.push_back(r);
        }
        if (parts.empty()) return false;
        if (parts.size() == 1) return out = parts[0], true;
        std::vector<urban::Seg> segs;
        for (const Region& r : parts) urban::addSegments(r, segs);
        auto regs = urban::regionWhere(segs, std::max(tol, 1e-4 * m), [&](const Pt& q) {
            for (const Region& r : parts)
                if (r.contains(q)) return true;
            return false;
        });
        if (regs.empty()) return false;
        out = *std::max_element(regs.begin(), regs.end(), [](const Region& a, const Region& b) { return a.area() < b.area(); });
        return true;
    }
    PlaneCut cut = cutWithPlane(gs, pl, tol);
    std::vector<Ring> rings;
    for (const auto& c : cut.curves) {
        if (!c || !c->IsClosed()) continue;
        Ring r;
        ON_SimpleArray<ON_3dPoint> poly;
        if (c->IsPolyline(&poly) >= 4) {
            for (int i = 0; i + 1 < poly.Count(); ++i) r.push_back(Pt(poly[i].x, poly[i].y));
        } else {
            const double l = curveLength(*c);
            const int n = std::clamp(int(std::ceil(l / (1.0 * m))), 16, 720);
            const ON_Interval d = c->Domain();
            for (int i = 0; i < n; ++i) {
                const ON_3dPoint p = c->PointAt(d.ParameterAt(double(i) / n));
                r.push_back(Pt(p.x, p.y));
            }
        }
        if (r.size() >= 3) rings.push_back(urban::simplify(r, std::max(tol, 1e-3 * m)));
    }
    if (rings.empty()) return false;
    // The largest ring with the rings inside it as holes.
    std::sort(rings.begin(), rings.end(), [](const Ring& a, const Ring& b) { return std::fabs(urban::signedArea(a)) > std::fabs(urban::signedArea(b)); });
    out = Region{rings[0], {}};
    if (urban::signedArea(out.outer) < 0) std::reverse(out.outer.begin(), out.outer.end());
    for (size_t i = 1; i < rings.size(); ++i)
        if (!rings[i].empty() && urban::inRing(out.outer, rings[i][0])) {
            Ring h = rings[i];
            if (urban::signedArea(h) > 0) std::reverse(h.begin(), h.end());
            out.holes.push_back(h);
        }
    return out.outer.size() >= 3;
}

Form makeForm(const Request& rq)
{
    Form F;
    const double m = rq.m > 0 ? rq.m : 1, tol = rq.tol > 0 ? rq.tol : 1e-3 * m;
    F.tol = tol, F.m = m;
    auto fail = [&F](const std::string& w) -> Form {
        F.ok = false, F.why = w, F.pieces.clear(), F.cellRects.clear();
        return std::move(F);
    };
    // ---- the plan
    Shape sh;
    if (!rq.curves.empty()) {
        for (size_t i = 0; i < rq.curves.size(); ++i) {
            Loop l;
            if (!rq.curves[i] || !loopOfCurve(*rq.curves[i], i == 0, tol, l)) return fail("the plan's curve " + std::to_string(i + 1) + " is not a closed curve");
            sh.loops.push_back(l);
        }
    } else {
        if (rq.plan.outer.size() < 3) return fail("there is no plan (give a closed outline)");
        sh = shapeOfRegion(rq.plan);
    }
    Region plan = regionOf(sh, m);
    if (!(plan.area() > 1 * m * m)) return fail("the plan is too small (under 1 m²)");

    // ---- heights and storeys
    double sh0 = rq.storeyHeight > 0 ? rq.storeyHeight : 3.5 * m;
    std::vector<double> lv = rq.levels;
    double H = rq.height;
    if (lv.size() < 2) {
        int n = rq.storeys;
        if (H <= 0) H = (n > 0 ? n : 10) * sh0;
        if (n <= 0) n = std::max(1, int(std::lround(H / sh0)));
        if (n > 300) return fail("at most 300 storeys");
        lv.clear();
        for (int i = 0; i <= n; ++i) lv.push_back(H * i / n);
    } else {
        H = lv.back();
    }
    const int n = int(lv.size()) - 1;
    auto level = [&](int k) {
        if (k < 0) k = n + k;
        return lv[size_t(std::clamp(k, 0, n))];
    };
    auto storeyAt = [&](double h) {
        for (int i = 0; i < n; ++i)
            if (h < lv[size_t(i + 1)] - 1e-9) return i;
        return n - 1;
    };
    const double typical = H / n;

    // ---- read the ops in order
    Chain ch;
    bool stepped = false, bendSeen = false;
    const Op* pixel = nullptr;
    const Op* stack = nullptr;
    std::vector<const Op*> roofs;
    for (const Op& o0 : rq.ops) {
        const std::string op = lower(o0.op);
        const Op& o = o0;
        if (!isFormOp(op)) return fail("\"" + o.op + "\" is not a mass operation here (they are twist, lean, taper, pyramid, inverted, bend, round, ramp, pull, pixel, stack, path)");
        const bool section = op == "twist" || op == "lean" || op == "taper" || op == "pyramid" || op == "inverted" || op == "bend";
        if (section && bendSeen) return fail("bend comes after twist, lean and taper: write " + op + " before bend");
        if (section && o.mode == "stepped") stepped = true;
        if (section && !o.mode.empty() && o.mode != "true" && o.mode != "stepped") return fail(op + ": mode is true or stepped (not \"" + o.mode + "\")");
        const double h0 = level(o.from), h1 = o.to < 0 ? H : level(o.to + 1);
        if (section && !(h1 > h0)) return fail(op + ": from storey " + std::to_string(o.from) + " to " + std::to_string(o.to) + " leaves no height");
        std::string why;
        if (op == "twist") {
            Sec s;
            s.kind = Sec::Twist, s.h0 = h0, s.h1 = h1;
            if (o.per != "total" && o.per != "storey" && !o.per.empty()) return fail("twist: per is total or storey (not \"" + o.per + "\")");
            const double perStorey = o.per == "storey" ? o.angle : o.angle * typical / (h1 - h0);
            double total = o.per == "storey" ? o.angle * (h1 - h0) / typical : o.angle;
            if (std::fabs(perStorey) > 45 && o.fromStyle) {
                // Card 75C: a style's twist on a mass too low for it (parametric's 90° on a one- or two-storey plot): the
                // most the storeys carry, said, rather than no building.
                const double eased = std::copysign(45.0, perStorey) * (h1 - h0) / typical;
                F.notes.push_back("twist eased from " + num(total) + "° to " + num(eased) + "°: 45° a storey at most on a mass this low");
                total = eased;
            } else if (std::fabs(perStorey) > 45) {
                return fail("twist: " + num(perStorey) + "° a storey is more than 45°: the storeys would shear apart");
            }
            s.amount = total * kPi / 180;
            s.anchor = anchorOf(plan.outer, o.about, why);
            if (!why.empty()) return fail("twist: " + why);
            ch.secs.push_back(s);
            F.notes.push_back("twist " + num(total) + "° over " + metres(h1 - h0, m) + " (" + num(total * typical / (h1 - h0)) + "° a storey)");
        } else if (op == "lean") {
            if (!(std::fabs(o.angle) < 60)) return fail("lean: " + num(o.angle) + "° is too far: walls lean at most 60°");
            Sec s;
            s.kind = Sec::Lean, s.h0 = h0, s.h1 = h1;
            double b = 0;
            if (!bearingOf(o.toward.empty() ? "N" : o.toward, b)) return fail("lean: toward is a compass word or a bearing (not \"" + o.toward + "\")");
            s.dir = dirOf(b), s.amount = std::tan(o.angle * kPi / 180);
            ch.secs.push_back(s);
        } else if (op == "taper" || op == "pyramid" || op == "inverted") {
            double sc = o.scale >= 0 ? o.scale : op == "taper" ? 0.6 : op == "pyramid" ? 0 : 1.6;
            if (op == "inverted" && sc < 1) return fail("inverted: the top is larger: scale more than 1 (not " + num(sc) + ")");
            if (!(sc >= 0) || sc > 4) return fail(op + ": scale is the top against the foot, 0 to 4 (not " + num(sc) + ")");
            bool curved = false;
            for (const Loop& l : sh.loops)
                for (const Seg& s : l.segs) curved = curved || !(s.Degree() == 1 && s.CVCount() == 2);
            if (sc < 1e-6 && (curved || sh.loops.size() > 1 || h1 < H)) {
                return fail(op + ": a point at the top needs a straight-sided plan without holes reaching the top; give scale=0.05 for a near point");
            }
            Sec s;
            s.kind = Sec::Taper, s.h0 = h0, s.h1 = h1, s.amount = sc;
            s.anchor = anchorOf(plan.outer, o.about, why);
            if (!why.empty()) return fail(op + ": " + why);
            ch.secs.push_back(s);
        } else if (op == "bend") {
            bendSeen = true;
            Sec s;
            s.kind = Sec::Bend, s.h0 = h0, s.h1 = H;
            double b = 0;
            if (!bearingOf(o.toward.empty() ? "N" : o.toward, b)) return fail("bend: toward is a compass word or a bearing (not \"" + o.toward + "\")");
            s.dir = dirOf(b);
            s.anchor = urban::centroid(plan.outer);
            if (o.along == "path") {
                if (!rq.path) return fail("bend along=path: give a Path curve");
                const ON_Curve& c = *rq.path;
                // Parameters by length along the path (a table of fine samples).
                const int fine = 2048;
                std::vector<double> ts(fine + 1), ls(fine + 1, 0.0);
                {
                    const ON_Interval dd = c.Domain();
                    ON_3dPoint prev = c.PointAt(dd.Min());
                    for (int i = 0; i <= fine; ++i) {
                        ts[size_t(i)] = dd.ParameterAt(double(i) / fine);
                        const ON_3dPoint q = c.PointAt(ts[size_t(i)]);
                        if (i) ls[size_t(i)] = ls[size_t(i - 1)] + q.DistanceTo(prev);
                        prev = q;
                    }
                }
                const double len = ls.back();
                auto paramAt = [&](double f) {
                    const double target = f * len;
                    const size_t k = size_t(std::lower_bound(ls.begin(), ls.end(), target) - ls.begin());
                    if (k == 0) return ts[0];
                    if (k >= ls.size()) return ts.back();
                    const double w = (target - ls[k - 1]) / std::max(1e-12, ls[k] - ls[k - 1]);
                    return ts[k - 1] + (ts[k] - ts[k - 1]) * w;
                };
                if (!(len > tol)) return fail("bend: the path has no length");
                const int M = std::clamp(int(std::ceil(len / (0.5 * m))), 16, 600);
                s.spineStep = len / M;
                const ON_3dPoint start = c.PointAtStart();
                ON_3dVector N3(s.dir.x, s.dir.y, 0);
                for (int i = 0; i <= M; ++i) {
                    const double t = paramAt(double(i) / M);
                    ON_3dVector T = c.TangentAt(t);
                    ON_3dPoint P = c.PointAt(t) - ON_3dVector(start);
                    if (i == 0) {
                        N3 = N3 - (N3 * T) * T;
                        if (!N3.Unitize()) return fail("bend: the path starts along the bend's direction");
                        if (T.z < 0.98) F.notes.push_back("bend: the path does not start upright, so the foot is tilted with it");
                    } else {
                        // Rotation-minimising: the last normal turned with the tangent (double reflection, simplified).
                        const ON_3dVector v1 = P - s.spineP.back();
                        const double c1 = v1 * v1;
                        if (c1 > 0) {
                            const ON_3dVector rL = N3 - (2 / c1) * (v1 * N3) * v1, tL = s.spineT.back() - (2 / c1) * (v1 * s.spineT.back()) * v1;
                            const ON_3dVector v2 = T - tL;
                            const double c2 = v2 * v2;
                            N3 = c2 > 0 ? rL - (2 / c2) * (v2 * rL) * v2 : rL;
                        }
                        N3 = N3 - (N3 * T) * T;
                        N3.Unitize();
                    }
                    s.spineP.push_back(P), s.spineT.push_back(T), s.spineN.push_back(N3), s.spineB.push_back(ON_CrossProduct(T, N3));
                }
                if (std::fabs(len - (H - h0)) > 0.01 * m) F.notes.push_back("bend: the mass follows the path's length (" + metres(len, m) + " above where the bend starts)");
                // The height is the path's from h0 on.
                const double newH = h0 + len;
                if (std::fabs(newH - H) > tol) {
                    for (double& x : lv) x *= newH / H;
                    H = newH;
                    s.h1 = H;
                }
            } else {
                double R = o.radius > 0 ? o.radius * m : 0;
                if (R <= 0) {
                    if (!(std::fabs(o.angle) > 0)) return fail("bend: give an angle (degrees over the height) or a radius");
                    if (std::fabs(o.angle) > 180) return fail("bend: at most 180° (the top would come back down)");
                    R = (H - h0) / (std::fabs(o.angle) * kPi / 180);
                    if (o.angle < 0) s.dir = -s.dir;
                }
                // The inner side must not fold: the plan's reach toward the bend less than the radius.
                double reach = 0;
                for (const Pt& p : plan.outer) reach = std::max(reach, (p - s.anchor) * s.dir);
                if (reach >= R * 0.98)
                    return fail("bend: a radius of " + metres(R, m) + " is tighter than the block is deep toward the bend (" + metres(reach, m) +
                                "): the inner wall would fold through itself");
                if ((H - h0) / R > kPi * 1.001) return fail("bend: more than 180° over the height");
                s.amount = R;
                F.notes.push_back("bend over a radius of " + metres(R, m) + " (" + num((H - h0) / R * 180 / kPi) + "°)");
            }
            ch.secs.push_back(s);
        } else if (op == "round") {
            const std::string shape = o.shape.empty() ? "corners" : o.shape;
            if (shape == "corners") {
                const double r = o.radius * m;
                if (!(r > 0)) return fail("round: give a corner radius (round 4)");
                Shape out;
                for (size_t li = 0; li < sh.loops.size(); ++li) {
                    const Loop& L = sh.loops[li];
                    for (const Seg& s : L.segs)
                        if (!(s.Degree() == 1 && s.CVCount() == 2)) return fail("round: rounds the corners of straight-sided plans (this one is already curved)");
                    const Ring rg = ringOf(L, m);
                    const size_t N = rg.size();
                    std::vector<double> t(N, 0);
                    std::vector<bool> on(N, false);
                    const Pt c = urban::centroid(plan.outer);
                    for (size_t i = 0; i < N; ++i) {
                        const Pt p = rg[(i + N - 1) % N], v = rg[i], q = rg[(i + 1) % N];
                        ON_2dVector e1 = p - v, e2 = q - v;
                        const double l1 = e1.Length(), l2 = e2.Length();
                        e1.Unitize(), e2.Unitize();
                        const double al = std::acos(std::clamp(e1 * e2, -1.0, 1.0));
                        if (al > kPi * 0.995) continue;  // straight on
                        if (!o.sides.empty() && lower(o.sides) != "all") {
                            const ON_2dVector dv = v - c;
                            const double bb = std::fmod(std::atan2(dv.x, dv.y) * 180 / kPi + 360, 360);
                            static const char* const c8[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
                            const std::string word = c8[int(std::floor(std::fmod(bb + 22.5, 360) / 45)) % 8];
                            std::istringstream is(o.sides);
                            std::string w;
                            bool hit = false;
                            while (is >> w) hit = hit || lower(w) == lower(word) || lower(w) == "all";
                            if (!hit) continue;
                        }
                        t[i] = r / std::tan(al / 2);
                        on[i] = true;
                        (void)l1, (void)l2;
                    }
                    for (size_t i = 0; i < N; ++i) {
                        const double l = rg[i].DistanceTo(rg[(i + 1) % N]);
                        if (t[i] + t[(i + 1) % N] > l * 1.0001)
                            return fail("round: a radius of " + metres(r, m) + " does not fit the side of " + metres(l, m) + " (the arcs at its ends would overlap); give a smaller radius");
                    }
                    Loop nl;
                    for (size_t i = 0; i < N; ++i) {
                        const Pt v = rg[i], q = rg[(i + 1) % N];
                        ON_2dVector e = q - v;
                        e.Unitize();
                        const Pt a = v + e * t[i], b = q - e * t[(i + 1) % N];
                        if (a.DistanceTo(b) > tol) nl.segs.push_back(lineSeg(a, b));
                        // The corner at q.
                        const size_t j = (i + 1) % N;
                        if (!on[j]) continue;
                        const Pt w = rg[(j + 1) % N];
                        ON_2dVector e2 = w - q;
                        e2.Unitize();
                        const Pt s0 = q - e * t[j], s1 = q + e2 * t[j];
                        ON_2dVector bis = (-e) + e2;
                        bis.Unitize();
                        const double al = std::acos(std::clamp((-e) * e2, -1.0, 1.0));
                        const Pt cen = q + bis * (r / std::sin(al / 2));
                        const Pt mid = cen + (q - cen) * (r / (q - cen).Length());
                        ON_Arc arc(ON_3dPoint(s0.x, s0.y, 0), ON_3dPoint(mid.x, mid.y, 0), ON_3dPoint(s1.x, s1.y, 0));
                        ON_ArcCurve ac(arc);
                        Seg sg;
                        ac.GetNurbForm(sg);
                        nl.segs.push_back(sg);
                    }
                    // Start the loop at a line (the corner arcs were added after their sides).
                    out.loops.push_back(nl);
                }
                sh = out;
            } else if (shape == "capsule" || shape == "ellipse") {
                if (sh.loops.size() > 1) return fail("round " + shape + ": the plan has holes; a " + shape + " has none");
                const urban::Obb box = urban::orientedBox(plan.outer);
                const ON_2dVector u = box.u, v = perp(box.u);
                const double a = o.length > 0 ? o.length * m / 2 : box.hu, b = o.width > 0 ? o.width * m / 2 : box.hv;
                Loop L;
                const double rot = std::atan2(u.y, u.x);
                if (shape == "ellipse") {
                    ON_Plane pl(ON_3dPoint(box.c.x, box.c.y, 0), ON_3dVector(u.x, u.y, 0), ON_3dVector(v.x, v.y, 0));
                    ON_Ellipse el(pl, a, b);
                    ON_NurbsCurve nc;
                    el.GetNurbForm(nc);
                    const ON_Interval d = nc.Domain();
                    for (int k = 0; k < 4; ++k) {
                        Seg s = nc;
                        s.Trim(ON_Interval(d.ParameterAt(k / 4.0), d.ParameterAt((k + 1) / 4.0)));
                        L.segs.push_back(s);
                    }
                } else {
                    const double r = std::min(a, b), straight = std::max(a, b) - r;
                    const ON_2dVector ax = a >= b ? u : v, ay = perp(ax);
                    const double r0 = std::atan2(ax.y, ax.x);
                    const Pt c1 = box.c + ax * straight, c0 = box.c - ax * straight;
                    addArcs(L.segs, c1, r, r0 - kPi / 2, r0 + kPi / 2);
                    if (straight > tol) L.segs.push_back(lineSeg(c1 + ay * r, c0 + ay * r));
                    addArcs(L.segs, c0, r, r0 + kPi / 2, r0 + 3 * kPi / 2);
                    if (straight > tol) L.segs.push_back(lineSeg(c0 - ay * r, c1 - ay * r));
                }
                (void)rot;
                sh.loops = {L};
            } else if (shape == "curve") {
                if (!rq.path || !rq.path->IsClosed()) return fail("round shape=curve: give a closed Path curve as the plan");
                Loop L;
                if (!loopOfCurve(*rq.path, true, tol, L)) return fail("round shape=curve: the Path curve cannot be read as a plan");
                sh.loops = {L};
            } else {
                return fail("round: shape is corners, capsule, ellipse or curve (not \"" + shape + "\")");
            }
            plan = regionOf(sh, m);
        } else if (op == "path") {
            const urban::Obb box = urban::orientedBox(plan.outer);
            const std::string shape = o.shape.empty() ? "snake" : o.shape;
            const double w = o.width > 0 ? o.width * m : std::min(12 * m, 2 * box.hv);
            if (!(w > 1 * m)) return fail("path: the band is at least 1 m wide");
            Shape out;
            if (shape == "ring") {
                const double R = o.radius > 0 ? o.radius * m : std::max(box.hu, box.hv) - w / 2;
                if (!(R > w / 2 * 1.02)) return fail("path ring: its radius (" + metres(R, m) + ") must be more than half the width (" + metres(w / 2, m) + ")");
                const double gap = o.gap * kPi / 180;
                if (gap < 0 || gap > kPi * 1.7) return fail("path ring: the gap is 0 to 300 degrees");
                Loop L;
                if (gap <= 0) {
                    addArcs(L.segs, box.c, R + w / 2, 0, 2 * kPi);
                    out.loops.push_back(L);
                    Loop Hh;
                    addArcs(Hh.segs, box.c, R - w / 2, 2 * kPi, 0);
                    out.loops.push_back(Hh);
                } else {
                    double b = 180;
                    if (!o.toward.empty() && !bearingOf(o.toward, b)) return fail("path: toward is a compass word or a bearing");
                    const ON_2dVector d = dirOf(b);
                    const double f0 = std::atan2(d.y, d.x), s = f0 + gap / 2, e = f0 + 2 * kPi - gap / 2;
                    addArcs(L.segs, box.c, R + w / 2, s, e);
                    const Pt oe = box.c + ON_2dVector(std::cos(e), std::sin(e)) * (R + w / 2), ie = box.c + ON_2dVector(std::cos(e), std::sin(e)) * (R - w / 2);
                    const Pt os = box.c + ON_2dVector(std::cos(s), std::sin(s)) * (R + w / 2), is = box.c + ON_2dVector(std::cos(s), std::sin(s)) * (R - w / 2);
                    L.segs.push_back(lineSeg(oe, ie));
                    addArcs(L.segs, box.c, R - w / 2, e, s);
                    L.segs.push_back(lineSeg(is, os));
                    out.loops.push_back(L);
                }
                F.notes.push_back("path ring: " + metres(w, m) + " wide round a radius of " + metres(R, m));
            } else if (shape == "snake") {
                const double L = o.length > 0 ? o.length * m : 2 * box.hu;
                const double waves = o.waves > 0 ? o.waves : 1;
                const double A = o.amplitude > 0 ? o.amplitude * m : std::max(box.hv - w / 2, 0.12 * L / waves);
                const double k = 2 * kPi * waves / L;
                if (A * k * k * (w / 2) >= 0.97)
                    return fail("path snake: its bends (tightest radius " + metres(1 / (A * k * k), m) + ") are tighter than half its width (" + metres(w / 2, m) +
                                "): the inner side would cross itself; give fewer waves, less amplitude or a narrower band");
                const int K = std::max(32, int(std::ceil(40 * waves)));
                std::vector<ON_3dPoint> left, right;
                const ON_2dVector u = box.u, v = perp(box.u);
                for (int i = 0; i <= K; ++i) {
                    const double x = -L / 2 + L * i / K, y = A * std::sin(k * (x + L / 2)), dy = A * k * std::cos(k * (x + L / 2));
                    ON_2dVector t = u + v * dy;
                    t.Unitize();
                    const ON_2dVector nn = perp(t);
                    const Pt c = box.c + u * x + v * y;
                    const Pt l = c + nn * (w / 2), r = c - nn * (w / 2);
                    left.push_back(ON_3dPoint(l.x, l.y, 0)), right.push_back(ON_3dPoint(r.x, r.y, 0));
                }
                auto cl = interpolate(left), cr = interpolate(right);
                if (!cl || !cr) return fail("path snake: its sides could not be drawn");
                Loop Lp;
                Lp.segs.push_back(*cr);
                Lp.segs.push_back(lineSeg(Pt(right.back().x, right.back().y), Pt(left.back().x, left.back().y)));
                cl->Reverse();
                Lp.segs.push_back(*cl);
                Lp.segs.push_back(lineSeg(Pt(left.front().x, left.front().y), Pt(right.front().x, right.front().y)));
                out.loops.push_back(Lp);
                F.notes.push_back("path snake: " + metres(L, m) + " long, " + metres(w, m) + " wide, " + num(waves) + " waves swaying " + metres(A, m));
            } else if (shape == "curve") {
                if (!rq.path) return fail("path shape=curve: give a Path curve");
                std::unique_ptr<ON_Curve> c(rq.path->DuplicateCurve());
                ON_Xform flat;
                flat.PlanarProjection(ON_Plane::World_xy);
                c->Transform(flat);
                const ON_Plane pl = ON_Plane::World_xy;
                OffsetResult a = offsetCurve(*c, pl, w / 2, OffsetCorner::Round, tol), b = offsetCurve(*c, pl, -w / 2, OffsetCorner::Round, tol);
                if (a.curves.size() != 1 || b.curves.size() != 1)
                    return fail("path: the band of " + metres(w, m) + " along the curve falls apart (the curve bends tighter than half the width)");
                auto segsOf = [&](const ON_Curve& cc, std::vector<Seg>& segs) {
                    if (const ON_PolyCurve* pc = ON_PolyCurve::Cast(&cc)) {
                        for (int i = 0; i < pc->Count(); ++i) {
                            Seg s;
                            if (pc->SegmentCurve(i) && pc->SegmentCurve(i)->GetNurbForm(s)) flatten(s), segs.push_back(s);
                        }
                    } else {
                        Seg s;
                        if (cc.GetNurbForm(s)) flatten(s), segs.push_back(s);
                    }
                };
                if (c->IsClosed()) {
                    Loop lo, li;
                    if (!loopOfCurve(*a.curves[0], true, tol, lo) || !loopOfCurve(*b.curves[0], false, tol, li)) return fail("path: the band's sides are not closed");
                    // The larger one is the outside.
                    if (std::fabs(urban::signedArea(ringOf(lo, m))) < std::fabs(urban::signedArea(ringOf(li, m)))) {
                        loopOfCurve(*b.curves[0], true, tol, lo), loopOfCurve(*a.curves[0], false, tol, li);
                    }
                    out.loops = {lo, li};
                } else {
                    Loop L;
                    std::unique_ptr<ON_Curve> right(b.curves[0]->DuplicateCurve()), left(a.curves[0]->DuplicateCurve());
                    segsOf(*right, L.segs);
                    const ON_3dPoint re = right->PointAtEnd(), le = left->PointAtEnd(), ls = left->PointAtStart(), rs = right->PointAtStart();
                    L.segs.push_back(lineSeg(Pt(re.x, re.y), Pt(le.x, le.y)));
                    left->Reverse();
                    segsOf(*left, L.segs);
                    L.segs.push_back(lineSeg(Pt(ls.x, ls.y), Pt(rs.x, rs.y)));
                    if (urban::signedArea(ringOf(L, m)) < 0) {
                        for (Seg& s : L.segs) s.Reverse();
                        std::reverse(L.segs.begin(), L.segs.end());
                    }
                    out.loops = {L};
                }
            } else {
                return fail("path: shape is ring, snake or curve (not \"" + shape + "\")");
            }
            sh = out;
            plan = regionOf(sh, m);
        } else if (op == "ramp" || op == "pull") {
            roofs.push_back(&o);
        } else if (op == "pixel") {
            if (pixel) return fail("pixel: once is enough (one grid of cells)");
            pixel = &o;
        } else if (op == "stack") {
            if (stack) return fail("stack: once is enough");
            if (pixel) return fail("stack comes before pixel (the cells are cut out of the stacked boxes)");
            stack = &o;
        }
    }
    if (!(plan.area() > 1 * m * m)) return fail("nothing is left of the plan");
    F.levels = lv, F.storeys = n, F.height = H;

    // ---- blocks: the whole, or the stacked boxes
    struct Block {
        Shape shape;
        Region plan;
        double lo = 0, hi = 0;
        int storey = 0;
    };
    std::vector<Block> blocks;
    // Card 65B (a 65A leftover): a stack on a mass of one storey steps down to the mass as it is, said (not refused).
    if (stack && n < 2) {
        F.notes.push_back("stack: the mass has one storey, so nothing is stacked (the boxes step down to the mass as it is)");
        stack = nullptr;
    }
    if (stack) {
        int count = stack->count > 0 ? stack->count : 4;
        // Card 59D: a style's stack on a mass with fewer storeys than boxes: a box a storey, and said (not refused).
        if (count > n && n >= 2 && stack->storeys <= 1) {
            F.notes.push_back("stack: " + std::to_string(n) + " boxes, one a storey (" + std::to_string(count) + " asked; the mass has " + std::to_string(n) + " storeys)");
            count = n;
        }
        if (count < 2 || count > 40) return fail("stack: 2 to 40 boxes");
        const int per = stack->storeys > 1 ? stack->storeys : std::max(1, n / count);
        if (count * per > n) return fail("stack: " + std::to_string(count) + " boxes of " + std::to_string(per) + " storeys need " + std::to_string(count * per) + " storeys (there are " + std::to_string(n) + ")");
        if (count * per < n) F.notes.push_back("stack: " + std::to_string(count) + " boxes of " + std::to_string(per) + " storeys reach storey " + std::to_string(count * per) + " of " + std::to_string(n));
        const double turn = (stack->angle != 0 ? stack->angle : 12) * kPi / 180;
        const urban::Obb box = urban::orientedBox(plan.outer);
        const double shift = stack->shift != 0 ? stack->shift * m : 0.18 * box.hu;
        const double scale = stack->scale > 0 ? stack->scale : 1;
        const bool alternate = stack->mode != "turn";
        const double support = stack->share >= 0 ? stack->share : 0.3;
        const Pt c = urban::centroid(plan.outer);
        for (int j = 0; j < count; ++j) {
            const double th = alternate ? (j % 2 ? turn : -turn) * (j ? 1 : 0) : turn * j;
            const double sx = j == 0 ? 0 : (j % 2 ? shift : -shift * 0.5);
            Block b;
            b.lo = lv[size_t(j * per)], b.hi = lv[size_t((j + 1) * per)], b.storey = j * per;
            const double cs = std::cos(th), sn = std::sin(th);
            auto move = [&](const Pt& p) {
                const ON_2dVector d = (p - c) * scale;
                return c + ON_2dVector(cs * d.x - sn * d.y, sn * d.x + cs * d.y) + box.u * sx;
            };
            for (const Loop& L : sh.loops) {
                Loop nl;
                for (Seg s : L.segs) {
                    for (int i = 0; i < s.CVCount(); ++i) {
                        ON_4dPoint p;
                        s.GetCV(i, p);
                        const double w = s.IsRational() ? p.w : 1;
                        const Pt q = move(Pt(p.x / w, p.y / w));
                        s.SetCV(i, ON_4dPoint(q.x * w, q.y * w, 0, w));
                    }
                    nl.segs.push_back(s);
                }
                b.shape.loops.push_back(nl);
            }
            b.plan = regionOf(b.shape, m);
            if (j > 0) {
                const double shared = overlapArea(b.plan.outer, blocks.back().plan.outer, 1e-4 * m) / b.plan.area();
                if (shared < 0.02)
                    return fail("stack: box " + std::to_string(j + 1) + " rests on nothing (" + num(shared * 100) + "% over the box below); turn or shift less");
                if (shared < support)
                    F.notes.push_back("stack: box " + std::to_string(j + 1) + " rests " + num(std::round(shared * 100)) + "% on the one below (less than " +
                                      num(support * 100) + "%): a long cantilever");
            }
            blocks.push_back(std::move(b));
        }
    } else {
        Block b;
        b.shape = sh, b.plan = plan, b.lo = 0, b.hi = H;
        blocks.push_back(std::move(b));
    }

    // ---- the roof planes (ramp, pull): over the top sections
    struct Cut {
        ON_2dVector dir;
        double zHigh = 0, dMax = 0, slope = 0;
        // Card 59D: a warped pull: heights at the corners of the plan's box (-,-), (+,-), (+,+), (-,+) along u, v,
        // bilinear between them (a hyperbolic paraboloid).
        bool warp = false;
        Pt c;
        ON_2dVector u{1, 0}, v{0, 1};
        double hu = 1, hv = 1, h[4] = {0, 0, 0, 0};
        double at(const ON_3dPoint& p) const
        {
            if (warp) {
                const ON_2dVector d = Pt(p.x, p.y) - c;
                const double s = (d * u) / hu, t = (d * v) / hv;
                return 0.25 * ((1 - s) * (1 - t) * h[0] + (1 + s) * (1 - t) * h[1] + (1 + s) * (1 + t) * h[2] + (1 - s) * (1 + t) * h[3]);
            }
            return zHigh - slope * (dMax - (Pt(p.x, p.y) - Pt(0, 0)) * dir);
        }
    };
    std::vector<Cut> cuts;
    for (const Op* o : roofs) {
        double b = 0;
        const std::string tw = o->toward.empty() ? (o->op == "pull" ? "NE" : "N") : o->toward;
        if (!bearingOf(tw, b)) return fail(o->op + ": toward is a compass word or a bearing (not \"" + o->toward + "\")");
        Cut c;
        c.dir = dirOf(b);
        double dMin = 1e300, dMax = -1e300, top = 0;
        for (const Block& bl : blocks)
            for (const Pt& p : bl.plan.outer) {
                const ON_3dPoint q = ch.place(p, bl.hi, bl.hi);
                const double d = (Pt(q.x, q.y) - Pt(0, 0)) * c.dir;
                dMin = std::min(dMin, d), dMax = std::max(dMax, d), top = std::max(top, q.z);
            }
        const double run = dMax - dMin;
        if (!(run > tol)) return fail(o->op + ": the mass has no depth toward " + tw);
        if (o->op == "ramp") {
            double s = o->slope;
            if (!(s > 0)) {
                if (o->low >= 0) s = (top - o->low * m) / run;
                else return fail("ramp: give a slope (ramp 1:12) or the low end's height (low=)");
            }
            if (s > 3) return fail("ramp: a slope of " + slopeText(s) + " is steeper than a wall");
            c.slope = s;
            const double lowZ = top - s * run;
            if (lowZ < 0) F.notes.push_back("ramp: at " + slopeText(s) + " it reaches the ground " + metres(-lowZ / s, m) + " in from the low side");
            else F.notes.push_back("ramp: from " + metres(lowZ, m) + " up to " + metres(top, m) + " at " + slopeText(s));
        } else {
            double low = o->low >= 0 ? o->low * m : std::max(typical, 0.25 * top);
            // Card 65B (a 65A leftover): on a mass no higher than a storey the default low end steps down to half the
            // top (said), instead of refusing; a low end given by hand is still refused when it is not below the top.
            if (low >= top && o->low < 0 && top > 0) {
                low = 0.5 * top;
                F.notes.push_back("pull: the mass is one storey high, so its low end is half the top (" + metres(low, m) + ")");
            }
            if (low >= top) return fail("pull: the low end (" + metres(low, m) + ") is not below the top (" + metres(top, m) + ")");
            c.slope = (top - low) / run;
            F.notes.push_back("pull toward " + tw + ": from " + metres(low, m) + " up to " + metres(top, m) + " (" + slopeText(c.slope) + ")");
        }
        // The plane a millimetre under the top at the high side: it cuts the walls cleanly, not along the top's edge.
        c.zHigh = top - 1e-3 * m, c.dMax = dMax;
        if (o->op == "pull" && !o->heights.empty()) {
            // Card 59D: the warped roof. The corners of the plan's box named by compass (the nearest corner to each
            // word), heights as shares of the top; a corner not named takes the plane's height there.
            Ring all;
            for (const Block& bl : blocks)
                for (const Pt& p : bl.plan.outer) {
                    const ON_3dPoint q = ch.place(p, bl.hi, bl.hi);
                    all.push_back(Pt(q.x, q.y));
                }
            const urban::Obb box = urban::orientedBox(all);
            Cut w = c;
            w.warp = true, w.c = box.c, w.u = box.u, w.v = perp(box.u), w.hu = std::max(box.hu, tol), w.hv = std::max(box.hv, tol);
            const double sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
            Pt corner[4];
            for (int k = 0; k < 4; ++k) {
                corner[k] = box.c + w.u * (sx[k] * w.hu) + w.v * (sy[k] * w.hv);
                w.h[k] = c.at(ON_3dPoint(corner[k].x, corner[k].y, 0));
            }
            std::istringstream is(o->heights);
            std::string word;
            std::string said;
            while (is >> word) {
                const size_t eq = word.find('=');
                double share = 0, b = 0;
                if (eq == std::string::npos || !bearingOf(word.substr(0, eq), b) || !readNumber(word.substr(eq + 1), share))
                    return fail("pull: heights are corner=share of the top, e.g. SW=0.1 NE=1 (not \"" + word + "\")");
                if (share < 0 || share > 1) return fail("pull: a corner's height is a share of the top, 0 to 1 (not " + num(share) + ")");
                const ON_2dVector want = dirOf(b);
                int best = 0;
                double bestDot = -1e300;
                for (int k = 0; k < 4; ++k) {
                    ON_2dVector d = corner[k] - box.c;
                    const double l = d.Length();
                    if (l > 0) d = d / l;
                    if (d * want > bestDot) bestDot = d * want, best = k;
                }
                w.h[best] = std::min(top - 1e-3 * m, share * top);
                said += (said.empty() ? "" : ", ") + word.substr(0, eq) + " " + metres(w.h[best], m);
            }
            // The steepest slope on it: at the corners, along u and v and their sum.
            double steep = 0;
            for (int k = 0; k < 4; ++k) {
                const double du = (sx[k] > 0 ? w.h[k] - w.h[k ^ 1] : w.h[k ^ 1] - w.h[k]) / (2 * w.hu);
                const int kv = 3 - k;  // the corner across v: 0<->3, 1<->2
                const double dv = (sy[k] > 0 ? w.h[k] - w.h[kv] : w.h[kv] - w.h[k]) / (2 * w.hv);
                steep = std::max(steep, std::hypot(du, dv));
            }
            w.slope = steep;
            c = w;
            // Its straight rulings (both ways) where they lie over the plan: a warped roof reads by them in a drawing.
            const int nr = 8;
            for (int dirn = 0; dirn < 2; ++dirn)
                for (int i = 1; i < nr; ++i) {
                    const double a = -1 + 2.0 * i / nr;
                    std::vector<ON_3dPoint> run;
                    for (int k = 0; k <= 40; ++k) {
                        const double b2 = -1 + 2.0 * k / 40;
                        const double s2 = dirn ? b2 : a, t2 = dirn ? a : b2;
                        const Pt p = w.c + w.u * (s2 * w.hu) + w.v * (t2 * w.hv);
                        bool inside = false;
                        for (const Block& bl : blocks) inside = inside || bl.plan.contains(p);
                        if (inside) run.push_back(ON_3dPoint(p.x, p.y, w.at(ON_3dPoint(p.x, p.y, 0)) + rq.z0 + 0.1 * m));
                        else if (run.size() >= 2) F.lines.push_back(run), run.clear();
                        else run.clear();
                    }
                    if (run.size() >= 2) F.lines.push_back(run);
                }
            F.notes.push_back("pull warped: corners " + said + ": a hyperbolic paraboloid roof (no plane), steepest " + slopeText(steep));
        }
        F.slope = c.slope;
        F.walkable = c.slope <= o->walkable + 1e-12;
        F.notes.push_back(std::string(F.walkable ? "the sloped roof is walkable (" : "the sloped roof is not walkable (") + slopeText(c.slope) +
                          (F.walkable ? " is no steeper than " : " is steeper than ") + slopeText(o->walkable) + ")");
        cuts.push_back(c);
    }

    // ---- pixel: cells
    if (pixel) {
        const Op& o = *pixel;
        std::vector<ON_Color> pal;
        bool noColour = false;
        std::string why;
        if (!readColours(o.colours, pal, noColour, why)) return fail(why);
        const int cs = std::max(1, o.storeys);
        std::mt19937 rng(unsigned(o.seed));
        dn::UniformReal U01(0, 1);
        std::set<std::string> rules;
        {
            std::istringstream is(o.rule.empty() ? (o.cells.empty() ? "random" : "") : o.rule);
            std::string w;
            while (is >> w) {
                w = lower(w);
                if (w != "random" && w != "sun" && w != "view" && w != "cells" && w != "push" && w != "none")
                    return fail("pixel: a rule is random, sun, view, cells, push or none (not \"" + w + "\")");
                rules.insert(w);
            }
        }
        if (!o.cells.empty()) rules.insert("cells");
        double sunB = 180;
        if (!o.toward.empty() && !bearingOf(o.toward, sunB)) return fail("pixel: toward is a compass word or a bearing");
        int cellCount = 0;
        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            const Block& bl = blocks[bi];
            const urban::Obb box = urban::orientedBox(bl.plan.outer);
            const ON_2dVector u = box.u, v = perp(box.u);
            const double a0 = o.cell > 0 ? o.cell * m : 6 * m, b0 = o.across > 0 ? o.across * m : a0;
            const int ni = std::max(1, int(std::lround(2 * box.hu / a0))), nj = std::max(1, int(std::lround(2 * box.hv / b0)));
            const double a = 2 * box.hu / ni, b = 2 * box.hv / nj;
            if (bi == 0 && (std::fabs(a - a0) > 1e-3 * m || std::fabs(b - b0) > 1e-3 * m))
                F.notes.push_back("pixel: cells " + metres(a, m) + " × " + metres(b, m) + " to fit the block (" + std::to_string(ni) + " × " + std::to_string(nj) + ")");
            const int s0 = storeyAt(bl.lo + 1e-6), s1 = storeyAt(bl.hi - 1e-6);
            const int nk = std::max(1, (s1 - s0 + 1) / cs);
            if (long(ni) * nj * nk > 6000) return fail("pixel: " + std::to_string(long(ni) * nj * nk) + " cells are too many (at most 6000); give larger cells");
            // Which cells stand in the plan.
            std::vector<char> in(size_t(ni * nj), 0);
            for (int i = 0; i < ni; ++i)
                for (int j = 0; j < nj; ++j) {
                    const Pt c = box.c + u * (-box.hu + a * (i + 0.5)) + v * (-box.hv + b * (j + 0.5));
                    in[size_t(i * nj + j)] = bl.plan.contains(c) ? 1 : 0;
                }
            std::vector<char> keep(size_t(ni * nj * nk), 0);
            auto K = [&](int i, int j, int k) -> char& { return keep[size_t((k * ni + i) * nj + j)]; };
            // Card 59D: why a cell went (1 sun terrace, 2 the view through, 3 at random, 4 by hand), for colours by rule.
            std::vector<char> gone(keep.size(), 0);
            auto G = [&](int i, int j, int k) -> char& { return gone[size_t((k * ni + i) * nj + j)]; };
            auto drop = [&](int i, int j, int k, char why) {
                if (K(i, j, k) && !G(i, j, k)) G(i, j, k) = why;
                K(i, j, k) = 0;
            };
            for (int k = 0; k < nk; ++k)
                for (int i = 0; i < ni; ++i)
                    for (int j = 0; j < nj; ++j) K(i, j, k) = in[size_t(i * nj + j)];
            const int top = nk - 1;
            // Sun: terraces stepping down toward the sun side, one row a level, over the upper half.
            if (rules.count("sun")) {
                const ON_2dVector sd = dirOf(sunB);
                const bool alongU = std::fabs(sd * u) >= std::fabs(sd * v);
                const double sign = alongU ? (sd * u > 0 ? 1 : -1) : (sd * v > 0 ? 1 : -1);
                const int rows = alongU ? ni : nj;
                // (card 59D: at least one level when terraces are asked; a small share meant for the random holes gave none)
                const int levels = std::min(o.share > 0 && o.share <= 1 ? std::max(1, int(std::lround(o.share * nk))) : std::max(1, nk / 2), rows - 1);
                for (int t = 0; t < levels; ++t) {
                    const int k = top - t, cut = levels - t;  // the top level loses the most rows
                    for (int r = 0; r < cut; ++r) {
                        const int idx = sign > 0 ? rows - 1 - r : r;
                        for (int q = 0; q < (alongU ? nj : ni); ++q) alongU ? drop(idx, q, k, 1) : drop(q, idx, k, 1);
                    }
                }
            }
            // View: a hole through the block, its width cells (o.width, in cells: 2) over the middle third.
            if (rules.count("view")) {
                double vb = 0;
                if (!o.toward.empty()) bearingOf(o.toward, vb);
                const ON_2dVector vd = dirOf(vb);
                const bool throughV = std::fabs(vd * v) >= std::fabs(vd * u);  // looking across the short side: cut along j
                const int wcells = std::max(1, int(std::lround(o.width > 0 ? o.width : 2)));
                const int k0 = o.from > 0 ? std::min(o.from, top) : nk / 3, k1 = o.to >= 0 ? std::min(o.to, top) : std::max(k0, (2 * nk) / 3 - 1);
                const int mid = (throughV ? ni : nj) / 2;
                for (int k = k0; k <= k1; ++k)
                    for (int c = mid - wcells / 2; c < mid - wcells / 2 + wcells; ++c)
                        for (int q = 0; q < (throughV ? nj : ni); ++q)
                            if (c >= 0 && c < (throughV ? ni : nj)) throughV ? drop(c, q, k, 2) : drop(q, c, k, 2);
            }
            if (rules.count("random")) {
                const double share = o.share >= 0 ? std::min(o.share, 0.9) : 0.15;
                for (int k = 1; k < nk; ++k)
                    for (int i = 0; i < ni; ++i)
                        for (int j = 0; j < nj; ++j)
                            if (K(i, j, k) && U01(rng) < share) drop(i, j, k, 3);
            }
            if (rules.count("cells")) {
                std::istringstream is(o.cells);
                std::string w;
                while (is >> w) {
                    int i = 0, j = 0, k = 0;
                    if (std::sscanf(w.c_str(), "%d:%d:%d", &i, &j, &k) != 3) return fail("pixel: a cell is i:j:k (not \"" + w + "\")");
                    if (i < 0 || i >= ni || j < 0 || j >= nj || k < 0 || k >= nk)
                        return fail("pixel: cell " + w + " is outside the grid (" + std::to_string(ni) + " × " + std::to_string(nj) + " × " + std::to_string(nk) + ")");
                    drop(i, j, k, 4);
                }
            }
            // Push: some outer cells stand out from their facade.
            std::vector<ON_2dVector> pushOf(keep.size(), ON_2dVector(0, 0));
            if (rules.count("push")) {
                const double d = o.push > 0 ? o.push * m : 0.3 * std::min(a, b);
                const double share = o.share >= 0 ? std::min(o.share, 1.0) : 0.12;
                for (int k = 0; k < nk; ++k)
                    for (int i = 0; i < ni; ++i)
                        for (int j = 0; j < nj; ++j) {
                            if (!K(i, j, k)) continue;
                            ON_2dVector out(0, 0);
                            auto empty = [&](int ii, int jj) { return ii < 0 || ii >= ni || jj < 0 || jj >= nj || !in[size_t(ii * nj + jj)]; };
                            if (empty(i + 1, j)) out = u;
                            else if (empty(i - 1, j)) out = -u;
                            else if (empty(i, j + 1)) out = v;
                            else if (empty(i, j - 1)) out = -v;
                            if (out.Length() > 0 && U01(rng) < share) pushOf[size_t((k * ni + i) * nj + j)] = out * d;
                        }
            }
            // Card 59D: colours by rule, not at random. The body is the last colour given (the bright set's white); the
            // others, in order: void: the cells lining the view through, pushed cells, cells lining a hole, the edge of a
            // terrace; facing: the side a cell is open to (N, E, S, W); height: bands up the storeys.
            const bool given = !o.colours.empty() && o.colours[0] == '#';
            const ON_Color body = given ? pal.back() : ON_Color(245, 243, 236);
            std::vector<ON_Color> accents;
            for (size_t q = 0; q < pal.size(); ++q)
                if (!(given ? q + 1 == pal.size() : pal[q] == ON_Color(245, 243, 236))) accents.push_back(pal[q]);
            if (accents.empty()) accents.push_back(body);
            auto inGrid = [&](int i, int j) { return i >= 0 && i < ni && j >= 0 && j < nj; };
            auto ruleColour = [&](int i, int j, int k, bool pushed) -> ON_Color {
                const size_t A = accents.size();
                if (o.by == "height") return accents[size_t(std::min<long>(long(A) - 1, long(k) * long(A) / std::max(1, nk)))];
                const int di[4] = {0, 1, 0, -1}, dj[4] = {1, 0, -1, 0};  // +v, +u, -v, -u
                if (o.by == "facing") {
                    for (int s2 = 0; s2 < 4; ++s2) {
                        const int ii = i + di[s2], jj = j + dj[s2];
                        if (!inGrid(ii, jj) || !in[size_t(ii * nj + jj)] || !K(ii, jj, k)) {
                            const ON_2dVector out = di[s2] ? u * double(di[s2]) : v * double(dj[s2]);
                            double b = std::atan2(out.x, out.y) * 180 / kPi;  // clockwise from north
                            if (b < 0) b += 360;
                            const int quarter = int(std::floor(std::fmod(b + 45, 360) / 90)) % 4;  // N E S W
                            return accents[size_t(quarter) % A];
                        }
                    }
                    return body;
                }
                // void
                if (pushed) return accents[1 % A];
                int best = 0;  // 2 view, 3/4 hole, 1 terrace
                auto rank = [](int w) { return w == 2 ? 3 : (w == 3 || w == 4) ? 2 : w == 1 ? 1 : 0; };
                for (int s2 = 0; s2 < 4; ++s2) {
                    const int ii = i + di[s2], jj = j + dj[s2];
                    if (inGrid(ii, jj) && in[size_t(ii * nj + jj)] && !K(ii, jj, k) && rank(G(ii, jj, k)) > rank(best)) best = G(ii, jj, k);
                }
                if (k + 1 < nk && !K(i, j, k + 1) && rank(G(i, j, k + 1)) > rank(best)) best = G(i, j, k + 1);
                if (best == 2) return accents[0];
                if (best == 3 || best == 4) return accents[2 % A];
                if (best == 1) return accents[3 % A];
                return body;
            };
            // The cells as boxes, carried by the maps at their middle height.
            int floating = 0;
            for (int k = 0; k < nk; ++k) {
                const int st = s0 + k * cs;
                const double h0 = lv[size_t(st)], h1 = lv[size_t(std::min(n, st + cs))], hm = (h0 + h1) / 2;
                const ON_2dVector slide = (o.shift != 0 && k % 2 == 1) ? u * (o.shift * m) : ON_2dVector(0, 0);
                for (int i = 0; i < ni; ++i)
                    for (int j = 0; j < nj; ++j) {
                        if (!K(i, j, k)) continue;
                        const ON_2dVector pv = pushOf[size_t((k * ni + i) * nj + j)];
                        const Pt c0 = box.c + u * (-box.hu + a * i) + v * (-box.hv + b * j) + slide + pv;
                        const Pt q[4] = {c0, c0 + u * a, c0 + u * a + v * b, c0 + v * b};
                        const Pt mid = c0 + u * (a / 2) + v * (b / 2);
                        bool cutAway = false;
                        for (const Cut& c : cuts) {
                            const ON_3dPoint cm = ch.place(mid, hm, hm);
                            if (cm.z > c.at(cm)) cutAway = true;
                        }
                        if (cutAway) continue;
                        ON_3dPoint P[8];
                        for (int t = 0; t < 4; ++t) P[t] = ch.place(q[t], h0, hm), P[t + 4] = ch.place(q[t], h1, hm);
                        Piece pc;
                        pc.brep = boxOf(P);
                        if (!pc.brep) continue;
                        pc.kind = "cell", pc.storey = st;
                        pc.label = std::to_string(i) + ":" + std::to_string(j) + ":" + std::to_string(k);
                        if (!noColour && (o.by == "void" || o.by == "facing" || o.by == "height")) {
                            pc.colour = ruleColour(i, j, k, pv.Length() > 0);
                        } else if (!noColour) {
                            size_t ci = 0;
                            if (o.by == "storey") ci = size_t(k);
                            else if (o.by == "column") ci = size_t(i * 7 + j * 3);
                            else ci = size_t(rng() % pal.size());
                            // The bright set reads best as a light block with coloured cells: about half stay its white.
                            if (o.by != "storey" && o.by != "column" && o.colours.empty() && U01(rng) < 0.5) ci = 6;
                            pc.colour = pal[ci % pal.size()];
                        }
                        if (k > 0 && !K(i, j, k - 1) && pv.Length() == 0) {
                            const bool side = (i > 0 && K(i - 1, j, k)) || (i + 1 < ni && K(i + 1, j, k)) || (j > 0 && K(i, j - 1, k)) || (j + 1 < nj && K(i, j + 1, k));
                            if (!side) ++floating;
                        }
                        Form::CellRect cr;
                        cr.z0 = rq.z0 + h0, cr.z1 = rq.z0 + h1;
                        for (int t = 0; t < 4; ++t) cr.ring.push_back(Pt(P[t].x, P[t].y));
                        if (urban::signedArea(cr.ring) < 0) std::reverse(cr.ring.begin(), cr.ring.end());
                        F.cellRects.push_back(cr);
                        F.pieces.push_back(std::move(pc));
                        ++cellCount;
                    }
            }
            if (floating) F.notes.push_back("pixel: " + std::to_string(floating) + " cells have nothing under them and no neighbour beside them (they float)");
        }
        if (cellCount == 0) return fail("pixel: every cell was removed");
        F.notes.push_back("pixel: " + std::to_string(cellCount) + " cells");
    } else {
        // ---- solids
        for (size_t bi = 0; bi < blocks.size(); ++bi) {
            const Block& bl = blocks[bi];
            std::vector<std::unique_ptr<ON_Brep>> made;
            std::string why;
            if (stepped) {
                for (int s = storeyAt(bl.lo + 1e-6); s < n && lv[size_t(s)] < bl.hi - 1e-6; ++s) {
                    const double h0 = lv[size_t(s)], h1 = std::min(bl.hi, lv[size_t(s + 1)]);
                    auto b = sweep(bl.shape, ch, h0, h1, (h0 + h1) / 2, tol, why);
                    if (!b) return fail("storey " + std::to_string(s + 1) + ": " + why);
                    made.push_back(std::move(b));
                }
            } else {
                auto b = sweep(bl.shape, ch, bl.lo, bl.hi, -1, tol, why);
                if (!b) return fail(why);
                made.push_back(std::move(b));
            }
            if (stack && stack->tilt != 0 && bi > 0) {
                // Card 59D: the box leans, alternately to either side of the stack's long side (a shear: its foot and
                // top stay level, its walls slope), from its own foot.
                const double k = std::tan(std::clamp(stack->tilt, -60.0, 60.0) * kPi / 180) * (bi % 2 ? 1 : -1);
                const urban::Obb ob = urban::orientedBox(bl.plan.outer);
                const ON_2dVector side = perp(ob.u);
                ON_Xform xf(1);
                xf[0][2] = k * side.x, xf[1][2] = k * side.y;
                xf[0][3] = -k * side.x * bl.lo, xf[1][3] = -k * side.y * bl.lo;
                for (auto& b : made) b->Transform(xf);
                if (bi == 1) F.notes.push_back("stack: the boxes above the first lean " + num(std::fabs(stack->tilt)) + "°, alternately");
            }
            for (auto& b : made) {
                Piece p;
                p.brep = std::move(b);
                p.kind = stack ? "box" : "mass";
                p.storey = bl.storey;
                if (stack) p.label = "box " + std::to_string(bi + 1);
                F.pieces.push_back(std::move(p));
            }
        }
        // The roof planes cut them.
        for (const Cut& c : cuts) {
            ON_BoundingBox bb;
            for (const Piece& p : F.pieces) bb.Union(p.brep->BoundingBox());
            const double D = 2 * bb.Diagonal().Length() + 10 * m;
            Pt cen(0.5 * (bb.m_min.x + bb.m_max.x), 0.5 * (bb.m_min.y + bb.m_max.y));
            ON_2dVector d = c.dir, p2 = perp(c.dir);
            double Du = D, Dv = D;
            if (c.warp) {
                // Card 59D: the warped cutter's bottom is the same bilinear surface: its corners on the box's axes, a
                // little past the box (far out the saddle runs away).
                cen = c.c, d = c.u, p2 = c.v;
                Du = c.hu * 1.05 + 2 * m, Dv = c.hv * 1.05 + 2 * m;
            }
            ON_3dPoint P[8];
            const Pt q[4] = {cen - d * Du - p2 * Dv, cen + d * Du - p2 * Dv, cen + d * Du + p2 * Dv, cen - d * Du + p2 * Dv};
            double ztop = -1e300;
            for (int t = 0; t < 4; ++t) {
                P[t] = ON_3dPoint(q[t].x, q[t].y, 0);
                P[t].z = c.at(P[t]);
                ztop = std::max(ztop, P[t].z);
            }
            for (int t = 0; t < 4; ++t) P[t + 4] = ON_3dPoint(q[t].x, q[t].y, ztop + D);
            auto cutter = boxOf(P);
            if (!cutter) return fail("the roof plane could not be made");
            std::vector<Piece> kept;
            for (Piece& p : F.pieces) {
                ON_Brep moved = *p.brep;
                BooleanResult r = booleanSolids(moved, *cutter, BooleanOp::Difference, tol);
                if (!r.error.empty() && r.breps.empty()) {
                    if (!r.meet) {  // under the plane all along, or wholly above it
                        ON_BoundingBox pb = p.brep->BoundingBox();
                        if (pb.m_max.z < c.at(pb.Center())) {
                            kept.push_back(std::move(p));
                            continue;
                        }
                        continue;
                    }
                    return fail("the sloped roof could not be cut: " + r.error);
                }
                for (auto& b : r.breps) {
                    Piece q2;
                    q2.brep = std::move(b);
                    q2.kind = p.kind, q2.storey = p.storey, q2.label = p.label;
                    kept.push_back(std::move(q2));
                }
            }
            if (kept.empty()) return fail("the sloped roof leaves nothing of the mass");
            F.pieces = std::move(kept);
        }
        // Card 59D: a warped roof over a plan that fills its box (a rectangle) also as a skin of its own, a hair above
        // the mass's top (a green roof, a roof to show in a colour of its own); shown, not cut.
        for (const Cut& c : cuts) {
            if (!c.warp || std::fabs(plan.area() - 4 * c.hu * c.hv) > 0.02 * plan.area() || blocks.size() != 1) continue;
            const double sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
            ON_3dPoint q[4];
            for (int k = 0; k < 4; ++k) {
                const Pt p = c.c + c.u * (sx[k] * c.hu) + c.v * (sy[k] * c.hv);
                q[k] = ON_3dPoint(p.x, p.y, c.h[k] + 0.05 * m);
            }
            ON_NurbsSurface* s = ON_NurbsSurfaceQuadrilateral(q[0], q[1], q[2], q[3]);
            auto b = std::make_unique<ON_Brep>();
            if (s && b->Create(s) && b->IsValid()) {
                Piece p;
                p.brep = std::move(b);
                p.kind = "roof", p.cut = false, p.storey = n;
                F.pieces.push_back(std::move(p));
            }
        }
    }
    if (F.pieces.empty()) return fail("nothing was made");
    // Into place.
    ON_BoundingBox all;
    for (Piece& p : F.pieces) {
        if (rq.z0 != 0) p.brep->Translate(ON_3dVector(0, 0, rq.z0));
        F.faces += p.brep->m_F.Count();
        // The box of the edges (a cut face's surface reaches past its trims).
        for (int ei = 0; ei < p.brep->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = p.brep->m_E[ei];
            const ON_Interval d = e.Domain();
            for (int k = 0; k <= 16; ++k) all.Set(e.PointAt(d.ParameterAt(k / 16.0)), all.IsValid());
        }
    }
    F.height = all.m_max.z - rq.z0;
    // Card 59D: a style's massing.form over the result (MassFlow.h).
    if (!rq.form.kind.empty() && lower(rq.form.kind) != "none") {
        std::string why;
        if (!applyFlowForm(rq.form, rq, plan, F, why)) return fail(why);
    }
    F.ok = true;
    return F;
}

}  // namespace dn::arch::mass
