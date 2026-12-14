// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F: a whole chain with its clasp, and the defaults per scale. See core/ChainPieces.h.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/ChainPieces.h"
#include "core/CurveMath.h"
#include "core/Scales.h"

namespace dn::chainpieces {

namespace jn = dn::jewelnodes;
namespace cl = dn::clasps;

namespace {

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

}  // namespace

Defaults defaultsFor(const scales::Scale& s, double k)
{
    Defaults d;
    if (s.id == "Product") {
        d.chainWidth = 6, d.chainLength = 300, d.clasp = "Lobster";
        d.letterHeight = 30, d.letterThickness = 3, d.minStroke = 1.5, d.minCounter = 1.2, d.minGap = 1.0;
        d.engraveStroke = 0.4, d.engraveDepth = 0.5, d.raise = 1.0;
        d.ringInner = 45, d.ringWidth = 30, d.ringThickness = 3, d.ringLetter = 12;
    } else if (s.id == "Sculpture") {
        d.chainWidth = 40, d.chainLength = 3000, d.clasp = "None";
        d.letterHeight = 300, d.letterThickness = 30, d.minStroke = 5, d.minCounter = 5, d.minGap = 4;
        d.engraveStroke = 2, d.engraveDepth = 4, d.raise = 8;
        d.ringInner = 600, d.ringWidth = 300, d.ringThickness = 40, d.ringLetter = 150;
    } else if (s.id == "Architecture") {
        // A bollard chain: links about 60 mm across of 16 mm bar; letters for a sign.
        d.chainWidth = 0.06, d.chainLength = 3.0, d.clasp = "None";
        d.letterHeight = 0.6, d.letterThickness = 0.05, d.minStroke = 0.03, d.minCounter = 0.03, d.minGap = 0.02;
        d.engraveStroke = 0.005, d.engraveDepth = 0.015, d.raise = 0.03;
        d.ringInner = 4.0, d.ringWidth = 1.2, d.ringThickness = 0.3, d.ringLetter = 0.5;
    }
    for (double* v : {&d.chainWidth, &d.chainLength, &d.letterHeight, &d.letterThickness, &d.minStroke, &d.minCounter, &d.minGap, &d.engraveStroke,
                      &d.engraveDepth, &d.raise, &d.ringInner, &d.ringWidth, &d.ringThickness, &d.ringLetter})
        *v *= k;
    return d;
}

const std::vector<std::string>& claspChoices()
{
    static const std::vector<std::string> n{"None", "Lobster", "SpringRing", "Toggle", "Box"};
    return n;
}

std::unique_ptr<ON_Curve> necklaceLoop(double length, const ON_Plane& plane)
{
    if (!(length > 0)) return nullptr;
    // Ramanujan's perimeter of an ellipse with half axes 1 (up) and 0.8 (across).
    const double a = 1, b = 0.8;
    const double P = ON_PI * (3 * (a + b) - std::sqrt((3 * a + b) * (a + 3 * b)));
    const double s = length / P;
    // Its first axis up the plane's y, so it starts at the top and runs round to the left.
    const ON_Plane pl(plane.origin, plane.yaxis, -plane.xaxis);
    const ON_Ellipse e(pl, a * s, b * s);
    auto nc = std::make_unique<ON_NurbsCurve>();
    if (!e.GetNurbForm(*nc)) return nullptr;
    return std::unique_ptr<ON_Curve>(nc.release());
}

void placeClasp(cl::Clasp& c, const ON_Plane& to)
{
    ON_Xform x;
    x.Rotation(ON_xy_plane, to);
    for (auto* v : {&c.parts, &c.mate})
        for (auto& p : *v)
            if (p.brep) p.brep->Transform(x);
}

std::string clashText(const std::vector<jn::ChainClash>& c, double minBend, const std::string& u, int most)
{
    std::string s;
    int n = 0;
    for (const auto& k : c) {
        if (n++ >= most) {
            s += " (" + std::to_string(c.size() - size_t(most)) + " more)";
            break;
        }
        if (n > 1) s += "; ";
        s += "links " + std::to_string(k.a + 1) + " and " + std::to_string(k.b + 1) + " overlap by " + fmt(k.overlap, 3) + " " + u + " at " + fmt(k.along) + " along";
        if (k.bend > 0) s += " (the curve bends at " + fmt(k.bend) + " there)";
    }
    if (minBend > 0) s += (s.empty() ? "" : "; ") + std::string("this chain lies round ") + fmt(minBend) + " " + u + " at the least";
    return s;
}

ChainBuilt buildChain(const ON_Curve& path, const ChainBuild& b, const ON_3dVector* up)
{
    ChainBuilt out;
    const double wire = b.wire > 0 ? b.wire : jn::linkWireForWidth(b.kind, b.width);
    if (!(wire > 0)) return out.why = "The chain's width must be above 0.", std::move(out);
    const double L = arcLength(path, path.Domain().Min(), path.Domain().Max());
    if (!(L > 0)) return out.why = "The curve has no length.", std::move(out);
    const bool closedCurve = path.IsClosed();
    const double W = jn::linkWidthForWire(b.kind, wire);
    out.wire = wire, out.width = W;
    jn::ChainSet cs;
    cs.kind = b.kind, cs.wire = wire, cs.tol = b.tol;
    cs.flatEnds = true;
    const bool capped = b.kind == jn::LinkKind::Rope || b.kind == jn::LinkKind::Box;
    // The plane "up": the curve's plane when it is flat.
    ON_3dVector upv = up && up->IsValid() ? *up : ON_3dVector::ZAxis;
    {
        ON_Plane pl;
        if (!up && path.IsPlanar(&pl, 1e-6 * (1 + L))) upv = pl.zaxis.z < 0 ? -pl.zaxis : pl.zaxis;
    }
    // Rope and box chains end in a cap (a tube over the last links) with an eye; the other kinds end in their last link.
    const double dj = std::max(wire, b.minWall), de = std::max(wire, b.minWall);
    const double re = 0.6 * (dj + de);
    const double capLen = 1.4 * W, capR = 0.5 * W + 0.5 * std::max(0.5 * wire, 0.4 * b.minWall);
    auto ends = [&](const jn::ChainResult& r, ON_3dPoint hook[2], std::vector<BuiltPart>* caps) {
        for (int e = 0; e < 2; ++e) {
            hook[e] = r.hook[e];
            if (!capped) continue;
            ON_3dVector o = r.out[e];
            o.Unitize();
            // On the chain's middle line: from the end link's middle, just past its far end.
            ON_3dPoint c = r.hook[e];
            double ext = 0;
            if (!r.lines.empty()) {
                const auto& line = e == 0 ? r.lines.front() : r.lines.back();
                ON_3dPoint m(0, 0, 0);
                for (const auto& q : line) m += q;
                c = m / double(std::max<size_t>(1, line.size()));
                for (const auto& q : line) ext = std::max(ext, (q - c) * o);
            }
            const ON_3dPoint p1 = c + (ext + 0.1 * W) * o, p0 = p1 - capLen * o;
            ON_3dVector across = ON_CrossProduct(upv, o);
            if (!across.Unitize()) across = ON_CrossProduct(ON_3dVector::ZAxis, o), across.Unitize();
            const ON_3dPoint ce = p1 + (re - 0.3 * de) * o;
            hook[e] = ce + re * o;
            if (caps) {
                ON_Plane cp(p0, o);
                ON_Cylinder cyl(ON_Circle(cp, capR), capLen);
                caps->push_back({"cap", solidOut(ON_BrepCylinder(cyl, true, true))});
                ON_Plane ep(ce, o, across);
                caps->push_back({"cap", solidOut(ON_BrepTorus(ON_Torus(ep, re, 0.5 * de)))});
            }
        }
    };
    jn::ChainResult r;
    std::vector<BuiltPart> caps;
    ON_3dPoint hook[2];
    if (!b.clasp) {
        if (closedCurve) {
            cs.closed = 1;
        } else {
            cs.closed = 0;
            cs.total = b.length > 0 ? std::min(L, b.length) - (capped ? 2 * (0.25 * W + 2 * re) : 0) : L - (capped ? 2 * (0.25 * W + 2 * re) : 0);
            cs.start = capped ? 0.25 * W + 2 * re : 0;
        }
        r = jn::chain(path, cs, up);
        if (r.links.empty()) return out.why = r.why, std::move(out);
        if (!r.closed) {
            ends(r, hook, &caps);
            out.freeEnds = true;
            for (int e = 0; e < 2; ++e) out.hook[e] = hook[e], out.out[e] = r.out[e], out.across[e] = r.across[e];
        }
        out.closed = r.closed;
        out.length = r.closed ? L : (b.length > 0 ? std::min(L, b.length) : L);
    } else {
        cl::ClaspSet ks;
        ks.kind = *b.clasp, ks.chainWidth = W, ks.wire = wire, ks.minWall = b.minWall, ks.open = b.open, ks.tol = b.tol;
        cl::Clasp clasp = cl::makeClasp(ks);
        if (!clasp.why.empty()) return out.why = clasp.why, std::move(out);
        const double G = clasp.length;
        const double capReach = capped ? 0.25 * W + 2 * re : 0;
        cs.closed = 0, cs.fill = true;
        if (closedCurve) {
            // A gap at the curve's start for the clasp, its two ends' wires as far apart as the clasp is long.
            // Fitted with centre lines only, then made solid once.
            double g = G + 2 * capReach;
            jn::ChainSet fit = cs;
            fit.solids = false, fit.check = false;
            for (int it = 0; it < 8; ++it) {
                fit.start = 0.5 * g, fit.total = L - g;
                if (!(fit.total > 0)) return out.why = "The curve is shorter than the clasp.", std::move(out);
                const auto rf = jn::chain(path, fit, up);
                if (rf.lines.empty()) return out.why = rf.why, std::move(out);
                ends(rf, hook, nullptr);
                const double c = hook[0].DistanceTo(hook[1]);
                if (std::abs(c - G) < 1e-4 * (1 + G)) break;
                g += G - c;
            }
            cs.start = fit.start, cs.total = fit.total;
            r = jn::chain(path, cs, up);
            if (r.links.empty()) return out.why = r.why, std::move(out);
            ends(r, hook, nullptr);
            out.closed = true;
            out.length = L;
        } else {
            const double total = b.length > 0 ? std::min(L, b.length) : L;
            cs.start = 0, cs.total = std::max(0.0, total - G - capReach);
            r = jn::chain(path, cs, up);
            if (r.links.empty()) return out.why = r.why, std::move(out);
            ends(r, hook, nullptr);
            out.length = total;
        }
        ends(r, hook, &caps);
        // The clasp from end 1's wire towards end 0's (round a closed chain), or on along the chain (an open one).
        ON_3dVector x = closedCurve ? hook[0] - hook[1] : r.out[1];
        if (!x.Unitize()) x = ON_3dVector::XAxis;
        ON_3dVector z = upv - (upv * x) * x;
        if (!z.Unitize()) z = ON_3dVector::ZAxis;
        ON_Plane to(hook[1], x, ON_CrossProduct(z, x));
        placeClasp(clasp, to);
        for (auto& p : clasp.parts) out.parts.push_back({p.role, std::move(p.brep)});
        for (auto& p : clasp.mate) out.parts.push_back({p.role, std::move(p.brep)});
        out.claspSizes = clasp.sizes;
        out.claspChecks = clasp.checks;
    }
    out.links = int(r.links.size());
    out.pitch = r.pitch;
    out.clashes = r.clashes;
    {
        jn::ChainSet probe = cs;
        out.minBend = jn::chainMinBend(probe);
    }
    std::vector<BuiltPart> linkParts;
    for (auto& l : r.links) linkParts.push_back({"link", std::move(l)});
    for (auto& c : caps) linkParts.push_back(std::move(c));
    for (auto& p : out.parts) linkParts.push_back(std::move(p));
    out.parts = std::move(linkParts);
    return out;
}

}  // namespace dn::chainpieces
