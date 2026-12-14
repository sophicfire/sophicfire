// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66C (docs/commands/batch66_jewelry_language.md, "66C"): the craft moves, each its own function, built from batch
// 18's functions (ringShank, shankSection, standardGem / gemBrep, prongLayout, bezelSolid), batch 47's tracery (the
// pierced gallery's openings) and plain solids. Each works on the panel (core/JewelryCraft.h: u, v on the decorated face,
// z out of it, millimetres) or, the band moves, on the ring's or bangle's band (the finger along x, the top +z). Also the
// better versions of three of card 66A's moves (ribbons, inlay_lines, domes' single dome), same names and meaning.
#include <algorithm>
#include "SameRandom.h"
#include <cstdio>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>

#include "core/Boolean.h"
#include "core/CurveMath.h"
#include "core/DirectEdit.h"
#include "core/JewelNodes.h"
#include "core/Jewelry.h"
#include "core/JewelryCraft.h"
#include "core/JewelryMoves.h"
#include "core/JewelryPave.h"
#include "core/Measure.h"
#include "core/Pipe.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
#include "core/Tracery.h"

namespace dn::jewelry::craft {

namespace {

constexpr double kTol = 0.001;

std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::string w;
    for (char ch : s) {
        if (ch == ' ' || ch == ',' || ch == '|') {
            if (!w.empty()) out.push_back(w), w.clear();
        } else {
            w += ch;
        }
    }
    if (!w.empty()) out.push_back(w);
    return out;
}

// ---------------------------------------------------------------- the band (ring, bangle)

// Where the band is: its part's index in the piece (-1: none, a pendant or earring).
int bandIndex(const Ctx& c)
{
    for (size_t i = 0; i < c.out->parts.size(); ++i)
        if ((c.out->parts[i].role == "shank" || c.out->parts[i].role == "band") && c.out->parts[i].unit == 0) return int(i);
    return -1;
}

// The direction out from the finger at angle s from the top (towards +y), and the finger's axis.
ON_3dVector radialAt(double s) { return ON_3dVector(0, std::sin(s), std::cos(s)); }
const ON_3dVector kFinger(1, 0, 0);  // not ON_3dVector::XAxis: another file's static, maybe not made yet

// The section's share of the way from the bottom to the top at angle s (as ringShank changes width and thickness).
double topShare(double s) { return std::pow(0.5 * (1 + std::cos(s)), 2); }

// A section (x out from the inner circle, y along the finger) placed at angle s round the band, `along` mm along the finger.
ON_NurbsCurve placedSection(const ON_NurbsCurve& sec, double rin, double s, double along)
{
    ON_NurbsCurve c(sec);
    c.ChangeDimension(3);
    const ON_3dVector r = radialAt(s), n = ON_CrossProduct(r, kFinger);
    const ON_3dPoint o = ON_3dPoint::Origin + r * rin + kFinger * along;
    ON_Xform x(1.0);
    for (int i = 0; i < 3; ++i) {
        x.m_xform[i][0] = r[i];
        x.m_xform[i][1] = kFinger[i];
        x.m_xform[i][2] = n[i];
        x.m_xform[i][3] = o[i];
    }
    c.Transform(x);
    return c;
}

// A stretch of band from angle s0 to s1, its section at each angle from `section(s)` (alike in structure), closed with flat
// ends: a solid.
std::unique_ptr<ON_Brep> bandStretch(const std::function<ON_NurbsCurve(double)>& section, double s0, double s1, double step = 0.35)
{
    std::vector<double> knots;
    const int n = std::max(2, int(std::ceil(std::fabs(s1 - s0) / step)));
    for (int i = 1; i < n; ++i) knots.push_back(s0 + (s1 - s0) * i / n);
    auto open = fitSectionsAlong(section, s0, s1, knots, 0.004);
    if (!open) return nullptr;
    // Flat ends: each end section filled by a plane, joined on.
    std::vector<std::unique_ptr<ON_Brep>> caps;
    for (double s : {s0, s1}) {
        const ON_NurbsCurve end = section(s);
        ON_Plane pl;
        if (!end.IsPlanar(&pl, 0.01)) {
            // Its plane through three of its points (IsPlanar can refuse a closed curve whose ends fold back on a line).
            const ON_Interval d = end.Domain();
            pl = ON_Plane(end.PointAt(d.ParameterAt(0.05)), end.PointAt(d.ParameterAt(0.38)), end.PointAt(d.ParameterAt(0.71)));
            if (!pl.IsValid()) return nullptr;
        }
        std::unique_ptr<ON_Brep> b(ON_BrepTrimmedPlane(pl, end));
        if (!b) return nullptr;
        caps.push_back(std::move(b));
    }
    JoinBrepsResult j = joinBreps({open.get(), caps[0].get(), caps[1].get()}, 10 * kTol);
    if (j.breps.size() != 1 || !j.breps[0]->IsSolid()) return nullptr;
    if (j.breps[0]->SolidOrientation() < 0) j.breps[0]->Flip();
    return std::move(j.breps[0]);
}

// A round wire of radius r along path(t), t0 to t1, flat ends (knots about `step` apart in t).
std::unique_ptr<ON_Brep> tubeAlong(const std::function<ON_3dPoint(double)>& path, double t0, double t1, double r, double step)
{
    auto section = [&](double t) {
        const double dt = 1e-5 * (t1 - t0);
        ON_3dVector T = path(t + dt) - path(t - dt);
        T.Unitize();
        ON_Circle circ(ON_Plane(path(t), T), r);
        ON_NurbsCurve nc;
        circ.GetNurbForm(nc);
        return nc;
    };
    return bandStretch(section, t0, t1, step);
}

// Replaces (or, given null, removes) the band; the band's top moved by `dTop` mm moves the face with it when nothing has
// been placed on it yet.
void moveTopBy(Ctx& c, double dTop, size_t partsBefore)
{
    if (std::fabs(dTop) < 1e-9) return;
    if (c.out->parts.size() > partsBefore) {
        c.note("the band's top changed under parts made before it (put the band moves first)");
        return;
    }
    c.bandRadius += dTop;
    c.face.origin = c.face.origin + c.face.zaxis * dTop;
    c.face.UpdateEquation();
}

bool needsBand(Ctx& c, const char* move)
{
    if (c.bandRadius > 0 && bandIndex(c) >= 0 && c.innerRadius > 0) return true;
    c.note(std::string(move) + ": only on a ring or bangle band (nothing done on the " + c.piece + ")");
    return false;
}

// ---- tapered: the band narrows (or widens) towards the top.
void mTapered(Ctx& c, const Json& op)
{
    if (!needsBand(c, "tapered")) return;
    const int bi = bandIndex(c);
    const size_t before = size_t(bi) + 1;
    ShankSpec sp = c.shank;
    const double t1 = sp.topThickness > 0 ? sp.topThickness : sp.thickness;
    sp.topWidth = std::clamp(num(op, "to", 0.6), 0.3, 2.0) * sp.width;
    sp.topThickness = std::clamp(num(op, "thicken", 1.0), 0.7, 1.8) * t1;
    std::string why;
    const ON_Plane ip(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    auto sh = ringShank(ON_Circle(ip, c.innerRadius), sp, 1, nullptr, nullptr, why);
    if (!sh) return c.note("tapered: " + why);
    c.out->parts[size_t(bi)].geometry = std::shared_ptr<const ON_Geometry>(sh.release());
    c.shank = sp;
    moveTopBy(c, sp.topThickness - t1, c.out->parts.size() > before ? before : c.out->parts.size());
}

// ---- knife_edge: the band's outside drawn up to a ridge.
void mKnifeEdge(Ctx& c, const Json& op)
{
    if (!needsBand(c, "knife_edge")) return;
    const int bi = bandIndex(c);
    ShankSpec sp = c.shank;
    const double t1 = sp.topThickness > 0 ? sp.topThickness : sp.thickness;
    const double k = std::clamp(num(op, "height", 1.25), 0.8, 1.8);
    sp.profile = ShankProfile::Knife;
    sp.thickness *= k;
    if (sp.topThickness > 0) sp.topThickness *= k;
    std::string why;
    const ON_Plane ip(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    auto sh = ringShank(ON_Circle(ip, c.innerRadius), sp, 1, nullptr, nullptr, why);
    if (!sh) return c.note("knife_edge: " + why);
    c.out->parts[size_t(bi)].geometry = std::shared_ptr<const ON_Geometry>(sh.release());
    c.shank = sp;
    moveTopBy(c, (sp.topThickness > 0 ? sp.topThickness : sp.thickness) - t1, size_t(bi) + 1);
}

// ---- twisted: two or three round wires twisted round each other, all the way round.
void mTwisted(Ctx& c, const Json& op)
{
    if (!needsBand(c, "twisted")) return;
    const int bi = bandIndex(c);
    const std::string role = c.out->parts[size_t(bi)].role;
    const double t1 = c.shank.topThickness > 0 ? c.shank.topThickness : c.shank.thickness;
    const int wires = std::clamp(int(num(op, "wires", 2)), 2, 3);
    // Two wires side by side are as thick as the band (three a little less each).
    const double wire = std::clamp(num(op, "wire", wires == 2 ? 0.5 * t1 : 0.45 * t1), c.least(0.55, 0.4), 2.0);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double rw = 0.5 * wire;
    const double ro = wires == 2 ? 0.92 * rw : 1.1 * rw;  // each wire's centre off the band's middle line (they touch)
    const double rc = c.innerRadius + ro + rw;
    const double pitch = std::clamp(num(op, "pitch", 5.0), 2.0, 12.0);
    const int turns = std::max(4, int(std::lround(2 * kPi * rc / pitch)));
    std::vector<std::unique_ptr<ON_Brep>> made;
    for (int k = 0; k < wires; ++k) {
        auto path = [&, k](double th) {
            const double ph = turns * th + 2 * kPi * k / wires;
            return ON_3dPoint::Origin + radialAt(th) * (rc + ro * std::cos(ph)) + kFinger * (ro * std::sin(ph));
        };
        // Each wire in four quarters, end to end (one fitted surface round a whole ring of many turns is too much).
        for (int q = 0; q < 4; ++q) {
            auto b = tubeAlong(path, q * 0.5 * kPi, (q + 1) * 0.5 * kPi, rw, kPi / (4.0 * turns));
            if (!b) return c.note("twisted: a wire could not be made");
            made.push_back(std::move(b));
        }
    }
    Part& band = c.out->parts[size_t(bi)];
    band.geometry = std::shared_ptr<const ON_Geometry>(made[0].release());
    for (size_t k = 1; k < made.size(); ++k) {
        Part p;
        p.geometry = std::shared_ptr<const ON_Geometry>(made[k].release());
        p.role = role;
        p.unit = 0;
        c.out->parts.insert(c.out->parts.begin() + bi + long(k), std::move(p));
    }
    moveTopBy(c, (ro + rw) * 2 - t1, size_t(bi) + made.size());
}

// ---- split: two arms over the top, opening round the head and closing on the shoulders.
void mSplit(Ctx& c, const Json& op)
{
    if (!needsBand(c, "split")) return;
    const int bi = bandIndex(c);
    const std::string role = c.out->parts[size_t(bi)].role;
    const ShankSpec sp = c.shank;
    const double w0 = sp.width, t0 = sp.thickness;
    const double w1 = sp.topWidth > 0 ? sp.topWidth : w0, t1 = sp.topThickness > 0 ? sp.topThickness : t0;
    const double span = std::clamp(num(op, "span", 55.0), 30.0, 85.0) * kPi / 180;
    const double gap = std::clamp(num(op, "gap", 1.8), 0.5, 5.0);
    auto wAt = [&](double s) { return w0 + (w1 - w0) * topShare(s); };
    auto tAt = [&](double s) { return t0 + (t1 - t0) * topShare(s); };
    const double rin = c.innerRadius;
    // The lower band, whole width.
    auto lowerSection = [&](double s) {
        auto sec = shankSection(sp.profile, wAt(s), tAt(s));
        return sec ? placedSection(*sec, rin, s, 0) : ON_NurbsCurve();
    };
    // In two halves meeting at the bottom (one fitted stretch round most of the ring is too long to fit well).
    auto lower = bandStretch(lowerSection, span, kPi);
    auto lower2 = bandStretch(lowerSection, kPi, 2 * kPi - span);
    if (!lower || !lower2) return c.note("split: the lower band could not be made");
    // The arms: each half as wide, parting smoothly to `gap` between them at the top.
    std::vector<std::unique_ptr<ON_Brep>> arms;
    for (int side : {-1, 1}) {
        auto arm = bandStretch(
            [&, side](double s) {
                const double aw = 0.5 * wAt(s);
                const double bump = 0.5 * (1 + std::cos(kPi * s / span));
                auto sec = shankSection(sp.profile, aw, tAt(s));
                return sec ? placedSection(*sec, rin, s, side * (0.5 * aw + 0.5 * gap * bump)) : ON_NurbsCurve();
            },
            -span, span);
        if (!arm) return c.note("split: an arm could not be made");
        arms.push_back(std::move(arm));
    }
    c.out->parts[size_t(bi)].geometry = std::shared_ptr<const ON_Geometry>(lower.release());
    arms.insert(arms.begin(), std::move(lower2));
    for (size_t k = 0; k < arms.size(); ++k) {
        Part p;
        p.geometry = std::shared_ptr<const ON_Geometry>(arms[k].release());
        p.role = role;
        c.out->parts.insert(c.out->parts.begin() + bi + 1 + long(k), std::move(p));
    }
}

// ---- cathedral: arches rising from the band's shoulders to the head.
void mCathedral(Ctx& c, const Json& op)
{
    if (!needsBand(c, "cathedral")) return;
    if (!c.hasCentre && !c.hasPlate) return c.note("cathedral: no head to carry (put it after the centre stone or the plate)");
    const double R = c.bandRadius;
    const double alpha = std::clamp(num(op, "angle", 40.0), 20.0, 70.0) * kPi / 180;
    const double rise = std::clamp(num(op, "rise", 0.75), 0.3, 1.0);
    const double wire = std::clamp(num(op, "wire", 0.9), c.least(0.55, 0.4), 1.8);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const int pairs = std::clamp(int(num(op, "pairs", 2)), 1, 2);
    const double bw = c.shank.topWidth > 0 ? c.shank.topWidth : c.shank.width;
    double ut, zt;
    if (c.hasCentre) {
        const double W = std::max(c.centre.width, c.centre.length);
        ut = 0.3 * W;
        zt = rise * (c.centreGirdle - 0.3 * W * c.centre.pavilion);
    } else {
        ut = 0.7 * c.outline.a;
        zt = c.plateBottom;
    }
    const double u0 = R * std::sin(alpha), z0 = R * std::cos(alpha) - R;
    if (zt - z0 < 0.4 || u0 < ut) return c.note("cathedral: the head is too low or too wide for shoulders here");
    for (int side : {-1, 1})
        for (int k = 0; k < pairs; ++k) {
            const double v = pairs == 1 ? 0.0 : (k == 0 ? -1 : 1) * 0.3 * bw;
            const ON_3dPoint P0(side * u0, v, z0 - 0.15), P3(side * ut, v * 0.6, zt);
            const double L = P0.DistanceTo(P3);
            const ON_3dVector T0(-side * std::cos(alpha), 0, std::sin(alpha) + 0.9);
            ON_3dVector t0 = T0;
            t0.Unitize();
            const ON_3dPoint P1 = P0 + t0 * (0.45 * L), P2 = P3 + ON_3dVector(side * 0.35, 0, -1) * (0.35 * L);
            ON_BezierCurve bz(3, false, 4);
            bz.SetCV(0, P0), bz.SetCV(1, P1), bz.SetCV(2, P2), bz.SetCV(3, P3);
            ON_NurbsCurve nc;
            bz.GetNurbForm(nc);
            nc.Transform(c.toPiece());
            PipeResult pr = makePipe(nc, {{nc.PointAtStart(), 0.5 * wire}, {nc.PointAtEnd(), 0.36 * wire}}, PipeCap::Round, kTol);
            if (pr.brep) c.add(std::move(pr.brep), "shoulder", false);
            else c.note("cathedral: an arch could not be made: " + pr.error);
        }
    c.reach = std::max(c.reach, u0 + wire);
}

// ---------------------------------------------------------------- settings

// The centre's prongs as batch 18 lays them out (the same settings the centre move used).
std::vector<Prong> centreProngs(const Ctx& c, int count)
{
    GemInfo gi;
    gi.spec = c.centre;
    gi.frame = c.frameAt(0, 0, c.centreGirdle);
    gi.scale = 1;
    ProngSettings ps;
    ps.count = count;
    ps.diameter = std::clamp(0.12 * c.centre.width, 0.45, 1.1);
    return prongLayout({gi}, ps);
}

int centreProngCount(const Ctx& c)
{
    int n = 0;
    const double r = 0.75 * std::max(c.centre.width, c.centre.length);
    const ON_3dPoint o = c.at(0, 0, 0);
    for (const Part& p : c.out->parts) {
        if (p.role != "prong" || p.unit != c.unit) continue;
        const ON_BoundingBox bb = p.geometry->BoundingBox();
        ON_3dPoint m = bb.Center();
        const ON_3dVector d = m - o;
        const double across = (d - c.face.zaxis * (d * c.face.zaxis)).Length();
        if (across < r && bb.Diagonal().Length() > 0.25 * c.centre.width) ++n;
    }
    return n;
}

// The support under the centre (the plate's top, or the band's).
double supportZ(const Ctx& c) { return c.hasPlate ? c.top : c.baseZ(0); }

// ---- basket: rails joining the prongs under the stone.
void mBasket(Ctx& c, const Json& op)
{
    if (!c.hasCentre) return c.note("basket: no centre stone");
    int n = centreProngCount(c);
    if (n < 3) return c.note("basket: the centre has no prongs to join (set it in prongs first)");
    const auto prongs = centreProngs(c, n);
    const int rails = std::clamp(int(num(op, "rails", 2)), 1, 3);
    const double wire = std::clamp(num(op, "wire", std::clamp(0.08 * c.centre.width, c.least(0.55, 0.35), 0.6)), c.least(0.55, 0.25), 0.9);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double base = supportZ(c);
    const double zg = c.centreGirdle - 0.35 * c.centre.width * c.centre.pavilion;  // under the girdle, clear of the stone
    if (zg - base < 0.5) return c.note("basket: no room under the stone (raise it with rise)");
    const double lo = std::clamp(num(op, "low", 0.25), 0.05, 0.6), hi = std::clamp(num(op, "high", 0.7), 0.3, 0.95);
    for (int r = 0; r < rails; ++r) {
        const double f = rails == 1 ? 0.5 * (lo + hi) : lo + (hi - lo) * r / (rails - 1);
        const double z = base + f * (zg - base);
        std::vector<ON_3dPoint> pts;
        for (const Prong& p : prongs) {
            // Where the prong's axis is at that height (in the panel's z).
            const double zb = c.face.DistanceTo(p.base), dz = p.axis * c.face.zaxis;
            if (std::fabs(dz) < 1e-6) continue;
            pts.push_back(p.base + p.axis * ((z - zb) / dz));
        }
        if (pts.size() < 3) continue;
        // Round them in order about the stone's axis, with points between so the rail bows out a little like a hoop.
        const ON_3dPoint o = c.at(0, 0, z);
        std::sort(pts.begin(), pts.end(), [&](const ON_3dPoint& a, const ON_3dPoint& b) {
            const ON_3dVector da = a - o, db = b - o;
            return std::atan2(da * c.face.yaxis, da * c.face.xaxis) < std::atan2(db * c.face.yaxis, db * c.face.xaxis);
        });
        std::vector<ON_3dPoint> ring;
        for (size_t i = 0; i < pts.size(); ++i) {
            const ON_3dPoint& a = pts[i];
            const ON_3dPoint& b = pts[(i + 1) % pts.size()];
            ring.push_back(a);
            ON_3dPoint m = 0.5 * (a + b);
            ON_3dVector out = m - o;
            out.Unitize();
            ring.push_back(m + out * (0.04 * c.centre.width));
        }
        if (auto cv = smoothClosed(ring)) c.add(pipeAlong(*cv, 0.5 * wire), "head", false);
    }
}

// The tracery cell for the pierced gallery: a ring of foils inscribed in a circle (batch 47's "trefoil" example graph,
// worked out by compass), its centre lines as point lists in the unit square [-1, 1].
const std::vector<std::vector<ON_2dPoint>>& foilCell(int foils)
{
    static std::map<int, std::vector<std::vector<ON_2dPoint>>> cache;
    static std::mutex mx;
    std::lock_guard<std::mutex> lk(mx);
    auto it = cache.find(foils);
    if (it != cache.end()) return it->second;
    std::vector<std::vector<ON_2dPoint>> lines;
    if (auto g = dn::tracery::example("trefoil")) {
        dn::tracery::setRoot(*g, "n", std::to_string(foils));
        const dn::tracery::Evaluation e = dn::tracery::evaluate(*g);
        double R = 100;
        for (const auto& pr : e.products)
            for (const auto& cv : pr.curves) {
                if (cv.key.find('/') != std::string::npos || !cv.isArc) continue;  // the centre lines only
                std::vector<ON_2dPoint> pts;
                const double sweep = cv.full ? 2 * kPi : cv.sweep;
                const int n = std::max(8, int(std::fabs(sweep) / (2 * kPi) * 48));
                for (int i = 0; i <= n; ++i) {
                    const double a = cv.a0 + sweep * i / n;
                    pts.push_back(ON_2dPoint((cv.c.x + cv.r * std::cos(a)) / R, (cv.c.y + cv.r * std::sin(a)) / R));
                }
                lines.push_back(std::move(pts));
            }
    }
    // The cell's round frame (the graph draws it only as offsets): its centre line.
    std::vector<ON_2dPoint> frame;
    for (int i = 0; i <= 48; ++i) frame.push_back(ON_2dPoint(std::cos(2 * kPi * i / 48), std::sin(2 * kPi * i / 48)));
    lines.push_back(std::move(frame));
    return cache[foils] = std::move(lines);
}

// ---- pierced_gallery: an openwork band of tracery under the centre.
void mPiercedGallery(Ctx& c, const Json& op)
{
    if (!c.hasCentre) return c.note("pierced_gallery: no centre stone");
    const double W = std::min(c.centre.width, c.centre.length);
    const double base = supportZ(c) + (c.hasPlate ? 0.0 : -0.25);
    const double wire = c.hand ? std::clamp(num(op, "wire", std::clamp(0.045 * W, 0.2, 0.32)), 0.15, 0.5) : std::clamp(num(op, "wire", std::clamp(0.045 * W, 0.55, 0.6)), 0.55, 0.6);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double rw = 0.5 * wire;
    // The gallery stands inside the girdle, as wide as the pavilion lets it at its top.
    const double Rg = 0.42 * W;
    const double zTop = c.centreGirdle - c.centre.pavilion * W * (1 - Rg / (0.5 * W) + 0.05) - wire;
    const double room = zTop - base;
    const double h = std::clamp(num(op, "height", 0.85), 0.3, 1.0) * room;
    if (h < 0.7) return c.note("pierced_gallery: no room under the stone for a gallery (raise it with rise)");
    const double z0 = zTop - h, zm = zTop - 0.5 * h;
    const int foils = std::clamp(int(num(op, "foils", 3)), 3, 4);
    // As many cells round as are about as wide as the band is high.
    int n = int(num(op, "cells", 0));
    if (n <= 0) n = std::max(6, int(std::lround(2 * kPi * Rg / h)));
    const double scale = 0.5 * std::min(h - 2 * wire, 2 * kPi * Rg / n) * 0.96;
    const auto& cell = foilCell(foils);
    if (cell.size() < 2) c.note("pierced_gallery: the tracery cell could not be worked out; round openings only");
    auto at = [&](double ang, double z) { return c.at(Rg * std::cos(ang), Rg * std::sin(ang), z); };
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * i / n;
        for (const auto& line : cell) {
            std::vector<ON_3dPoint> pts;
            for (const ON_2dPoint& q : line) pts.push_back(at(th + q.x * scale / Rg, zm + q.y * scale));
            const bool closed = line.front().DistanceTo(line.back()) < 1e-6;
            if (closed) pts.pop_back();
            auto cv = closed ? smoothClosed(pts) : smoothOpen(pts);
            if (cv) c.add(pipeAlong(*cv, rw), "head", false);
        }
    }
    // The rails: above and below the cells.
    for (double z : {z0 + rw, zTop - rw}) c.add(torusBrep(c.frameAt(0, 0, z), Rg, rw * 1.15), "head", false);
    // The gallery's foot down to the support when it does not reach it.
    if (z0 - base > 0.2) c.add(cylinderBrep(c.at(0, 0, base - 0.2), c.face.zaxis, std::max(0.4, 0.12 * W), z0 - base + 0.4), "head", false);
}

// ---- hidden_gallery: a ring of small stones under the centre's girdle.
void mHiddenGallery(Ctx& c, const Json& op)
{
    if (!c.hasCentre) return c.note("hidden_gallery: no centre stone");
    const GemSpec& g = c.centre;
    const double W = std::min(g.width, g.length);
    const double s = std::clamp(num(op, "size", std::clamp(0.17 * W, 0.8, 1.3)), 0.6, 2.0);
    const double drop = std::clamp(num(op, "drop", 0.25), 0.1, 0.5) * W;
    const double tilt = std::clamp(num(op, "tilt", 35.0), 10.0, 60.0) * kPi / 180;
    const double zr = c.centreGirdle - drop;
    if (zr - 0.5 * s < supportZ(c) - 0.3) return c.note("hidden_gallery: no room under the stone (raise it with rise)");
    // The pavilion's half width at that depth (a cone from the girdle to the culet), and the stones just outside it.
    const double pav = g.pavilion * W;
    const double rp = 0.5 * W * std::max(0.0, 1 - drop / pav);
    const double R = rp + 0.5 * s * std::cos(tilt) + 0.25;
    const int n = std::max(8, int(std::floor(2 * kPi * R / (s + 0.12))));
    GemSpec small = standardGem(GemCut::Round, s);
    small.material = g.material;
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * (i + 0.5) / n;
        const ON_3dVector radial = c.face.xaxis * std::cos(th) + c.face.yaxis * std::sin(th);
        const ON_3dVector tang = ON_CrossProduct(c.face.zaxis, radial);
        const ON_3dVector up = radial * std::sin(tilt) + c.face.zaxis * std::cos(tilt);  // facing out and up
        ON_3dVector x = tang;
        ON_Plane fr(c.at(R * std::cos(th), R * std::sin(th), zr), x, ON_CrossProduct(up, x));
        c.addGem(small, fr);
    }
    // The collar they sit in: a sloping ring of metal under them, and beads between them at the rim.
    std::vector<ON_3dPoint> out, in;
    for (int i = 0; i < 64; ++i) {
        const double th = 2 * kPi * i / 64;
        out.push_back(ON_3dPoint((R + 0.45 * s) * std::cos(th), (R + 0.45 * s) * std::sin(th), 0));
        in.push_back(ON_3dPoint((rp - 0.1) * std::cos(th), (rp - 0.1) * std::sin(th), 0));
    }
    auto co = smoothClosed(out), ci = smoothClosed(in);
    const double zc = zr - 0.55 * s;
    if (co && ci) c.add(plateBrep(*co, {ci.get()}, zc - 0.45, zc), "head");
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * i / n;
        c.add(sphereBrep(c.at((R + 0.35 * s) * std::cos(th), (R + 0.35 * s) * std::sin(th), zr + 0.1 * s), 0.14 * s + 0.05), "prong", false);
    }
}

// ---------------------------------------------------------------- edges and surfaces

// The part a surface move works on: the last plate, table or step of this unit (its index), else -1.
int faceBody(const Ctx& c)
{
    for (size_t i = c.out->parts.size(); i-- > 0;) {
        const Part& p = c.out->parts[i];
        if (p.unit == c.unit && (p.role == "plate" || p.role == "table" || p.role == "step")) return int(i);
    }
    return -1;
}

// The highest z (in the panel's frame) of a part.
double topInPanel(const Ctx& c, const ON_Geometry& g)
{
    const ON_BoundingBox bb = g.BoundingBox();
    ON_3dPoint corners[8];
    bb.GetCorners(corners);
    double z = -1e300;
    for (const auto& q : corners) z = std::max(z, c.face.DistanceTo(q));
    return z;
}

// ---- engraving: grooves cut into the face with a graver.
void mEngraving(Ctx& c, const Json& op)
{
    const std::string pattern = str(op, "pattern", "scroll");
    const double width = std::clamp(num(op, "width", 0.3), 0.1, 0.6), depth = std::clamp(num(op, "depth", 0.12), 0.04, 0.3);
    const double rw = 0.5 * width;
    int bi = faceBody(c);
    bool onBand = false;
    if (bi < 0 && c.bandRadius > 0) bi = bandIndex(c), onBand = true;
    if (bi < 0) return c.note("engraving: no plate, table or band to cut into");
    const ON_Brep* body = ON_Brep::Cast(c.out->parts[size_t(bi)].geometry.get());
    if (!body) return c.note("engraving: the face is not a solid");
    std::vector<std::unique_ptr<ON_Curve>> paths;
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.5 : 0;
    double zs = onBand ? 0 : topInPanel(c, *body);
    const double zc = zs + rw - depth;  // the groove's middle: `depth` into the face
    if (onBand) {
        // Lines across the band's shoulders, following its curve (bright-cut lines).
        const double R = c.bandRadius, pitch = std::clamp(num(op, "pitch", 0.8), 0.4, 2.0);
        const double bw = c.shank.topWidth > 0 ? c.shank.topWidth : c.shank.width;
        const double from = keep > 0 ? keep / R + 0.15 : 0.12;
        for (double a = from; a < 1.2; a += pitch / R)
            for (int side : {-1, 1}) {
                const double u = side * R * std::sin(a), z = R * std::cos(a) - R + rw - depth;
                std::vector<ON_3dPoint> pts = {ON_3dPoint(u, -0.36 * bw, z), ON_3dPoint(u, 0.36 * bw, z)};
                paths.push_back(smoothOpen(pts));
            }
    } else if (pattern == "lines") {
        // Parallel bright-cut lines at an angle, inside a border, round the stone.
        const double pitch = std::clamp(num(op, "pitch", 0.9), 0.3, 2.0), ang = num(op, "angle", 35) * kPi / 180;
        const ON_2dVector d(std::cos(ang), std::sin(ang)), nrm(-std::sin(ang), std::cos(ang));
        const double reach = std::hypot(o.a, o.b);
        for (double t = -reach; t <= reach; t += pitch) {
            // Walk along the line, keeping the runs inside the outline (less a margin) and outside the stone.
            std::vector<ON_3dPoint> run;
            auto flush = [&]() {
                if (run.size() >= 2 && run.front().DistanceTo(run.back()) > 0.6) paths.push_back(smoothOpen({run.front(), run.back()}));
                run.clear();
            };
            for (double s = -reach; s <= reach; s += 0.1) {
                const double u = d.x * s + nrm.x * t, v = d.y * s + nrm.y * t;
                if (o.inside(u, v, 1, 0.8) && std::hypot(u, v) > keep) run.push_back(ON_3dPoint(u, v, zc));
                else flush();
            }
            flush();
        }
        if (auto b = o.curve(1, 0.45)) {
            b->Translate(ON_3dVector(0, 0, zc));
            paths.push_back(std::move(b));
        }
    } else if (pattern == "border") {
        if (auto b = o.curve(1, 0.6)) {
            b->Translate(ON_3dVector(0, 0, zc));
            paths.push_back(std::move(b));
        }
        // A wriggle: a wavy line inside the border.
        std::vector<ON_3dPoint> w;
        const auto ring = o.points(1, 160, 1.25);
        for (size_t i = 0; i < ring.size(); ++i) {
            const ON_3dPoint& p = ring[i];
            const ON_3dPoint& q = ring[(i + 1) % ring.size()];
            ON_3dVector t = q - p;
            ON_3dVector nn(-t.y, t.x, 0);
            nn.Unitize();
            w.push_back(ON_3dPoint(p.x, p.y, zc) + nn * (0.28 * std::sin(i * 2 * kPi * 40 / ring.size())));
        }
        paths.push_back(smoothClosed(w));
    } else {
        // Foliate scroll: a wavy stem round the face with curls branching off it, in and out by turns.
        const double R = keep > 0 ? 0.5 * (keep + 0.9 * m) : 0.6 * m;
        const int waves = std::max(4, int(2 * kPi * R / (0.55 * m + 1.5)));
        std::vector<ON_3dPoint> stem;
        for (int i = 0; i < 180; ++i) {
            const double th = 2 * kPi * i / 180;
            const double r = R + 0.1 * m * std::sin(waves * th);
            stem.push_back(ON_3dPoint(r * std::cos(th) * o.a / m, r * std::sin(th) * o.b / m, zc));
        }
        paths.push_back(smoothClosed(stem));
        for (int k = 0; k < waves; ++k) {
            const double th = 2 * kPi * (k + 0.25) / waves;
            const int dir = (k & 1) ? 1 : -1;
            const double r0 = R + dir * 0.1 * m;
            const double cu = (r0 + dir * 0.17 * m) * std::cos(th) * o.a / m, cv = (r0 + dir * 0.17 * m) * std::sin(th) * o.b / m;
            auto curl = spiral(cu, cv, 0.12 * m * 0.25, 0.17 * m, 1.1, th + (dir > 0 ? kPi : 0), dir, zc);
            paths.push_back(smoothOpen(curl));
        }
    }
    // The grooves: round wires along the paths, flat ended (a round-ended groove's half spheres meet the face where the
    // kernel cannot place them).
    std::vector<std::unique_ptr<ON_Brep>> grooves;
    int cut = 0, missed = 0;
    for (auto& p : paths) {
        if (!p) continue;
        p->Transform(c.toPiece());
        PipeResult gp = makePipe(*p, {{p->PointAtStart(), rw}, {p->PointAtEnd(), rw}}, PipeCap::Flat, kTol);
        if (gp.brep && gp.brep->IsSolid()) grooves.push_back(std::move(gp.brep));
        else ++missed;
    }
    // One at a time (several disjoint cutters at once is slower and often fails): the installed Boolean (OCCT in the
    // program), then DNURBS's own; a groove neither can cut is left out and said.
    std::unique_ptr<ON_Brep> cur(body->Duplicate());
    for (auto& groove : grooves) {
        std::string why;
        auto d = directBoolean(*cur, *groove, DirectBooleanOp::Difference, kTol, why);
        if (d.size() == 1 && d[0]->IsSolid()) {
            cur = std::move(d[0]);
            ++cut;
            continue;
        }
        BooleanResult r = booleanSolids(*cur, *groove, BooleanOp::Difference, kTol);
        if (r.breps.size() == 1 && r.breps[0]->IsSolid()) {
            cur = std::move(r.breps[0]);
            ++cut;
        } else {
            ++missed;
        }
    }
    if (cut == 0) return c.note("engraving: no groove could be cut");
    if (missed > 0) c.note("engraving: " + std::to_string(missed) + " groove(s) could not be cut and were left out");
    c.out->parts[size_t(bi)].geometry = std::shared_ptr<const ON_Geometry>(cur.release());
}

// The parts a finish or a second metal goes on: all (every metal part of this unit), body, settings, decor, shank, or
// role names.
bool partChosen(const Part& p, int unit, const std::vector<std::string>& which)
{
    if (p.role == "gem") return false;
    const bool band = p.role == "shank" || p.role == "band";
    if (!band && p.unit != unit) return false;
    static const std::set<std::string> body = {"shank", "band", "plate", "step", "table", "hoop"};
    static const std::set<std::string> settings = {"prong", "head", "bezel", "rim"};
    static const std::set<std::string> fittings = {"bail", "post"};
    for (const std::string& w : which) {
        if (w == "all") return true;
        if (w == "body" && body.count(p.role)) return true;
        if (w == "settings" && settings.count(p.role)) return true;
        if (w == "shank" && band) return true;
        if (w == "decor" && !body.count(p.role) && !settings.count(p.role) && !fittings.count(p.role)) return true;
        if (w == p.role) return true;
    }
    return false;
}

void applyFinish(Ctx& c, const Json& op, const std::string& finishId)
{
    const moves::Finish* f = moves::finish(finishId);
    if (!f) return c.note("finish: no finish \"" + finishId + "\" (polished, matte, hammered, brushed, sandblast, oxidised)");
    const auto which = words(str(op, "parts", "all"));
    int n = 0;
    for (Part& p : c.out->parts)
        if (partChosen(p, c.unit, which)) p.finish = f->id, ++n;
    if (n == 0) c.note(f->id + ": no metal parts to finish");
}

void mFinish(Ctx& c, const Json& op) { applyFinish(c, op, str(op, "finish", "polished")); }
void mHammered(Ctx& c, const Json& op) { applyFinish(c, op, "hammered"); }
void mBrushed(Ctx& c, const Json& op) { applyFinish(c, op, "brushed"); }
void mSandblast(Ctx& c, const Json& op) { applyFinish(c, op, "sandblast"); }
void mOxidised(Ctx& c, const Json& op) { applyFinish(c, op, "oxidised"); }

void mTwoTone(Ctx& c, const Json& op)
{
    const std::string metal = str(op, "metal", "18KW");
    if (!findDensity(metalDensities(), metal)) return c.note("two_tone: no metal \"" + metal + "\" in metals.json");
    const auto which = words(str(op, "parts", "settings"));
    int n = 0;
    for (Part& p : c.out->parts)
        if (partChosen(p, c.unit, which)) p.metal = findDensity(metalDensities(), metal)->id, ++n;
    if (n == 0) c.note("two_tone: no parts to make in " + metal);
}

// ---------------------------------------------------------------- form

// ---- organic_cast: irregular nodules melted together.
void mOrganicCast(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const int n = std::clamp(int(num(op, "count", 8)), 3, 16);
    const double h = std::clamp(num(op, "height", 1.2), 0.3, 3.0);
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.2 : 0;
    std::mt19937 rng(static_cast<unsigned>(num(op, "seed", 7)) * 7919u + unsigned(c.unit));
    dn::UniformReal U(0, 1);
    int placed = 0;
    for (int tries = 0; placed < n && tries < 400; ++tries) {
        const double u = (2 * U(rng) - 1) * o.a, v = (2 * U(rng) - 1) * o.b;
        const double ra = m * (0.2 + 0.2 * U(rng)), rb = ra * (0.55 + 0.4 * U(rng));
        if (!o.inside(u, v, 1, 0.9 * ra) || std::hypot(u, v) < keep + 0.6 * ra) continue;
        const double turn = 2 * kPi * U(rng);  // drawn in the order they always were
        const double hz = h * (0.8 + 0.5 * U(rng));
        double zc = c.top - 0.2 * h;
        // Card 66E-2: on a band, kept 0.15 out of the finger (a lump reached 0.8 mm in).
        if (c.bandRadius > 0 && c.innerRadius > 0) zc = std::max(zc, hz - (c.bandRadius - c.innerRadius) + 0.15);
        ON_Plane fr = c.frameAt(u, v, zc);
        fr.Rotate(turn, fr.zaxis);
        c.add(ellipsoidBrep(fr, ra, rb, hz), "cast", false);
        ++placed;
    }
    // A few drips and seeds of metal between them.
    for (int k = 0; k < n / 2; ++k) {
        const double u = (2 * U(rng) - 1) * o.a * 0.85, v = (2 * U(rng) - 1) * o.b * 0.85;
        if (!o.inside(u, v, 1, 0.5) || std::hypot(u, v) < keep + 0.3) continue;
        c.add(sphereBrep(c.at(u, v, c.top + 0.15 * h), std::max(0.32, (0.06 + 0.06 * U(rng)) * m)), "cast", false);  // card 66E-2: 0.64 at least
    }
    c.top += 0.75 * h;
}

// ---- geometric_stepped: polygon tiers, each smaller and turned.
void mGeometricStepped(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const int n = std::clamp(int(num(op, "count", 3)), 2, 6);
    const int sides = std::clamp(int(num(op, "sides", 4)), 3, 12);
    const double turn = num(op, "turn", 180.0 / sides) * kPi / 180;
    const double h = std::clamp(num(op, "height", 0.5), 0.2, 1.2);
    const double R0 = 0.95 * std::min(o.a, o.b);
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.4 : 0;
    for (int k = 0; k < n; ++k) {
        const double R = R0 * (1 - 0.7 * k / n);
        if (R < keep + 0.5) break;
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < sides; ++i) {
            const double a = kPi / 2 + k * turn + 2 * kPi * i / sides;
            pts.push_back(ON_3dPoint(R * std::cos(a) * (o.a >= o.b ? std::min(1.25, o.a / o.b) : 1.0), R * std::sin(a), 0));
        }
        auto cv = polyClosed(pts);
        c.add(plateBrep(*cv, {}, c.top + k * h - 0.02, c.top + (k + 1) * h), "step");
    }
    c.top += n * h;
}

// ---- overlapping: thin leaves or discs laid round, each over the one before.
void mOverlapping(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double m = std::min(o.a, o.b);
    const std::string shape = str(op, "shape", "leaf");
    const double re = std::clamp(num(op, "size", 0.36), 0.15, 0.6) * m;  // each element's half length
    const double th = std::clamp(num(op, "thickness", 0.5), c.least(0.65, 0.3), 1.0);  // card 66E-2: over the 0.6 a sheet casts from
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.3 : 0.25 * m;
    const double Rr = std::max(keep + 0.55 * re, 0.92 * m - re);
    int n = int(num(op, "count", 0));
    if (n <= 0) n = std::max(5, int(std::lround(2 * kPi * Rr / (1.15 * re))));
    const double lift = 0.12, tiltA = 9 * kPi / 180;
    for (int i = 0; i < n; ++i) {
        const double a = 2 * kPi * i / n;
        // Its outline in its own frame: x along the ring, y out.
        std::vector<ON_3dPoint> pts;
        for (int k = 0; k < 40; ++k) {
            const double t = 2 * kPi * k / 40;
            double x = re * std::cos(t), y = re * std::sin(t);
            if (shape == "leaf") y = 0.48 * re * std::sin(t) * (1 - 0.25 * std::cos(t));   // a leaf, fuller at its tip end
            else if (shape == "square") {
                const double q = std::pow(std::pow(std::fabs(std::cos(t)), 4) + std::pow(std::fabs(std::sin(t)), 4), -0.25);
                x = re * std::cos(t) * q * 0.85, y = re * std::sin(t) * q * 0.85;
            }
            pts.push_back(ON_3dPoint(x, y, 0));
        }
        auto cv = smoothClosed(pts);
        auto b = plateBrep(*cv, {}, 0, th);
        if (!b) continue;
        // Placed round the ring, each a little higher than the last and tipped so its leading end rises over the next.
        ON_Xform tip;
        tip.Rotation(-tiltA, ON_3dVector::YAxis, ON_3dPoint(-re, 0, 0));
        b->Transform(tip);
        // Its frame in the panel (c.add takes it on to the piece).
        ON_Plane fr(ON_3dPoint(Rr * std::cos(a) * o.a / m, Rr * std::sin(a) * o.b / m, c.top + i * lift / std::max(1, n / 4)), ON_3dVector(1, 0, 0),
                    ON_3dVector(0, 1, 0));
        fr.Rotate(a + kPi / 2, fr.zaxis);
        ON_Xform toFrame;
        toFrame.ChangeBasis(fr, ON_Plane::World_xy);
        b->Transform(toFrame);
        c.add(std::move(b), "leaf");
    }
    c.top += th + 2 * re * std::sin(tiltA);
}

// ---- woven: wires over and under in a plain weave.
void mWoven(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double pitch = std::clamp(num(op, "pitch", 1.6), 0.8, 4.0);
    const double rw = 0.5 * std::clamp(num(op, "wire", 0.6), c.least(0.55, 0.3), 1.2);  // card 66E-2: over the casting minimum (66E: wire 0.5, bead 0.4)
    const double ang = num(op, "angle", 45) * kPi / 180;
    const double A = 0.95 * rw;  // how far each wire rises and dips: they just clear each other at the crossings
    const double z0 = c.top + rw + A;
    const double keep = c.hasCentre ? 0.5 * std::max(c.centre.width, c.centre.length) + 0.4 : 0;
    const double reach = std::hypot(o.a, o.b);
    const ON_2dVector d(std::cos(ang), std::sin(ang)), e(-std::sin(ang), std::cos(ang));
    for (int dir = 0; dir < 2; ++dir) {
        const ON_2dVector along = dir == 0 ? d : e, across = dir == 0 ? e : d;
        const double sign = dir == 0 ? 1 : -1;
        for (int j = -int(reach / pitch) - 1; j <= int(reach / pitch) + 1; ++j) {
            std::vector<ON_3dPoint> run;
            auto flush = [&]() {
                if (run.size() >= 4) {
                    if (auto cv = smoothOpen(run)) {
                        cv->Transform(c.toPiece());
                        c.add(pipeAlong(*cv, rw), "wire", false);
                    }
                }
                run.clear();
            };
            for (double s = -reach; s <= reach; s += 0.125 * pitch) {
                const double u = along.x * s + across.x * j * pitch, v = along.y * s + across.y * j * pitch;
                if (o.inside(u, v, 1, rw + 0.25) && std::hypot(u, v) > keep) {
                    // Warp (dir 0) and weft (dir 1) cross with opposite phase: over at one crossing, under at the next.
                    const double z = z0 + sign * A * std::cos(kPi * s / pitch + kPi * j);
                    run.push_back(ON_3dPoint(u, v, z));
                } else {
                    flush();
                }
            }
            flush();
        }
    }
    // A frame wire round the weave.
    if (auto cv = o.curve(1, rw + 0.1)) {
        cv->Translate(ON_3dVector(0, 0, z0));
        cv->Transform(c.toPiece());
        c.add(pipeAlong(*cv, 1.2 * rw), "wire", false);
    }
    c.top = z0 + A + rw;
}

// A rope: two wires twisted round a closed path in the panel (its points at z), whole turns about `pitch` long, each wire
// in quarters end to end.
void ropeAlong(Ctx& c, const std::vector<ON_3dPoint>& path, double rw, double pitch, double z)
{
    std::vector<ON_3dPoint> flat;
    for (const ON_3dPoint& p : path) flat.push_back(ON_3dPoint(p.x, p.y, z));
    auto base = smoothClosed(flat);
    if (!base) return c.note("twisted_wire: the path could not be made");
    const ON_Interval d = base->Domain();
    const double L = arcLength(*base, d.Min(), d.Max());
    const int turns = std::max(4, int(std::lround(L / pitch)));
    // Card 66E-2: card 66N-1's rope (two round strands, each one closed tube through points along the path): fitting
    // each quarter of a strand to 0.004 mm took 40 s to a minute and gigabytes round an edge or a centre stone.
    {
        std::unique_ptr<ON_Curve> inPiece(base->DuplicateCurve());
        inPiece->Transform(c.toPiece());
        dn::jewelnodes::RopeSet rs;
        rs.kind = dn::jewelnodes::RopeKind::Plain;
        rs.size = 4 * rw, rs.strands = 2, rs.lay = L / turns, rs.tol = 0.001;
        const ON_3dVector up = c.face.zaxis;
        auto rope = dn::jewelnodes::rope(*inPiece, rs, &up);
        if (!rope.parts.empty()) {
            for (auto& w : rope.parts) c.add(std::move(w), "wire", false);
            return;
        }
        c.note("twisted_wire: " + (rope.why.empty() ? std::string("the rope could not be made") : rope.why) + "; made strand by strand");
    }
    const double ro = 0.95 * rw;
    const ON_Xform toPiece = c.toPiece();
    for (int k = 0; k < 2; ++k) {
        auto at = [&, k](double t) {
            const ON_3dPoint p = base->PointAt(t);
            ON_3dVector T = base->TangentAt(t);
            T.z = 0;
            T.Unitize();
            const ON_3dVector N(-T.y, T.x, 0);
            const double ph = 2 * kPi * turns * (t - d.Min()) / d.Length() + kPi * k;
            ON_3dPoint q = p + N * (ro * std::cos(ph)) + ON_3dVector(0, 0, ro * std::sin(ph));
            q.Transform(toPiece);
            return q;
        };
        for (int quarter = 0; quarter < 4; ++quarter) {
            const double a = d.ParameterAt(0.25 * quarter), b = d.ParameterAt(0.25 * (quarter + 1));
            if (auto w = tubeAlong(at, a, b, rw, d.Length() / (6.0 * turns))) c.add(std::move(w), "wire", false);
            else c.note("twisted_wire: a strand could not be made");
        }
    }
}

// ---- twisted_wire: a rope border round the edge (or the centre).
void mTwistedWire(Ctx& c, const Json& op)
{
    const Outline& o = c.outline;
    const double rw = 0.5 * std::clamp(num(op, "wire", c.hand ? 0.45 : 0.5), c.least(0.55, 0.2), 1.0);  // card 66E-2: over the 0.5 casting needs
    const double pitch = std::clamp(num(op, "pitch", 6 * rw), 3 * rw, 12 * rw);
    const std::string where = str(op, "where", "edge");
    const double z = c.top + 1.9 * rw;
    if (where == "edge" || where == "both") ropeAlong(c, o.points(1, 160, 2.1 * rw), rw, pitch, z);
    if ((where == "centre" || where == "both") && c.hasCentre) {
        const double R = 0.5 * std::max(c.centre.width, c.centre.length) + 0.3 + 2 * rw;
        std::vector<ON_3dPoint> ring;
        for (int i = 0; i < 120; ++i) ring.push_back(ON_3dPoint(R * std::cos(2 * kPi * i / 120), R * std::sin(2 * kPi * i / 120), 0));
        ropeAlong(c, ring, rw, pitch, std::max(z, c.top + 1.9 * rw));
    } else if (where == "centre") {
        c.note("twisted_wire: no centre stone to go round");
    }
    c.top = std::max(c.top, z + 2 * rw);
}

// ---------------------------------------------------------------- card 66A's moves made better (same names, same meaning)

// A flat ribbon swept along a path in the panel (u, v, z at t), its section an ellipse `h` across and `th` thick whose
// long axis leans `tilt(t)` from the face's normal towards the path's left, with flat ends (a closed loop is made as two
// halves meeting end to end).
std::unique_ptr<ON_Brep> ribbonAlong(const std::function<ON_3dPoint(double)>& path, double t0, double t1, double h, double th,
                                     const std::function<double(double)>& tilt)
{
    auto section = [&](double t) {
        const double dt = 1e-4 * (t1 - t0);
        ON_3dVector T = path(t + dt) - path(t - dt);
        T.Unitize();
        const ON_3dVector Z(0, 0, 1);
        ON_3dVector N = ON_CrossProduct(Z, T);
        N.Unitize();
        const double a = tilt(t);
        ON_3dVector A = Z * std::cos(a) + N * std::sin(a);
        ON_3dVector B = ON_CrossProduct(T, A);
        B.Unitize();
        ON_Ellipse el(ON_Plane(path(t), A, B), 0.5 * h, 0.5 * th);
        ON_NurbsCurve nc;
        el.GetNurbForm(nc);
        return nc;
    };
    return bandStretch(section, t0, t1);
}

void mRibbons2(Ctx& c, const Json& op)
{
    const double rw = num(op, "radius", 1.3);
    const std::string pattern = str(op, "pattern", "bow");
    const Outline& o = c.outline;
    const double z = c.top + 0.3 * rw;
    if (pattern == "bow" || pattern == "both") {
        // Two loops of flat ribbon, the left larger, crossing at the knot, each leaning out as a tied ribbon's loops flare;
        // two tails hanging below the knot.
        const double h = 2.6 * rw, th = 0.95 * rw;  // a rolled ribbon: broad, and thick enough to stand
        for (int side : {-1, 1}) {
            const double L = (side < 0 ? 1.0 : 0.82) * o.a;
            const double k = side < 0 ? 1 : 0.85;
            auto path = [&, side, L, k](double t) {
                return ON_3dPoint(side * (0.15 * L + 0.42 * L * (1 - std::cos(t))), 0.55 * o.b * std::sin(t) * k, z + 0.3 * rw + 0.6 * rw * (1 - std::cos(t)));
            };
            auto tilt = [side](double t) { return side * (0.38 + 0.16 * std::cos(t)); };
            for (double t0 : {0.0, kPi}) {
                if (auto b = ribbonAlong(path, t0, t0 + kPi, h, th, tilt)) c.add(std::move(b), "scroll");
                else c.note("ribbons: a loop could not be made");
            }
        }
        for (int side : {-1, 1}) {
            auto path = [&, side](double t) {
                return ON_3dPoint(side * (0.1 + 0.32 * t) * o.a * 0.6, -(0.15 + 0.75 * t) * o.b, z + 0.2 * rw * (1 - t) + 0.15 * rw * std::sin(3 * t));
            };
            auto tilt = [side](double t) { return side * (0.5 - 0.3 * t); };
            if (auto b = ribbonAlong(path, 0, 1, 0.85 * h, th, tilt)) c.add(std::move(b), "scroll");
        }
        // The knot: a short wrapped band across the crossing (the centre stone sits on it when there is one).
        if (!c.hasCentre) c.add(ellipsoidBrep(c.frameAt(0, 0, z + 0.4 * rw), 1.3 * rw, 1.6 * rw, 1.2 * rw), "scroll", false);
        else c.add(ellipsoidBrep(c.frameAt(0, 0, z + 0.2 * rw), 1.1 * rw, 1.4 * rw, 0.9 * rw), "scroll", false);
    }
    if (pattern == "fan" || pattern == "both") {
        // Pleats: thick rolls fanning out on one side of the middle (as card 66A made them).
        for (int k = 0; k < 5; ++k) {
            const double a = -0.9 + 0.45 * k;
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i <= 10; ++i) {
                const double r = (0.2 + 0.7 * i / 10.0) * o.b * 0.95;
                pts.push_back(ON_3dPoint(-0.25 * o.a + r * std::sin(a) * 0.8, -r * std::cos(a), z + 0.1 * i / 10.0));
            }
            if (auto cv = smoothOpen(pts)) {
                cv->Transform(c.toPiece());
                c.add(pipeAlong(*cv, 0.62 * rw), "scroll", false);
            }
        }
    }
    if (pattern == "scroll") {
        auto pts = spiral(0.35 * o.a, 0.1 * o.b, 0.6, 0.8 * o.b, 1.25, 0, 1, z);
        if (auto cv = smoothOpen(pts)) {
            cv->Transform(c.toPiece());
            c.add(pipeAlong(*cv, rw), "scroll", false);
        }
    }
    c.top = z + rw;
}

void mInlay2(Ctx& c, const Json& op)
{
    const double rw = 0.5 * num(op, "width", 0.28);
    const Outline& o = c.outline;
    const double z = c.top - 0.5 * rw;  // sunk: only a sliver above the face
    const std::string pattern = str(op, "pattern", "meander");
    auto line = [&](std::vector<ON_3dPoint> pts, bool smooth, bool closed = false) {
        for (auto& p : pts) p.z = z;
        std::unique_ptr<ON_Curve> cv;
        if (closed) cv = smoothClosed(pts);
        else if (smooth) cv = smoothOpen(pts);
        else {
            ON_Polyline pl;
            for (const auto& p : pts) pl.Append(p);
            cv = std::make_unique<ON_PolylineCurve>(pl);
        }
        if (!cv) return;
        cv->Transform(c.toPiece());
        c.add(pipeAlong(*cv, rw), "inlay", false);
    };
    // A border line just inside the edge.
    if (auto cv = o.curve(1, 0.7)) {
        cv->Translate(ON_3dVector(0, 0, z));
        cv->Transform(c.toPiece());
        c.add(pipeAlong(*cv, rw), "inlay", false);
    }
    const double m = std::min(o.a, o.b);
    if (pattern == "meander") {
        // A key band round the middle: two border rings and between them a running key, each hook rising from the inner
        // ring and turning in on itself, the hooks one cell apart so the band reads as one continuous fret.
        const double R = 0.62 * m, H = std::max(0.26 * m, 7 * rw);
        const double Rin = R - 0.5 * H;
        const int n = std::max(8, int(std::lround(2 * kPi * R / (1.05 * H))));
        const double Lc = 2 * kPi * R / n;
        auto P = [&](double th, double a, double r) {
            const double ang = th + a / R, rho = Rin + r;
            return ON_3dPoint(rho * std::cos(ang) * o.a / m, rho * std::sin(ang) * o.b / m, 0);
        };
        for (double r : {0.0, H}) {
            std::vector<ON_3dPoint> ring;
            for (int i = 0; i < 4 * n; ++i) ring.push_back(P(2 * kPi * i / (4 * n), 0, r));
            line(ring, true, true);
        }
        for (int i = 0; i < n; ++i) {
            const double th = 2 * kPi * i / n;
            line({P(th, 0, 0), P(th, 0, 0.8 * H), P(th, 0.72 * Lc, 0.8 * H), P(th, 0.72 * Lc, 0.22 * H), P(th, 0.3 * Lc, 0.22 * H),
                  P(th, 0.3 * Lc, 0.5 * H), P(th, 0.5 * Lc, 0.5 * H)},
                 false);
        }
    }
    // Cloud scrolls: pairs of spirals.
    const int n = pattern == "meander" ? 2 : 4;
    for (int i = 0; i < n; ++i) {
        const double th = 2 * kPi * i / n + 0.4;
        const double R = pattern == "meander" ? 0.22 * m : 0.5 * m;
        const double cu = R * std::cos(th), cv = R * std::sin(th);
        line(spiral(cu, cv, 0.15, 0.2 * m, 1.4, th, 1, 0), true);
        line(spiral(-cu * 0.6 + 0.3 * m * std::cos(th + 1), -cv * 0.6, 0.15, 0.14 * m, 1.2, th + kPi, -1, 0), true);
    }
}

void mDomes2(Ctx& c, const Json& op)
{
    if (str(op, "pattern", "flower") != "single") return mDomes(c, op);
    // One whole raised face: a fine chased line round the dome's foot and a second one part way up its swell, so the
    // swelling reads in a line drawing as well as in shade.
    const double h = num(op, "height", 0.9);
    const Outline& o = c.outline;
    const double ra = 0.72 * o.a, rb = 0.72 * o.b;
    const double z0 = c.top - 0.15;  // as card 66A set it: the stones set on it stay above it
    c.add(ellipsoidBrep(c.frameAt(0, 0, z0), ra, rb, h), "relief", false);
    const double lw = std::clamp(0.05 * std::min(ra, rb), 0.09, 0.16);
    for (double f : {1.0, 0.62}) {
        std::vector<ON_3dPoint> pts;
        const double zf = z0 + h * std::sqrt(std::max(0.0, 1 - f * f)) - (f < 1 ? 0.35 * lw : 0);
        for (int i = 0; i < 96; ++i) {
            const double t = 2 * kPi * i / 96;
            pts.push_back(ON_3dPoint((f * ra + (f < 1 ? 0 : 0.5 * lw)) * std::cos(t), (f * rb + (f < 1 ? 0 : 0.5 * lw)) * std::sin(t), zf));
        }
        if (auto cv = smoothClosed(pts)) {
            cv->Transform(c.toPiece());
            c.add(pipeAlong(*cv, lw), "relief", false);
        }
    }
    c.top += 0.6 * h;
}

}  // namespace

void addCraftMoves(std::vector<std::pair<std::string, MoveFn>>& t)
{
    auto put = [&](const std::string& name, MoveFn fn) {
        for (auto& e : t)
            if (e.first == name) {
                e.second = fn;
                return;
            }
        t.push_back({name, fn});
    };
    // Better versions of card 66A's moves (same names, same meaning).
    put("ribbons", mRibbons2);
    put("inlay_lines", mInlay2);
    put("domes", mDomes2);
    // Shank and shoulders.
    put("cathedral", mCathedral);
    put("split", mSplit);
    put("twisted", mTwisted);
    put("knife_edge", mKnifeEdge);
    put("tapered", mTapered);
    // Settings.
    put("basket", mBasket);
    put("pierced_gallery", mPiercedGallery);
    put("hidden_gallery", mHiddenGallery);
    // Edges and surfaces: the second names, engraving, finishes, two-tone.
    put("granulation", mGranules);
    put("filigree", mWireScrolls);
    put("repousse", mDomes2);
    put("engraving", mEngraving);
    put("finish", mFinish);
    put("hammered", mHammered);
    put("brushed", mBrushed);
    put("sandblast", mSandblast);
    put("oxidised", mOxidised);
    put("two_tone", mTwoTone);
    // Form.
    put("organic_cast", mOrganicCast);
    put("geometric_stepped", mGeometricStepped);
    put("overlapping", mOverlapping);
    put("woven", mWoven);
    put("twisted_wire", mTwistedWire);
    // Card 66D: the style library's moves (core/JewelryStyleMoves.cpp).
    addStyleMoves(t);
}

}  // namespace dn::jewelry::craft
