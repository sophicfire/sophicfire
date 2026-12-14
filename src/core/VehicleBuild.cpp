// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67A: a vehicle category's package as solids (Vehicle.h build()). Plain boxes, prisms of a side outline, cylinders
// and lofts of sections: a package is the skeleton the body is drawn over later (card 67B), not the body itself. Metres;
// x forward, y left, z up.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/JewelNodes.h"
#include "core/Jewelry.h"
#include "core/Vehicle.h"
#include "core/VehicleLanguage.h"
#include "core/VehicleParts.h"

namespace dn::vehicle {

namespace {

using P = ON_3dPoint;
using V = ON_3dVector;
constexpr double kTol = 1e-6;
// A point of a side outline: x along, y up (z in the model).
struct XZ {
    double x, y;
    double DistanceTo(const XZ& o) const { return std::hypot(x - o.x, y - o.y); }
};
constexpr double kPi = 3.14159265358979323846;
double rad(double deg) { return deg * kPi / 180.0; }

std::shared_ptr<const ON_Geometry> share(std::unique_ptr<ON_Brep> b)
{
    if (!b) return nullptr;
    if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return std::shared_ptr<const ON_Geometry>(b.release());
}

// A hexahedron: c[0..3] one end's ring, c[4..7] the other's, in the same order.
std::unique_ptr<ON_Brep> hexa(const P c[8])
{
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    if (z0 > z1) std::swap(z0, z1);
    const P c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return hexa(c);
}

// A box centred across y.
std::unique_ptr<ON_Brep> boxC(double x0, double x1, double halfW, double z0, double z1, double yc = 0)
{
    return box(x0, yc - halfW, z0, x1, yc + halfW, z1);
}

std::unique_ptr<ON_Brep> cylinder(const P& base, const V& axis, double r, double h)
{
    V z = axis;
    if (!z.Unitize() || !(r > 0) || !(h > 0)) return nullptr;
    ON_Plane pl(base, z);
    ON_Cylinder cyl(ON_Circle(pl, r), h);
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, true, true));
}

std::unique_ptr<ON_Brep> tube(const P& a, const P& b, double r) { return cylinder(a, b - a, r, a.DistanceTo(b)); }

// A box along the segment a-b: `width` across y, `depth` across the segment in the xz plane.
std::unique_ptr<ON_Brep> segBox(const P& a, const P& b, double width, double depth)
{
    V d = b - a;
    if (!d.Unitize()) return nullptr;
    V y = ON_3dVector::YAxis;
    V n = ON_CrossProduct(y, d);
    if (!n.Unitize()) {
        n = ON_3dVector::XAxis;
        y = ON_CrossProduct(d, n);
        y.Unitize();
    }
    const V hy = y * (width / 2), hn = n * (depth / 2);
    const P c[8] = {a - hn - hy, a + hn - hy, a + hn + hy, a - hn + hy, b - hn - hy, b + hn - hy, b + hn + hy, b - hn + hy};
    return hexa(c);
}

double signedArea(const std::vector<XZ>& pts)
{
    double a = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const auto& p = pts[i];
        const auto& q = pts[(i + 1) % pts.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return a / 2;
}

// A prism: a side outline (x, z), from y = -half to +half. At the outline's top (z from zBelt to zTop) the sides lean in
// by `lean` (0: straight); every face stays flat.
std::unique_ptr<ON_Brep> sidePrism(std::vector<XZ> xz, double half, double lean = 0, double zBelt = 0, double zTop = 1)
{
    // Drop repeated corners.
    std::vector<XZ> pts;
    for (const auto& p : xz)
        if (pts.empty() || pts.back().DistanceTo(p) > 1e-6) pts.push_back(p);
    while (pts.size() > 2 && pts.front().DistanceTo(pts.back()) < 1e-6) pts.pop_back();
    if (pts.size() < 3) return nullptr;
    if (signedArea(pts) < 0) std::reverse(pts.begin(), pts.end());
    const int n = int(pts.size());
    auto inset = [&](double z) { return lean > 0 && zTop > zBelt ? lean * std::clamp((z - zBelt) / (zTop - zBelt), 0.0, 1.0) : 0.0; };
    std::vector<P> corners;
    for (const auto& p : pts) corners.push_back(P(p.x, -half + inset(p.y), p.y));  // left: -y
    for (const auto& p : pts) corners.push_back(P(p.x, half - inset(p.y), p.y));   // right: +y
    std::vector<std::vector<int>> faces;
    std::vector<int> left, right;
    for (int i = 0; i < n; ++i) left.push_back(i);
    for (int i = n - 1; i >= 0; --i) right.push_back(n + i);
    faces.push_back(left);
    faces.push_back(right);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        faces.push_back({i, n + i, n + j, j});
    }
    auto b = dn::polyhedronBrep(corners, faces, 1e-7);
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

// A wing-like slab: a trapezoid from a root chord to a tip chord. Root leading edge `rootLE`, chord along -x; tip at
// `tipLE`; `thick` the root's thickness (the tip's in proportion) along `up`; `span` direction from root to tip.
std::unique_ptr<ON_Brep> slab(const P& rootLE, double rootChord, const P& tipLE, double tipChord, const V& up, double rootThick, double tipThick)
{
    V u = up;
    u.Unitize();
    const V back(-1, 0, 0);
    const V hr = u * (rootThick / 2), ht = u * (tipThick / 2);
    const P rLE = rootLE, rTE = rootLE + back * rootChord, tLE = tipLE, tTE = tipLE + back * tipChord;
    const P c[8] = {rLE - hr, rTE - hr, tTE - ht, tLE - ht, rLE + hr, rTE + hr, tTE + ht, tLE + ht};
    return hexa(c);
}

// A flat ground (or water) plane: a planar face over x0..x1, y0..y1 at height z.
std::shared_ptr<const ON_Geometry> plane(double x0, double x1, double y0, double y1, double z)
{
    ON_Plane pl(P(0, 0, z), ON_3dVector::ZAxis);
    auto* ps = new ON_PlaneSurface(pl);
    ps->SetExtents(0, ON_Interval(x0, x1), true);
    ps->SetExtents(1, ON_Interval(y0, y1), true);
    auto b = std::make_unique<ON_Brep>();
    ON_PlaneSurface* raw = ps;
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    return std::shared_ptr<const ON_Geometry>(b.release());
}

void add(Package& p, std::unique_ptr<ON_Brep> b, const std::string& role, const std::string& name, int people = 0)
{
    if (!b) {
        p.notes.push_back("the " + name + " could not be made");
        return;
    }
    Part part;
    part.geometry = share(std::move(b));
    part.role = role;
    part.name = name;
    part.people = people;
    p.parts.push_back(std::move(part));
}

void addG(Package& p, std::shared_ptr<const ON_Geometry> g, const std::string& role, const std::string& name)
{
    if (!g) return;
    Part part;
    part.geometry = std::move(g);
    part.role = role;
    part.name = name;
    p.parts.push_back(std::move(part));
}

// Several solids as one part (a row of people, a bicycle's frame).
struct Lumps {
    std::unique_ptr<ON_Brep> b;
    void add(std::unique_ptr<ON_Brep> x)
    {
        if (!x) return;
        if (!b) b = std::move(x);
        else b->Append(*x);
    }
};

double arrayAt(const std::vector<double>& a, size_t i, double fb) { return i < a.size() ? a[i] : fb; }

// ---------------------------------------------------------------- people

// A person's segments from the stature S (adult proportions in round numbers).
struct Body {
    double sit, thigh, shin, shoulder, torsoDepth, legWidth;
    explicit Body(double S) : sit(0.52 * S - 0.09), thigh(0.245 * S), shin(0.285 * S), shoulder(0.255 * S), torsoDepth(0.13 * S), legWidth(0.19 * S) {}
};

// One seated (or riding, or reclined) person at hip H facing +x: their solids into `into`, their points into `out`.
Person sitAt(const P& hip, double S, double backAngle, double h30, const std::string& posture, Lumps& into)
{
    const Body b(S);
    Person pr;
    pr.hip = hip;
    pr.halfWidth = b.shoulder / 2;
    // The torso leans back from upright by the back angle (a rider leans forward).
    const double a = rad(backAngle);
    const V up = posture == "rider" ? V(std::sin(a), 0, std::cos(a)) : V(-std::sin(a), 0, std::cos(a));
    pr.head = hip + up * b.sit;
    // The heel on the floor h30 below the hip, as far forward as a relaxed leg puts it (a rider's foot under the hip).
    double dx;
    if (posture == "rider") {
        dx = 0.18;
    } else {
        const double D = 0.92 * (b.thigh + b.shin);
        dx = std::sqrt(std::max(0.0, D * D - h30 * h30));
        if (posture == "upright") dx = std::min(dx, 0.62 * S * 0.5 + 0.1);
    }
    pr.heel = hip + V(dx, 0, -h30);
    // The knee: two links from the hip to the heel, bent up.
    const V hf = pr.heel - hip;
    const double d = hf.Length();
    if (d >= b.thigh + b.shin - 1e-9) {
        pr.knee = hip + hf * (b.thigh / (b.thigh + b.shin));
    } else {
        const double along = (b.thigh * b.thigh - b.shin * b.shin + d * d) / (2 * d);
        const double h = std::sqrt(std::max(0.0, b.thigh * b.thigh - along * along));
        V perp(-hf.z / d, 0, hf.x / d);
        if (perp.z < 0) perp = -perp;
        pr.knee = hip + hf * (along / d) + perp * h;
    }
    into.add(segBox(hip, pr.head, b.shoulder, b.torsoDepth));
    into.add(segBox(hip, pr.knee, b.legWidth, 0.085 * S));
    into.add(segBox(pr.knee, pr.heel, b.legWidth * 0.85, 0.065 * S));
    return pr;
}

Person standAt(const P& foot, double S, Lumps& into)
{
    const Body b(S);
    Person pr;
    pr.standing = true;
    pr.heel = foot;
    pr.hip = foot + V(0, 0, 0.53 * S);
    pr.knee = foot + V(0, 0, 0.28 * S);
    pr.head = foot + V(0, 0, S);
    pr.halfWidth = b.shoulder / 2;
    into.add(boxC(foot.x - 0.07 * S, foot.x + 0.07 * S, b.shoulder / 2, foot.z, foot.z + S, foot.y));
    return pr;
}

// Positions across a row of n seats inside `inner` width; with `aisle` > 0 and n >= 3 the row splits round an aisle.
std::vector<double> seatsAcross(int n, double inner, double seatW, double aisle)
{
    std::vector<double> y;
    if (n <= 0) return y;
    if (n == 1) return {0.0};
    if (aisle > 0 && n >= 2 && (n >= 3 || seatW * 2 + aisle <= inner)) {
        const int left = n / 2, right = n - left;
        for (int i = 0; i < left; ++i) y.push_back(aisle / 2 + seatW * (i + 0.5));
        for (int i = 0; i < right; ++i) y.push_back(-(aisle / 2 + seatW * (i + 0.5)));
        std::sort(y.begin(), y.end());
        return y;
    }
    const double s = std::min(seatW, inner / n);
    for (int i = 0; i < n; ++i) y.push_back((i - (n - 1) / 2.0) * s);
    return y;
}

// The rows of people: row r's hips at x = xOf(r), z = zOf(r), across by seatsAcross.
template <class XOf, class ZOf>
void addRows(Package& p, XOf xOf, ZOf zOf, double inner, double seatW, double aisle)
{
    const int rows = int(std::lround(p.n("rows")));
    const double S = p.person;
    for (int r = 0; r < rows; ++r) {
        const int n = int(std::lround(arrayAt(p.seats, size_t(r), p.seats.empty() ? 1 : p.seats.back())));
        if (n <= 0) continue;
        Lumps row;
        for (double y : seatsAcross(n, inner, seatW, aisle)) {
            Person pr = sitAt(P(xOf(r), y, zOf(r)), S, p.n("back_angle", 20), p.n("h30", 0.3), p.posture, row);
            pr.row = r;
            p.people.push_back(pr);
        }
        add(p, std::move(row.b), "person", "row " + std::to_string(r + 1), n);
    }
}

// ---------------------------------------------------------------- wheels

void wheel(Package& p, double x, double y, double d, double w, const std::string& name)
{
    add(p, cylinder(P(x, y - w / 2, d / 2), V(0, 1, 0), d / 2, w), "wheel", name);
}

void axleWheels(Package& p, double x, const std::string& which)
{
    const double d = p.n("wheel_d"), w = p.n("wheel_w"), t = p.n("track");
    if (t < 0.05) {
        wheel(p, x, 0, d, w, "wheel " + which);
        return;
    }
    wheel(p, x, t / 2, d, w, "wheel " + which + " left");
    wheel(p, x, -t / 2, d, w, "wheel " + which + " right");
}

// The wheel arches round a steering axle: the room the tyre turns in.
void wells(Package& p, double x)
{
    const double d = p.n("wheel_d"), w = p.n("wheel_w"), t = p.n("track"), gap = p.n("arch_gap", 0.05), aw = p.n("arch_width", 0.15);
    if (t < 0.05 || p.n("max_steer") <= 0) return;
    for (int s : {1, -1}) {
        const double yo = s * (t / 2 + w / 2 + 0.02), yi = s * (t / 2 - w / 2 - aw);
        add(p, box(x - d / 2 - gap, std::min(yo, yi), 0.0, x + d / 2 + gap, std::max(yo, yi), d + gap), "well", s > 0 ? "wheel arch front left" : "wheel arch front right");
    }
}

// ---------------------------------------------------------------- wheeled

void buildWheeled(Package& p)
{
    const double wb = p.n("wheelbase"), fo = p.n("front_overhang"), ro = p.n("rear_overhang");
    const double fa = wb, tail = -ro, nose = wb + fo, W = p.n("width"), gc = p.n("ground_clearance");
    const double d = p.n("wheel_d");
    const std::string& f = p.form;
    addG(p, plane(tail - 1.0, nose + 1.0, -W / 2 - 1.0, W / 2 + 1.0, 0), "ground", "ground");
    auto ax = [&](double aft) { return fa - aft; };  // a position behind the front axle -> x

    // Wheels: rail bogies, a rear tandem, or two axles.
    if (f == "tram" || f == "locomotive") {
        const int bogies = std::max(2, int(std::lround(p.n("axles", 2))));
        const int per = std::max(1, int(std::lround(p.n("axles_per_bogie", 2))));
        const double sp = p.n("bogie_axle", 1.8);
        for (int b = 0; b < bogies; ++b) {
            const double xc = fa - wb * b / (bogies - 1);
            for (int a = 0; a < per; ++a) {
                const double x = xc + (a - (per - 1) / 2.0) * sp;
                axleWheels(p, x, "bogie " + std::to_string(b + 1) + " axle " + std::to_string(a + 1));
            }
            add(p, boxC(xc - sp * (per - 1) / 2 - d * 0.6, xc + sp * (per - 1) / 2 + d * 0.6, p.n("track") / 2 - 0.08, d * 0.25, d * 0.95), "gear",
                "bogie " + std::to_string(b + 1));
        }
    } else {
        axleWheels(p, fa, "front");
        const double tandem = p.n("tandem");
        if (tandem > 0) {
            axleWheels(p, tandem / 2, "rear 1");
            axleWheels(p, -tandem / 2, "rear 2");
        } else {
            axleWheels(p, 0, "rear");
        }
        wells(p, fa);
    }

    const double belt = p.n("belt"), roof = p.n("roof"), noseZ = p.n("nose"), deck = p.n("deck");
    const double fl = p.n("front_lip"), rl = p.n("rear_lip");
    const double cowl = ax(p.n("cowl")), rf = ax(p.n("roof_front")), rr = ax(p.n("roof_rear"));
    double rgb = ax(p.n("rear_glass_base"));
    const double lean = p.n("tumblehome");

    if (f == "bicycle" || f == "motorcycle") {
        const double r = d / 2;
        Lumps frame;
        if (f == "bicycle") {
            const P rear(0, 0, r), front(fa, 0, r), bb(0.41, 0, 0.27), seatTop(0.24, 0, p.n("h_point") - 0.06), headTop(fa - 0.20, 0, 0.98), headBot(fa - 0.16, 0, 0.82);
            const double t = 0.017;
            for (auto [a, b] : {std::pair{rear, bb}, {rear, seatTop}, {bb, seatTop}, {seatTop, headTop}, {bb, headBot}, {headBot, front}, {headTop, headBot}})
                frame.add(tube(a, b, t));
            frame.add(tube(headTop, headTop + V(-0.08, 0, 0.12), t));
            frame.add(boxC(headTop.x - 0.1, headTop.x - 0.06, 0.28, headTop.z + 0.1, headTop.z + 0.14));  // the bar
            frame.add(boxC(seatTop.x - 0.14, seatTop.x + 0.1, 0.08, seatTop.z, seatTop.z + 0.05));        // the saddle
        } else {
            std::vector<XZ> tank = {{fa - 0.22, 1.0}, {fa - 0.70, 0.93}, {0.45, 0.84}, {-0.30, 0.90}, {-0.30, 0.72}, {0.40, 0.58}, {fa - 0.42, 0.60}};
            frame.add(sidePrism(tank, 0.17));
            frame.add(tube(P(fa - 0.25, 0, 1.02), P(fa, 0, r), 0.035));     // the fork
            frame.add(tube(P(0.45, 0, 0.45), P(0, 0, r), 0.04));            // the swing arm
            frame.add(boxC(fa - 0.32, fa - 0.24, 0.38, 1.05, 1.10));         // the bar
        }
        add(p, std::move(frame.b), "body", f == "bicycle" ? "frame" : "frame and tank");
        if (p.powerPlace != "none" && p.power.size() >= 3)
            add(p, boxC(wb * 0.55 - p.power[0] / 2, wb * 0.55 + p.power[0] / 2, p.power[1] / 2, gc, gc + p.power[2]), "power", "engine");
        addRows(p, [&](int r) { return ax(p.n("first_row") + r * p.n("row_pitch")); }, [&](int) { return p.n("h_point"); }, 0.6, 0.5, 0);
        return;
    }

    // The body's side outline.
    std::vector<XZ> body;
    // The bumpers' undersides slope up to their lips (a long overhang over a longer run).
    const double runF = std::max({0.05, (fl - gc) * 2.5, 0.3 * fo}), runR = std::max({0.05, (rl - gc) * 2.5, 0.3 * ro});
    if (f == "truck") {
        const double cabBack = nose - p.n("cab", 2.0);
        body = {{cabBack, gc + 0.35}, {nose - runF, gc + 0.35}, {nose, fl}, {nose, noseZ}, {cowl, belt}, {cabBack, belt}};
        add(p, sidePrism(body, W / 2), "body", "cab");
        add(p, boxC(tail + 0.1, cabBack, 0.45, 0.80, 1.10), "body", "chassis");
    } else if (f == "locomotive") {
        const double cab = p.n("cab", 2.6), floorZ = p.n("floor", 1.6);
        add(p, boxC(tail, nose, W / 2, gc + 0.6, floorZ), "body", "underframe");
        add(p, boxC(nose - cab, nose, W / 2, floorZ, belt), "body", "cab front");
        add(p, boxC(tail, tail + cab, W / 2, floorZ, belt), "body", "cab rear");
        for (int s : {1, -1}) {
            const double end = s > 0 ? nose : tail, in = end - s * cab;
            std::vector<XZ> g = {{end - s * 0.05, belt}, {end - s * 0.45, roof}, {in, roof}, {in, belt}};
            add(p, sidePrism(g, W / 2 - 0.05, lean, belt, roof), "glass", s > 0 ? "glass front" : "glass rear");
        }
        if (p.power.size() >= 3) {
            const double c = (nose + tail) / 2;
            add(p, boxC(c - p.power[0] / 2, c + p.power[0] / 2, p.power[1] / 2, floorZ, floorZ + p.power[2]), "power", "machinery room");
        }
        addRows(p, [&](int) { return nose - cab * 0.55; }, [&](int) { return p.n("h_point"); }, W - 0.4, 0.8, 0);
        return;
    } else if (f == "pickup") {
        const double cabBack = rr - 0.05, bedFloor = deck - (p.luggage.size() >= 3 ? p.luggage[2] : 0.5);
        body = {{tail + runR, gc}, {nose - runF, gc}, {nose, fl}, {nose - 0.04, noseZ}, {cowl, belt}, {cabBack, belt}, {cabBack, bedFloor}, {tail + 0.03, bedFloor},
                {tail, rl}};
        add(p, sidePrism(body, W / 2), "body", "body");
    } else {
        rgb = std::max(rgb, tail + 0.06);
        const double zr = std::max(deck, belt);
        body = {{tail + runR, gc}, {nose - runF, gc}, {nose, fl}, {nose - 0.04, noseZ}, {cowl, belt}, {rgb, zr}, {tail + 0.03, deck}, {tail, rl}};
        add(p, sidePrism(body, W / 2), "body", "body");
    }

    // The glass envelope: windscreen foot, roof front, roof end, rear glass foot (a convertible: the windscreen only).
    if (roof > belt + 0.05) {
        const double zr = std::max(std::max(deck, belt), belt);
        std::vector<XZ> g = {{cowl, belt}, {rf, roof}, {rr, roof}, {std::min(rgb, rr), f == "pickup" || f == "truck" ? belt : zr}};
        add(p, sidePrism(g, W / 2 - 0.03, lean, belt, roof), "glass", "glass");
    } else {
        const double top = belt + 0.38;
        std::vector<XZ> g = {{cowl, belt}, {rf, top}, {rf - 0.04, top}, {cowl - 0.04, belt}};
        add(p, sidePrism(g, W / 2 - 0.08), "glass", "windscreen");
    }

    // Power and luggage.
    if (p.power.size() >= 3 && p.powerPlace != "none") {
        const double L = p.power[0], hw = p.power[1] / 2, H = p.power[2];
        const std::string& pl = p.powerPlace;
        if (pl == "front") add(p, boxC(fa - L * 0.35, fa + L * 0.65, hw, gc + 0.12, gc + 0.12 + H), "power", "engine");
        else if (pl == "mid") add(p, boxC(ax(p.n("first_row")) - 0.35 - L, ax(p.n("first_row")) - 0.35, hw, gc + 0.1, gc + 0.1 + H), "power", "engine");
        else if (pl == "rear") add(p, boxC(tail + 0.15, tail + 0.15 + L, hw, gc + 0.12, gc + 0.12 + H), "power", "engine");
        else if (pl == "floor") add(p, boxC(0.25, fa - 0.25, hw, gc + 0.02, gc + 0.02 + H), "power", "battery");
        else if (pl == "under") {
            const double c = f == "tram" ? wb / 2 : fa;
            add(p, boxC(c - L / 2, c + L / 2, hw, gc + 0.25, gc + 0.25 + H), "power", f == "tram" ? "traction" : "engine");
        }
    }
    if (f == "tram") add(p, boxC(wb / 2 - 0.9, wb / 2 + 0.9, 0.5, roof, roof + 0.55), "power", "pantograph");
    if (p.luggage.size() >= 3 && p.luggagePlace != "none") {
        const double L = p.luggage[0], hw = p.luggage[1] / 2, H = p.luggage[2];
        const std::string& pl = p.luggagePlace;
        if (pl == "rear") add(p, boxC(tail + 0.12, tail + 0.12 + L, hw, std::max(gc + 0.2, rl - 0.05), std::max(gc + 0.2, rl - 0.05) + H), "luggage", "boot");
        else if (pl == "front") add(p, boxC(nose - 0.15 - L, nose - 0.15, hw, gc + 0.2, gc + 0.2 + H), "luggage", "front boot");
        else if (pl == "box") add(p, boxC(tail, tail + L, hw, p.n("height") - H, p.n("height")), "luggage", "cargo box");
        else if (pl == "bed") {
            const double x0 = tail + 0.03, x1 = x0 + L, z0 = deck - H, t = 0.04;
            Lumps bed;
            bed.add(boxC(x0, x1, hw, z0 - t, z0));
            bed.add(boxC(x0, x0 + t, hw, z0, deck));
            bed.add(boxC(x1 - t, x1, hw, z0, deck));
            bed.add(box(x0, hw - t, z0, x1, hw, deck));
            bed.add(box(x0, -hw, z0, x1, -hw + t, deck));
            add(p, std::move(bed.b), "luggage", "open bed");
        }
    }

    // People.
    const double inner = W - 2 * (lean + 0.12);
    const bool bigBox = f == "bus" || f == "tram";
    addRows(p, [&](int r) { return ax(p.n("first_row") + r * p.n("row_pitch")); },
            [&](int r) { return p.n("h_point") + (bigBox ? 0.0 : 0.03 * r); }, inner, bigBox ? 0.45 : 0.6, bigBox ? 0.5 : 0);
    const int standing = int(std::lround(p.n("standing")));
    if (standing > 0) {
        Lumps st;
        const double floorZ = p.n("floor", 0.35), stepX = 0.42;
        const double xFront = ax(p.n("first_row") - 0.6), xEnd = tail + 1.0;
        std::vector<double> lanes = {0.12, -0.12};
        int placed = 0;
        for (double x = xFront; x > xEnd && placed < standing; x -= stepX)
            for (double y : lanes) {
                if (placed >= standing) break;
                Person pr = standAt(P(x, y, floorZ), p.person, st);
                pr.row = -1;
                p.people.push_back(pr);
                ++placed;
            }
        if (placed < standing) {
            char buf[120];
            std::snprintf(buf, sizeof buf, "%d of %d standing people found room in the aisle", placed, standing);
            p.notes.push_back(buf);
        }
        add(p, std::move(st.b), "person", "standing", placed);
    }
}

// ---------------------------------------------------------------- aircraft

void buildAircraft(Package& p)
{
    const std::string& f = p.form;
    const double L = p.n("length"), D = p.n("fuselage_d"), R = D / 2, gear = p.n("gear");
    const double zc = gear + R;
    const double span = p.n("span");
    addG(p, plane(-1.0, L + 1.0, -std::max(span, p.n("rotor_d", 1)) / 2 - 1.0, std::max(span, p.n("rotor_d", 1)) / 2 + 1.0, 0), "ground", "ground");

    if (f == "drone") {
        const double arm = p.n("arm"), rd = p.n("rotor_d"), h = p.n("fuselage_d"), bz = gear;
        const double c = L / 2;
        add(p, boxC(c - 0.09, c + 0.09, 0.09, bz, bz + h), "fuselage", "body");
        const int n = std::max(3, int(std::lround(p.n("rotors", 4))));
        for (int i = 0; i < n; ++i) {
            const double a = 2 * kPi * (i + 0.5) / n;
            const P m(c + arm * std::cos(a), arm * std::sin(a), bz + h * 0.6);
            add(p, segBox(P(c, 0, bz + h * 0.6), m, 0.02, 0.02), "fuselage", "arm " + std::to_string(i + 1));
            add(p, cylinder(m + V(0, 0, -0.02), V(0, 0, 1), 0.016, 0.04), "engine", "motor " + std::to_string(i + 1));
            add(p, cylinder(m + V(0, 0, p.n("rotor_h") - h * 0.6), V(0, 0, 1), rd / 2, 0.004), "rotor", "rotor " + std::to_string(i + 1));
        }
        for (int s : {1, -1}) add(p, boxC(c - 0.07, c + 0.07, 0.005, 0, bz, s * 0.07), "gear", s > 0 ? "leg left" : "leg right");
        if (p.power.size() >= 3) add(p, boxC(c - p.power[0] / 2, c + p.power[0] / 2, p.power[1] / 2, bz + h, bz + h + p.power[2]), "power", "battery");
        return;
    }

    // The fuselage: round sections along x, a rounded nose and a tail cone that rises to the tail (helicopter: a cabin
    // pod and a thin boom).
    {
        struct St {
            double x, r, z;
        };
        std::vector<St> st;
        if (f == "helicopter") {
            const double cabin = p.n("boom", 4.2), br = std::max(0.12, R * 0.16);
            st = {{L, R * 0.25, zc - R * 0.1}, {L - 0.5, R * 0.8, zc},     {L - cabin * 0.35, R, zc}, {L - cabin * 0.85, R * 0.95, zc},
                  {L - cabin * 1.05, R * 0.45, zc + R * 0.25}, {L - cabin * 1.2, br, zc + R * 0.4}, {0.3, br * 0.9, zc + R * 0.45}, {0.0, br * 0.7, zc + R * 0.45}};
        } else {
            const double noseL = (f == "light" ? 1.1 : f == "glider" ? 1.3 : 1.7) * D, tailL = (f == "light" ? 2.8 : f == "glider" ? 4.5 : 3.0) * D;
            const double tailR = f == "glider" ? R * 0.18 : R * 0.22;
            st = {{L, R * 0.08, zc - R * 0.25}, {L - noseL * 0.25, R * 0.6, zc - R * 0.12}, {L - noseL * 0.6, R * 0.92, zc - R * 0.03}, {L - noseL, R, zc},
                  {tailL, R, zc}, {tailL * 0.55, R * 0.62, zc + R * 0.25}, {tailL * 0.15, tailR * 1.3, zc + R * 0.55}, {0.0, tailR, zc + R * 0.6}};
            if (f == "glider") {  // a pod and a thin boom
                st[4] = {L - 2.2 * D, R * 0.95, zc};
                st[5] = {L - 3.2 * D, R * 0.45, zc + R * 0.1};
            }
        }
        std::vector<std::vector<P>> rows;
        const int n = 12;
        for (const St& s : st) {
            std::vector<P> ring;
            for (int i = 0; i < n; ++i) {
                const double a = 2 * kPi * i / n;
                ring.push_back(P(s.x, s.r * std::cos(a), s.z + s.r * std::sin(a)));
            }
            rows.push_back(ring);
        }
        add(p, dn::jewelnodes::loftRows(rows, true, false, kTol), "fuselage", "fuselage");
    }

    if (f == "helicopter") {
        const double rd = p.n("rotor_d"), hub = p.n("rotor_h"), cabin = p.n("boom", 4.2), mx = L - cabin * 0.45;
        add(p, cylinder(P(mx, 0, zc + R * 0.8), V(0, 0, 1), 0.08, hub - zc - R * 0.8), "mast", "rotor mast");
        add(p, cylinder(P(mx, 0, hub), V(0, 0, 1), rd / 2, 0.05), "rotor", "main rotor");
        const double tr = p.n("tail_rotor_d", 1.6) / 2;
        add(p, cylinder(P(0.35, 0.22, zc + R * 0.55), V(0, 1, 0), tr, 0.04), "rotor", "tail rotor");
        add(p, slab(P(0.75, 0, zc + R * 0.5), 0.7, P(0.45, 0, zc + R * 0.5 + 1.1), 0.45, V(0, 1, 0), 0.08, 0.06), "vtail", "fin");
        if (p.power.size() >= 3) add(p, boxC(mx - p.power[0] / 2 - 0.2, mx + p.power[0] / 2 - 0.2, p.power[1] / 2, zc + R * 0.75, zc + R * 0.75 + p.power[2]), "power", "engine");
        for (int s : {1, -1}) add(p, boxC(L - cabin * 1.0, L - cabin * 0.1, 0.04, 0.0, 0.06, s * R * 0.95), "gear", s > 0 ? "skid left" : "skid right");
        addRows(p, [&](int r) { return L - (p.n("first_row") + r * p.n("row_pitch")); }, [&](int) { return zc - R * 0.55 + p.n("h30"); }, D - 0.3, 0.5, 0);
        return;
    }

    // The wing: trapezoids each side.
    const double rootLE = L * (1 - p.n("wing_x")), rc = p.n("root_chord"), tc = p.n("tip_chord"), sw = rad(p.n("sweep")), dh = rad(p.n("dihedral"));
    const double zw = zc + p.n("wing_z") * D, half = span / 2;
    auto leAt = [&](double y) { return rootLE - std::fabs(y) * std::tan(sw); };
    for (int s : {1, -1}) {
        const P root(rootLE, 0, zw), tip(leAt(half), s * half, zw + half * std::tan(dh));
        add(p, slab(root, rc, tip, tc, V(0, 0, 1), rc * 0.12, tc * 0.1), "wing", s > 0 ? "wing left" : "wing right");
    }
    // The tail: a fin and a tailplane (on the fuselage, or on the fin's top: a T-tail).
    const double vh = p.n("vtail_h"), vr = p.n("vtail_root"), vt = p.n("vtail_tip"), ts = rad(p.n("tail_sweep"));
    const double finBase = zc + R * 0.45, finLE = std::min(L * 0.25, vr + 0.05 * L);
    add(p, slab(P(finLE, 0, finBase), vr, P(finLE - vh * std::tan(ts), 0, finBase + vh), vt, V(0, 1, 0), vr * 0.1, vt * 0.1), "vtail", "fin");
    const double hs = p.n("htail_span"), hr = p.n("htail_root"), ht = p.n("htail_tip"), hz = p.n("htail_z");
    const double tz = hz > 0.5 ? finBase + vh * hz : zc + R * 0.25;
    const double tLE = hz > 0.5 ? finLE - vh * hz * std::tan(ts) + 0.05 * vr : std::min(L * 0.22, hr + 0.06 * L);
    for (int s : {1, -1})
        add(p, slab(P(tLE, 0, tz), hr, P(tLE - hs / 2 * std::tan(ts), s * hs / 2, tz), ht, V(0, 0, 1), hr * 0.1, ht * 0.1), "htail",
            s > 0 ? "tailplane left" : "tailplane right");

    // Engines.
    const int ne = int(std::lround(p.n("engines")));
    const double ed = p.n("engine_d"), el = p.n("engine_l");
    if (ne > 0 && ed > 0) {
        if (p.powerPlace == "wing") {
            for (int i = 0; i < ne; ++i) {
                const int s = i % 2 ? -1 : 1;
                const double y = s * half * (0.34 + 0.25 * (i / 2));
                const double x0 = leAt(y) - el * 0.25;
                add(p, cylinder(P(x0, y, zw - ed * 0.25), V(1, 0, 0), ed / 2, el), "engine", "engine " + std::to_string(i + 1));
            }
        } else if (p.powerPlace == "tail") {
            for (int i = 0; i < ne; ++i) {
                const int s = i % 2 ? -1 : 1;
                add(p, cylinder(P(finLE + 0.2, s * (R + ed * 0.6), zc + R * 0.35), V(1, 0, 0), ed / 2, el), "engine", "engine " + std::to_string(i + 1));
            }
        } else if (p.powerPlace == "nose") {
            add(p, cylinder(P(L + 0.02, 0, zc - R * 0.1), V(1, 0, 0), ed / 2, 0.04), "engine", "propeller");
            if (p.power.size() >= 3) add(p, boxC(L - 0.2 - p.power[0], L - 0.2, p.power[1] / 2, zc - R * 0.5, zc - R * 0.5 + p.power[2]), "power", "engine");
        }
    }
    // The landing gear: a nose (or front) wheel and two mains.
    {
        const double wd = std::max(0.2, gear * 0.55);
        const double mainX = rootLE - rc * 0.75;
        const double tr = f == "glider" ? 0 : std::max(R * 1.2, span * 0.07);
        if (f == "glider") {
            add(p, cylinder(P(mainX + 0.3, -0.04, wd / 2), V(0, 1, 0), wd / 2, 0.08), "wheel", "main wheel");
        } else {
            add(p, cylinder(P(L - std::max(1.0, D * 1.2), -0.08, wd / 2), V(0, 1, 0), wd / 2 * 0.8, 0.16), "wheel", "nose wheel");
            for (int s : {1, -1}) add(p, cylinder(P(mainX, s * tr / 2 - 0.1, wd / 2), V(0, 1, 0), wd / 2, 0.2), "wheel", s > 0 ? "main wheel left" : "main wheel right");
        }
    }
    if (p.luggage.size() >= 3 && p.luggagePlace == "hold")
        add(p, boxC(L * 0.5 - p.luggage[0] / 2, L * 0.5 + p.luggage[0] / 2, p.luggage[1] / 2, zc - R * 0.9, zc - R * 0.9 + p.luggage[2]), "luggage", "hold");
    // People: rows behind the nose on a floor below the centre line.
    const int ab = std::max(1, int(std::lround(p.n("abreast", 2))));
    const double floorZ = zc - R * (f == "glider" ? 0.7 : f == "light" ? 0.62 : 0.38);
    const bool aisle = f == "airliner" || f == "bizjet";
    const double seatW = f == "airliner" ? 0.5 : f == "bizjet" ? 0.62 : 0.55;
    p.seats = {double(ab)};
    addRows(p, [&](int r) { return L - (p.n("first_row") + r * p.n("row_pitch")); }, [&](int) { return floorZ + p.n("h30"); }, D - 0.3, seatW, aisle ? 0.5 : 0);
}

// ---------------------------------------------------------------- boats

void buildBoat(Package& p)
{
    const std::string& f = p.form;
    const double L = p.n("length"), B = p.n("width"), fb = p.n("freeboard"), dr = p.n("draft"), dead = rad(p.n("deadrise"));
    const double bowShare = p.n("bow_share", 0.4), k = p.n("_k", 1);
    addG(p, plane(-L * 0.15, L * 1.15, -B * 1.1, B * 1.1, 0), "waterline", "waterline");
    // The hull: stations from the transom to the stem; each a keel, two chines and two sheer points.
    {
        const double transom = f == "sail" ? 0.72 : f == "cargo" ? 0.92 : 0.88;
        std::vector<std::vector<P>> rows;
        const int N = 9;
        for (int i = 0; i < N; ++i) {
            const double t = double(i) / (N - 1), x = t * L;
            double hb;  // half beam
            const double bowStart = 1 - bowShare;
            if (t <= 0.45) hb = B / 2 * (transom + (1 - transom) * t / 0.45);
            else if (t <= bowStart) hb = B / 2;
            else {
                const double u = (t - bowStart) / bowShare;
                hb = B / 2 * std::max(0.02, std::cos(u * kPi / 2));
            }
            const double keelZ = -dr * (t > 0.85 ? std::max(0.2, 1 - (t - 0.85) / 0.15 * 0.8) : 1.0);
            const double sheer = fb * (1 + 0.15 * t * t);
            const double chineY = hb * 0.85, chineZ = keelZ + std::tan(dead * (t < 0.7 ? 1.0 : 1 + (t - 0.7) * 2)) * chineY;
            rows.push_back({P(x, 0, keelZ), P(x, chineY, std::min(chineZ, sheer - 0.05)), P(x, hb, sheer), P(x, -hb, sheer), P(x, -chineY, std::min(chineZ, sheer - 0.05))});
        }
        add(p, dn::jewelnodes::loftRows(rows, false, false, kTol), "hull", "hull");
    }
    // Superstructure tiers, each stepping back and in.
    if (p.house.size() >= 3) {
        const int tiers = std::max(1, int(std::lround(p.n("decks", 1))));
        double x0 = p.house[0] * k, len = p.house[1] * k;
        const double th = p.house[2];
        double z = fb + 0.05, hw = B * (f == "cargo" ? 0.48 : 0.34);
        for (int t = 0; t < tiers; ++t) {
            add(p, boxC(x0, x0 + len, hw, z, z + th), "house", "house tier " + std::to_string(t + 1));
            z += th;
            if (f != "cargo") {
                x0 += len * 0.12;
                len *= 0.72;
                hw *= 0.9;
            }
        }
        if (f == "speed" || f == "yacht") {}
    }
    if (f == "speed") {
        const double x = L * 0.58, s = p.n("screen", 0.4);
        add(p, sidePrism({{x, fb}, {x - s * 0.8, fb + s}, {x - s * 0.8 - 0.03, fb + s}, {x - 0.03, fb}}, B * 0.4), "glass", "windscreen");
    }
    if (f == "sail") {
        const double kd = p.n("keel"), mastX = L * 0.58, mh = p.n("mast");
        add(p, boxC(L * 0.42, L * 0.42 + L * 0.13, 0.06, -dr - kd, -dr + 0.05), "keel", "fin keel");
        add(p, cylinder(P(mastX, 0, fb), V(0, 0, 1), 0.08, mh - fb), "mast", "mast");
        add(p, sidePrism({{mastX - 0.1, fb + 1.2}, {L * 0.12, fb + 1.2}, {mastX - 0.1, mh - 0.6}}, 0.01), "sail", "mainsail");
        add(p, sidePrism({{mastX + 0.2, fb + 0.6}, {L * 0.97, fb + 0.3}, {mastX + 0.15, mh * 0.82}}, 0.01), "sail", "headsail");
    }
    // Power and cargo.
    if (p.power.size() >= 3 && p.powerPlace != "none") {
        if (p.powerPlace == "stern")
            add(p, boxC(-p.power[0], 0.0, p.power[1] / 2, -0.6, -0.6 + p.power[2] + 0.6), "power", "outboard");
        else
            add(p, boxC(L * 0.12, L * 0.12 + p.power[0] * k, p.power[1] / 2, -dr * 0.6, -dr * 0.6 + p.power[2]), "power", "engine room");
    }
    if (p.luggage.size() >= 3 && p.luggagePlace == "deck") {
        const double x0 = (p.house.size() >= 3 ? (p.house[0] + p.house[1]) * k : L * 0.1) + 2;
        const double x1 = std::min(L * 0.9, x0 + p.luggage[0] * k);
        add(p, boxC(x0, x1, p.luggage[1] / 2, fb, fb + p.luggage[2]), "luggage", "deck cargo");
    } else if (p.luggage.size() >= 3 && p.luggagePlace == "cabin") {
        add(p, boxC(L * 0.55, L * 0.55 + p.luggage[0], p.luggage[1] / 2, -dr * 0.3, -dr * 0.3 + p.luggage[2]), "luggage", "cabin stowage");
    }
    addRows(p, [&](int r) { return L - (p.n("first_row") + r * p.n("row_pitch")); }, [&](int) { return p.n("h_point"); }, B * 0.7, 0.6, 0);
}

}  // namespace

bool build(const Params& prm, Package& out, std::string& why)
{
    out = Package();
    Json entry;
    if (!library().resolve(prm.category, entry, why)) return false;
    if (!(prm.person > 0.5 && prm.person < 2.6)) return why = "a person's stature is between 0.5 and 2.6 m", false;
    if (!resolveNumbers(entry, prm, out.num, out.notes, why)) return false;
    out.category = entry.str("id");
    const Json* about = entry.get("about");
    const Json* pk = entry.get("package");
    out.name = about ? about->str("name", out.category) : out.category;
    out.nameZh = about ? about->str("name_zh") : std::string();
    out.family = about ? about->str("family") : std::string();
    out.form = pk ? pk->str("form") : std::string();
    out.posture = pk ? pk->str("posture", "seated") : std::string("seated");
    out.powerPlace = pk ? pk->str("power_place", "none") : std::string("none");
    out.luggagePlace = pk ? pk->str("luggage_place", "none") : std::string("none");
    out.person = prm.person;
    auto arr = [&](const char* k) {
        std::vector<double> v;
        if (const Json* a = pk ? pk->get(k) : nullptr)
            for (const Json& x : a->items)
                if (x.isNumber()) v.push_back(x.n);
        return v;
    };
    out.seats = arr("seats");
    out.power = arr("power");
    out.luggage = arr("luggage");
    out.house = arr("house");
    // Card 67D: a form language's moves on the numbers (and the parts' values) before anything is built.
    Params fitted = prm;
    if (!prm.language.empty()) {
        LanguageRun lr;
        if (!applyLanguage(prm.language, prm, out.family, out.num, lr, why)) return false;
        out.language = lr.id;
        out.languageMoved = lr.moved;
        for (const auto& [k, v] : lr.partValues)
            if (!fitted.partValues.count(k)) fitted.partValues[k] = v;
        if (out.num.count("wheelbase") && out.num.count("front_overhang") && out.num.count("rear_overhang") && out.family != "aircraft" && out.family != "boat")
            out.num["length"] = out.num["front_overhang"] + out.num["wheelbase"] + out.num["rear_overhang"];
        out.notes.push_back("form language " + lr.id + ": " + std::to_string(lr.steps.size()) + " moves");
        for (const std::string& s : lr.steps) out.notes.push_back("  " + s);
        for (const std::string& s : lr.notes) out.notes.push_back("  " + s);
    }
    if (out.family == "aircraft") buildAircraft(out);
    else if (out.family == "boat") buildBoat(out);
    else buildWheeled(out);
    if (out.parts.empty()) return why = "nothing could be made", false;
    if (prm.detail != "full" && prm.detail != "basic" && prm.detail != "none") return why = "Parts= is full, basic or none", false;
    buildBody(out);      // card 67B: the body surfaces (before the parts, which land on them)
    fitParts(out, fitted);  // card 67C: wheels, rotors, propellers ... and the fittings (card 67D: a language's choices under the user's)
    return true;
}

}  // namespace dn::vehicle
