// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F: parametric clasps (lobster, spring ring, toggle, box). See core/Clasps.h.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Boolean.h"
#include "core/Clasps.h"
#include "core/JewelNodes.h"
#include "core/SurfaceTools.h"

namespace dn::clasps {

namespace {

namespace jn = dn::jewelnodes;

std::string fmt(double v, int d = 2)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s(b);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

std::unique_ptr<ON_Brep> solidOut(ON_Brep* b)
{
    std::unique_ptr<ON_Brep> out(b);
    if (out && out->IsSolid() && out->SolidOrientation() < 0) out->Flip();
    return out;
}

// A ring (torus) round `c`, its plane spanned by x and y (its axis x cross y), centre line radius R, wire d.
std::unique_ptr<ON_Brep> ring(const ON_3dPoint& c, const ON_3dVector& x, const ON_3dVector& y, double R, double d)
{
    ON_Plane pl(c, x, y);
    ON_Torus t(pl, R, 0.5 * d);
    return solidOut(ON_BrepTorus(t));
}

std::unique_ptr<ON_Brep> sphere(const ON_3dPoint& c, double r) { return solidOut(ON_BrepSphere(ON_Sphere(c, r))); }

std::unique_ptr<ON_Brep> rod(const ON_3dPoint& a, const ON_3dPoint& b, double r)
{
    ON_3dVector ax = b - a;
    const double h = ax.Length();
    if (!(h > 0) || !ax.Unitize()) return nullptr;
    ON_Plane pl(a, ax);
    ON_Cylinder cyl(ON_Circle(pl, r), h);
    return solidOut(ON_BrepCylinder(cyl, true, true));
}

std::unique_ptr<ON_Brep> box(double x0, double x1, double y0, double y1, double z0, double z1)
{
    const ON_3dPoint k[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return solidOut(ON_BrepBox(k));
}

// A bar along a path in the x-y plane with an oval section: `a` across in the plane, `b` up (z); capped ends.
std::unique_ptr<ON_Brep> ovalBar(const std::vector<ON_3dPoint>& path, const std::vector<double>& a, const std::vector<double>& b, double tol)
{
    const size_t n = path.size();
    if (n < 2) return nullptr;
    std::vector<std::vector<ON_3dPoint>> rows;
    const int k = 14;
    for (size_t i = 0; i < n; ++i) {
        ON_3dVector t = (i + 1 < n ? path[i + 1] : path[i]) - (i > 0 ? path[i - 1] : path[i]);
        t.z = 0;
        if (!t.Unitize()) t = ON_3dVector::XAxis;
        const ON_3dVector nn = ON_CrossProduct(ON_3dVector::ZAxis, t);
        std::vector<ON_3dPoint> row;
        for (int j = 0; j < k; ++j) {
            const double ang = 2 * ON_PI * j / k;
            row.push_back(path[i] + a[i] * std::cos(ang) * nn + b[i] * std::sin(ang) * ON_3dVector::ZAxis);
        }
        rows.push_back(std::move(row));
    }
    return jn::loftRows(rows, true, false, tol);
}

// A flat profile in the x-z plane (points (x, z)) made solid across y from -w/2 to w/2.
std::unique_ptr<ON_Brep> profileAcross(const std::vector<ON_2dPoint>& xz, double w, double tol)
{
    ON_Polyline pl;
    for (const auto& p : xz) pl.Append(ON_3dPoint(p.x, -0.5 * w, p.y));
    pl.Append(pl[0]);
    ON_PolylineCurve c(pl);
    std::vector<const ON_Curve*> ptrs{&c};
    PlanarSurfaces f = planarSurfaces(ptrs, -ON_3dVector::YAxis, tol);
    if (f.breps.empty()) return nullptr;
    return extrudeBrep(*f.breps.front(), ON_3dVector(0, w, 0), tol);
}

std::unique_ptr<ON_Brep> cut(std::unique_ptr<ON_Brep> a, const ON_Brep* b, double tol)
{
    if (!a || !b) return a;
    BooleanResult r = booleanSolids(*a, *b, BooleanOp::Difference, tol);
    if (r.error.empty() && !r.breps.empty()) return std::move(r.breps.front());
    return a;
}

void add(std::vector<ClaspPart>& v, const char* role, std::unique_ptr<ON_Brep> b)
{
    if (b) v.push_back({role, std::move(b)});
}

void moveAll(std::vector<ClaspPart>& v, const ON_3dVector& by)
{
    for (auto& p : v)
        if (p.brep) p.brep->Translate(by);
}

// The sizes every clasp shares: the jump rings and eyes, from the chain's wire and the least wall.
struct Fittings {
    double d = 0;          // the chain's wire
    double dj = 0, rj = 0; // jump ring wire and centre line radius
    double de = 0, re = 0; // eye wire and radius
};
Fittings fittings(const ClaspSet& s, double main)
{
    Fittings f;
    f.d = s.wire > 0 ? s.wire : s.chainWidth / 3.8;
    f.dj = std::max(f.d, s.minWall);
    f.de = std::max(0.9 * f.d, std::max(s.minWall, 0.07 * main));
    // Two rings link when each one's centre lies on the other's wire; the hole must then take both wires with room
    // to move: the eye round the jump ring's wire, the jump ring round the chain's wire and clear of the eye's.
    f.re = 0.6 * (f.dj + f.de);
    f.rj = f.re + 0.6 * (f.d + f.de);
    return f;
}

// The jump ring round the chain's end wire at the origin (standing in x-z, centred there) and the eye on its far wire
// (flat in x-y); where the eye's far side is. Without jump rings the eye itself stands round the chain's wire.
double startFittings(const ClaspSet& s, const Fittings& f, std::vector<ClaspPart>& parts)
{
    if (s.jumpRings) {
        add(parts, "jump", ring(ON_3dPoint(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, f.rj, f.dj));
        add(parts, "eye", ring(ON_3dPoint(f.rj, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis, f.re, f.de));
        return f.rj + f.re;
    }
    const double r = f.re + 0.6 * f.d;
    add(parts, "eye", ring(ON_3dPoint(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, r, f.de));
    return r;
}

// The same at the mate's far end, from x (the mate's metal) on: its eye, its jump ring; returns where the chain's other
// end wire is (the clasp's length).
double endFittings(const ClaspSet& s, const Fittings& f, double x, std::vector<ClaspPart>& mate)
{
    if (s.jumpRings) {
        const double ce = x + f.re - 0.3 * f.de;
        add(mate, "eye", ring(ON_3dPoint(ce, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis, f.re, f.de));
        const double cj = ce + f.re;
        add(mate, "jump", ring(ON_3dPoint(cj, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, f.rj, f.dj));
        return cj;
    }
    const double r = f.re + 0.6 * f.d;
    const double ce = x + r - 0.3 * f.de;
    add(mate, "eye", ring(ON_3dPoint(ce, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, r, f.de));
    return ce;
}

// ---------------------------------------------------------------- lobster

void lobster(const ClaspSet& s, Clasp& out)
{
    const double Lb = out.size;
    const Fittings f = fittings(s, Lb);
    const double x0 = startFittings(s, f, out.parts);
    const double ab = 0.07 * Lb, bb = 0.11 * Lb;  // the body's section: half across in its plane, half its thickness
    // Lb runs from the eye's far side to the tip.
    const double A = 0.5 * (Lb - 2 * f.re - ab);
    const double B = 0.2 * Lb;
    const double xc = x0 - 0.4 * f.de + A;
    // The claw's line: narrow at the heel (by the eye), full towards the tip.
    auto egg = [&](double deg, double shrink) {
        const double t = deg * ON_PI / 180;
        return ON_3dPoint(xc + shrink * A * std::cos(t), shrink * B * std::sin(t) * (1 + 0.35 * std::cos(t)), 0);
    };
    // The body: from the gate's hinge on the +y side, round the heel and the back to the tip, curling in to a point.
    std::vector<ON_3dPoint> path;
    std::vector<double> a, b;
    const double t0 = 150, t1 = 405;
    for (int i = 0; i <= 72; ++i) {
        const double t = t0 + (t1 - t0) * i / 72;
        path.push_back(egg(t, 1));
        const double heel = 1 + 0.3 * std::max(0.0, 1 - std::abs(t - 180) / 40);
        const double taper = t > 330 ? 1 - 0.35 * std::min(1.0, (t - 330) / 75) : 1;
        a.push_back(ab * heel * taper), b.push_back(bb * heel * taper);
    }
    add(out.parts, "body", ovalBar(path, a, b, s.tol));
    // The gate: on the claw's line from the hinge to the tip, closing the opening; open: turned in about its hinge.
    const double openTurn = s.open ? -20.0 : 0.0;
    const ON_3dPoint hinge = egg(150, 1);
    ON_Xform turn;
    turn.Rotation(openTurn * ON_PI / 180, ON_3dVector::ZAxis, hinge);
    std::vector<ON_3dPoint> gate;
    std::vector<double> ga, gb;
    for (int i = 0; i <= 24; ++i) {
        const double t = 150 - (150 - 47) * i / 24.0;
        ON_3dPoint p = egg(t, 1);
        p.Transform(turn);
        gate.push_back(p);
        ga.push_back(0.04 * Lb), gb.push_back(0.08 * Lb);
    }
    add(out.parts, "gate", ovalBar(gate, ga, gb, s.tol));
    // The lever on the gate (a thumb pushes it in): a short stem out of the gate and a round end.
    {
        ON_3dPoint p = egg(132, 1), q = egg(132, 1.38);
        p.Transform(turn), q.Transform(turn);
        add(out.parts, "lever", rod(p, q, 0.035 * Lb));
        add(out.parts, "lever", sphere(q, 0.055 * Lb));
    }
    // The end ring (the mate) round the tip's bar, standing across it; its far side takes the chain's other end.
    const ON_3dPoint tip = egg(360, 1);
    const double dt = std::max(f.dj, 0.8 * f.de);
    const double Rt = std::max(0.17 * Lb, 1.25 * (0.7 * bb + 0.5 * dt));
    double xt = tip.x;
    if (s.open) xt += Rt + 0.45 * Lb;  // let go of
    add(out.mate, "tag", ring(ON_3dPoint(xt, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, Rt, dt));
    out.length = xt + Rt - 0.55 * (f.d + dt);  // the chain's other end link round the end ring's far wire
    // The gate's opening when open, against the end ring's wire.
    ON_3dPoint gEnd = egg(47, 1);
    ON_Xform openX;
    openX.Rotation(-20.0 * ON_PI / 180, ON_3dVector::ZAxis, hinge);
    gEnd.Transform(openX);
    const double opening = gEnd.DistanceTo(egg(45, 1)) - 0.04 * Lb - ab * 0.65;
    out.checks.push_back("the open gate leaves " + fmt(opening) + " for the end ring's " + fmt(dt) + " wire" + (opening > 1.1 * dt ? "" : " (too tight)"));
    if (opening <= 1.1 * dt) out.fits = false;
    double wide = 0;
    for (const auto& p : path) wide = std::max(wide, std::abs(p.y));
    out.sizes = "lobster " + fmt(Lb) + " long, " + fmt(2 * wide + 2 * ab) + " wide, " + fmt(2 * bb) + " thick; end ring " + fmt(2 * Rt + dt) + " across (" + fmt(dt) +
                " wire); jump rings " + fmt(2 * f.rj + f.dj) + " (" + fmt(f.dj) + " wire)";
}

// ---------------------------------------------------------------- spring ring

void springRing(const ClaspSet& s, Clasp& out)
{
    const double D = out.size;
    const Fittings f = fittings(s, D);
    const double x0 = startFittings(s, f, out.parts);
    const double ds = std::max(0.17 * D, s.minWall);
    const double R = 0.5 * (D - ds);
    const ON_3dPoint C(x0 - 0.3 * f.de + R + 0.5 * ds, 0, 0);
    auto at = [&](double deg, double r) { return ON_3dPoint(C.x + r * std::cos(deg * ON_PI / 180), r * std::sin(deg * ON_PI / 180), 0); };
    // The tube round, all but the gap the gate draws back from when open (on the far side, a little to +y).
    const double gap0 = 15, gap1 = 75;
    std::vector<ON_3dPoint> path;
    if (s.open) {
        for (int i = 0; i <= 60; ++i) path.push_back(at(gap1 + (360 - (gap1 - gap0)) * i / 60.0, R));
        out.parts.push_back({"ring", jn::tubeThrough(path, std::vector<double>(path.size(), 0.5 * ds), false, s.tol)});
    } else {
        add(out.parts, "ring", ring(C, ON_3dVector::XAxis, ON_3dVector::YAxis, R, ds));
    }
    // The pull: a knob on a short stem, slid back round the ring when the gate is open.
    const double knob = s.open ? 160 : 110;
    add(out.parts, "lever", rod(at(knob, R), at(knob, R + 0.5 * ds + 0.16 * D), 0.22 * ds));
    add(out.parts, "lever", sphere(at(knob, R + 0.5 * ds + 0.16 * D), 0.4 * ds + 0.03 * D));
    // The end ring hangs on the far side of the ring (centred on its wire there).
    const double dt = std::max(f.dj, 0.8 * f.de);
    const double Rt = std::max(0.3 * D, 1.3 * 0.5 * (ds + dt));
    double xt = C.x + R;
    if (s.open) xt += Rt + 0.4 * D;
    add(out.mate, "tag", ring(ON_3dPoint(xt, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, Rt, dt));
    out.length = xt + Rt - 0.55 * (f.d + dt);  // the chain's other end link round the end ring's far wire
    out.checks.push_back("the gate draws back " + fmt((gap1 - gap0) / 360 * 2 * ON_PI * R) + " for the end ring's " + fmt(dt) + " wire");
    out.sizes = "spring ring " + fmt(D) + " across (" + fmt(ds) + " tube); end ring " + fmt(2 * Rt + dt) + " across; jump rings " + fmt(2 * f.rj + f.dj) + " (" + fmt(f.dj) + " wire)";
}

// ---------------------------------------------------------------- toggle

void toggle(const ClaspSet& s, Clasp& out)
{
    const double D = out.size;
    const Fittings f = fittings(s, D);
    const double dr = std::max(0.17 * D, s.minWall), R = 0.5 * (D - dr), Di = D - 2 * dr;
    const double Lt = 1.15 * D, db = std::max(0.14 * D, 1.2 * s.minWall);
    // The bar's side: a jump ring through the chain's end, two links, an eye at the bar's middle; the bar lies on the
    // ring, across it.
    if (s.jumpRings) add(out.parts, "jump", ring(ON_3dPoint(f.rj, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis, f.rj, f.dj));
    const double xStart = s.jumpRings ? f.rj : 0;  // the wire the first link goes round
    const double zBar = 0.5 * dr + 0.5 * db;
    const double cx = xStart + 2 * f.dj + R + 0.5 * dr + 3.4 * f.dj;  // the ring's middle
    // Links from the jump ring up over the ring's near side to the bar's eye.
    {
        const ON_3dPoint p0(xStart - 0.55 * (f.dj + (s.jumpRings ? f.dj : f.d)) - 0.5 * f.dj, 0, 0), q(cx - R - 0.5 * dr - 0.5 * f.dj, 0, zBar), p1(cx - 0.5 * db - 2 * f.re + f.dj, 0, zBar);
        ON_Polyline pl;
        pl.Append(p0), pl.Append(q), pl.Append(p1);
        ON_PolylineCurve path(pl);
        const double len = pl.Length();
        jn::ChainSet cs;
        cs.kind = jn::LinkKind::Cable;
        cs.wire = f.dj;
        const int n = std::max(2, int(std::lround((len - 2 * f.dj) / (3.2 * f.dj))));
        cs.length = (len - 2 * f.dj) / n * 0.97;
        cs.width = 1.8 * f.dj;
        cs.closed = 0, cs.check = false, cs.tol = s.tol;
        auto links = jn::chain(path, cs);
        for (auto& l : links.links) out.parts.push_back({"link", std::move(l)});
    }
    const double bx = s.open ? cx - R - 0.5 * D : cx;  // open: the bar beside the ring, not across it
    const double bz = s.open ? 0 : zBar;
    add(out.parts, "eye", ring(ON_3dPoint(bx - 0.5 * db - f.re + 0.3 * f.de, 0, bz), ON_3dVector::XAxis, ON_3dVector::YAxis, f.re, f.de));
    {
        auto bar = rod(ON_3dPoint(bx, -0.5 * Lt + 0.5 * db, bz), ON_3dPoint(bx, 0.5 * Lt - 0.5 * db, bz), 0.5 * db);
        add(out.parts, "bar", std::move(bar));
        add(out.parts, "bar", sphere(ON_3dPoint(bx, -0.5 * Lt + 0.5 * db, bz), 0.5 * db));
        add(out.parts, "bar", sphere(ON_3dPoint(bx, 0.5 * Lt - 0.5 * db, bz), 0.5 * db));
    }
    // The ring (the mate) and its eye on the far side.
    double rx = cx;
    if (s.open) rx += 0.6 * D;
    add(out.mate, "ring", ring(ON_3dPoint(rx, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis, R, dr));
    out.length = endFittings(s, f, rx + R + 0.5 * dr - 0.2 * f.de, out.mate);
    const double holds = Lt / Di;
    out.checks.push_back("the bar is " + fmt(holds) + " x the ring's inside (" + fmt(Di) + "): " + (holds >= 1.25 ? "it holds" : "it may slip through"));
    out.checks.push_back(std::string("turned end on, the bar (") + fmt(db) + ") and a link (" + fmt(3.8 * f.dj) + ") pass the ring's inside " +
                         (Di > db + 1.8 * f.dj ? "easily" : "only just"));
    if (holds < 1.25 || Di <= db + 1.8 * f.dj) out.fits = false;
    out.sizes = "toggle ring " + fmt(D) + " across (" + fmt(dr) + " wire, " + fmt(Di) + " inside); bar " + fmt(Lt) + " long, " + fmt(db) + " thick";
}

// ---------------------------------------------------------------- box

void boxClasp(const ClaspSet& s, Clasp& out)
{
    const double Lb = out.size;
    const double t = s.minWall;
    const double Wb = std::max(1.3 * s.chainWidth + 2 * t, 6 * t);
    const double Hb = std::max(0.55 * Wb, 4 * t);
    const double tw = std::max(0.9 * t, 0.08 * Wb);
    const Fittings f = fittings(s, Wb);
    const double x0 = startFittings(s, f, out.parts);
    // The thumb piece (outside the box) and the tongue (inside it): a strip folded back on itself, the upper leaf
    // springing up with a catch that shows in the box's window.
    const double thumb = 0.2 * Lb;
    const double tx0 = x0 - 0.3 * f.de, tx1 = tx0 + thumb;
    const double gapIn = 0.15 * t;
    const double hx0 = tx1 + gapIn;  // the box's mouth
    const double inW = Wb - 2 * tw, inH = Hb - 2 * tw;
    const double tt = std::max(0.6 * t, 0.22 * inH);  // the strip's thickness
    const double tongueW = inW - 2 * gapIn;
    const double zLo = -0.5 * inH + 0.05 * t;
    const double leafEnd = hx0 + 0.35 * Lb;  // where the catch sits (under the window)
    const double far = hx0 + Lb - tw - gapIn;
    {
        add(out.parts, "thumb", box(tx0, tx1, -0.5 * Wb, 0.5 * Wb, -0.5 * Hb, 0.5 * Hb));
        // A lip to push on, on top of the thumb piece.
        add(out.parts, "thumb", box(tx0 + 0.25 * thumb, tx1 - 0.1 * thumb, -0.3 * Wb, 0.3 * Wb, 0.5 * Hb - 0.1 * t, 0.5 * Hb + 0.9 * t));
        const double zTop = 0.5 * inH - 0.05 * t;
        const double fold = 0.15 * inH;  // the gap inside the fold
        // Round the strip's section: the lower plate, up round the fold, the upper leaf back to the catch, and under
        // the leaf back down to the top of the lower plate.
        const std::vector<ON_2dPoint> xz = {
            ON_2dPoint(tx1 - 0.2 * thumb, zLo),           ON_2dPoint(far, zLo),
            ON_2dPoint(far, zLo + 2 * tt + fold),         ON_2dPoint(leafEnd + 0.06 * Lb, zTop),
            ON_2dPoint(leafEnd, zTop + tw + 0.3 * t),     ON_2dPoint(leafEnd - 0.05 * Lb, zTop + tw + 0.3 * t),
            ON_2dPoint(leafEnd - 0.05 * Lb, zTop - tt),   ON_2dPoint(far - tt, zLo + tt + fold),
            ON_2dPoint(far - tt, zLo + tt),               ON_2dPoint(tx1 - 0.2 * thumb, zLo + tt),
        };
        add(out.parts, "tongue", profileAcross(xz, tongueW, s.tol));
    }
    // The box (the mate): hollow, open at the mouth, a window on top for the catch.
    {
        auto housing = box(hx0, hx0 + Lb, -0.5 * Wb, 0.5 * Wb, -0.5 * Hb, 0.5 * Hb);
        auto inside = box(hx0 - t, hx0 + Lb - tw, -0.5 * inW, 0.5 * inW, -0.5 * inH, 0.5 * inH);
        auto window = box(leafEnd - 0.09 * Lb, leafEnd + 0.03 * Lb, -0.3 * inW, 0.3 * inW, 0, 0.5 * Hb + t);
        housing = cut(std::move(housing), inside.get(), s.tol);
        housing = cut(std::move(housing), window.get(), s.tol);
        add(out.mate, "box", std::move(housing));
    }
    out.length = endFittings(s, f, hx0 + Lb, out.mate);
    if (s.open) {
        // The box pulled off the tongue.
        moveAll(out.mate, ON_3dVector(Lb * 1.05, 0, 0));
        out.length += Lb * 1.05;
    }
    out.checks.push_back("the tongue is " + fmt(gapIn) + " clear of the box each side and the catch stands " + fmt(tw + 0.3 * t) + " up into its window");
    out.sizes = "box " + fmt(Lb) + " x " + fmt(Wb) + " x " + fmt(Hb) + " (" + fmt(tw) + " walls); thumb piece " + fmt(thumb);
}

}  // namespace

const std::vector<std::string>& claspKindNames()
{
    static const std::vector<std::string> n{"Lobster", "SpringRing", "Toggle", "Box"};
    return n;
}
std::optional<ClaspKind> claspKindNamed(const std::string& text)
{
    const int i = jn::namedIndex(text, claspKindNames());
    if (i < 0) return std::nullopt;
    return ClaspKind(i);
}

double claspSizeFor(ClaspKind k, double W, double minWall)
{
    // The thinnest metal never makes a clasp smaller than it can be made; but a big chain's least wall must not make
    // its clasp huge either (a quarter of the chain's width at most counts).
    const double t = std::min(minWall, 0.25 * W);
    switch (k) {
    case ClaspKind::Lobster: return std::max(4.6 * W + 2 * t, 16 * t);
    case ClaspKind::SpringRing: return std::max(2 * W + 4 * t, 10 * t);
    case ClaspKind::Toggle: return std::max(4.5 * W + 6 * t, 20 * t);
    case ClaspKind::Box: return std::max(2.4 * std::max(1.3 * W + 2 * t, 6 * t), 12 * t);
    }
    return W;
}

Clasp makeClasp(const ClaspSet& s)
{
    Clasp out;
    if (!(s.chainWidth > 0)) return out.why = "The chain's width must be above 0.", std::move(out);
    out.size = s.size > 0 ? s.size : claspSizeFor(s.kind, s.chainWidth, s.minWall);
    switch (s.kind) {
    case ClaspKind::Lobster: lobster(s, out); break;
    case ClaspKind::SpringRing: springRing(s, out); break;
    case ClaspKind::Toggle: toggle(s, out); break;
    case ClaspKind::Box: boxClasp(s, out); break;
    }
    if (out.parts.empty() && out.mate.empty()) out.why = "No clasp could be made.";
    for (const auto& p : out.parts)
        if (!p.brep) out.why = "A part of the clasp could not be made.";
    return out;
}

}  // namespace dn::clasps
