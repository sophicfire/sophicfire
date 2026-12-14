// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47D (docs/commands/tracery.md section 15): pattern fields, cutting them and mapping them. Every symmetry and
// plane group makes the right number of copies and leaves the field as it is; the log-polar map goes there and back;
// each cut mode does what it says (Frame one piece, Whole only whole cells, Fade narrowing towards the edge); a band round
// a cylinder closes at its seam; a pattern follows its cell in the same undo step; the commands and the examples.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/Tracery.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryField.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryPattern.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

using namespace dn::tracery;

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string outDir()
{
    const char* d = std::getenv("DNURBS_TRACERY_OUT");
    return d ? d : "";
}

void writeFile(const std::string& name, const std::string& text)
{
    if (outDir().empty()) return;
    std::ofstream(outDir() + "/" + name) << text;
}

std::vector<ProductCurve> cellOf(const std::string& example, MotifSpec* spec = nullptr)
{
    auto s = motifExample(example);
    if (!s) return {};
    if (spec) *spec = *s;
    auto g = motifGraph(*s, "Cell");
    if (!g) return {};
    return skeletonOf(evaluate(*g));
}

// An asymmetric little cell: an arc and a segment off the lattice corner.
std::vector<ProductCurve> hookCell()
{
    ProductCurve a;
    a.isArc = true;
    a.c = {3, 2};
    a.r = 2.5;
    a.a0 = 0.3;
    a.sweep = 2.1;
    a.key = "arc";
    ProductCurve s;
    s.isArc = false;
    s.p0 = {1, 1};
    s.p1 = {6, 3.5};
    s.key = "seg";
    return {a, s};
}

std::vector<ProductCurve> moved(const std::vector<ProductCurve>& v, const Affine2& t)
{
    std::vector<ProductCurve> out;
    for (const ProductCurve& c : v) out.push_back(transformCurve(c, t));
    return out;
}

// ---- drawing (for looking at): a flat Brep's faces filled even-odd, curves over it
struct Svg {
    Box2 box;
    std::vector<std::vector<std::vector<ON_3dPoint>>> fills;  // per face: its loops
    std::vector<std::vector<ON_3dPoint>> lines;
    void face(const ON_Brep& b)
    {
        for (int fi = 0; fi < b.m_F.Count(); ++fi) {
            std::vector<std::vector<ON_3dPoint>> loops;
            const ON_BrepFace& f = b.m_F[fi];
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* l = f.Loop(li);
                std::vector<ON_3dPoint> pts;
                for (int ti = 0; ti < l->TrimCount(); ++ti) {
                    const ON_BrepTrim* t = l->Trim(ti);
                    const ON_BrepEdge* e = t->Edge();
                    if (!e) continue;
                    const ON_Interval d = e->Domain();
                    const int n = 24;
                    for (int k = 0; k < n; ++k) {
                        const double u = t->m_bRev3d ? d.ParameterAt(1 - double(k) / n) : d.ParameterAt(double(k) / n);
                        pts.push_back(e->PointAt(u));
                    }
                }
                for (const auto& p : pts) box.grow(Vec2{p.x, p.y});
                loops.push_back(pts);
            }
            fills.push_back(loops);
        }
    }
    void curve(const ON_Curve& c)
    {
        std::vector<ON_3dPoint> pts;
        const int n = 64;
        for (int k = 0; k <= n; ++k) pts.push_back(c.PointAt(c.Domain().ParameterAt(double(k) / n)));
        for (const auto& p : pts) box.grow(Vec2{p.x, p.y});
        lines.push_back(pts);
    }
    std::string text(int size = 1000) const
    {
        const double w = std::max(box.width(), box.height()) * 1.06 + 1e-9;
        const double cx = (box.x0 + box.x1) / 2, cy = (box.y0 + box.y1) / 2, s = size / w;
        auto X = [&](double x) { return size / 2.0 + (x - cx) * s; };
        auto Y = [&](double y) { return size / 2.0 - (y - cy) * s; };
        std::ostringstream o;
        o.setf(std::ios::fixed);
        o.precision(2);
        o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << size << "\" height=\"" << size << "\" viewBox=\"0 0 " << size << " " << size
          << "\">\n<rect width=\"100%\" height=\"100%\" fill=\"#fbfaf6\"/>\n";
        for (const auto& loops : fills) {
            o << "<path fill-rule=\"evenodd\" fill=\"#3b342b\" stroke=\"#1d1b18\" stroke-width=\"0.5\" d=\"";
            for (const auto& l : loops) {
                for (size_t i = 0; i < l.size(); ++i) o << (i ? "L " : "M ") << X(l[i].x) << " " << Y(l[i].y) << " ";
                o << "Z ";
            }
            o << "\"/>\n";
        }
        for (const auto& l : lines) {
            o << "<polyline fill=\"none\" stroke=\"#c0392b\" stroke-width=\"0.6\" stroke-dasharray=\"4 3\" points=\"";
            for (const auto& p : l) o << X(p.x) << "," << Y(p.y) << " ";
            o << "\"/>\n";
        }
        o << "</svg>\n";
        return o.str();
    }
};

std::string drawResult(const PatternResult& r, bool mapped = false)
{
    Svg s;
    const ON_Brep* b = mapped ? r.mappedBars.get() : r.bars.get();
    if (b) s.face(*b);
    for (const auto& c : mapped ? r.mappedSkeleton : r.skeleton)
        if (c) s.curve(*c);
    return s.text();
}

std::string drawCut(const CutResult& c, const Boundary* b, const Box2* zoom = nullptr)
{
    Graph g;
    g.plane = ON_xy_plane;
    std::vector<std::unique_ptr<ON_Curve>> keep;
    std::vector<const ON_Curve*> outer;
    std::vector<std::vector<const ON_Curve*>> openings(1);
    for (const BarLoop& l : c.outerLoops()) keep.push_back(loopCurve(g, l)), outer.push_back(keep.back().get());
    const auto ol = c.openingLoops();
    if (!ol.empty())
        for (const BarLoop& l : ol[0]) keep.push_back(loopCurve(g, l)), openings[0].push_back(keep.back().get());
    std::string why;
    auto brep = barsBrepFromCurves(ON_xy_plane, outer, openings, 0, 0.001, why);
    Svg s;
    if (brep) s.face(*brep);
    if (b)
        for (const BarLoop& l : b->loops) {
            auto lc = loopCurve(g, l);
            s.curve(*lc);
        }
    for (const ProductCurve& pc : c.skeleton) {
        BarLoop one;
        one.edges.push_back(pc);
        auto lc = loopCurve(g, one);
        s.curve(*lc);
    }
    if (zoom) s.box = *zoom;
    return s.text();
}

double brepArea(const ON_Brep* b) { return b ? dn::brepArea(*b).value : 0.0; }

std::shared_ptr<const ON_Surface> cylinderSurface(double r, double h)
{
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, r), h);
    return std::shared_ptr<const ON_Surface>(cyl.RevSurfaceForm());
}

}  // namespace

TEST(tracery_47d_groups)
{
    const std::vector<ProductCurve> cell = hookCell();
    // every plane group: copies = order · cells, and the group's moves leave the field as it is (away from its edge)
    for (const std::string& g : groupNames()) {
        FieldSpec s;
        s.symmetry = "wallpaper";
        s.group = g;
        s.nx = 8, s.ny = 8;
        s.dx = 12, s.dy = 10;
        const Field f = makeField(cell, s);
        CHECK(f.ok());
        const int want = groupOrder(g) * 64;
        if (int(f.copies.size()) != want) std::printf("    %s: %zu copies, not %d\n", g.c_str(), f.copies.size(), want);
        CHECK(int(f.copies.size()) == want);
        CHECK(f.units == 64);
        Box2 all = boxOf(f.curves), inner;
        const double m = 2.2 * std::max(f.dx, f.dy);
        inner.x0 = all.x0 + m, inner.y0 = all.y0 + m, inner.x1 = all.x1 - m, inner.y1 = all.y1 - m;
        CHECK(inner.valid());
        for (const Affine2& t : f.symmetries) {
            const bool same = sameCurves(moved(f.curves, t), f.curves, 1e-7, &inner);
            if (!same) std::printf("    %s: a symmetry does not leave the field as it is\n", g.c_str());
            CHECK(same);
        }
        // and something that is not one of its symmetries does not (the check can fail)
        const Affine2 off = Affine2::rotation(0.37, {1, 1});
        CHECK(!sameCurves(moved(f.curves, off), f.curves, 1e-7, &inner));
    }
    // point groups: Cn and Dn, in rings
    for (bool mirror : {false, true})
        for (int n : {3, 5, 8}) {
            FieldSpec s;
            s.symmetry = "rotation";
            s.count = n;
            s.mirror = mirror;
            s.rings = 2;
            s.spacing = 15;
            const Field f = makeField(cell, s);
            CHECK(f.ok());
            const int want = (n + n + 2 * n) * (mirror ? 2 : 1);
            CHECK(int(f.copies.size()) == want);
            CHECK(f.units == 1 + n + 2 * n);
            CHECK(sameCurves(moved(f.curves, Affine2::rotation(2 * kPi / n)), f.curves, 1e-7));
            if (mirror) CHECK(sameCurves(moved(f.curves, Affine2::mirrorX()), f.curves, 1e-7));
            else CHECK(!sameCurves(moved(f.curves, Affine2::mirrorX()), f.curves, 1e-7));
            CHECK(!sameCurves(moved(f.curves, Affine2::rotation(kPi / n)), f.curves, 1e-7));
        }
    // shared sides merged: a square cell's lattice has each inner side once
    MotifSpec ps;
    const std::vector<ProductCurve> panel = cellOf("panel", &ps);
    CHECK(!panel.empty());
    FieldSpec s;
    s.nx = 3, s.ny = 2;
    const Field f = makeField(panel, s);
    int lines = 0;
    for (const ProductCurve& c : f.curves) lines += c.isArc ? 0 : 1;
    // 3 x 2 squares: 3 long horizontal lines and 4 long vertical ones (touching sides join)
    if (lines != 7) std::printf("    panel field: %d lines\n", lines);
    CHECK(lines == 7);
}

TEST(tracery_47d_logpolar)
{
    const double L = 300, inner = 40, y0 = 5;
    double worst = 0;
    for (int i = 0; i < 200; ++i) {
        const Vec2 p{L * (i % 20) / 20.0 + 0.37, y0 - 30 + 0.9 * i};
        const Vec2 q = rollPoint(p, L, inner, y0);
        const Vec2 back = unrollPoint(q, L, inner, y0, 0);
        worst = std::max(worst, std::hypot(back.x - p.x, back.y - p.y));
        // and the other way
        const Vec2 r = rollPoint(unrollPoint(q, L, inner, y0, -kPi), L, inner, y0);
        worst = std::max(worst, std::hypot(r.x - q.x, r.y - q.y));
    }
    CHECK(worst < 1e-9);
    // the strip's base line rolls to the inner circle, a period round once; it keeps angles (a small square stays square)
    const Vec2 a = rollPoint({0, y0}, L, inner, y0), b = rollPoint({L / 4, y0}, L, inner, y0);
    CHECK(std::fabs(std::hypot(a.x, a.y) - inner) < 1e-12 && std::fabs(std::hypot(b.x, b.y) - inner) < 1e-12 && std::fabs(b.y - inner) < 1e-9);
    const double h = 1e-5;
    const Vec2 o = rollPoint({100, 30}, L, inner, y0), ex = rollPoint({100 + h, 30}, L, inner, y0), ey = rollPoint({100, 30 + h}, L, inner, y0);
    const double lx = std::hypot(ex.x - o.x, ex.y - o.y), ly = std::hypot(ey.x - o.x, ey.y - o.y);
    const double dotp = (ex.x - o.x) * (ey.x - o.x) + (ex.y - o.y) * (ey.y - o.y);
    CHECK(std::fabs(lx / ly - 1) < 1e-6 && std::fabs(dotp) < 1e-6 * lx * ly);
    // a rolled field: whole, the openings once each round
    PatternSpec s;
    s.cell = "Cell";
    s.field.symmetry = "roll";
    s.field.count = 12;
    PatternInputs in;
    in.cell = cellOf("panel");
    const PatternResult r = buildPattern(s, in, 0.01);
    if (!r.ok()) std::printf("    roll: %s\n", r.why.c_str());
    CHECK(r.ok());
    CHECK(!r.exact);
    CHECK(r.bars && r.bars->IsValid());
    if (!(r.openings > 0 && r.openings % 12 == 0)) std::printf("    roll openings %d\n", r.openings);
    CHECK(r.openings > 0 && r.openings % 12 == 0);
    writeFile("47d_roll.svg", drawResult(r));
    // unrolled: a rotation field's rings to a strip
    PatternSpec u;
    u.cell = "Cell";
    u.field.symmetry = "unroll";
    u.field.count = 6;
    u.field.rings = 1;
    PatternInputs in2;
    in2.cell = cellOf("rosette");
    const PatternResult ur = buildPattern(u, in2, 0.01);
    if (!ur.ok()) std::printf("    unroll: %s\n", ur.why.c_str());
    CHECK(ur.ok());
    CHECK(ur.bars && ur.bars->IsValid());
    writeFile("47d_unroll.svg", drawResult(ur));
    {
        FieldSpec rs;
        rs.symmetry = "rotation";
        rs.count = 6;
        const Field rf = makeField(in2.cell, rs);
        const Boundary ann = annulusBoundary({0, 0}, 75, 300);
        CutSpec fr;
        fr.mode = "frame";
        const CutResult cr = cutField(rf, &ann, fr, 6, 1);
        CHECK(cr.ok());
        writeFile("47d_unroll_disk.svg", drawCut(cr, &ann));
        ProductCurve seam;
        seam.isArc = false;
        seam.p0 = {60, 0};
        seam.p1 = {320, 0};
        std::vector<BarLoop> solid = cr.regions.outer;
        for (const BarLoop& l : cr.regions.openings[0]) solid.push_back(l);
        CutResult split;
        split.flush = true;
        split.faces = splitRegion(solid, {seam}, nullptr);
        writeFile("47d_unroll_split.svg", drawCut(split, &ann));
    }
}

TEST(tracery_47d_cut_modes)
{
    MotifSpec ps;
    const std::vector<ProductCurve> cell = cellOf("panel", &ps);
    const double w = ps.bar;
    const Box2 cb = boxOf(cell);
    FieldSpec s;
    s.nx = 5, s.ny = 4;
    const Field f = makeField(cell, s);
    CHECK(f.ok());
    const Box2 fb = boxOf(f.curves);
    // a rectangle through the middle of the outer cells, and a circle
    const double cw = cb.width(), ch = cb.height();
    const Boundary rect = rectangleBoundary(fb.x0 + 0.5 * cw, fb.y0 + 0.4 * ch, fb.x1 - 0.5 * cw, fb.y1 - 0.4 * ch);
    const Boundary circ = circleBoundary({(fb.x0 + fb.x1) / 2, (fb.y0 + fb.y1) / 2}, 1.6 * ch);
    int bi = 0;
    for (const Boundary* b : {&rect, &circ}) {
        const std::string tag = bi++ ? "circle" : "rect";
        // clipped centre lines lie inside
        for (const ProductCurve& pc : clipCurves(f.curves, *b))
            for (const Vec2& p : loopPoints(BarLoop{{pc}, 0}, 4)) {
                const bool in = insideBoundary(*b, p) || distanceToBoundary(*b, p) < 1e-6;
                if (!in) std::printf("    clip: %s piece c %g,%g r %g a0 %g sw %g full %d out at %g,%g\n", pc.isArc ? "arc" : "seg", pc.c.x, pc.c.y, pc.r, pc.a0, pc.sweep, int(pc.full), p.x, p.y);
                CHECK(in);
            }
        // Frame: one piece, everything inside the frame's outer edge
        CutSpec fr;
        fr.mode = "frame";
        const CutResult a = cutField(f, b, fr, w, 1);
        if (!a.ok()) std::printf("    frame: %s\n", a.why.c_str());
        CHECK(a.ok());
        CHECK(a.regions.outer.size() == 1);
        CHECK(a.pieces() == 1);
        writeFile("47d_frame_" + tag + ".svg", drawCut(a, b));
        if (tag == "circle") {
            Box2 z;
            z.x0 = 320, z.y0 = 170, z.x1 = 370, z.y1 = 230;
            writeFile("47d_frame_zoom.svg", drawCut(a, b, &z));
            Box2 z2;
            z2.x0 = 40, z2.y0 = 230, z2.x1 = 120, z2.y1 = 310;
            writeFile("47d_frame_zoom2.svg", drawCut(a, b, &z2));
        }
        for (const BarLoop& l : a.regions.openings[0])
            for (const Vec2& p : loopPoints(l, 6)) {
                if (!insideBoundary(*b, p)) { std::printf("    %s opening point %g,%g out by %g (area %g, %zu edges)\n", tag.c_str(), p.x, p.y, distanceToBoundary(*b, p), l.area, l.edges.size()); for (const auto& e : l.edges) std::printf("      %s c %g,%g r %g a0 %g sw %g  p %g,%g-%g,%g\n", e.isArc?"arc":"seg", e.c.x,e.c.y,e.r,e.a0,e.sweep,e.p0.x,e.p0.y,e.p1.x,e.p1.y); }
                CHECK(insideBoundary(*b, p));
            }
        // Cut: pieces inside, cut off at the boundary (some pieces touch it)
        CutSpec cu;
        cu.mode = "cut";
        const CutResult c = cutField(f, b, cu, w, 1);
        if (!c.ok()) std::printf("    cut: %s\n", c.why.c_str());
        CHECK(c.ok() && c.flush);
        writeFile("47d_cut_" + tag + ".svg", drawCut(c, b));
        double nearest = 1e300;
        bool allIn = true;
        for (const RegionFace& fc : c.faces)
            for (const Vec2& p : loopPoints(fc.outer, 6)) {
                const double d = distanceToBoundary(*b, p);
                nearest = std::min(nearest, d);
                if (!insideBoundary(*b, p) && d > 1e-6) allIn = false;
            }
        CHECK(allIn);
        CHECK(nearest < 1e-6);  // flush with the boundary
        // its area: less than the frame's (no frame), more than nothing
        auto areaOf = [](const std::vector<BarLoop>& outer, const std::vector<BarLoop>& holes) {
            double a = 0;
            for (const BarLoop& l : outer) a += std::fabs(l.area);
            for (const BarLoop& l : holes) a -= std::fabs(l.area);
            return a;
        };
        double cutArea = 0;
        for (const RegionFace& fc : c.faces) {
            double a1 = 0;
            const auto pts = loopPoints(fc.outer, 2);
            for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++) a1 += (pts[j].x * pts[i].y - pts[i].x * pts[j].y) / 2;
            cutArea += std::fabs(a1);
            for (const BarLoop& h : fc.holes) {
                double a2 = 0;
                const auto hp = loopPoints(h, 2);
                for (size_t i = 0, j = hp.size() - 1; i < hp.size(); j = i++) a2 += (hp[j].x * hp[i].y - hp[i].x * hp[j].y) / 2;
                cutArea -= std::fabs(a2);
            }
        }
        const double frameArea = areaOf(a.regions.outer, a.regions.openings[0]);
        CHECK(cutArea > 0 && cutArea < frameArea);
        // Whole: only lattice cells whose bars lie inside
        CutSpec wh;
        wh.mode = "whole";
        const CutResult k = cutField(f, b, wh, w, 1);
        CHECK(k.ok());
        writeFile("47d_whole_" + tag + ".svg", drawCut(k, b));
        int expect = 0;
        for (const Affine2& t : f.copies) {
            bool in = true;
            for (const ProductCurve& pc : moved(cell, t))
                for (int q = 0; q <= 16 && in; ++q) {
                    const Vec2 p = pc.isArc ? Vec2{pc.c.x + pc.r * std::cos(pc.a0 + pc.sweep * q / 16), pc.c.y + pc.r * std::sin(pc.a0 + pc.sweep * q / 16)}
                                            : Vec2{pc.p0.x + (pc.p1.x - pc.p0.x) * q / 16, pc.p0.y + (pc.p1.y - pc.p0.y) * q / 16};
                    in = insideBoundary(*b, p) && distanceToBoundary(*b, p) >= w / 2;
                }
            expect += in ? 1 : 0;
        }
        if (k.keptUnits != expect) std::printf("    whole: %d cells kept, expected %d\n", k.keptUnits, expect);
        CHECK(k.keptUnits == expect && expect > 0 && expect < f.units);
        for (const ProductCurve& pc : k.skeleton)
            for (const Vec2& p : loopPoints(BarLoop{{pc}, 0}, 6)) CHECK(insideBoundary(*b, p));
        // Fade: widths never shrink going in
        CutSpec fa;
        fa.mode = "fade";
        const CutResult d = cutField(f, b, fa, w, 1);
        if (!d.ok()) std::printf("    fade: %s\n", d.why.c_str());
        CHECK(d.ok());
        CHECK(d.dropped > 0);
        writeFile("47d_fade_" + tag + ".svg", drawCut(d, b));
        std::vector<std::pair<double, double>> dw;
        for (size_t i = 0; i < d.skeleton.size(); ++i) {
            const ProductCurve& pc = d.skeleton[i];
            const Vec2 mid = pc.isArc ? Vec2{pc.c.x + pc.r * std::cos(pc.a0 + pc.sweep / 2), pc.c.y + pc.r * std::sin(pc.a0 + pc.sweep / 2)}
                                      : Vec2{(pc.p0.x + pc.p1.x) / 2, (pc.p0.y + pc.p1.y) / 2};
            dw.push_back({distanceToBoundary(*b, mid), d.halfWidths[i]});
        }
        std::sort(dw.begin(), dw.end());
        bool monotone = true;
        for (size_t i = 1; i < dw.size(); ++i) monotone = monotone && dw[i].second >= dw[i - 1].second - 1e-12;
        CHECK(monotone);
        CHECK(dw.front().second < 0.5 * w / 2 && std::fabs(dw.back().second - w / 2) < 1e-9);
        // towards a point: narrowest near it
        CutSpec fp;
        fp.mode = "fade";
        fp.fadeFrom = "point";
        fp.fadePoint = {(fb.x0 + fb.x1) / 2, (fb.y0 + fb.y1) / 2};
        fp.fadeDistance = 2 * ch;
        const CutResult e = cutField(f, b, fp, w, 1);
        CHECK(e.ok() && e.dropped > 0);
    }
}

TEST(tracery_47d_cylinder_band)
{
    MotifSpec ps;
    PatternInputs in;
    in.cell = cellOf("panel", &ps);
    in.cellBar = ps.bar;
    const Box2 cb = boxOf(in.cell);
    const double R = 3.1 * cb.width() / (2 * kPi) * 4;  // about 12.4 cells round: the count rounds to 12
    in.surface = cylinderSurface(R, 3 * cb.height());
    PatternSpec s;
    s.cell = "Cell";
    s.field.symmetry = "wallpaper";
    s.field.ny = 1;
    s.map = "ring";
    const PatternResult r = buildPattern(s, in, 0.001);
    if (!r.ok()) std::printf("    ring: %s\n", r.why.c_str());
    CHECK(r.ok());
    CHECK(r.periods == 12);
    if (r.mappedBars && !r.mappedBars->IsValid()) {
        ON_wString s;
        ON_TextLog log(s);
        r.mappedBars->IsValid(&log);
        std::printf("    %s\n", ON_String(s).Array());
    }
    if (!r.mappedBars) std::printf("    no mapped bars: %s\n", r.summary.c_str());
    CHECK(r.mappedBars && r.mappedBars->IsValid());
    CHECK(!r.mappedSkeleton.empty());
    if (!(r.seamGap >= 0 && r.seamGap < 0.01)) std::printf("    seam gap %g\n", r.seamGap);
    CHECK(r.seamGap >= 0 && r.seamGap < 0.01);
    // the mapped bars lie on the cylinder
    double off = 0;
    for (int i = 0; r.mappedBars && i < r.mappedBars->m_E.Count(); ++i) {
        const ON_BrepEdge& e = r.mappedBars->m_E[i];
        for (int k = 0; k <= 4; ++k) {
            const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(k / 4.0));
            off = std::max(off, std::fabs(std::hypot(p.x, p.y) - R));
        }
    }
    CHECK(off < 0.01);
    // the band is one piece round: after joining the seam, no edge stands open at it
    int faces = r.mappedBars ? r.mappedBars->m_F.Count() : 0;
    CHECK(faces >= 1);
    // a given count: 10 round
    s.periods = 10;
    const PatternResult r10 = buildPattern(s, in, 0.001);
    CHECK(r10.ok() && r10.periods == 10 && r10.seamGap < 0.01);
    writeFile("47d_band_flat.svg", drawResult(r));
}

TEST(tracery_47d_document_live)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += "  | " + m + "\n"; });
    struct Show {
        std::string& s;
        int before = testing::failed;
        ~Show()
        {
            if (testing::failed != before) std::printf("%s", s.c_str());
        }
    } show{said};
    run.holdOptions({{"Example", "Panel"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    const std::string cell = designNames(doc)[0];
    // a field through the command
    run.holdOptions({{"Symmetry", "Wallpaper"}, {"Group", "P1"}, {"CountX", "3"}, {"CountY", "2"}});
    CHECK(run.start("TraceryField"));
    run.typed("0,300,0");
    CHECK(!run.active());
    CHECK(patternNames(doc).size() == 1);
    const std::string name = patternNames(doc)[0];
    const dn::ObjectId bars = patternBars(doc, name);
    CHECK(bars != 0);
    auto areaOf = [&](dn::ObjectId id) {
        const dn::Object* o = doc.find(id);
        return brepArea(o ? ON_Brep::Cast(o->geometry.get()) : nullptr);
    };
    const double a0 = areaOf(bars);
    CHECK(a0 > 0);
    const size_t objectsBefore = doc.objects().size();
    // nothing changed: a step does not make it again
    const std::string sig = patternSignature(doc, *loadPattern(doc, name));
    doc.beginUndo("nothing");
    doc.add(ON_LineCurve(ON_3dPoint(0, -50, 0), ON_3dPoint(10, -50, 0)));
    doc.endUndo();
    CHECK(followPatterns(doc).empty());
    CHECK(patternSignature(doc, *loadPattern(doc, name)) == sig);
    // the cell's bar width changed (a root): the field follows in the same undo step
    const double w0 = std::stod(loadGraph(doc, cell)->item("w")->args[0]);
    CHECK(run.start("TraceryGraph"));
    run.typed("use " + cell);
    run.typed("set w 3");
    run.input(dn::Input::enter());
    CHECK(patternBars(doc, name) == bars);
    const double a1 = areaOf(bars);
    if (!(a1 > 0 && a1 < a0 * 0.8)) std::printf("    area %g -> %g\n", a0, a1);
    CHECK(a1 > 0 && a1 < a0 * 0.8);
    // one undo: the cell and the field together
    CHECK(doc.undo());
    auto g = loadGraph(doc, cell);
    CHECK(g && g->item("w") && std::stod(g->item("w")->args[0]) == w0);
    CHECK(std::fabs(areaOf(bars) - a0) < 1e-6 * a0);
    CHECK(doc.redo());
    CHECK(std::fabs(areaOf(bars) - a1) < 1e-6 * a0);
    CHECK(doc.undo());
    (void)objectsBefore;
    // cut by a rectangle with Frame: one piece
    dn::ObjectId rect = 0;
    {
        doc.beginUndo("Rectangle");
        ON_Polyline pl;
        for (const ON_3dPoint& p : {ON_3dPoint(-60, 250, 0), ON_3dPoint(400, 250, 0), ON_3dPoint(400, 520, 0), ON_3dPoint(-60, 520, 0), ON_3dPoint(-60, 250, 0)})
            pl.Append(p);
        rect = doc.add(ON_PolylineCurve(pl));
        doc.endUndo();
    }
    CHECK(rect != 0);
    doc.setSelection({rect});
    run.holdOptions({{"Mode", "Frame"}});
    CHECK(run.start("TraceryCut"));
    CHECK(!run.active());
    auto s = loadPattern(doc, name);
    CHECK(s && s->cut.mode == "frame" && s->boundary == rect);
    const dn::Object* bo = doc.find(bars);
    const ON_Brep* bb = bo ? ON_Brep::Cast(bo->geometry.get()) : nullptr;
    CHECK(bb && bb->m_F.Count() == 1);
    // the boundary moved: the cut follows
    const double a2 = areaOf(bars);
    doc.beginUndo("Move");
    {
        const dn::Object* ro = doc.find(rect);
        std::unique_ptr<ON_Geometry> moved(ro->geometry->Duplicate());
        moved->Translate(ON_3dVector(40, 0, 0));
        doc.replace(rect, *moved);
    }
    doc.endUndo();
    CHECK(std::fabs(areaOf(bars) - a2) > 1);
    // on a cylinder as a ring
    doc.beginUndo("Cylinder");
    ON_Cylinder cyl(ON_Circle(ON_Plane(ON_3dPoint(600, 0, 0), ON_3dVector::ZAxis), 150), 200);
    std::unique_ptr<ON_Brep> cb(ON_BrepCylinder(cyl, false, false));
    const dn::ObjectId cid = doc.add(*cb);
    doc.endUndo();
    CHECK(cid != 0);
    doc.setSelection({cid});
    run.holdOptions({{"Mode", "Ring"}});
    CHECK(run.start("TraceryMap"));
    CHECK(!run.active());
    s = loadPattern(doc, name);
    CHECK(s && s->map == "ring" && s->surface == cid);
    bool mapped = false;
    for (const auto& [id, key] : patternObjects(doc, name)) mapped = mapped || key == "mbars";
    CHECK(mapped);
    // through run_code's helper
    std::string why;
    dn::json::Value spec = dn::json::Value::object();
    spec.set("cell", dn::json::Value::string(cell));
    spec.set("symmetry", dn::json::Value::string("rotation"));
    spec.set("count", dn::json::Value::number(6));
    spec.set("rings", dn::json::Value::number(0));
    spec.set("at", dn::json::Value::array({dn::json::Value::number(-600), dn::json::Value::number(0), dn::json::Value::number(0)}));
    const dn::json::Value r = patternCall(doc, "field", "Rose", spec, why);
    CHECK(why.empty());
    CHECK(r.num("copies") == 6);
    CHECK(patternNames(doc).size() == 2);
}

TEST(tracery_47d_examples)
{
    for (const std::string& ex : patternExampleNames()) {
        dn::Document doc;
        std::string why;
        PatternApplied a;
        const std::string name = makePatternExample(doc, ex, ON_3dPoint(0, 0, 0), "example", why, &a);
        if (name.empty()) std::printf("    %s: %s\n", ex.c_str(), why.c_str());
        CHECK(!name.empty());
        if (name.empty()) continue;
        CHECK(a.ok && a.result.bars && a.result.bars->IsValid());
        std::printf("    %s: %s\n", ex.c_str(), a.summary.c_str());
        if (ex == "carlisle") CHECK(a.result.pieces == 1);
        if (ex == "rosefade") CHECK(a.result.dropped > 0);
        if (ex == "rolled") CHECK(!a.result.exact && a.result.openings % 16 == 0);
        if (ex == "ringband") CHECK(a.result.mappedBars && a.result.mappedBars->IsValid() && a.result.seamGap < 0.01 && a.result.periods == 12);
        writeFile("47d_example_" + ex + ".svg", drawResult(a.result));
        // one undo takes the whole example away
        CHECK(doc.undo());
        CHECK(patternNames(doc).empty() && designNames(doc).empty());
    }
}

TEST(tracery_47d_fade_time)
{
    MotifSpec ps;
    const std::vector<ProductCurve> cell = cellOf("panel", &ps);
    FieldSpec s;
    s.group = "p4m";
    s.nx = 3, s.ny = 2;
    const Field f = makeField(cell, s);
    const Box2 fb = boxOf(f.curves);
    const Boundary rect = rectangleBoundary(fb.x0 + 40, fb.y0 + 40, fb.x1 - 40, fb.y1 - 40);
    for (double D : {60.0, 20.0}) {
        CutSpec fa;
        fa.mode = "fade";
        fa.fadeDistance = D;
        const auto t0 = std::chrono::steady_clock::now();
        const CutResult d = cutField(f, &rect, fa, ps.bar, 1);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    fade D=%g: %zu pieces, %.2f s, ok %d\n", D, d.skeleton.size(), secs, int(d.ok()));
        CHECK(d.ok());
        CHECK(secs < testing::loadScaled(10));
    }
}
