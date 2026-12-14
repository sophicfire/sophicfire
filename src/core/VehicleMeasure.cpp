// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A: a vehicle package measured off its parts, its category's criteria and check vehicle_package (Vehicle.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>

#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleParts.h"

namespace dn::vehicle {

namespace {

constexpr double kPi = 3.14159265358979323846;
struct XZ {
    double x, y;
};
double rad(double d) { return d * kPi / 180; }
double deg(double r) { return r * 180 / kPi; }

// A part's tight box (a trimmed plane's untrimmed surface can reach past its edges).
ON_BoundingBox boxOf(const Part& p)
{
    ON_BoundingBox b;
    if (!p.geometry) return b;
    if (const ON_Brep* br = ON_Brep::Cast(p.geometry.get())) {
        // The edges bound every planar face; a curved face is added whole (its own tight box).
        for (int i = 0; i < br->m_E.Count(); ++i)
            if (const ON_Curve* c = br->m_E[i].EdgeCurveOf()) c->GetTightBoundingBox(b, true);
        for (int i = 0; i < br->m_F.Count(); ++i) {
            const ON_Surface* s = br->m_F[i].SurfaceOf();
            if (s && !s->IsPlanar()) s->GetTightBoundingBox(b, true);
        }
        if (b.IsValid()) return b;
    }
    p.geometry->GetTightBoundingBox(b, false);
    return b;
}

ON_BoundingBox unionOf(const Package& p, const std::function<bool(const Part&)>& take)
{
    ON_BoundingBox b;
    for (const Part& part : p.parts)
        if (part.geometry && take(part)) {
            ON_BoundingBox pb = boxOf(part);
            if (pb.IsValid()) b.Union(pb);
        }
    return b;
}

bool isRole(const Part& p, std::initializer_list<const char*> roles)
{
    for (const char* r : roles)
        if (p.role == r) return true;
    return false;
}

bool startsWith(const std::string& s, const char* w) { return s.rfind(w, 0) == 0; }

// A solid's corners (a brep's vertices; other kinds their box's corners).
std::vector<ON_3dPoint> cornersOf(const Part& part)
{
    std::vector<ON_3dPoint> out;
    if (!part.geometry) return out;
    if (const ON_Brep* b = ON_Brep::Cast(part.geometry.get())) {
        for (int i = 0; i < b->m_V.Count(); ++i) out.push_back(b->m_V[i].point);
        return out;
    }
    ON_BoundingBox bb = boxOf(part);
    if (bb.IsValid())
        for (int i = 0; i < 8; ++i) out.push_back(bb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
    return out;
}

// A trapezoid-like slab (a wing, a tailplane half, a fin): its span along `axis` (1 y, 2 z), chords at both ends, leading
// edges at both ends and the area of its planform (or side) between them.
struct Surface {
    bool ok = false;
    double rootPos = 0, tipPos = 0, rootChord = 0, tipChord = 0, rootLE = 0, tipLE = 0, mid = 0;
    double span() const { return std::fabs(tipPos - rootPos); }
    double area() const { return 0.5 * (rootChord + tipChord) * span(); }
    // The x of the quarter chord of its mean chord (area-weighted).
    double quarterChordX() const
    {
        double num = 0, den = 0;
        for (int i = 0; i < 20; ++i) {
            const double t = (i + 0.5) / 20;
            const double c = rootChord + (tipChord - rootChord) * t, le = rootLE + (tipLE - rootLE) * t;
            num += c * (le - 0.25 * c);
            den += c;
        }
        return den > 0 ? num / den : rootLE;
    }
};

Surface surfaceOf(const Part& part, int axis)
{
    Surface s;
    const auto pts = cornersOf(part);
    if (pts.size() < 4) return s;
    double lo = 1e300, hi = -1e300;
    for (const auto& p : pts) {
        const double v = axis == 1 ? std::fabs(p.y) : p.z;
        lo = std::min(lo, v), hi = std::max(hi, v);
    }
    const double tol = std::max(1e-4, (hi - lo) * 0.02);
    double rMin = 1e300, rMax = -1e300, tMin = 1e300, tMax = -1e300, midSum = 0;
    int midN = 0;
    for (const auto& p : pts) {
        const double v = axis == 1 ? std::fabs(p.y) : p.z;
        if (v <= lo + tol) rMin = std::min(rMin, p.x), rMax = std::max(rMax, p.x);
        if (v >= hi - tol) tMin = std::min(tMin, p.x), tMax = std::max(tMax, p.x);
        midSum += axis == 1 ? p.z : std::fabs(p.y);
        ++midN;
    }
    if (rMax < rMin || tMax < tMin) return s;
    s.ok = true;
    s.rootPos = lo, s.tipPos = hi;
    s.rootChord = rMax - rMin, s.tipChord = tMax - tMin;
    s.rootLE = rMax, s.tipLE = tMax;
    s.mid = midN ? midSum / midN : 0;
    return s;
}

// The steepest ramp angle (degrees) a wheel of radius r at (cx, r) can climb before the body point q touches it, the
// ramp rising towards q (dir +1: forward, -1: backward).
double rampAngle(double cx, double r, const ON_3dPoint& q, int dir)
{
    // The ramp through q at angle a: z - q.z = tan(a) * dir * (x - q.x). Find a where the wheel centre is r above it.
    auto dist = [&](double a) {
        const double nx = -std::sin(a) * dir, nz = std::cos(a);  // the ramp's upward normal
        return nx * (cx - q.x) + nz * (r - q.z);
    };
    if (dist(0) >= r) return 0;  // q at or under the wheel's bottom: no ramp clears it
    double lo = 0, hi = rad(89.9);
    if (dist(hi) < r) return 89.9;
    for (int i = 0; i < 60; ++i) {
        const double m = (lo + hi) / 2;
        (dist(m) < r ? lo : hi) = m;
    }
    return deg(lo);
}

}  // namespace

const std::vector<std::pair<std::string, std::string>>& measureNames()
{
    static const std::vector<std::pair<std::string, std::string>> m = [] {
        std::vector<std::pair<std::string, std::string>> out;
        if (const Json* ms = library().schema().get("measures"))
            for (const auto& [k, v] : ms->fields) out.push_back({k, v.s});
        return out;
    }();
    return m;
}

std::map<std::string, double> measure(const Package& p)
{
    std::map<std::string, double> m;
    const bool air = p.family == "aircraft", boat = p.family == "boat";
    // Card 67C's fittings (lamps, mirrors, panes ...) are not the envelope, nor card 67B's body surfaces, their glass, panel
    // lines and cage (the envelopes under them are measured).
    const ON_BoundingBox ext = unionOf(p, [](const Part& x) {
        return !isRole(x, {"ground", "waterline", "person", "well", "shell", "window", "seam", "cage", "trim"}) && !isFittingRole(x.role);
    });
    if (!ext.IsValid()) return m;
    double length = ext.m_max.x - ext.m_min.x, width = ext.m_max.y - ext.m_min.y, height = ext.m_max.z - std::max(0.0, ext.m_min.z);
    const ON_BoundingBox fus = unionOf(p, [](const Part& x) { return x.role == "fuselage" && x.name == "fuselage"; });
    const ON_BoundingBox hull = unionOf(p, [](const Part& x) { return x.role == "hull"; });
    if (air && fus.IsValid()) length = fus.m_max.x - fus.m_min.x;
    if (boat && hull.IsValid()) length = hull.m_max.x - hull.m_min.x, width = hull.m_max.y - hull.m_min.y;
    m["length"] = length;
    if (width > 0) m["height_width"] = height / width;

    // People.
    int people = 0, rows = 0;
    double floorZ = 1e300;
    for (const Part& x : p.parts)
        if (x.role == "person") {
            people += x.people;
            if (startsWith(x.name, "row")) ++rows;
            const ON_BoundingBox b = boxOf(x);
            if (b.IsValid()) floorZ = std::min(floorZ, b.m_min.z);
        }
    m["people"] = people;
    m["rows"] = rows;
    if (floorZ < 1e299 && !air && !boat) m["floor_height"] = floorZ;
    if (!p.people.empty()) m["hpoint_height"] = p.people.front().hip.z;
    bool power = false;
    for (const Part& x : p.parts) power = power || isRole(x, {"power", "engine"});
    m["has_power"] = power ? 1 : 0;
    auto share = [&](const std::function<bool(const Part&)>& take) {
        double most = 0;
        for (const Part& x : p.parts)
            if (take(x)) {
                const ON_BoundingBox b = boxOf(x);
                if (b.IsValid()) most = std::max(most, b.m_max.x - b.m_min.x);
            }
        return length > 0 ? most / length : 0;
    };
    m["power_share"] = share([](const Part& x) { return x.role == "power"; });
    m["cargo_share"] = share([](const Part& x) { return x.role == "luggage"; });

    if (!air && !boat) {
        // Wheels and axles.
        std::vector<ON_3dPoint> centres;
        double wheelD = 0;
        for (const Part& x : p.parts)
            if (x.role == "wheel") {
                const ON_BoundingBox b = boxOf(x);
                if (!b.IsValid()) continue;
                centres.push_back(b.Center());
                wheelD = std::max(wheelD, b.m_max.z - b.m_min.z);
            }
        m["wheels"] = double(centres.size());
        std::vector<double> axles;
        for (const auto& c : centres)
            if (std::none_of(axles.begin(), axles.end(), [&](double a) { return std::fabs(a - c.x) < 0.05; })) axles.push_back(c.x);
        std::sort(axles.begin(), axles.end());
        m["axles"] = double(axles.size());
        int bogies = 0;
        for (const Part& x : p.parts) bogies += x.role == "gear" && startsWith(x.name, "bogie") ? 1 : 0;
        m["bogies"] = bogies;
        if (axles.size() >= 2) {
            const double front = axles.back();
            double rear = axles.front();
            if (!bogies && axles.size() > 2) {
                double s = 0;
                for (size_t i = 0; i + 1 < axles.size(); ++i) s += axles[i];
                rear = s / double(axles.size() - 1);
            }
            const double wb = front - rear;
            if (wb > 0) {
                m["wheelbase_ratio"] = length / wb;
                m["front_overhang_ratio"] = (ext.m_max.x - front) / wb;
                m["rear_overhang_ratio"] = (rear - ext.m_min.x) / wb;
            }
            double ymin = 1e300, ymax = -1e300;
            for (const auto& c : centres)
                if (std::fabs(c.x - front) < 0.05) ymin = std::min(ymin, c.y), ymax = std::max(ymax, c.y);
            m["track_width"] = ymax - ymin;
        }
        if (height > 0) m["wheel_share"] = wheelD / height;
        // The lowest point of the body, its power and its luggage.
        const ON_BoundingBox low = unionOf(p, [](const Part& x) { return isRole(x, {"body", "power", "luggage"}); });
        if (low.IsValid()) m["ground_clearance"] = low.m_min.z;
        // The glass envelope: its roof, belt, front foot, rear foot.
        std::vector<ON_3dPoint> g;
        for (const Part& x : p.parts)
            if (x.role == "glass") {
                auto c = cornersOf(x);
                g.insert(g.end(), c.begin(), c.end());
            }
        if (!g.empty()) {
            double top = -1e300, bot = 1e300, front = -1e300;
            for (const auto& q : g) top = std::max(top, q.z), bot = std::min(bot, q.z), front = std::max(front, q.x);
            double tMin = 1e300, tMax = -1e300;
            for (const auto& q : g)
                if (q.z >= top - 0.005) tMin = std::min(tMin, q.x), tMax = std::max(tMax, q.x);
            // The rear glass's foot: the rearmost corner below the roof.
            ON_3dPoint foot(1e300, 0, 0);
            for (const auto& q : g)
                if (q.z < top - 0.005 && q.x < foot.x) foot = q;
            m["roof_share"] = length > 0 ? (tMax - tMin) / length : 0;
            if (height > 0) m["glass_share"] = (top - bot) / height;
            m["hood_share"] = length > 0 ? std::max(0.0, ext.m_max.x - front) / length : 0;
            if (foot.x < 1e299) {
                m["rear_deck_share"] = length > 0 ? std::max(0.0, foot.x - ext.m_min.x) / length : 0;
                const double run = tMin - foot.x, rise = top - foot.z;
                m["rear_glass_slope"] = run <= 1e-6 ? 90.0 : deg(std::atan2(rise, run));
            }
        }
        m["bed_share"] = share([](const Part& x) { return x.role == "luggage" && x.name == "open bed"; });
        m["cab_share"] = share([](const Part& x) { return x.role == "body" && startsWith(x.name, "cab"); });
        languageMeasures(p, m);  // card 67D
        return m;
    }

    if (air) {
        // Wings and tails.
        double S = 0, span = 0, sweep = 0, wingZ = 0;
        int wings = 0;
        for (const Part& x : p.parts)
            if (x.role == "wing") {
                const Surface s = surfaceOf(x, 1);
                if (!s.ok) continue;
                S += s.area();
                span += s.span();
                sweep += deg(std::atan2(s.rootLE - s.tipLE, s.span()));
                wingZ += s.mid;
                ++wings;
            }
        m["aspect_ratio"] = S > 0 ? span * span / S : 0;
        if (wings) {
            m["sweep"] = sweep / wings;
            m["span_length"] = length > 0 ? span / length : 0;
        }
        const double D = fus.IsValid() ? fus.m_max.y - fus.m_min.y : p.n("fuselage_d");
        const double zc = p.n("gear") + p.n("fuselage_d") / 2;
        if (D > 0) {
            m["fineness"] = length / D;
            if (wings) m["wing_height"] = (wingZ / wings - zc) / D;
        }
        double Sh = 0, Sv = 0, finBase = 0, finTop = 0, tailZ = 0;
        int tails = 0;
        for (const Part& x : p.parts) {
            if (x.role == "htail") {
                const Surface s = surfaceOf(x, 1);
                if (s.ok) Sh += s.area(), tailZ += s.mid, ++tails;
            } else if (x.role == "vtail") {
                const Surface s = surfaceOf(x, 2);
                if (s.ok) Sv += s.area(), finBase = s.rootPos, finTop = s.tipPos;
            }
        }
        if (S > 0) m["htail_ratio"] = Sh / S, m["vtail_ratio"] = Sv / S;
        if (tails && finTop > finBase) m["htail_height"] = std::clamp((tailZ / tails - finBase) / (finTop - finBase), 0.0, 1.0);
        // Engines and rotors.
        int engines = 0, aft = 0, onWing = 0, nose = 0, lifting = 0;
        double rotorD = 0;
        const double R = D / 2;
        for (const Part& x : p.parts) {
            const ON_BoundingBox b = boxOf(x);
            if (!b.IsValid()) continue;
            if (x.role == "engine" && !startsWith(x.name, "motor")) {
                ++engines;
                const ON_3dPoint c = b.Center();
                if (b.m_max.x >= length - 0.1 + (fus.IsValid() ? fus.m_min.x : 0)) ++nose;
                else if (std::fabs(c.y) > R * 1.5 && c.z < zc) ++onWing;
                else if (c.x < 0.4 * length) ++aft;
            } else if (x.role == "engine") {
                ++engines;
            } else if (x.role == "rotor") {
                const double dz = b.m_max.z - b.m_min.z, dx = b.m_max.x - b.m_min.x;
                if (dz < 0.2 * dx) ++lifting, rotorD = std::max(rotorD, dx);
            }
        }
        m["engines"] = engines;
        m["engines_aft"] = aft > 0 ? 1 : 0;
        m["engines_wing"] = onWing > 0 ? 1 : 0;
        m["engines_nose"] = nose > 0 ? 1 : 0;
        m["rotors"] = lifting;
        if (p.form == "drone") {
            m["length"] = length = std::max(ext.m_max.x - ext.m_min.x, ext.m_max.y - ext.m_min.y);
        }
        m["rotor_length"] = length > 0 ? rotorD / length : 0;
        languageMeasures(p, m);  // card 67D
        return m;
    }

    // Boats.
    if (hull.IsValid()) {
        m["length_beam"] = width > 0 ? length / width : 0;
        // Freeboard: the sheer's height at the transom and at the stem (the hull's end faces, by their edges), the
        // lower of the two.
        double sternTop = -1e300, bowTop = -1e300;
        for (const Part& x : p.parts) {
            const ON_Brep* br = x.role == "hull" ? ON_Brep::Cast(x.geometry.get()) : nullptr;
            if (!br) continue;
            for (int fi = 0; fi < br->m_F.Count(); ++fi) {
                ON_BoundingBox fb;
                const ON_BrepFace& face = br->m_F[fi];
                for (int li = 0; li < face.m_li.Count(); ++li) {
                    const ON_BrepLoop& loop = br->m_L[face.m_li[li]];
                    for (int ti = 0; ti < loop.m_ti.Count(); ++ti) {
                        const ON_BrepTrim& t = br->m_T[loop.m_ti[ti]];
                        if (t.m_ei >= 0)
                            if (const ON_Curve* c = br->m_E[t.m_ei].EdgeCurveOf()) c->GetTightBoundingBox(fb, true);
                    }
                }
                if (!fb.IsValid() || fb.m_max.x - fb.m_min.x > 0.02 * length) continue;
                if (fb.m_min.x <= hull.m_min.x + 0.02 * length) sternTop = std::max(sternTop, fb.m_max.z);
                if (fb.m_max.x >= hull.m_max.x - 0.02 * length) bowTop = std::max(bowTop, fb.m_max.z);
            }
        }
        const double fb = std::min(sternTop, bowTop);
        if (fb > -1e299) {
            m["freeboard"] = fb;
            m["freeboard_ratio"] = length > 0 ? fb / length : 0;
        }
        m["deadrise"] = p.n("deadrise");
        const ON_BoundingBox mast = unionOf(p, [](const Part& x) { return x.role == "mast"; });
        m["mast_length"] = mast.IsValid() && length > 0 ? mast.m_max.z / length : 0;
        const ON_BoundingBox keel = unionOf(p, [](const Part& x) { return x.role == "keel"; });
        m["keel_ratio"] = keel.IsValid() && length > 0 ? (hull.m_min.z - keel.m_min.z) / length : 0;
        int decks = 0;
        for (const Part& x : p.parts) decks += x.role == "house" ? 1 : 0;
        m["decks"] = decks;
        const ON_BoundingBox house = unionOf(p, [](const Part& x) { return x.role == "house"; });
        if (house.IsValid() && length > 0) m["house_aft"] = ((house.m_min.x + house.m_max.x) / 2 - hull.m_min.x) / length;
    }
    languageMeasures(p, m);  // card 67D: on the body surfaces (VehicleLanguage.cpp)
    return m;
}

dn::form::FitResult fit(const Package& p, const Json& entry)
{
    dn::form::FitResult r;
    r.style = entry.str("id", "own");
    const Json* rec = entry.get("recognition");
    const Json* crit = rec ? rec->get("criteria") : nullptr;
    if (!crit || crit->items.empty()) {
        r.error = "the category lists no recognition criteria";
        return r;
    }
    const auto m = measure(p);
    char buf[200];
    for (const Json& c : crit->items) {
        dn::form::CriterionResult row;
        row.measure = c.str("measure");
        row.what = c.str("what");
        if (const Json* v = c.get("min"); v && v->isNumber()) row.hasMin = true, row.min = v->n;
        if (const Json* v = c.get("max"); v && v->isNumber()) row.hasMax = true, row.max = v->n;
        auto it = m.find(row.measure);
        if (it == m.end()) {
            row.miss = "cannot be measured on a " + (p.family.empty() ? std::string("package") : p.family);
        } else {
            row.measured = true;
            row.value = it->second;
            const double eps = 1e-9;
            if (row.hasMin && row.value < row.min - eps) {
                std::snprintf(buf, sizeof buf, "%.3g, needs at least %.3g (%.3g short)", row.value, row.min, row.min - row.value);
                row.miss = buf;
            } else if (row.hasMax && row.value > row.max + eps) {
                std::snprintf(buf, sizeof buf, "%.3g, needs at most %.3g (%.3g over)", row.value, row.max, row.value - row.max);
                row.miss = buf;
            } else {
                row.pass = true;
            }
        }
        if (row.pass) ++r.passed;
        r.rows.push_back(row);
    }
    return r;
}

dn::form::FitResult fitId(const Package& p, const std::string& id)
{
    Json e;
    std::string why;
    if (!library().resolve(id, e, why)) {
        dn::form::FitResult r;
        r.style = id;
        r.error = why;
        return r;
    }
    return fit(p, e);
}

// ---------------------------------------------------------------- check vehicle_package

namespace {

CheckItem item(const std::string& name, bool pass, const std::string& text)
{
    CheckItem c;
    c.item = name;
    c.pass = pass;
    c.level = pass ? "pass" : "fail";
    c.text = text;
    return c;
}

CheckItem valued(const std::string& name, double v, double limit, bool atLeast, const std::string& unit, const std::string& what)
{
    CheckItem c;
    c.item = name;
    c.value = v, c.limit = limit, c.hasValue = c.hasLimit = true;
    c.unit = unit;
    c.pass = atLeast ? v >= limit - 1e-9 : v <= limit + 1e-9;
    c.level = c.pass ? "pass" : "fail";
    char buf[300];
    const char* u = unit.empty() ? "" : unit.c_str();
    if (c.pass) std::snprintf(buf, sizeof buf, "%s %.3g%s (%s %.3g%s)", what.c_str(), v, u, atLeast ? "at least" : "at most", limit, u);
    else std::snprintf(buf, sizeof buf, "%s %.3g%s, needs %s %.3g%s (%.3g%s %s)", what.c_str(), v, u, atLeast ? "at least" : "at most", limit, u, std::fabs(limit - v), u,
                       atLeast ? "short" : "over");
    c.text = buf;
    return c;
}

CheckItem info(const std::string& name, const std::string& text)
{
    CheckItem c;
    c.item = name;
    c.level = "info";
    c.text = text;
    return c;
}

// The glass envelope's top over x (cars, buses, trucks): the polyline windscreen foot, roof front, roof end, rear foot.
double ceilingAt(const Package& p, double x, bool& inside)
{
    const double fa = p.n("wheelbase");
    auto ax = [&](double aft) { return fa - aft; };
    const double belt = p.n("belt"), roof = p.n("roof"), zr = std::max(p.n("deck"), belt);
    const double tail = -p.n("rear_overhang");
    const double rgb = std::max(ax(p.n("rear_glass_base")), tail + 0.06);
    std::vector<XZ> chain = {{ax(p.n("cowl")), belt}, {ax(p.n("roof_front")), roof}, {ax(p.n("roof_rear")), roof}, {std::min(rgb, ax(p.n("roof_rear"))), zr}};
    inside = x <= chain.front().x && x >= chain.back().x;
    for (size_t i = 0; i + 1 < chain.size(); ++i) {
        const auto& a = chain[i];
        const auto& b = chain[i + 1];
        if (x <= a.x + 1e-9 && x >= b.x - 1e-9) return a.x - b.x < 1e-9 ? std::max(a.y, b.y) : a.y + (b.y - a.y) * (a.x - x) / (a.x - b.x);
    }
    return x > chain.front().x ? belt : zr;
}

void peopleChecks(const Package& p, std::vector<CheckItem>& out)
{
    if (p.people.empty()) {
        if (p.form == "drone") out.push_back(info("people_fit", "no people: an uncrewed aircraft"));
        return;
    }
    const double S = p.person;
    const bool air = p.family == "aircraft", boat = p.family == "boat";
    const bool openTop = p.form == "convertible" || p.form == "bicycle" || p.form == "motorcycle" || boat || p.form == "locomotive";
    // Headroom: the worst head.
    double worst = 1e300;
    std::string where;
    int outside = 0;
    for (const Person& pr : p.people) {
        double clear;
        if (air) {
            const double R = p.n("fuselage_d") / 2 - 0.12, zc = p.n("gear") + p.n("fuselage_d") / 2;
            const double y = std::fabs(pr.head.y);
            clear = y < R ? zc + std::sqrt(R * R - y * y) - pr.head.z : -1;
        } else if (openTop) {
            continue;
        } else {
            bool inside = true;
            const double c = ceilingAt(p, pr.head.x, inside);
            if (!inside && !pr.standing) ++outside;
            clear = c - pr.head.z;
            if (pr.standing) clear = p.n("roof") - 0.12 - pr.head.z;
        }
        if (clear < worst) {
            worst = clear;
            char buf[80];
            std::snprintf(buf, sizeof buf, "%s %d", pr.standing ? "standing" : "row", pr.row + 1);
            where = buf;
        }
    }
    if (worst < 1e299) {
        CheckItem c = valued("headroom", worst, 0.04, true, " m", "headroom over the tallest head (" + where + ", a " + std::to_string(int(std::lround(S * 100))) + " cm person)");
        if (outside) {
            c.pass = false;
            c.level = "fail";
            c.text += "; " + std::to_string(outside) + " head(s) behind or in front of the glass";
        }
        out.push_back(c);
    } else if (openTop) {
        out.push_back(info("headroom", "open above the heads: nothing to hit"));
    }
    // Shoulder room in each row: the people across against the room inside.
    if (!air || true) {
        const double shoulder = 0.255 * S;
        double worstRoom = 1e300;
        int worstRow = 0;
        std::map<int, std::vector<const Person*>> rows;
        for (const Person& pr : p.people)
            if (!pr.standing) rows[pr.row].push_back(&pr);
        for (const auto& [r, ps] : rows) {
            if (ps.size() < 2) continue;
            std::vector<double> ys;
            for (const Person* q : ps) ys.push_back(q->hip.y);
            std::sort(ys.begin(), ys.end());
            double gap = 1e300;
            for (size_t i = 0; i + 1 < ys.size(); ++i) gap = std::min(gap, ys[i + 1] - ys[i] - shoulder);
            double room;
            if (air) {
                const double R = p.n("fuselage_d") / 2 - 0.12, zc = p.n("gear") + p.n("fuselage_d") / 2;
                const double zs = ps.front()->hip.z + 0.45 * (0.52 * S - 0.09);
                const double half = std::sqrt(std::max(0.0, R * R - (zs - zc) * (zs - zc)));
                room = std::min(gap, half - (std::max(std::fabs(ys.front()), std::fabs(ys.back())) + shoulder / 2));
            } else {
                const double inner = (boat ? p.n("width") * 0.85 : p.n("width") - 2 * (p.n("tumblehome") + 0.08)) / 2;
                room = std::min(gap, inner - (std::max(std::fabs(ys.front()), std::fabs(ys.back())) + shoulder / 2));
            }
            if (room < worstRoom) worstRoom = room, worstRow = r;
        }
        if (worstRoom < 1e299)
            out.push_back(valued("shoulder_room", worstRoom, -0.03, true, " m",
                                 "shoulder room left in the tightest row (row " + std::to_string(worstRow + 1) + "; shoulders may touch by 3 cm)"));
    }
    // Knee room: each row's knees behind the seat back in front.
    {
        std::map<int, double> hipX, kneeX;
        for (const Person& pr : p.people) {
            if (pr.standing) continue;
            hipX[pr.row] = pr.hip.x;
            kneeX[pr.row] = std::max(kneeX.count(pr.row) ? kneeX[pr.row] : -1e300, pr.knee.x);
        }
        double worstKnee = 1e300;
        int at = 0;
        for (const auto& [r, x] : hipX) {
            if (!hipX.count(r - 1)) continue;
            const double seatBack = hipX[r - 1] - 0.15;
            const double room = seatBack - (kneeX[r] + 0.06);
            if (room < worstKnee) worstKnee = room, at = r;
        }
        if (worstKnee < 1e299) out.push_back(valued("knee_room", worstKnee, 0.02, true, " m", "knee room to the seat in front (row " + std::to_string(at + 1) + ")"));
    }
    // A rider's or driver's leg reaches the floor or the pedals.
    {
        const double reach = (0.245 + 0.285) * S;
        double worstReach = -1e300;
        for (const Person& pr : p.people)
            if (!pr.standing) worstReach = std::max(worstReach, pr.hip.DistanceTo(pr.heel) - reach);
        if (worstReach > -1e299) out.push_back(valued("leg_reach", -worstReach, 0, true, " m", "the legs reach their feet's place (spare length)"));
    }
    int n = 0;
    for (const Part& x : p.parts) n += x.role == "person" ? x.people : 0;
    char buf[160];
    std::snprintf(buf, sizeof buf, "%d people at %.2f m tall", n, S);
    out.push_back(info("people", buf));
}

}  // namespace

std::vector<CheckItem> check(const Package& p)
{
    std::vector<CheckItem> out;
    const auto m = measure(p);
    auto mv = [&](const char* k, double fb = 0) {
        auto it = m.find(k);
        return it == m.end() ? fb : it->second;
    };
    char buf[300];
    peopleChecks(p, out);
    const std::string& f = p.form;
    if (p.family == "car" || p.family == "heavy" || p.family == "two-wheeler") {
        // Wheels on the ground.
        double off = 0;
        for (const Part& x : p.parts)
            if (x.role == "wheel") off = std::max(off, std::fabs(boxOf(x).m_min.z));
        out.push_back(valued("wheels_on_ground", off, 0.005, false, " m", "every wheel stands on the ground (the farthest off)"));
        const bool rail = f == "tram" || f == "locomotive";
        // Steering: each front wheel turned both ways inside its arch.
        if (rail) {
            out.push_back(info("steer", "on rails: the bogies swivel, the wheels do not steer"));
        } else if (p.n("track") < 0.05) {
            out.push_back(info("steer", "one track: the fork steers the front wheel, there is no wheel arch to fit"));
        } else {
            const double th = rad(p.n("max_steer"));
            double worst = 1e300;
            std::string which;
            for (const Part& well : p.parts) {
                if (well.role != "well") continue;
                const ON_BoundingBox wb = boxOf(well);
                // The wheel inside this arch.
                for (const Part& w : p.parts) {
                    if (w.role != "wheel") continue;
                    const ON_BoundingBox b = boxOf(w);
                    const ON_3dPoint c = b.Center();
                    if (!wb.IsPointIn(c)) continue;
                    const double r = (b.m_max.z - b.m_min.z) / 2, hw = (b.m_max.y - b.m_min.y) / 2;
                    for (double a : {th, -th})
                        for (int sx : {-1, 1})
                            for (int sy : {-1, 1}) {
                                const double x = sx * r, y = sy * hw;
                                const double rx = c.x + x * std::cos(a) - y * std::sin(a), ry = c.y + x * std::sin(a) + y * std::cos(a);
                                // Fore and aft, and inboard: outboard the arch is open to the side.
                                const double inboard = c.y > 0 ? ry - wb.m_min.y : wb.m_max.y - ry;
                                const double margin = std::min(std::min(rx - wb.m_min.x, wb.m_max.x - rx), inboard);
                                if (margin < worst) worst = margin, which = well.name;
                            }
                }
            }
            if (worst < 1e299) {
                CheckItem c = valued("steer", worst, 0, true, " m", "the front tyres turned " + std::to_string(int(std::lround(p.n("max_steer")))) +
                                                                   " degrees both ways stay inside their arches (tightest: " + which + ")");
                out.push_back(c);
                const double turn = 2 * (p.n("wheelbase") / std::sin(th) + (p.n("track") + p.n("wheel_w")) / 2);
                std::snprintf(buf, sizeof buf, "turning circle about %.1f m across (kerb to kerb, at %.0f degrees)", turn, p.n("max_steer"));
                CheckItem t = info("turning_circle", buf);
                t.value = turn, t.hasValue = true, t.unit = " m";
                out.push_back(t);
            } else {
                out.push_back(item("steer", false, "no wheel arch round the front wheels (the package's wheel arches are missing)"));
            }
        }
        // Ground clearance.
        const double gcNeed = f == "suv" || f == "pickup" ? 0.18 : f == "sports" ? 0.08 : f == "truck" || f == "bus" ? 0.12 : f == "tram" ? 0.05 : 0.10;
        out.push_back(valued("ground_clearance", mv("ground_clearance"), gcNeed, true, " m", "ground clearance"));
        // Approach and departure angles (road vehicles with a body over the wheels).
        if (!rail && p.n("track") >= 0.05) {
            double front = -1e300, rear = 1e300, r = 0;
            for (const Part& x : p.parts)
                if (x.role == "wheel") {
                    const ON_BoundingBox b = boxOf(x);
                    front = std::max(front, b.Center().x), rear = std::min(rear, b.Center().x);
                    r = std::max(r, (b.m_max.z - b.m_min.z) / 2);
                }
            double appr = 90, dep = 90;
            for (const Part& x : p.parts) {
                if (!isRole(x, {"body", "power", "luggage", "glass"})) continue;
                for (const auto& q : cornersOf(x)) {
                    if (q.x > front + 1e-6) appr = std::min(appr, rampAngle(front, r, q, +1));
                    if (q.x < rear - 1e-6) dep = std::min(dep, rampAngle(rear, r, q, -1));
                }
            }
            const double need = f == "suv" || f == "pickup" ? 20 : f == "sports" ? 7 : f == "bus" ? 4 : f == "truck" ? 12 : 10;
            out.push_back(valued("approach_angle", appr, need, true, " deg", "approach angle"));
            out.push_back(valued("departure_angle", dep, need, true, " deg", "departure angle"));
        }
    } else if (p.family == "aircraft") {
        if (f == "helicopter") {
            double mainR = 0, mastX = 0, tailR = 0, tailX = 0;
            for (const Part& x : p.parts)
                if (x.role == "rotor") {
                    const ON_BoundingBox b = boxOf(x);
                    if (x.name == "main rotor") mainR = (b.m_max.x - b.m_min.x) / 2, mastX = b.Center().x;
                    else tailR = (b.m_max.z - b.m_min.z) / 2, tailX = b.Center().x;
                }
            out.push_back(valued("tail_rotor", std::fabs(mastX - tailX) - mainR - tailR, 0.05, true, " m", "the tail rotor clear of the main rotor's disc"));
        } else if (f == "drone") {
            std::vector<ON_BoundingBox> rotors;
            for (const Part& x : p.parts)
                if (x.role == "rotor") rotors.push_back(boxOf(x));
            double worst = 1e300;
            for (size_t i = 0; i < rotors.size(); ++i)
                for (size_t j = i + 1; j < rotors.size(); ++j) {
                    const double d = rotors[i].Center().DistanceTo(rotors[j].Center());
                    const double ri = (rotors[i].m_max.x - rotors[i].m_min.x) / 2, rj = (rotors[j].m_max.x - rotors[j].m_min.x) / 2;
                    worst = std::min(worst, d - ri - rj);
                }
            if (worst < 1e299) out.push_back(valued("rotor_overlap", worst, 0.01, true, " m", "the propellers' discs clear of each other"));
        } else {
            out.push_back(valued("wing_aspect", mv("aspect_ratio"), 3, true, "", "wing aspect ratio (span squared over area)"));
            out.push_back(valued("htail_ratio", mv("htail_ratio"), 0.10, true, "", "tailplane area over wing area"));
            out.push_back(valued("vtail_ratio", mv("vtail_ratio"), 0.06, true, "", "fin area over wing area"));
            // Tail volumes: each tail's area times its arm, over the wing's area and its mean chord (span for the fin).
            double S = 0, span = 0, qcW = 0, Sh = 0, qcH = 0, Sv = 0, qcV = 0;
            for (const Part& x : p.parts) {
                if (x.role == "wing") {
                    const Surface s = surfaceOf(x, 1);
                    if (s.ok) S += s.area(), span += s.span(), qcW += s.quarterChordX() * s.area();
                } else if (x.role == "htail") {
                    const Surface s = surfaceOf(x, 1);
                    if (s.ok) Sh += s.area(), qcH += s.quarterChordX() * s.area();
                } else if (x.role == "vtail") {
                    const Surface s = surfaceOf(x, 2);
                    if (s.ok) Sv += s.area(), qcV += s.quarterChordX() * s.area();
                }
            }
            if (S > 0 && span > 0 && Sh > 0 && Sv > 0) {
                qcW /= S, qcH /= Sh, qcV /= Sv;
                const double cbar = S / span;
                const double vh = Sh * (qcW - qcH) / (S * cbar), vv = Sv * (qcW - qcV) / (S * span);
                CheckItem a = valued("htail_volume", vh, 0.3, true, "", "tailplane volume (area x arm over wing area x mean chord)");
                if (vh > 1.6) a.pass = false, a.level = "fail", a.text += "; more than 1.6 is a tail far too big";
                out.push_back(a);
                CheckItem b = valued("vtail_volume", vv, 0.015, true, "", "fin volume (area x arm over wing area x span)");
                if (vv > 0.2) b.pass = false, b.level = "fail", b.text += "; more than 0.2 is a fin far too big";
                out.push_back(b);
            }
        }
        // Nothing but the wheels, skids and legs touches the ground.
        double low = 1e300;
        std::string what;
        for (const Part& x : p.parts) {
            if (isRole(x, {"ground", "wheel", "gear", "person", "shell", "window", "seam", "cage"})) continue;  // card 67B: the package's parts
            const double z = boxOf(x).m_min.z;
            if (z < low) low = z, what = x.name;
        }
        if (low < 1e299) out.push_back(valued("belly", low, f == "drone" ? 0.02 : 0.15, true, " m", "the lowest part off the ground but for the gear (" + what + ")"));
    } else if (p.family == "boat") {
        const double L = mv("length"), lb = mv("length_beam");
        CheckItem b = valued("beam", lb, 2.0, true, "", "length over beam");
        if (lb > 9) b.pass = false, b.level = "fail", b.text += "; over 9 is too slender to stand up";
        out.push_back(b);
        const double need = std::max(0.35, 0.06 * std::pow(std::max(L, 0.0), 0.85));
        out.push_back(valued("freeboard", mv("freeboard"), need, true, " m", "freeboard amidships (a rough rule of 0.06 x length^0.85, not a load line)"));
        out.push_back(valued("stability", p.n("width") / std::max(0.05, p.n("draft")), 2.0, true, "", "beam over the hull's draft (a rough form-stability check)"));
        if (!p.people.empty()) {
            double low = 1e300;
            for (const Person& pr : p.people) low = std::min(low, pr.hip.z);
            out.push_back(valued("people_above_water", low, 0.2, true, " m", "the lowest hip point above the waterline"));
        }
    }
    return out;
}

std::string checkText(const std::vector<CheckItem>& items, const std::string& name)
{
    std::string s;
    int fails = 0;
    for (const auto& c : items) fails += c.level == "fail" ? 1 : 0;
    s = fails ? "check " + name + ": " + std::to_string(fails) + " of " + std::to_string(items.size()) + " items fail" : "check " + name + ": every item passes";
    for (const auto& c : items) s += "\n  " + c.level + " " + c.item + ": " + c.text;
    return s;
}

}  // namespace dn::vehicle
