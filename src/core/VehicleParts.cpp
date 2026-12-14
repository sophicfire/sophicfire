// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67C: a vehicle's parametric parts (VehicleParts.h): the kinds and their values, the builders (each in its own
// frame, metres), a frame on a body's named face, and the parts a package gets by default (fitParts). Generic shapes of
// our own: no maker's wheel, lamp or grille.
#include "core/VehicleParts.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/JewelNodes.h"
#include "core/Jewelry.h"
#include "core/PartNames.h"
#include "core/PointsFromObjects.h"
#include "core/RoundSolids.h"
#include "core/SurfaceTools.h"
#include "core/Vehicle.h"
#include "core/VehicleAnatomy.h"

namespace dn::vehicle {

namespace {

using P = ON_3dPoint;
using V = ON_3dVector;
using P2 = ON_2dPoint;
constexpr double kTol = 1e-6;
constexpr double kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// "Spoke_Count", "spoke-count", "SpokeCount" -> "spokecount"
std::string squash(const std::string& s)
{
    std::string o;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) o += char(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

// ---------------------------------------------------------------- the kinds

std::vector<PartKind> makeKinds()
{
    std::vector<PartKind> k;
    auto L = [](const char* key, double def, double lo, double hi, const char* what) { return PartValue{key, what, def, lo, hi, true}; };
    auto N = [](const char* key, double def, double lo, double hi, const char* what) { return PartValue{key, what, def, lo, hi, false}; };
    k.push_back({"wheel", "Wheel", "车轮", "a rim with its spokes, a tyre by its aspect ratio and a brake disc; its axle is the frame's z", "wheel", "side.north",
                 {"straight", "split", "disc", "wire", "rail"},
                 {L("diameter", 0.66, 0.1, 3, "outside diameter (the tyre's, or a steel wheel's flange)"), L("width", 0.22, 0.02, 1, "tyre width"),
                  N("aspect", 0.55, 0, 1, "tyre aspect ratio: sidewall height over width (0: no tyre, a steel or bare wheel)"),
                  N("spokes", 5, 0, 64, "number of spokes"), N("brake", 1, 0, 1, "1: a brake disc and its caliper behind the spokes"),
                  N("dish", 0.35, 0, 0.5, "how far out of the tyre's middle the spokes sit (share of the width)")},
                 false});
    k.push_back({"lamp", "Lamp cluster", "灯组", "a lamp cluster: a slim band, round cells, or split into a thin upper band and a lower block", "fitting", "side.east",
                 {"slim", "round", "split"},
                 {L("width", 0.42, 0.02, 3, "width across the face"), L("height", 0.09, 0.01, 1, "height up the face"),
                  L("depth", 0.03, 0.002, 0.3, "how far it stands proud of the face (half its depth is sunk into it)"),
                  N("cells", 1, 1, 12, "round: the number of round cells side by side")},
                 false});
    k.push_back({"grille", "Intake / grille", "进气口和格栅", "an intake or grille: a frame with a mesh, horizontal bars, or closed", "fitting", "side.east",
                 {"mesh", "bars", "closed"},
                 {L("width", 0.8, 0.05, 4, "width across the face"), L("height", 0.22, 0.02, 2, "height up the face"),
                  N("bars", 5, 0, 40, "number of horizontal bars (mesh: rows; columns follow the proportions)"),
                  L("depth", 0.04, 0.005, 0.4, "the frame's depth"), L("frame", 0.025, 0.004, 0.2, "the frame's width"),
                  N("taper", 1, 0.3, 1.5, "the top's width over the bottom's")},
                 false});
    k.push_back({"mirror", "Mirror", "后视镜", "a door mirror: a stalk off the face and a rounded housing", "fitting", "side.north", {},
                 {L("width", 0.2, 0.03, 1, "how far the housing reaches out"), L("height", 0.12, 0.02, 0.6, "housing height"),
                  L("depth", 0.08, 0.02, 0.4, "housing depth"), L("stalk", 0.07, 0, 0.6, "the stalk's length off the face")},
                 false});
    k.push_back({"handle", "Door handle", "门把手", "a door handle: a bar on two posts, or flush with the door", "fitting", "side.north", {"bar", "flush"},
                 {L("length", 0.17, 0.03, 0.6, "length"), L("height", 0.035, 0.01, 0.2, "height"), L("depth", 0.03, 0.003, 0.15, "how far it stands off")},
                 false});
    k.push_back({"wiper", "Wiper", "雨刷", "a wiper at rest: a pivot, an arm and a blade lying along the foot of the glass", "fitting", "slope.east", {},
                 {L("length", 0.55, 0.1, 2, "blade length"), L("arm", 0.45, 0.05, 2, "arm length from the pivot"),
                  N("angle", 6, -45, 45, "the arm's angle up off the glass's foot (degrees)")},
                 false});
    k.push_back({"glass", "Curved glass", "曲面玻璃", "a pane following the face it covers, set off it and bowed out", "pane", "slope.east", {},
                 {L("inset", 0.035, 0, 0.5, "margin in from the face's edges"), L("offset", 0.004, 0, 0.2, "gap off the face"),
                  L("bow", 0.02, 0, 0.3, "extra bow out in the middle, across"), L("thickness", 0.006, 0.002, 0.05, "thickness")},
                 true});
    k.push_back({"rotor", "Rotor", "旋翼", "a rotor's blades and hub (a helicopter's main or tail rotor, a drone's propeller); its axis is the frame's z", "rotor",
                 "top", {},
                 {L("diameter", 10, 0.05, 40, "diameter"), N("blades", 4, 2, 8, "number of blades"), N("chord", 0.05, 0.01, 0.3, "blade chord over the diameter"),
                  N("pitch", 10, -45, 60, "blade pitch at the root (degrees)"), N("twist", 6, -30, 30, "less pitch at the tip than the root (degrees)"),
                  N("hub", 0.07, 0.02, 0.5, "hub diameter over the diameter"), N("phase", 0, -360, 360, "where the first blade points (degrees round the axis)")},
                 false});
    k.push_back({"propeller", "Propeller", "螺旋桨", "a propeller: blades and a spinner; its axis (the thrust) is the frame's z", "engine", "side.east", {},
                 {L("diameter", 1.9, 0.05, 8, "diameter"), N("blades", 2, 2, 8, "number of blades"), N("chord", 0.08, 0.02, 0.3, "blade chord over the diameter"),
                  N("pitch", 25, -10, 70, "blade pitch at the root (degrees)"), N("twist", 15, -30, 40, "less pitch at the tip than the root (degrees)"),
                  N("hub", 0.14, 0.04, 0.5, "spinner diameter over the diameter"), N("phase", 90, -360, 360, "where the first blade points (degrees round the axis)")},
                 false});
    k.push_back({"nacelle", "Engine nacelle", "发动机短舱", "an engine pod on a pylon off the face: its axis along the face's up (on a level face, forward)", "engine",
                 "bottom", {},
                 {L("diameter", 2.0, 0.1, 6, "pod diameter"), L("length", 3.6, 0.2, 12, "pod length"), L("pylon", 0.5, 0, 4, "pylon height off the face"),
                  N("intake", 0.86, 0.5, 1, "intake lip diameter over the pod's"), N("nozzle", 0.6, 0.3, 1, "nozzle diameter over the pod's")},
                 false});
    k.push_back({"gear", "Landing gear", "起落架", "a landing gear leg with one or two wheels: the leg runs out of the face (down off an underside)", "gear", "bottom", {},
                 {L("leg", 1.0, 0.05, 6, "from the face to the axle"), L("wheel", 0.8, 0.05, 2.5, "wheel diameter"), L("wheel_width", 0.25, 0.02, 1, "wheel width"),
                  N("wheels", 2, 1, 2, "wheels on the axle"), L("strut", 0.14, 0.01, 0.6, "leg diameter")},
                 false});
    k.push_back({"windows", "Window row", "舷窗排列", "a row of windows sitting on the face, one by one, across it from the spot", "pane", "surface",
                 {"rounded", "round", "rect"},
                 {N("count", 12, 1, 120, "number of windows"), L("pitch", 0.53, 0.05, 5, "spacing"), L("width", 0.25, 0.02, 3, "window width"),
                  L("height", 0.36, 0.02, 3, "window height"), L("depth", 0.012, 0.002, 0.1, "how far a window stands proud")},
                 true});
    k.push_back({"portholes", "Portholes", "舷窗", "a row of round portholes with their rims, sitting on the face", "pane", "surface", {"round", "rounded"},
                 {N("count", 4, 1, 60, "number of portholes"), L("pitch", 0.9, 0.05, 6, "spacing"), L("width", 0.22, 0.02, 2, "glass diameter"),
                  L("height", 0.22, 0.02, 2, "glass height (rounded)"), L("depth", 0.02, 0.002, 0.2, "rim depth"), L("rim", 0.03, 0.005, 0.3, "rim width")},
                 true});
    k.push_back({"mast", "Mast", "桅杆", "a mast standing out of the face (a deck) with spreaders and a boom running back along the face's down", "mast", "top", {},
                 {L("height", 12, 1, 60, "height above the face"), L("diameter", 0.16, 0.02, 1.5, "section"), N("spreaders", 2, 0, 5, "pairs of spreaders"),
                  L("spread", 1.0, 0.1, 6, "each spreader's reach"), L("boom", 3.6, 0, 20, "boom length (0: none)"), L("boom_height", 1.1, 0.2, 6, "boom height above the face")},
                 false});
    k.push_back({"sail", "Sail", "帆", "a sail between its tack, head and clew, bellied out: a main along the frame's x and y, or a jib", "sail", "top", {"main", "jib"},
                 {L("luff", 10, 0.5, 60, "the luff's height (tack to head)"), L("foot", 3.6, 0.3, 30, "the foot's length (tack to clew)"),
                  L("rake", 0, -30, 30, "how far the head lies along x from the tack"), N("camber", 0.08, 0, 0.25, "belly depth over the chord"),
                  L("thickness", 0.01, 0.002, 0.1, "cloth thickness (drawn)")},
                 false});
    k.push_back({"rail", "Rail", "栏杆", "a guard rail round the face's edge, set in from it: posts and a top and a middle rail", "fitting", "top", {},
                 {L("height", 0.65, 0.1, 2, "height"), L("spacing", 1.6, 0.2, 10, "post spacing"), L("inset", 0.08, 0, 2, "set in from the edge"),
                  L("post", 0.03, 0.005, 0.2, "post and rail diameter")},
                 true});
    return k;
}

}  // namespace

const std::vector<PartKind>& partKinds()
{
    static const std::vector<PartKind> k = makeKinds();
    return k;
}

const PartKind* partKind(const std::string& id)
{
    const std::string w = squash(id);
    for (const PartKind& k : partKinds())
        if (squash(k.id) == w || squash(k.name) == w) return &k;
    if (w == "tyre" || w == "tire" || w == "rim") return partKind("wheel");
    if (w == "light" || w == "headlamp" || w == "taillamp") return partKind("lamp");
    if (w == "intake") return partKind("grille");
    if (w == "pane" || w == "windscreen") return partKind("glass");
    if (w == "prop") return partKind("propeller");
    if (w == "engine" || w == "pod") return partKind("nacelle");
    if (w == "porthole") return partKind("portholes");
    if (w == "window") return partKind("windows");
    return nullptr;
}

bool isFittingRole(const std::string& role) { return role == "fitting" || role == "pane"; }

double PartSpec::get(const std::string& key) const
{
    auto it = v.find(key);
    if (it != v.end()) return it->second;
    if (const PartKind* k = partKind(kind))
        for (const PartValue& pv : k->values)
            if (pv.key == key) return pv.def;
    return 0;
}

std::string PartSpec::shapeOr() const
{
    if (!shape.empty()) return shape;
    const PartKind* k = partKind(kind);
    return k && !k->shapes.empty() ? k->shapes.front() : std::string();
}

std::string partValueOf(const PartKind& k, const std::string& word)
{
    const std::string w = squash(word);
    for (const PartValue& pv : k.values)
        if (squash(pv.key) == w) return pv.key;
    // A few plain words.
    static const std::map<std::string, std::string> said = {{"d", "diameter"}, {"dia", "diameter"}, {"w", "width"},   {"h", "height"},
                                                            {"n", "count"},    {"spoke", "spokes"},  {"blade", "blades"}, {"ratio", "aspect"},
                                                            {"bar", "bars"},   {"cell", "cells"},    {"spreader", "spreaders"}};
    auto it = said.find(w);
    if (it != said.end())
        for (const PartValue& pv : k.values)
            if (pv.key == it->second) return pv.key;
    return {};
}

int shapeIndex(const PartKind& k, const std::string& shape)
{
    const std::string w = lower(shape);
    for (size_t i = 0; i < k.shapes.size(); ++i)
        if (k.shapes[i] == w) return int(i);
    return -1;
}

namespace {

// ---------------------------------------------------------------- solids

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

std::unique_ptr<ON_Brep> cylinder(const P& base, const V& axis, double r, double h)
{
    V z = axis;
    if (!z.Unitize() || !(r > 0) || !(h > 0)) return nullptr;
    ON_Cylinder cyl(ON_Circle(ON_Plane(base, z), r), h);
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, true, true));
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

std::unique_ptr<ON_Brep> rod(const P& a, const P& b, double r) { return cylinder(a, b - a, r, a.DistanceTo(b)); }

// A bar along a-b: `w` across `side`, `d` across both.
std::unique_ptr<ON_Brep> bar(const P& a, const P& b, double w, double d, V side = V(0, 0, 1))
{
    V t = b - a;
    if (!t.Unitize()) return nullptr;
    side = side - (side * t) * t;
    if (!side.Unitize()) {
        side = std::fabs(t.z) < 0.9 ? V(0, 0, 1) : V(1, 0, 0);
        side = side - (side * t) * t;
        side.Unitize();
    }
    V n = ON_CrossProduct(t, side);
    n.Unitize();
    const V hw = side * (w / 2), hd = n * (d / 2);
    const P c[8] = {a - hw - hd, a + hw - hd, a + hw + hd, a - hw + hd, b - hw - hd, b + hw - hd, b + hw + hd, b - hw + hd};
    return hexa(c);
}

// A prism: an outline in the xy plane (counterclockwise), from z0 to z1.
std::unique_ptr<ON_Brep> prism(std::vector<P2> o, double z0, double z1)
{
    if (o.size() < 3 || !(z1 > z0)) return nullptr;
    double a = 0;
    for (size_t i = 0; i < o.size(); ++i) a += o[i].x * o[(i + 1) % o.size()].y - o[(i + 1) % o.size()].x * o[i].y;
    if (a < 0) std::reverse(o.begin(), o.end());
    const int n = int(o.size());
    std::vector<P> pts;
    for (const P2& q : o) pts.push_back(P(q.x, q.y, z0));
    for (const P2& q : o) pts.push_back(P(q.x, q.y, z1));
    std::vector<std::vector<int>> faces;
    std::vector<int> bottom, top;
    for (int i = n - 1; i >= 0; --i) bottom.push_back(i);
    for (int i = 0; i < n; ++i) top.push_back(n + i);
    faces.push_back(bottom);
    faces.push_back(top);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        faces.push_back({i, j, n + j, n + i});
    }
    auto b = dn::polyhedronBrep(pts, faces, 1e-7);
    if (b && b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return b;
}

std::vector<P2> stadium(double w, double h, double cx = 0, double cy = 0, int arc = 6)
{
    std::vector<P2> o;
    const double r = std::min(w, h) / 2;
    const double hx = w / 2 - r, hy = h / 2 - r;
    // Corners round: four quarter arcs (a stadium when the short side is all arc).
    const double cxs[4] = {hx, -hx, -hx, hx}, cys[4] = {hy, hy, -hy, -hy};
    for (int q = 0; q < 4; ++q)
        for (int i = 0; i <= arc; ++i) {
            const double t = kPi / 2 * (q + double(i) / arc);
            P2 p(cx + cxs[q] + r * std::cos(t), cy + cys[q] + r * std::sin(t));
            if (o.empty() || std::hypot(o.back().x - p.x, o.back().y - p.y) > 1e-6) o.push_back(p);
        }
    if (o.size() > 1 && std::hypot(o.front().x - o.back().x, o.front().y - o.back().y) < 1e-6) o.pop_back();
    return o;
}

std::vector<P2> roundedRect(double w, double h, double r, double cx = 0, double cy = 0)
{
    r = std::clamp(r, 0.0, std::min(w, h) / 2 * 0.999);
    if (r <= 1e-6) return {P2(cx - w / 2, cy - h / 2), P2(cx + w / 2, cy - h / 2), P2(cx + w / 2, cy + h / 2), P2(cx - w / 2, cy + h / 2)};
    std::vector<P2> o;
    const double hx = w / 2 - r, hy = h / 2 - r;
    const double cxs[4] = {hx, -hx, -hx, hx}, cys[4] = {hy, hy, -hy, -hy};
    for (int q = 0; q < 4; ++q)
        for (int i = 0; i <= 4; ++i) {
            const double t = kPi / 2 * (q + i / 4.0);
            o.push_back(P2(cx + cxs[q] + r * std::cos(t), cy + cys[q] + r * std::sin(t)));
        }
    return o;
}

std::vector<P2> circle(double r, double cx = 0, double cy = 0, int n = 20)
{
    std::vector<P2> o;
    for (int i = 0; i < n; ++i) o.push_back(P2(cx + r * std::cos(2 * kPi * i / n), cy + r * std::sin(2 * kPi * i / n)));
    return o;
}

struct Lumps {
    std::unique_ptr<ON_Brep> b;
    void add(std::unique_ptr<ON_Brep> x)
    {
        if (!x) return;
        if (!b) b = std::move(x);
        else b->Append(*x);
    }
};

// The box measures read (VehicleMeasure.cpp's boxOf): every edge, and every curved face whole.
ON_BoundingBox partBox(const ON_Brep& br)
{
    ON_BoundingBox b;
    for (int i = 0; i < br.m_E.Count(); ++i)
        if (const ON_Curve* c = br.m_E[i].EdgeCurveOf()) c->GetTightBoundingBox(b, true);
    for (int i = 0; i < br.m_F.Count(); ++i) {
        const ON_Surface* s = br.m_F[i].SurfaceOf();
        if (s && !s->IsPlanar()) s->GetTightBoundingBox(b, true);
    }
    return b;
}

// Scaled about the box's middle so its box is `want` across x, y and z (0: that one left alone), then moved to centre
// on `centre`.
void fitTo(ON_Brep& b, double wx, double wy, double wz, const P& centre)
{
    const ON_BoundingBox bb = partBox(b);
    if (!bb.IsValid()) return;
    const P c = bb.Center();
    const double sx = wx > 0 && bb.m_max.x - bb.m_min.x > 1e-9 ? wx / (bb.m_max.x - bb.m_min.x) : 1;
    const double sy = wy > 0 && bb.m_max.y - bb.m_min.y > 1e-9 ? wy / (bb.m_max.y - bb.m_min.y) : 1;
    const double sz = wz > 0 && bb.m_max.z - bb.m_min.z > 1e-9 ? wz / (bb.m_max.z - bb.m_min.z) : 1;
    ON_Xform t1 = ON_Xform::TranslationTransformation(P::Origin - c), s = ON_Xform::DiagonalTransformation(sx, sy, sz),
             t2 = ON_Xform::TranslationTransformation(centre - P::Origin);
    b.Transform(t2 * s * t1);
}

// ---------------------------------------------------------------- builders (own frame: x across, y up, z out; metres)

std::unique_ptr<ON_Brep> wheelLocal(const PartSpec& s)
{
    const double D = s.get("diameter"), W = s.get("width"), aspect = s.get("aspect");
    const int spokes = int(std::lround(s.get("spokes")));
    const std::string shape = s.shapeOr();
    const double R = D / 2;
    if (!(R > 0.02 && W > 0.005)) return nullptr;
    Lumps L;
    double rimR = R;
    if (aspect > 0.005 && shape != "rail") {
        // The tyre: a rounded section turned round the axle (the periodic cubics run inside their points; grown to
        // reach the radius).
        const double side = std::min(aspect * W, R * 0.7);
        rimR = R - side;
        const int around = 24;
        const double grow = 3.0 / (2.0 + std::cos(2 * kPi / around));
        const double r0 = rimR, r1 = R, hw = W / 2, sh = r1 - r0;
        const std::vector<P2> sec = {P2(r0, -hw * 0.82), P2(r0 + sh * 0.35, -hw), P2(r1 - sh * 0.22, -hw * 0.98), P2(r1, -hw * 0.6),
                                     P2(r1, hw * 0.6),   P2(r1 - sh * 0.22, hw * 0.98), P2(r0 + sh * 0.35, hw), P2(r0, hw * 0.82)};
        std::vector<std::vector<P>> rows;
        for (int i = 0; i < around; ++i) {
            const double a = 2 * kPi * i / around, c = std::cos(a) * grow, sn = std::sin(a) * grow;
            std::vector<P> row;
            for (const P2& q : sec) row.push_back(P(q.x * c, q.x * sn, q.y));
            rows.push_back(std::move(row));
        }
        L.add(dn::jewelnodes::loftRows(rows, true, true, kTol));
    } else if (shape == "rail") {
        // A steel wheel: the tread and its flange on the inner side.
        rimR = R - 0.025 * D / 0.9;
        L.add(cylinder(P(0, 0, -W / 2), V(0, 0, 1), rimR, W * 0.85));
        L.add(cylinder(P(0, 0, -W / 2), V(0, 0, 1), R, W * 0.15));
    }
    // The rim's barrel.
    const double barrel = std::max(0.004, 0.04 * rimR);
    if (rimR - barrel > 0.01 && shape != "rail") L.add(dn::tubeSolid(ON_Circle(ON_Plane(P(0, 0, -W * 0.44), V(0, 0, 1)), rimR), rimR - barrel, W * 0.88, kTol));
    const double inner = rimR - barrel;
    const double face = std::clamp(s.get("dish"), 0.0, 0.5) * W;  // the spokes' plane, out from the middle
    const double hubR = std::max(0.012, 0.17 * inner);
    L.add(cylinder(P(0, 0, -W * 0.3), V(0, 0, 1), hubR, std::min(W * 0.3 + face + 0.012, W * 0.3 + W * 0.49)));
    const double sd = std::max(0.006, 0.07 * inner);  // spoke depth
    if (shape == "disc" || (shape != "wire" && spokes <= 0)) {
        L.add(cylinder(P(0, 0, face - sd / 2), V(0, 0, 1), inner, sd));
        // A ring of bolt bosses.
        for (int i = 0; i < 5; ++i) {
            const double a = 2 * kPi * i / 5;
            L.add(cylinder(P(hubR * 1.6 * std::cos(a), hubR * 1.6 * std::sin(a), face), V(0, 0, 1), hubR * 0.18, sd * 0.6));
        }
    } else if (shape == "wire") {
        // Thin spokes from two hub flanges, crossing to the rim.
        const int n = std::max(8, spokes);
        const double r = std::max(0.0012, 0.0035 * D);
        for (int i = 0; i < n; ++i) {
            const double a = 2 * kPi * i / n, b = a + (i % 2 ? 0.35 : -0.35);
            const double z = i % 2 ? W * 0.25 : -W * 0.25;
            L.add(rod(P(hubR * std::cos(a), hubR * std::sin(a), z), P(inner * std::cos(b), inner * std::sin(b), 0), r));
        }
    } else if (shape != "rail") {
        const int n = std::max(1, spokes);
        const double root = std::clamp(2 * kPi * hubR / n * 0.75, 0.01, hubR * 1.4), tip = std::clamp(2 * kPi * inner / n * (shape == "split" ? 0.16 : 0.28), 0.008, inner);
        auto spoke = [&](double a0, double a1, double w0, double w1) {
            const V d0(std::cos(a0), std::sin(a0), 0), d1(std::cos(a1), std::sin(a1), 0);
            const V n0(-d0.y, d0.x, 0), n1(-d1.y, d1.x, 0);
            const P r0 = P(0, 0, face) + d0 * (hubR * 0.9), r1 = P(0, 0, face - sd * 0.6) + d1 * (inner + barrel * 0.4);
            const P c[8] = {r0 - n0 * (w0 / 2) - V(0, 0, sd / 2), r0 + n0 * (w0 / 2) - V(0, 0, sd / 2), r0 + n0 * (w0 / 2) + V(0, 0, sd / 2), r0 - n0 * (w0 / 2) + V(0, 0, sd / 2),
                            r1 - n1 * (w1 / 2) - V(0, 0, sd / 2), r1 + n1 * (w1 / 2) - V(0, 0, sd / 2), r1 + n1 * (w1 / 2) + V(0, 0, sd / 2), r1 - n1 * (w1 / 2) + V(0, 0, sd / 2)};
            L.add(hexa(c));
        };
        for (int i = 0; i < n; ++i) {
            const double a = 2 * kPi * i / n + kPi / 2;
            if (shape == "split") {
                const double spread = std::min(0.45 * 2 * kPi / n, 0.22);
                spoke(a, a - spread, root * 0.55, tip);
                spoke(a, a + spread, root * 0.55, tip);
            } else {
                spoke(a, a, root, tip);
            }
        }
    }
    // The brake disc and its caliper, behind the spokes.
    if (s.get("brake") > 0.5 && inner > 0.08 && shape != "rail") {
        const double br = std::max(hubR * 1.3, inner * 0.8);
        L.add(cylinder(P(0, 0, -W * 0.22), V(0, 0, 1), br, std::max(0.008, W * 0.11)));
        const double ca = kPi * 0.8;
        L.add(bar(P(br * 0.82 * std::cos(ca), br * 0.82 * std::sin(ca), -W * 0.3), P(br * 1.02 * std::cos(ca), br * 1.02 * std::sin(ca), -W * 0.3),
                  std::min(br * 0.7, inner - br + br * 0.45), W * 0.24, V(-std::sin(ca), std::cos(ca), 0)));
    }
    if (!L.b) return nullptr;
    // Exactly its diameter and width (what the package's measures read).
    fitTo(*L.b, D, D, W, P::Origin);
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> rotorLocal(const PartSpec& s, bool spinner)
{
    const double D = s.get("diameter"), R = D / 2;
    const int n = std::clamp(int(std::lround(s.get("blades"))), 2, 8);
    const double chord = std::max(0.004, s.get("chord") * D), pitch = rad(s.get("pitch")), twist = rad(s.get("twist"));
    const double hubR = std::max(0.006, s.get("hub") * D / 2), phase = rad(s.get("phase"));
    if (!(R > 0.02)) return nullptr;
    Lumps L;
    const double t = std::max(0.0015, 0.1 * chord);
    const double hubH = std::max(t * 2.2, std::min(chord * 1.1, hubR * 1.4));
    L.add(cylinder(P(0, 0, -hubH / 2), V(0, 0, 1), hubR, hubH));
    for (int i = 0; i < n; ++i) {
        const double a = phase + 2 * kPi * i / n;
        const V r(std::cos(a), std::sin(a), 0), c(-std::sin(a), std::cos(a), 0), z(0, 0, 1);
        auto ring = [&](double rr, double ch, double p, P out[4]) {
            const V cc = c * std::cos(p) + z * std::sin(p), tz = z * std::cos(p) - c * std::sin(p);
            const P m = P::Origin + r * rr;
            out[0] = m - cc * (ch / 2) - tz * (t / 2);
            out[1] = m + cc * (ch / 2) - tz * (t / 2);
            out[2] = m + cc * (ch / 2) + tz * (t / 2);
            out[3] = m - cc * (ch / 2) + tz * (t / 2);
        };
        P q[8];
        ring(hubR * 0.7, chord, pitch, q);
        ring(R, chord * 0.7, pitch - twist, q + 4);
        L.add(hexa(q));
    }
    if (spinner) L.add(dn::coneSolid(ON_Circle(ON_Plane(P(0, 0, hubH / 2), V(0, 0, 1)), hubR * 1.05), hubR * 2.2, kTol));
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> nacelleLocal(const PartSpec& s)
{
    const double d = s.get("diameter"), len = s.get("length"), py = s.get("pylon"), R = d / 2;
    const double lip = s.get("intake"), noz = s.get("nozzle");
    if (!(R > 0.02 && len > 0.05)) return nullptr;
    Lumps L;
    // The pod along y (forward), its middle R + pylon out of the face.
    const double zc = py + R;
    const int k = 14;
    const double grow = 3.0 / (2.0 + std::cos(2 * kPi / k));
    const std::vector<std::pair<double, double>> st = {{-0.5, noz}, {-0.38, 0.8}, {-0.15, 0.97}, {0.15, 1.0}, {0.38, 0.98}, {0.5, lip}};
    std::vector<std::vector<P>> rows;
    for (const auto& [f, r] : st) {
        std::vector<P> row;
        for (int i = 0; i < k; ++i) {
            const double a = 2 * kPi * i / k;
            row.push_back(P(R * r * grow * std::cos(a), f * len, zc + R * r * grow * std::sin(a)));
        }
        rows.push_back(std::move(row));
    }
    auto pod = dn::jewelnodes::loftRows(rows, true, false, kTol);
    if (!pod) return nullptr;
    fitTo(*pod, d, len, d, P(0, 0, zc));
    L.add(std::move(pod));
    // The fan face just inside the lip, and the exhaust cone.
    L.add(cylinder(P(0, len * 0.5 - 0.06 * len, zc), V(0, 1, 0), R * lip * 0.9, 0.02 * len));
    L.add(dn::coneSolid(ON_Circle(ON_Plane(P(0, -len * 0.5, zc), V(0, -1, 0)), R * noz * 0.55), R * noz * 0.9, kTol));
    if (py > 0.005) {
        const double ch = len * 0.62, th = std::max(0.01, R * 0.14);
        L.add(box(-th / 2, -ch * 0.6, -0.01, th / 2, ch * 0.4, zc - R * 0.7));
    }
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> gearLocal(const PartSpec& s)
{
    const double leg = s.get("leg"), wd = s.get("wheel"), ww = s.get("wheel_width"), sd = s.get("strut");
    const int n = std::clamp(int(std::lround(s.get("wheels"))), 1, 2);
    if (!(leg > 0.01 && wd > 0.02)) return nullptr;
    Lumps L;
    L.add(rod(P(0, 0, 0), P(0, 0, leg), sd / 2));
    PartSpec w;
    w.kind = "wheel";
    w.v = {{"diameter", wd}, {"width", ww}, {"aspect", 0.45}, {"spokes", 0}, {"brake", 0}, {"dish", 0.25}};
    w.shape = "disc";
    for (int i = 0; i < n; ++i) {
        const double x = n == 1 ? 0 : (i ? 1 : -1) * (ww / 2 + sd / 2 + 0.01);
        // Axle along x; the wheel's own z is its axle.
        ON_Plane f(P(x, 0, leg), V(0, 1, 0), V(0, 0, 1));  // x across, y up: z = x axis
        if (n == 2 && i == 0) f = ON_Plane(P(x, 0, leg), V(0, -1, 0), V(0, 0, 1));
        if (auto wb = wheelLocal(w)) {
            ON_Xform xf;
            xf.Rotation(ON_Plane::World_xy, f);
            wb->Transform(xf);
            L.add(std::move(wb));
        }
    }
    if (n == 2) L.add(bar(P(-(ww + sd / 2), 0, leg), P(ww + sd / 2, 0, leg), sd * 0.5, sd * 0.5, V(0, 1, 0)));
    else
        for (int sx : {-1, 1}) L.add(bar(P(sx * (ww / 2 + 0.012), 0, leg * 0.55), P(sx * (ww / 2 + 0.012), 0, leg), 0.02, sd * 0.5, V(0, 1, 0)));
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> lampLocal(const PartSpec& s)
{
    const double w = s.get("width"), h = s.get("height"), d = s.get("depth");
    const std::string shape = s.shapeOr();
    Lumps L;
    if (shape == "round") {
        const int n = std::clamp(int(std::lround(s.get("cells"))), 1, 12);
        const double r = std::min(h / 2, w / n / 2 * 0.92);
        for (int i = 0; i < n; ++i) {
            const double x = n == 1 ? 0 : -w / 2 + w / n * (i + 0.5);
            L.add(cylinder(P(x, 0, -d / 2), V(0, 0, 1), r, d));
            L.add(cylinder(P(x, 0, d / 2), V(0, 0, 1), r * 0.55, d * 0.25));  // the lens
        }
        // The housing joining the cells.
        if (n > 1) L.add(prism(stadium(w, h * 0.7), -d / 2, d * 0.25));
    } else if (shape == "split") {
        L.add(prism(stadium(w, h * 0.32, 0, h * 0.34), -d / 2, d / 2));
        L.add(prism(roundedRect(w * 0.55, h * 0.42, h * 0.08, w * 0.2, -h * 0.29), -d / 2, d * 0.35));
    } else {
        L.add(prism(stadium(w, h), -d / 2, d / 2));
        L.add(prism(stadium(w * 0.9, h * 0.35, 0, 0), d / 2, d * 0.7));  // the light line
    }
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> grilleLocal(const PartSpec& s)
{
    const double w = s.get("width"), h = s.get("height"), d = s.get("depth"), fr = std::min(s.get("frame"), std::min(w, h) / 3);
    const double taper = s.get("taper");
    const int bars = std::max(0, int(std::lround(s.get("bars"))));
    const std::string shape = s.shapeOr();
    const double wb = w, wt = w * taper;
    auto halfAt = [&](double y) { return (wb + (wt - wb) * (y + h / 2) / h) / 2; };
    Lumps L;
    const std::vector<P2> outline = {P2(-wb / 2, -h / 2), P2(wb / 2, -h / 2), P2(wt / 2, h / 2), P2(-wt / 2, h / 2)};
    // The frame: four bars round the outline.
    for (size_t i = 0; i < outline.size(); ++i) {
        const P2 a = outline[i], b = outline[(i + 1) % outline.size()];
        L.add(bar(P(a.x, a.y, 0), P(b.x, b.y, 0), d, fr, V(0, 0, 1)));
    }
    if (shape == "closed") {
        L.add(prism(outline, -d * 0.3, d * 0.2));
        L.add(bar(P(-halfAt(0) * 0.8, 0, d * 0.2), P(halfAt(0) * 0.8, 0, d * 0.2), d * 0.15, fr * 0.4, V(0, 0, 1)));
        return std::move(L.b);
    }
    // The back plate, then the bars over it.
    L.add(prism(outline, -d * 0.5, -d * 0.35));
    const double bt = std::max(0.004, std::min(fr * 0.6, h / (bars + 1) * 0.35));
    for (int i = 1; i <= bars; ++i) {
        const double y = -h / 2 + h * i / (bars + 1);
        const double hw = halfAt(y) - fr / 2;
        L.add(bar(P(-hw, y, -d * 0.1), P(hw, y, -d * 0.1), d * 0.55, bt, V(0, 0, 1)));
    }
    if (shape == "mesh") {
        const int cols = std::max(1, int(std::lround(bars * w / std::max(h, 1e-6))));
        for (int i = 1; i <= cols; ++i) {
            const double f = double(i) / (cols + 1);
            const double xb = -wb / 2 + wb * f, xt = -wt / 2 + wt * f;
            L.add(bar(P(xb, -h / 2 + fr / 2, -d * 0.15), P(xt, h / 2 - fr / 2, -d * 0.15), d * 0.45, bt, V(0, 0, 1)));
        }
    }
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> mirrorLocal(const PartSpec& s)
{
    const double w = s.get("width"), h = s.get("height"), d = s.get("depth"), st = s.get("stalk");
    Lumps L;
    if (st > 0.002) L.add(bar(P(0, -h * 0.15, 0), P(0, -h * 0.15, st + w * 0.2), std::min(0.04, d * 0.5), std::min(0.03, h * 0.35), V(1, 0, 0)));
    ON_Plane f(P(0, 0, st + w / 2), V(1, 0, 0), V(0, 1, 0));
    L.add(dn::ellipsoidSolid(f, d / 2, h / 2, w / 2, kTol));
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> handleLocal(const PartSpec& s)
{
    const double l = s.get("length"), h = s.get("height"), d = s.get("depth");
    Lumps L;
    if (s.shapeOr() == "flush") {
        L.add(prism(stadium(l, h), -d * 0.3, std::max(0.002, d * 0.15)));
        return std::move(L.b);
    }
    L.add(prism(stadium(l, h), d * 0.55, d));
    for (int sx : {-1, 1}) L.add(box(sx * l * 0.36 - 0.006, -h * 0.25, -d * 0.2, sx * l * 0.36 + 0.006, h * 0.25, d * 0.6));
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> wiperLocal(const PartSpec& s)
{
    const double len = s.get("length"), arm = s.get("arm"), a = rad(s.get("angle"));
    Lumps L;
    L.add(cylinder(P(0, 0, -0.005), V(0, 0, 1), 0.018, 0.03));
    const P tip(arm * std::cos(a), arm * std::sin(a), 0.022);
    L.add(bar(P(0, 0, 0.022), tip, 0.014, 0.008, V(0, 0, 1)));
    const V dir(std::cos(a), std::sin(a), 0);
    const P mid = tip - dir * (arm * 0.15) + V(0, 0, -0.008);
    L.add(bar(mid - dir * (len / 2), mid + dir * (len / 2), 0.018, 0.012, V(0, 0, 1)));
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> mastLocal(const PartSpec& s)
{
    const double h = s.get("height"), d = s.get("diameter"), spread = s.get("spread"), boom = s.get("boom"), bz = s.get("boom_height");
    const int n = std::max(0, int(std::lround(s.get("spreaders"))));
    Lumps L;
    L.add(cylinder(P(0, 0, 0), V(0, 0, 1), d / 2, h));
    for (int i = 1; i <= n; ++i) {
        const double z = h * i / (n + 1.5);
        L.add(bar(P(-spread, 0, z), P(spread, 0, z), d * 0.4, d * 0.25, V(0, 1, 0)));
    }
    if (boom > 0.05) L.add(rod(P(0, -d * 0.5, bz), P(0, -boom, bz), d * 0.38));
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> sailLocal(const PartSpec& s, std::string& why)
{
    const double luff = s.get("luff"), foot = s.get("foot"), rake = s.get("rake");
    // main: the tack at the origin, the clew along x, the head up y; a jib the same with its head raked back.
    return sailOf(P(0, 0, 0), P(rake, luff, 0), P(foot, 0, 0), V(0, 0, 1), s, why);
}

// ---------------------------------------------------------------- faces

std::vector<std::string> namesOf(const ON_Brep& body, const PartNames* names)
{
    std::vector<std::string> out;
    std::shared_ptr<const PartNames> own;
    if (!names || int(names->faces.size()) != body.m_F.Count()) {
        own = dn::partNamesFor(body, nullptr, "Vehicle", 1e-6);
        names = own.get();
    }
    for (int i = 0; i < body.m_F.Count(); ++i) out.push_back(names && size_t(i) < names->faces.size() ? names->faces[size_t(i)].alias : std::to_string(i));
    return out;
}

int faceIndexOf(const ON_Brep& body, const std::vector<std::string>& names, const PartNames* kept, const std::string& want)
{
    const std::string w = lower(want);
    for (size_t i = 0; i < names.size(); ++i)
        if (lower(names[i]) == w) return int(i);
    if (kept)
        for (size_t i = 0; i < kept->faces.size(); ++i)
            if (lower(kept->faces[i].full) == w) return int(i);
    char* end = nullptr;
    const long n = std::strtol(want.c_str(), &end, 10);
    if (!want.empty() && end && *end == 0 && n >= 0 && n < body.m_F.Count()) return int(n);
    return -1;
}

// The point of face `fi` nearest q, with its outward normal.
bool onFace(const ON_Brep& body, const ON_Brep& single, int fi, const P& q, P& at, V& n)
{
    P near = q;
    if (!dn::closestPointOn(single, q, near)) return false;
    const ON_BrepFace& f = body.m_F[fi];
    double u = 0, v = 0;
    dn::nearestOnSurface(f, near, u, v);
    P p;
    V du, dv;
    if (!f.EvNormal(u, v, p, du, dv, n)) return false;
    if (f.m_bRev) n = -n;
    if (body.IsSolid() && body.SolidOrientation() < 0) n = -n;
    at = near;
    return n.Unitize();
}

// The frame's axes at a normal: y up the face (world z laid on it; on a level face world x), x = y cross z.
void axesAt(const V& n, V& x, V& y)
{
    y = V(0, 0, 1) - (V(0, 0, 1) * n) * n;
    if (y.Length() < 0.25) {
        y = V(1, 0, 0) - (V(1, 0, 0) * n) * n;
        if (n.z < 0) y = -y;  // an underside: forward still, seen from below
        if (y.Length() < 0.25) y = V(0, 1, 0) - (V(0, 1, 0) * n) * n;
    }
    y.Unitize();
    x = ON_CrossProduct(y, n);
    x.Unitize();
}

// The face's outline (its outer loop's edges, sampled).
std::vector<P> outlineOf(const ON_Brep& b, int fi, int per = 10)
{
    std::vector<P> out;
    const ON_BrepFace& f = b.m_F[fi];
    const ON_BrepLoop* loop = f.OuterLoop();
    if (!loop) return out;
    for (int ti = 0; ti < loop->m_ti.Count(); ++ti) {
        const ON_BrepTrim& t = b.m_T[loop->m_ti[ti]];
        if (t.m_ei < 0) continue;
        const ON_BrepEdge& e = b.m_E[t.m_ei];
        const ON_Curve* c = e.EdgeCurveOf();
        if (!c) continue;
        const ON_Interval dom = e.Domain();
        const bool rev = t.m_bRev3d;
        const int k = c->IsLinear() ? 1 : per;
        for (int i = 0; i < k; ++i) {
            const double s = double(i) / k;
            out.push_back(e.PointAt(dom.ParameterAt(rev ? 1 - s : s)));
        }
    }
    return out;
}

}  // namespace

std::vector<std::string> faceNamesOf(const ON_Brep& body, const PartNames* names) { return namesOf(body, names); }

std::string faceNear(const ON_Brep& body, const PartNames* names, const P& p)
{
    const auto all = namesOf(body, names);
    double best = 1e300;
    std::string out;
    for (int i = 0; i < body.m_F.Count(); ++i) {
        std::unique_ptr<ON_Brep> one(body.DuplicateFace(i, false));
        P q;
        if (!one || !dn::closestPointOn(*one, p, q)) continue;
        const double d = q.DistanceTo(p);
        if (d < best - 1e-9) best = d, out = all[size_t(i)];
    }
    return out;
}

bool faceFrame(const ON_Brep& body, const PartNames* names, const Spot& spot, FaceFrame& out, std::string& why)
{
    const auto all = namesOf(body, names);
    const int fi = faceIndexOf(body, all, names, spot.face);
    if (fi < 0) {
        why = "no face \"" + spot.face + "\" on the body (its faces:";
        for (size_t i = 0; i < all.size() && i < 40; ++i) why += " " + all[i];
        why += ")";
        return false;
    }
    std::unique_ptr<ON_Brep> one(body.DuplicateFace(fi, false));
    if (!one) return why = "face " + all[size_t(fi)] + " could not be read", false;
    // The face's middle and its extent along its own axes there.
    const ON_BoundingBox bb = one->BoundingBox();
    P p0;
    V n0;
    if (!onFace(body, *one, fi, bb.Center(), p0, n0)) return why = "no point on face " + all[size_t(fi)], false;
    V x0, y0;
    axesAt(n0, x0, y0);
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (const P& q : outlineOf(*one, 0)) {
        const V d = q - p0;
        minX = std::min(minX, d * x0), maxX = std::max(maxX, d * x0), minY = std::min(minY, d * y0), maxY = std::max(maxY, d * y0);
    }
    if (minX > maxX) minX = maxX = minY = maxY = 0;
    P target = spot.hasAt ? spot.at
                          : p0 + x0 * ((minX + maxX) / 2 + std::clamp(spot.along, -1.0, 1.0) * (maxX - minX) / 2) +
                                y0 * ((minY + maxY) / 2 + std::clamp(spot.up, -1.0, 1.0) * (maxY - minY) / 2);
    P at;
    V n;
    if (!onFace(body, *one, fi, target, at, n)) return why = "no point on face " + all[size_t(fi)], false;
    V x, y;
    axesAt(n, x, y);
    if (std::fabs(spot.turn) > 1e-9) {
        const double a = rad(spot.turn);
        const V xr = x * std::cos(a) + y * std::sin(a), yr = y * std::cos(a) - x * std::sin(a);
        x = xr, y = yr;
    }
    out.plane = ON_Plane(at + n * spot.out, x, y);
    out.index = fi;
    out.name = all[size_t(fi)];
    out.halfX = (maxX - minX) / 2;
    out.halfY = (maxY - minY) / 2;
    return true;
}

std::unique_ptr<ON_Brep> makePart(const PartSpec& spec, const ON_Plane& frame, std::string& why)
{
    const PartKind* k = partKind(spec.kind);
    if (!k) return why = "no part kind \"" + spec.kind + "\"", nullptr;
    if (!spec.shape.empty() && !k->shapes.empty() && shapeIndex(*k, spec.shape) < 0) {
        why = "a " + k->id + " has no shape \"" + spec.shape + "\" (";
        for (size_t i = 0; i < k->shapes.size(); ++i) why += (i ? ", " : "") + k->shapes[i];
        return why += ")", nullptr;
    }
    for (const auto& [key, val] : spec.v) {
        const PartValue* pv = nullptr;
        for (const PartValue& x : k->values)
            if (x.key == key) pv = &x;
        if (!pv) return why = "a " + k->id + " has no value \"" + key + "\"", nullptr;
        if (!std::isfinite(val) || val < pv->lo - 1e-9 || val > pv->hi + 1e-9) {
            char buf[200];
            std::snprintf(buf, sizeof buf, "%s %s=%g is out of its range %g..%g", k->id.c_str(), key.c_str(), val, pv->lo, pv->hi);
            return why = buf, nullptr;
        }
    }
    std::unique_ptr<ON_Brep> b;
    const std::string& id = k->id;
    if (id == "wheel") b = wheelLocal(spec);
    else if (id == "rotor") b = rotorLocal(spec, false);
    else if (id == "propeller") b = rotorLocal(spec, true);
    else if (id == "nacelle") b = nacelleLocal(spec);
    else if (id == "gear") b = gearLocal(spec);
    else if (id == "lamp") b = lampLocal(spec);
    else if (id == "grille") b = grilleLocal(spec);
    else if (id == "mirror") b = mirrorLocal(spec);
    else if (id == "handle") b = handleLocal(spec);
    else if (id == "wiper") b = wiperLocal(spec);
    else if (id == "mast") b = mastLocal(spec);
    else if (id == "sail") b = sailLocal(spec, why);
    else return why = "a " + id + " takes its shape from a face: give it a body and a face", nullptr;
    if (!b) {
        if (why.empty()) why = "the " + id + " could not be made with these values";
        return nullptr;
    }
    ON_Xform xf;
    xf.Rotation(ON_Plane::World_xy, frame);
    b->Transform(xf);
    return b;
}

namespace {

// Glass over face fi: stations across x, each a closed section (outer over inner) in its own plane x = const.
std::unique_ptr<ON_Brep> glassOn(const ON_Brep& body, int fi, const FaceFrame& ff, const PartSpec& s, std::string& why)
{
    std::unique_ptr<ON_Brep> one(body.DuplicateFace(fi, false));
    if (!one) return why = "the face could not be read", nullptr;
    const ON_Plane& pl = ff.plane;
    const double inset = s.get("inset"), off = s.get("offset"), bow = s.get("bow"), th = s.get("thickness");
    // The outline in the frame, pulled in by the inset.
    std::vector<P2> poly;
    for (const P& q : outlineOf(*one, 0, 12)) {
        const V d = q - pl.origin;
        poly.push_back(P2(d * pl.xaxis, d * pl.yaxis));
    }
    if (poly.size() < 3) return why = "the face has no outline", nullptr;
    P2 c(0, 0);
    for (const P2& q : poly) c += q;
    c = c / double(poly.size());
    for (P2& q : poly) {
        ON_2dVector d = q - c;
        const double len = d.Length();
        if (len > 1e-9) q = len > inset * 1.5 ? q - d * (inset / len) : c + d * 0.33;
    }
    double x0 = 1e300, x1 = -1e300;
    for (const P2& q : poly) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x);
    if (x1 - x0 < 0.01) return why = "the face is too small for glass", nullptr;
    // The span of the outline at x.
    auto spanAt = [&](double x, double& y0, double& y1) {
        y0 = 1e300, y1 = -1e300;
        for (size_t i = 0; i < poly.size(); ++i) {
            const P2 a = poly[i], b = poly[(i + 1) % poly.size()];
            if ((a.x - x) * (b.x - x) > 0 || std::fabs(a.x - b.x) < 1e-12) {
                if (std::fabs(a.x - x) < 1e-9) y0 = std::min(y0, a.y), y1 = std::max(y1, a.y);
                continue;
            }
            const double t = (x - a.x) / (b.x - a.x), y = a.y + t * (b.y - a.y);
            y0 = std::min(y0, y), y1 = std::max(y1, y);
        }
        return y1 > y0 + 0.004;
    };
    const int cols = 9, rows = 7;
    std::vector<std::vector<P>> stations;
    for (int i = 0; i < cols; ++i) {
        const double x = x0 + (x1 - x0) * (0.01 + 0.98 * i / (cols - 1));
        double y0, y1;
        if (!spanAt(x, y0, y1)) continue;
        const double across = (x - (x0 + x1) / 2) / ((x1 - x0) / 2);
        const double lift = off + bow * (1 - across * across);
        std::vector<P> outer, inner;
        for (int j = 0; j < rows; ++j) {
            const double y = y0 + (y1 - y0) * j / (rows - 1);
            const P q0 = pl.origin + pl.xaxis * x + pl.yaxis * y;
            P at;
            V n;
            if (!onFace(body, *one, fi, q0, at, n)) at = q0, n = pl.zaxis;
            // Kept in this station's plane (x = const), so the ends cap flat.
            const double dx = (at - pl.origin) * pl.xaxis - x;
            at = at - pl.xaxis * dx;
            n = n - (n * pl.xaxis) * pl.xaxis;
            if (!n.Unitize()) n = pl.zaxis;
            inner.push_back(at + n * lift);
            outer.push_back(at + n * (lift + th));
        }
        std::vector<P> loop = outer;
        for (auto it = inner.rbegin(); it != inner.rend(); ++it) loop.push_back(*it);
        stations.push_back(std::move(loop));
    }
    if (stations.size() < 2) return why = "the face is too narrow for glass", nullptr;
    auto b = dn::jewelnodes::loftRows(stations, false, false, 1e-6);
    if (!b) why = "the glass could not be made over that face";
    return b;
}

// Windows (or portholes) one by one across the face from the spot.
std::unique_ptr<ON_Brep> windowsOn(const ON_Brep& body, int fi, const FaceFrame& ff, const PartSpec& s, bool portholes, std::string& why)
{
    std::unique_ptr<ON_Brep> one(body.DuplicateFace(fi, false));
    if (!one) return why = "the face could not be read", nullptr;
    const int n = std::max(1, int(std::lround(s.get("count"))));
    const double pitch = s.get("pitch"), w = s.get("width"), h = s.get("height"), d = s.get("depth");
    const std::string shape = s.shapeOr();
    Lumps L;
    for (int i = 0; i < n; ++i) {
        const double x = (i - (n - 1) / 2.0) * pitch;
        P at;
        V nn;
        if (!onFace(body, *one, fi, ff.plane.origin + ff.plane.xaxis * x, at, nn)) continue;
        V ax, ay;
        axesAt(nn, ax, ay);
        std::vector<P2> o = shape == "round" ? circle(w / 2) : shape == "rect" ? roundedRect(w, h, std::min(w, h) * 0.08) : stadium(w, h);
        std::unique_ptr<ON_Brep> win = prism(o, -d * 0.5, d * (portholes ? 0.4 : 0.5));
        Lumps one;
        one.add(std::move(win));
        if (portholes) {
            const double rim = s.get("rim");
            if (shape == "round") one.add(dn::tubeSolid(ON_Circle(ON_Plane(P(0, 0, -d * 0.5), V(0, 0, 1)), w / 2 + rim), w / 2, d, kTol));
            else one.add(prism(stadium(w + 2 * rim, h + 2 * rim), -d * 0.5, d * 0.2));
        }
        if (!one.b) continue;
        ON_Xform xf;
        xf.Rotation(ON_Plane::World_xy, ON_Plane(at, ax, ay));
        one.b->Transform(xf);
        L.add(std::move(one.b));
    }
    if (!L.b) why = "no window could be placed on that face";
    return std::move(L.b);
}

}  // namespace

std::unique_ptr<ON_Brep> railAlong(const std::vector<P>& path, const PartSpec& s, const V& upIn, std::string& why)
{
    if (path.size() < 2) return why = "a rail needs a path of two points or more", nullptr;
    const double h = s.get("height"), sp = std::max(0.1, s.get("spacing")), r = s.get("post") / 2;
    V up = upIn;
    if (!up.Unitize()) up = V(0, 0, 1);
    // Resample along the path: posts every spacing (both ends included).
    double len = 0;
    for (size_t i = 1; i < path.size(); ++i) len += path[i].DistanceTo(path[i - 1]);
    if (len < 1e-6) return why = "the rail's path has no length", nullptr;
    const int n = std::max(1, int(std::ceil(len / sp)));
    std::vector<P> posts;
    for (int k = 0; k <= n; ++k) {
        double want = len * k / n, run = 0;
        for (size_t i = 1; i < path.size(); ++i) {
            const double seg = path[i].DistanceTo(path[i - 1]);
            if (run + seg >= want - 1e-12 || i + 1 == path.size()) {
                const double t = seg > 1e-12 ? std::clamp((want - run) / seg, 0.0, 1.0) : 0;
                posts.push_back(path[i - 1] + (path[i] - path[i - 1]) * t);
                break;
            }
            run += seg;
        }
    }
    Lumps L;
    for (const P& p : posts) L.add(rod(p, p + up * h, r));
    for (double f : {1.0, 0.5}) {
        std::vector<P> top;
        for (const P& p : posts) top.push_back(p + up * (h * f));
        // Smooth along: more points between the posts.
        std::vector<P> fine;
        for (size_t i = 0; i + 1 < top.size(); ++i) {
            // Points close to each post too, so the smooth tube keeps to the corners.
            fine.push_back(top[i]);
            for (double t : {0.08, 0.5, 0.92}) fine.push_back(top[i] + (top[i + 1] - top[i]) * t);
        }
        fine.push_back(top.back());
        L.add(dn::jewelnodes::tubeThrough(fine, std::vector<double>(fine.size(), f > 0.9 ? r : r * 0.6), false, kTol));
    }
    if (!L.b) why = "the rail could not be made";
    return std::move(L.b);
}

std::unique_ptr<ON_Brep> sailOf(const P& tack, const P& head, const P& clew, const V& sideIn, const PartSpec& s, std::string& why)
{
    const double camber = s.get("camber"), t = std::max(0.002, s.get("thickness"));
    V side = sideIn;
    if (!side.Unitize()) return why = "the sail has no side to belly towards", nullptr;
    const int rows = 9, across = 7;
    std::vector<std::vector<P>> st;
    for (int j = 0; j < rows; ++j) {
        const double v = 0.97 * j / (rows - 1);
        const P lu = tack + (head - tack) * v, le = clew + (head - clew) * v;
        V c = le - lu;
        const double chord = std::max(c.Length(), 0.02 * tack.DistanceTo(clew));
        if (!c.Unitize()) c = clew - tack, c.Unitize();
        V sd = side - (side * c) * c;
        sd.Unitize();
        std::vector<P> outer, inner;
        for (int i = 0; i < across; ++i) {
            const double u = double(i) / (across - 1);
            const P m = lu + c * (chord * u) + sd * (camber * chord * 4 * u * (1 - u));
            outer.push_back(m + sd * (t / 2));
            inner.push_back(m - sd * (t / 2));
        }
        std::vector<P> loop = outer;
        for (auto it = inner.rbegin(); it != inner.rend(); ++it) loop.push_back(*it);
        st.push_back(std::move(loop));
    }
    auto b = dn::jewelnodes::loftRows(st, false, false, 1e-6);
    if (!b) why = "the sail could not be made";
    return b;
}

std::unique_ptr<ON_Brep> makePartOn(const PartSpec& spec, const ON_Brep& body, const PartNames* names, const Spot& spot, std::string& why)
{
    const PartKind* k = partKind(spec.kind);
    if (!k) return why = "no part kind \"" + spec.kind + "\"", nullptr;
    FaceFrame ff;
    if (!faceFrame(body, names, spot, ff, why)) return nullptr;
    if (!k->fromFace) return makePart(spec, ff.plane, why);
    for (const auto& [key, val] : spec.v) {
        bool known = false;
        for (const PartValue& x : k->values) known = known || x.key == key;
        if (!known) return why = "a " + k->id + " has no value \"" + key + "\"", nullptr;
    }
    if (k->id == "glass") return glassOn(body, ff.index, ff, spec, why);
    if (k->id == "windows" || k->id == "portholes") return windowsOn(body, ff.index, ff, spec, k->id == "portholes", why);
    if (k->id == "rail") {
        std::unique_ptr<ON_Brep> one(body.DuplicateFace(ff.index, false));
        std::vector<P> loop = one ? outlineOf(*one, 0, 8) : std::vector<P>();
        if (loop.size() < 3) return why = "the face has no edge to run a rail round", nullptr;
        P c(0, 0, 0);
        for (const P& q : loop) c += q;
        c = c / double(loop.size());
        const double inset = spec.get("inset");
        for (P& q : loop) {
            V d = q - c;
            const double len = d.Length();
            if (len > inset * 1.5) q = q - d * (inset / len);
        }
        loop.push_back(loop.front());
        return railAlong(loop, spec, ff.plane.zaxis, why);
    }
    return why = "no builder for " + k->id, nullptr;
}

// ---------------------------------------------------------------- a package's parts

bool parsePartKey(const std::string& key, std::string& kind, std::string& value)
{
    const size_t dot = key.find('.');
    if (dot == std::string::npos) return false;
    const PartKind* k = partKind(key.substr(0, dot));
    if (!k) return false;
    const std::string rest = key.substr(dot + 1);
    kind = k->id;
    if (squash(rest) == "shape" || squash(rest) == "spoke" || squash(rest) == "style") {
        if (k->shapes.empty()) return false;
        value = "shape";
        return true;
    }
    value = partValueOf(*k, rest);
    return !value.empty();
}

PartSpec specOf(const std::string& kind, const Params& p)
{
    PartSpec s;
    s.kind = kind;
    const PartKind* k = partKind(kind);
    for (const auto& [key, v] : p.partValues) {
        std::string kk, vv;
        if (!parsePartKey(key, kk, vv) || kk != kind) continue;
        if (vv == "shape") {
            const int i = int(std::lround(v));
            if (k && i >= 0 && i < int(k->shapes.size())) s.shape = k->shapes[size_t(i)];
        } else {
            s.v[vv] = v;
        }
    }
    return s;
}

namespace {

// The package's values for a kind, under the ones the user gave (Params::partValues): `base` the package's choices.
PartSpec over(PartSpec base, const Params& p)
{
    const PartSpec user = specOf(base.kind, p);
    for (const auto& [k, v] : user.v) base.v[k] = v;
    if (!user.shape.empty()) base.shape = user.shape;
    return base;
}

ON_BoundingBox boxOfPart(const Part& part)
{
    const ON_Brep* b = part.geometry ? ON_Brep::Cast(part.geometry.get()) : nullptr;
    if (b) return partBox(*b);
    ON_BoundingBox bb;
    if (part.geometry) part.geometry->GetTightBoundingBox(bb, false);
    return bb;
}

std::shared_ptr<const ON_Geometry> share(std::unique_ptr<ON_Brep> b)
{
    if (!b) return nullptr;
    if (b->IsSolid() && b->SolidOrientation() < 0) b->Flip();
    return std::shared_ptr<const ON_Geometry>(b.release());
}

void addPart(Package& pk, std::unique_ptr<ON_Brep> b, const std::string& role, const std::string& name, const std::string& why = {})
{
    if (!b) {
        pk.notes.push_back("the " + name + " could not be fitted" + (why.empty() ? std::string() : ": " + why));
        return;
    }
    Part part;
    part.geometry = share(std::move(b));
    part.role = role;
    part.name = name;
    pk.parts.push_back(std::move(part));
}

const Part* partNamed(const Package& pk, const std::string& role, std::initializer_list<const char*> names)
{
    // Card 67B: a body surface (role shell) stands in for the envelope it replaces (body, cab, fuselage, hull), so the
    // parts land on the body that shows.
    if (role == "body" || role == "fuselage" || role == "hull")
        for (const char* n : names)
            for (const Part& p : pk.parts)
                if (p.role == "shell" && p.name == n) return &p;
    for (const char* n : names)
        for (const Part& p : pk.parts)
            if (p.role == role && p.name == n) return &p;
    return nullptr;
}

// A part placed on a body's face by the face nearest a point (its name), the spot that point.
std::unique_ptr<ON_Brep> onBodyNear(const ON_Brep& body, const PartSpec& s, const P& at, std::string& why, double turn = 0)
{
    Spot spot;
    spot.face = faceNear(body, nullptr, at);
    spot.hasAt = true;
    spot.at = at;
    spot.turn = turn;
    if (spot.face.empty()) return why = "no face near", nullptr;
    return makePartOn(s, body, nullptr, spot, why);
}

// Both of a pair (mirrored across y) as one part.
std::unique_ptr<ON_Brep> pairNear(const ON_Brep& body, const PartSpec& s, const P& at, std::string& why)
{
    Lumps L;
    L.add(onBodyNear(body, s, at, why));
    L.add(onBodyNear(body, s, P(at.x, -at.y, at.z), why));
    return std::move(L.b);
}

std::string wheelShapeOf(const Package& pk)
{
    const std::string& f = pk.form;
    if (f == "bicycle") return "wire";
    if (f == "tram" || f == "locomotive") return "rail";
    if (f == "truck" || f == "bus" || f == "van") return "disc";
    if (f == "sports" || f == "motorcycle") return "split";
    return "straight";
}

void fitWheels(Package& pk, const Params& p)
{
    for (Part& part : pk.parts) {
        if (part.role != "wheel") continue;
        if (pk.family == "aircraft") continue;  // landing gear, below
        const ON_BoundingBox b = boxOfPart(part);
        if (!b.IsValid()) continue;
        const P c = b.Center();
        const double D = b.m_max.z - b.m_min.z, W = b.m_max.y - b.m_min.y;
        PartSpec s;
        s.kind = "wheel";
        s.shape = wheelShapeOf(pk);
        const std::string& f = pk.form;
        s.v["diameter"] = D;
        s.v["width"] = W;
        s.v["aspect"] = f == "bicycle" ? 0.12 : f == "motorcycle" ? 0.6 : f == "sports" ? 0.35 : f == "suv" || f == "pickup" ? 0.6 : f == "truck" || f == "bus" ? 0.75 : 0.5;
        s.v["spokes"] = f == "bicycle" ? 32 : f == "motorcycle" ? 6 : f == "sports" ? 7 : f == "truck" || f == "bus" || f == "van" ? 8 : 5;
        s.v["brake"] = f == "bicycle" || f == "tram" || f == "locomotive" ? 0 : 1;
        s = over(s, p);
        s.v["diameter"] = D, s.v["width"] = W;  // the package sets the size
        pk.fittedShapes["wheels"] = s.shapeOr();  // card 67E: the wheel measure reads it
        pk.fittedValues["wheels.spokes"] = s.get("spokes");
        // The axle out to the wheel's own side (a single-track wheel: to the left).
        const bool left = c.y > -1e-6;
        const ON_Plane frame = left ? ON_Plane(c, V(-1, 0, 0), V(0, 0, 1)) : ON_Plane(c, V(1, 0, 0), V(0, 0, 1));
        std::string why;
        if (auto w = makePart(s, frame, why)) {
            fitTo(*w, b.m_max.x - b.m_min.x, W, D, c);
            part.geometry = share(std::move(w));
        } else {
            pk.notes.push_back("the " + part.name + " kept its plain shape: " + why);
        }
    }
}

void fitAircraft(Package& pk, const Params& p, bool full)
{
    const double L = pk.n("length"), D = pk.n("fuselage_d"), R = D / 2, zc = pk.n("gear") + R;
    const std::string& f = pk.form;
    std::vector<Part> extra;
    for (Part& part : pk.parts) {
        const ON_BoundingBox b = boxOfPart(part);
        if (!b.IsValid()) continue;
        const P c = b.Center();
        std::string why;
        if (part.role == "rotor") {
            PartSpec s;
            s.kind = "rotor";
            const bool tail = part.name == "tail rotor";
            const double dia = tail ? b.m_max.z - b.m_min.z : std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
            if (f == "drone") s.v = {{"blades", 2}, {"chord", 0.09}, {"pitch", 14}, {"twist", 8}, {"hub", 0.12}};
            else if (tail) s.v = {{"blades", 2}, {"chord", 0.12}, {"pitch", 8}, {"twist", 0}, {"hub", 0.1}, {"phase", 90}};
            else s.v = {{"blades", 4}, {"chord", 0.05}, {"pitch", 8}, {"twist", 6}, {"hub", 0.06}};
            s = over(s, p);
            s.v["diameter"] = dia;
            if (tail) s.v["phase"] = 90;
            const ON_Plane frame = tail ? ON_Plane(c, V(-1, 0, 0), V(0, 0, 1)) : ON_Plane(P(c.x, c.y, b.m_min.z), V(1, 0, 0), V(0, 1, 0));
            if (auto r = makePart(s, frame, why)) part.geometry = share(std::move(r));
        } else if (part.role == "engine" && part.name == "propeller") {
            PartSpec s;
            s.kind = "propeller";
            s = over(s, p);
            s.v["diameter"] = b.m_max.z - b.m_min.z;
            const ON_Plane frame(P(b.m_min.x, c.y, c.z), V(0, 1, 0), V(0, 0, 1));  // z forward (the thrust)
            if (auto r = makePart(s, frame, why)) part.geometry = share(std::move(r));
        } else if (part.role == "engine" && part.name.rfind("engine", 0) == 0 && b.m_max.x - b.m_min.x > b.m_max.z - b.m_min.z) {
            // A pod in the cylinder's place, its pylon to the wing above or the fuselage beside.
            const double d = b.m_max.z - b.m_min.z, len = b.m_max.x - b.m_min.x;
            PartSpec s;
            s.kind = "nacelle";
            s = over(s, p);
            s.v["diameter"] = d, s.v["length"] = len, s.v["pylon"] = 0;
            // Own frame: y along the axis (forward), z from the mount into the pod: from the top, down.
            const ON_Plane frame(P(c.x, c.y, c.z + d / 2), V(0, 1, 0), V(1, 0, 0));  // x = +y, y = +x: z = -z
            if (auto r = makePart(s, frame, why)) {
                fitTo(*r, len, d, d, c);
                part.geometry = share(std::move(r));
            }
            const double th = std::max(0.02, d * 0.08), ch = len * 0.55;
            std::unique_ptr<ON_Brep> py;
            if (std::fabs(c.y) > R * 1.4) {
                const double zw = zc + pk.n("wing_z") * D + std::fabs(c.y) * std::tan(rad(pk.n("dihedral")));
                if (zw > c.z + d * 0.45) py = box(c.x - ch * 0.35, c.y - th / 2, c.z + d * 0.35, c.x + ch * 0.65, c.y + th / 2, zw);
            } else {
                const double s2 = c.y > 0 ? 1 : -1;
                py = box(c.x - ch * 0.5, s2 * R * 0.5, c.z - th / 2, c.x + ch * 0.5, c.y - s2 * d * 0.35, c.z + th / 2);
            }
            if (py) {
                Part pp;
                pp.geometry = share(std::move(py));
                pp.role = "fitting";
                pp.name = "pylon " + part.name.substr(6 + (part.name.size() > 6 ? 1 : 0));
                extra.push_back(std::move(pp));
            }
        } else if (part.role == "wheel") {
            // Landing gear: a leg up into the fuselage, the wheel (two on an airliner's mains) at its foot.
            const double wd = b.m_max.z - b.m_min.z, ww = std::max(0.06, b.m_max.y - b.m_min.y);
            const bool nose = part.name == "nose wheel";
            const double top = zc - R * 0.55;
            PartSpec s;
            s.kind = "gear";
            s.v = {{"wheel", wd}, {"wheel_width", ww * (f == "airliner" && !nose ? 0.55 : 0.8)}, {"wheels", f == "airliner" && !nose ? 2 : 1}, {"strut", std::max(0.03, wd * 0.16)}};
            s = over(s, p);
            s.v["leg"] = std::max(0.06, top - c.z);
            s.v["wheel"] = wd;
            // Own frame: z down from the mount, y forward.
            const ON_Plane frame(P(c.x, c.y, top), V(0, 1, 0), V(1, 0, 0));
            if (auto g = makePart(s, frame, why)) {
                part.geometry = share(std::move(g));
                part.role = "gear";
                part.name = nose ? "nose gear" : part.name == "main wheel" ? "main gear" : part.name == "main wheel left" ? "main gear left" : "main gear right";
            }
        }
    }
    for (Part& e : extra) pk.parts.push_back(std::move(e));
    if (!full || f == "drone") return;
    // Window rows along the cabin, on the fuselage's skin by its name.
    const Part* fus = partNamed(pk, "fuselage", {"fuselage"});
    const ON_Brep* fb = fus ? ON_Brep::Cast(fus->geometry.get()) : nullptr;
    if (!fb) return;
    PartSpec s;
    s.kind = "windows";
    double x0, x1, z;
    if (f == "airliner") s.v = {{"pitch", 0.53}, {"width", 0.23}, {"height", 0.33}}, x0 = L * 0.18, x1 = L - 4.2, z = zc + R * 0.12;
    else if (f == "bizjet") s.v = {{"pitch", 0.9}, {"width", 0.3}, {"height", 0.42}}, x0 = L * 0.45, x1 = L - 3.2, z = zc + R * 0.1;
    else if (f == "helicopter") s.v = {{"pitch", 0.9}, {"width", 0.6}, {"height", 0.55}}, s.shape = "rect", x0 = L - pk.n("boom", 4.2) * 0.85, x1 = L - 1.0, z = zc + R * 0.15;
    else if (f == "glider") s.v = {{"pitch", 1.0}, {"width", 1.4}, {"height", 0.38}}, x0 = L - 2.2, x1 = L - 0.9, z = zc + R * 0.55;
    else s.v = {{"pitch", 0.9}, {"width", 0.75}, {"height", 0.45}}, s.shape = "rect", x0 = L - 2.6, x1 = L - 1.4, z = zc + R * 0.25;
    s = over(s, p);
    const double pitch = s.get("pitch");
    s.v["count"] = std::max(1.0, std::floor((x1 - x0) / pitch) + 1);
    if (f == "glider") s.v["count"] = 1;
    const double xm = (x0 + x1) / 2;
    for (int side : {1, -1}) {
        std::string why;
        auto w = onBodyNear(*fb, s, P(xm, side * R * 2, z), why);
        addPart(pk, std::move(w), "pane", side > 0 ? "windows left" : "windows right", why);
        if (f == "glider") break;
    }
}

void fitBoat(Package& pk, const Params& p, bool full)
{
    const std::string& f = pk.form;
    const double L = pk.n("length"), B = pk.n("width"), fb = pk.n("freeboard");
    if (f == "sail") {
        const double mastX = L * 0.58, mh = pk.n("mast");
        for (Part& part : pk.parts) {
            std::string why;
            if (part.role == "mast") {
                PartSpec s;
                s.kind = "mast";
                s.v = {{"spreaders", 2}, {"spread", std::min(1.2, B * 0.3)}, {"boom", mastX - 0.1 - L * 0.12}, {"boom_height", 1.1}};
                s = over(s, p);
                s.v["height"] = mh - fb;
                // Own frame: z up, y forward: x = -y world.
                if (auto m = makePart(s, ON_Plane(P(mastX, 0, fb), V(0, -1, 0), V(1, 0, 0)), why)) part.geometry = share(std::move(m));
            } else if (part.role == "sail") {
                PartSpec s;
                s.kind = "sail";
                s = over(s, p);
                std::unique_ptr<ON_Brep> sb;
                if (part.name == "mainsail")
                    sb = sailOf(P(mastX - 0.1, 0, fb + 1.2), P(mastX - 0.1, 0, mh - 0.6), P(L * 0.12, 0, fb + 1.2), V(0, 1, 0), s, why);
                else
                    sb = sailOf(P(L * 0.97, 0, fb + 0.3), P(mastX + 0.15, 0, mh * 0.82), P(mastX + 0.2, 0, fb + 0.6), V(0, 1, 0), s, why);
                if (sb) part.geometry = share(std::move(sb));
            }
        }
    }
    if (!full) return;
    const Part* hull = partNamed(pk, "hull", {"hull"});
    const ON_Brep* hb = hull ? ON_Brep::Cast(hull->geometry.get()) : nullptr;
    if (!hb) return;
    // Portholes along the topsides, by the hull's face name.
    if (f == "yacht" || f == "sail" || f == "cargo") {
        PartSpec s;
        s.kind = "portholes";
        if (f == "yacht") s.v = {{"count", 6}, {"pitch", 1.1}, {"width", 0.3}};
        else if (f == "sail") s.v = {{"count", 3}, {"pitch", 0.7}, {"width", 0.16}, {"height", 0.16}, {"rim", 0.02}};
        else s.v = {{"count", 8}, {"pitch", 1.6}, {"width", 0.45}, {"height", 0.45}, {"rim", 0.06}};
        s = over(s, p);
        const double x = f == "cargo" ? L * 0.08 : L * 0.55, z = fb * (f == "cargo" ? 0.75 : 0.55);
        for (int side : {1, -1}) {
            std::string why;
            addPart(pk, onBodyNear(*hb, s, P(x, side * B, z), why), "pane", side > 0 ? "portholes left" : "portholes right", why);
        }
    }
    // A rail along the sheer, each side (the hull's edge found by the nearest points to a line above it).
    if (f == "yacht" || f == "sail" || f == "speed") {
        PartSpec s;
        s.kind = "rail";
        s.v = {{"height", f == "yacht" ? 0.9 : 0.6}, {"spacing", f == "yacht" ? 1.8 : 1.4}};
        s = over(s, p);
        for (int side : {1, -1}) {
            std::vector<P> path;
            const double from = f == "speed" ? 0.62 : 0.1, to = 0.86;
            for (int i = 0; i <= 10; ++i) {
                const double t = from + (to - from) * i / 10;
                P q;
                if (dn::closestPointOn(*hb, P(t * L, side * B, fb * (1 + 0.15 * t * t) + 1.0), q)) path.push_back(q - V(0, side * 0.06, 0));
            }
            std::string why;
            addPart(pk, path.size() >= 2 ? railAlong(path, s, V(0, 0, 1), why) : nullptr, "fitting", side > 0 ? "rail left" : "rail right", why);
        }
    }
}

void fitRoad(Package& pk, const Params& p)
{
    const std::string& f = pk.form;
    if (f == "bicycle") return;
    if (f == "motorcycle") {
        PartSpec s;
        s.kind = "lamp";
        s.shape = "round";
        s.v = {{"width", 0.19}, {"height", 0.17}, {"depth", 0.09}};
        s = over(s, p);
        std::string why;
        const double fa = pk.n("wheelbase");
        addPart(pk, makePart(s, ON_Plane(P(fa - 0.12, 0, 0.92), V(0, 1, 0), V(0, 0, 1)), why), "fitting", "headlamp", why);
        return;
    }
    const Part* body = partNamed(pk, "body", {"body", "cab", "cab front"});
    const bool shelled = body && body->role == "shell";  // card 67B: the body surface
    // Card 67F: a car with a body surface gets its fittings by its anatomy's hard points (VehicleAnatomy.h).
    if (shelled && pk.family == "car" && anatomyBuilt()) {
        fitCarAnatomy(pk, p);
        return;
    }
    const ON_Brep* bb = body ? ON_Brep::Cast(body->geometry.get()) : nullptr;
    if (!bb) return;
    const ON_BoundingBox box = partBox(*bb);
    const double nose = box.m_max.x, W = box.m_max.y - box.m_min.y;
    const double fl = pk.n("front_lip"), noseZ = f == "locomotive" ? pk.n("belt") : pk.n("nose"), belt = pk.n("belt");
    const double frontH = std::max(0.1, noseZ - fl);
    const bool heavy = pk.family == "heavy";
    std::string why;
    // Headlamps on the front face.
    {
        PartSpec s;
        s.kind = "lamp";
        s.shape = f == "suv" || f == "pickup" ? "split" : f == "van" || f == "truck" || f == "locomotive" ? "round" : "slim";
        s.v = {{"width", std::min(heavy ? 0.36 : 0.42, W * 0.2)}, {"height", std::clamp(frontH * 0.3, 0.05, 0.16)}, {"depth", 0.03}, {"cells", f == "truck" ? 2 : 1}};
        s = over(s, p);
        const double floorZ = pk.n("floor", 1.6);
        const double y = W / 2 - 0.08 - s.get("width") / 2, z = f == "locomotive" ? floorZ + (belt - floorZ) * 0.3 : fl + frontH * (heavy ? 0.35 : 0.62);
        addPart(pk, pairNear(*bb, s, P(nose, y, z), why), "fitting", "headlamps", why);
        pk.fittedShapes["headlamps"] = s.shapeOr();  // card 67D: the lamp measures read them
        for (const char* k : {"width", "height", "cells"}) pk.fittedValues[std::string("headlamps.") + k] = s.get(k);
    }
    // The intake or grille under them.
    if (f != "locomotive" && f != "tram") {
        PartSpec s;
        s.kind = "grille";
        s.shape = f == "suv" || f == "pickup" || f == "truck" ? "bars" : f == "sports" ? "mesh" : f == "bus" ? "closed" : "mesh";
        s.v = {{"width", W * (f == "sports" ? 0.5 : f == "truck" ? 0.55 : 0.4)}, {"height", std::clamp(frontH * (heavy ? 0.3 : 0.38), 0.06, 0.7)}, {"bars", f == "truck" ? 7 : 4},
               {"taper", f == "sports" ? 1.2 : 0.92}};
        s = over(s, p);
        why.clear();
        addPart(pk, onBodyNear(*bb, s, P(nose, 0, fl + frontH * (f == "sports" ? 0.3 : 0.32)), why), "fitting", "grille", why);
    }
    // Tail lamps on the back.
    if (f != "truck" && f != "locomotive") {
        PartSpec s;
        s.kind = "lamp";
        s.shape = f == "van" ? "round" : "slim";
        s.v = {{"width", std::min(0.4, W * 0.18)}, {"height", 0.07}, {"depth", 0.025}, {"cells", 2}};
        s = over(s, p);
        const double tail = box.m_min.x, rl = pk.n("rear_lip"), deck = pk.n("deck");
        const double z = rl + std::max(0.1, deck - rl) * 0.72;
        why.clear();
        addPart(pk, pairNear(*bb, s, P(tail, W / 2 - 0.06 - s.get("width") / 2, z), why), "fitting", "tail lamps", why);
    }
    // Mirrors at the foot of the windscreen's pillars.
    if (f != "locomotive" && f != "tram") {
        PartSpec s;
        s.kind = "mirror";
        s.v = heavy ? std::map<std::string, double>{{"width", 0.26}, {"height", 0.36}, {"depth", 0.1}, {"stalk", 0.18}} : std::map<std::string, double>{};
        s = over(s, p);
        const double cowl = pk.n("wheelbase") - pk.n("cowl");
        why.clear();
        addPart(pk, pairNear(*bb, s, P(cowl - 0.12, W / 2, belt - 0.06), why), "fitting", "mirrors", why);
    }
    // Door handles: one a row, each side.
    if (pk.family == "car") {
        PartSpec s;
        s.kind = "handle";
        s.shape = f == "sports" ? "flush" : "bar";
        s = over(s, p);
        const int rows = std::max(1, int(std::lround(pk.n("rows"))));
        Lumps left, right;
        for (int r = 0; r < std::min(rows, 2); ++r) {
            const double x = pk.n("wheelbase") - (pk.n("first_row") + r * pk.n("row_pitch")) + 0.32;
            why.clear();
            left.add(onBodyNear(*bb, s, P(x, W / 2, belt - 0.1), why));
            right.add(onBodyNear(*bb, s, P(x, -W / 2, belt - 0.1), why));
        }
        addPart(pk, std::move(left.b), "fitting", "door handles left", why);
        addPart(pk, std::move(right.b), "fitting", "door handles right", why);
    }
    // Glass: curved panes off the glass envelope's faces, wipers at the windscreen's foot.
    const Part* glass = partNamed(pk, "glass", {"glass", "windscreen", "glass front"});
    // Card 67B: on a body surface the glass is the body's own patches (role window), or the package's windscreen left
    // showing (a convertible): no panes then, and the wipers go on the body (or that windscreen).
    // (shelled: read before the parts were added, which may move the package's parts)
    const ON_Brep* gb = glass ? ON_Brep::Cast(glass->geometry.get()) : nullptr;
    if (shelled && (!glass || glass->hidden)) gb = bb;
    if (!gb) return;
    const ON_BoundingBox gbox = partBox(*gb);
    const double cowl = pk.n("wheelbase") - pk.n("cowl"), roofZ = shelled ? pk.n("roof", gbox.m_max.z) : gbox.m_max.z;
    PartSpec g;
    g.kind = "glass";
    g.v = {{"bow", 0.025}, {"inset", 0.035}};
    g = over(g, p);
    if (!shelled) {
        // The windscreen: the face nearest a point half up it.
        const double rf = pk.n("wheelbase") - pk.n("roof_front");
        const P mid((cowl + rf) / 2, 0, (belt + roofZ) / 2);
        why.clear();
        addPart(pk, onBodyNear(*gb, g, f == "locomotive" ? P(gbox.m_max.x, 0, (belt + roofZ) / 2) : mid, why), "pane", "windscreen", why);
    }
    if (!shelled && (pk.family == "car" || f == "bus" || f == "tram")) {
        PartSpec side = g;
        side.v["bow"] = 0.008;
        side.v["inset"] = std::max(0.05, g.get("inset"));
        const double xm = (gbox.m_min.x + gbox.m_max.x) / 2;
        for (int sgn : {1, -1}) {
            why.clear();
            addPart(pk, onBodyNear(*gb, side, P(xm, sgn * W, (belt + roofZ) / 2), why), "pane", sgn > 0 ? "side glass left" : "side glass right", why);
        }
    }
    {
        PartSpec s;
        s.kind = "wiper";
        s.v = heavy ? std::map<std::string, double>{{"length", 0.75}, {"arm", 0.6}} : std::map<std::string, double>{};
        s = over(s, p);
        // On the windscreen's face, just above its foot: the face found again by its name.
        const P foot(cowl + 0.02, 0, belt + 0.06);
        const std::string face = faceNear(*gb, nullptr, foot);
        Lumps L;
        for (double y : {-W * 0.32, W * 0.02}) {
            Spot spot;
            spot.face = face;
            spot.hasAt = true;
            spot.at = P(cowl + 0.02, y, belt + 0.05);
            why.clear();
            L.add(makePartOn(s, *gb, nullptr, spot, why));
        }
        if (f != "convertible" || L.b) addPart(pk, std::move(L.b), "fitting", "wipers", why);
    }
}

}  // namespace

void fitParts(Package& pk, const Params& p)
{
    if (p.detail == "none") return;
    const bool full = p.detail != "basic";
    if (pk.family == "aircraft") {
        fitAircraft(pk, p, full);
        return;
    }
    if (pk.family == "boat") {
        fitBoat(pk, p, full);
        return;
    }
    fitWheels(pk, p);
    if (full) fitRoad(pk, p);
}

}  // namespace dn::vehicle
