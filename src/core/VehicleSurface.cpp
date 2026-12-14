// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67B (docs/commands/batch67_vehicles.md "67B", the reflection check): check vehicle_surface (Vehicle.h
// checkSurface). The body's shells (role "shell") measured as reflections would show them, with the house's surface
// quality (core/SurfaceQuality.h): the seams' continuity (the centre plane), the highlight lines' flow (wobbles: bumps
// and dents; breaks and kinks: G1 and G2 breaks inside a face), the Gaussian curvature's sign changes and the sections'
// inflections (the zebra's numbers), the weight (control points), and whether the wheels show through their arches.
// Each finding says where it is on the vehicle in words (regionOf).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/HardSurface.h"
#include "core/SurfaceQuality.h"
#include "core/Vehicle.h"

namespace dn::vehicle {

namespace {

std::string f2(double v, int d = 2)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", d, v);
    return buf;
}

CheckItem item(const std::string& name, bool pass, const std::string& text, const std::string& level = "")
{
    CheckItem c;
    c.item = name;
    c.pass = pass;
    c.text = text;
    c.level = level.empty() ? (pass ? "pass" : "fail") : level;
    return c;
}

int controlPoints(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_S.Count(); ++i)
        if (const auto* s = ON_NurbsSurface::Cast(b.m_S[i])) n += s->CVCount(0) * s->CVCount(1);
        else if (b.m_S[i]) {
            ON_NurbsSurface ns;
            if (b.m_S[i]->GetNurbForm(ns)) n += ns.CVCount(0) * ns.CVCount(1);
        }
    return n;
}

}  // namespace

std::string regionOf(const Package& p, const ON_3dPoint& at)
{
    const std::string side = at.y > 0.05 ? " left" : at.y < -0.05 ? " right" : "";
    char up[64];
    std::snprintf(up, sizeof up, ", %.2f m up", at.z);
    if (p.family == "boat") {
        const double L = p.n("length", 1), t = at.x / L;
        const std::string along = t > 0.75 ? "bow" : t < 0.2 ? "stern" : "midships";
        const std::string where = at.z < -0.02 ? "bottom" : at.z > p.n("freeboard") * 0.95 ? "deck" : "topsides";
        return "hull " + along + ", " + where + side;
    }
    if (p.family == "aircraft") {
        const double L = p.n("length", 1), t = at.x / L;
        const double R = p.n("fuselage_d") / 2;
        if (std::fabs(at.y) > R * 1.3) return std::string(at.z > p.n("gear") + R * 2.5 ? "tail" : "wing") + side;
        return std::string("fuselage ") + (t > 0.85 ? "nose" : t < 0.3 ? "tail" : "middle") + side + up;
    }
    const double fa = p.n("wheelbase"), d = p.n("wheel_d"), belt = p.n("belt");
    const double tail = -p.n("rear_overhang"), nose = fa + p.n("front_overhang"), halfW = p.n("width") / 2;
    const bool onTop = std::fabs(at.y) < halfW * 0.55 && at.z > belt - 0.02;
    if (p.family == "car") {
        const double cowl = fa - p.n("cowl"), rf = fa - p.n("roof_front"), rr = fa - p.n("roof_rear"), rgb = fa - p.n("rear_glass_base");
        if (onTop) {
            if (at.x > cowl) return "bonnet" + side;
            if (at.x > rf) return "windscreen" + side;
            if (at.x > rr) return "roof" + side;
            if (at.x > rgb) return "rear glass" + side;
            return "boot lid" + side;
        }
        std::string part;
        if (at.x > nose - 0.25) part = "front bumper";
        else if (at.x < tail + 0.25) part = "rear bumper";
        else if (at.x > fa - d / 2 - 0.15) part = "front wing";
        else if (at.x < d / 2 + 0.15) part = "rear quarter";
        else part = at.z > belt + 0.03 ? "side glass" : "door";
        return part + side + up;
    }
    if (p.family == "two-wheeler") return std::string(at.x > fa * 0.45 ? "tank" : "seat") + side + up;
    const std::string along = at.x > nose - 1.0 ? "front end" : at.x < tail + 1.0 ? "rear end" : "side";
    return (onTop ? std::string("roof") : along) + side + up;
}

std::vector<CheckItem> checkSurface(const Package& p)
{
    std::vector<CheckItem> out;
    std::vector<const Part*> shells;
    for (const Part& x : p.parts)
        if (x.role == "shell" && ON_Brep::Cast(x.geometry.get())) shells.push_back(&x);
    if (shells.empty()) {
        out.push_back(item("shells", p.form == "bicycle" || p.form == "drone", p.form == "bicycle" || p.form == "drone"
                                                                                 ? "no body surfaces: its frame (or its arms) is its body"
                                                                                 : "no body surfaces: make the vehicle with Body=1",
                           p.form == "bicycle" || p.form == "drone" ? "info" : "fail"));
        return out;
    }
    const double size = [&] {
        ON_BoundingBox bb;
        for (const Part* s : shells) bb.Union(s->geometry->BoundingBox());
        return bb.IsValid() ? bb.Diagonal().Length() : 1.0;
    }();
    // Weight and closure.
    int cvs = 0, heaviest = 0, open = 0;
    std::string openNames;
    for (const Part* s : shells) {
        const auto* b = ON_Brep::Cast(s->geometry.get());
        const int n = controlPoints(*b);
        cvs += n;
        heaviest = std::max(heaviest, n);
        if (!b->IsSolid()) {
            ++open;
            openNames += (openNames.empty() ? "" : ", ") + s->name;
        }
    }
    {
        CheckItem c = item("weight", heaviest <= 2500,
                           std::to_string(shells.size()) + " body surfaces, " + std::to_string(cvs) + " control points (the heaviest " + std::to_string(heaviest) +
                               "; light: at most 2500 a surface)");
        c.value = heaviest, c.limit = 2500, c.hasValue = c.hasLimit = true;
        out.push_back(c);
    }
    out.push_back(item("closed", open == 0, open == 0 ? "every body surface is a closed solid" : std::to_string(open) + " not closed: " + openNames));
    // The seams: inside the shells, the centre plane (a periodic surface's own seam) and the cut edges.
    QualityLimits lim;
    lim.size = size;
    lim.distance = 1e-4 * std::max(1.0, size);
    int centre = 0, centreG2 = 0;
    std::string worstCentre;
    for (const Part* s : shells) {
        const auto* b = ON_Brep::Cast(s->geometry.get());
        for (int e = 0; e < b->m_E.Count(); ++e) {
            const ON_BrepEdge& ed = b->m_E[e];
            if (ed.TrimCount() != 2) continue;
            if (b->m_T[ed.m_ti[0]].Face() != b->m_T[ed.m_ti[1]].Face()) continue;  // only a face's seam with itself
            const SeamQuality q = edgeQuality(*b, e, lim, 12);
            if (!q.measured) continue;
            ++centre;
            if (levelAtLeast(q.level, "G2")) ++centreG2;
            else if (worstCentre.empty()) worstCentre = s->name + " " + q.level + " at " + regionOf(p, q.angleAt.IsValid() ? q.angleAt : q.curvatureAt);
        }
    }
    if (centre > 0)
        out.push_back(item("centre_plane", centreG2 == centre,
                           centreG2 == centre ? "across the centre plane the halves meet curvature-continuous (G2) on all " + std::to_string(centre) + " body surfaces"
                                              : std::to_string(centre - centreG2) + " of " + std::to_string(centre) + " not G2 across the centre plane: " + worstCentre));
    // Highlight lines: strip lights along the vehicle, up = z.
    int wobbles = 0, breaks = 0, kinks = 0, stripes = 0;
    std::vector<std::pair<HighlightSpot, std::string>> spots;
    int signChanges = 0, inflections = 0;
    std::vector<std::string> signAt;
    for (const Part* s : shells) {
        // Card 67F: the greenhouse is made of horizontal rings (its rows run round it, not along the car), and its glass
        // and pillars meet at tight corners on purpose: the strip lights along the car are read on the body.
        if (s->name == "greenhouse") continue;
        const auto* b = ON_Brep::Cast(s->geometry.get());
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            // The shell's own surface: the faces a cut made (arch walls, groove walls) are left out.
            const ON_Surface* srf = b->m_F[fi].SurfaceOf();
            ON_NurbsSurface ns;
            if (!srf || !srf->GetNurbForm(ns) || ns.CVCount(0) < 6 || ns.CVCount(1) < 6) continue;
            const HighlightFlow h = highlightFlow(*b, fi, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1), 10, 40, 3.0, 0.25);
            if (!h.measured) continue;
            wobbles += h.wobbles, breaks += h.breaks, kinks += h.kinks, stripes += h.stripes;
            for (const auto& sp : h.spots) spots.push_back({sp, s->name});
            const FaceCurvature fc = faceCurvature(*b, fi, 16, size);
            signChanges += fc.signChanges;
            for (const ON_3dPoint& q : fc.signChangeAt)
                if (signAt.size() < 4) signAt.push_back(regionOf(p, q));
            inflections += faceFairness(*b, fi, 7, 60).inflections;
        }
    }
    auto list = [&](const std::string& kind) {
        std::string t;
        int k = 0;
        for (const auto& [sp, name] : spots)
            if (sp.kind == kind && k < 5) {
                t += (k++ ? "; " : "") + regionOf(p, sp.at) + " (" + (kind == "kink" ? f2(sp.size * 100, 0) + " %" : f2(sp.size, 1) + " deg") + ")";
            }
        return t;
    };
    {
        CheckItem c = item("highlight_breaks", breaks + kinks == 0,
                           breaks + kinks == 0 ? "the highlight lines run on unbroken: no tangent (G1) or curvature (G2) break inside the body surfaces"
                                               : std::to_string(breaks) + " G1 and " + std::to_string(kinks) + " G2 breaks: " + list("break") + (breaks && kinks ? "; " : "") + list("kink"));
        c.value = breaks + kinks, c.limit = 0, c.hasValue = c.hasLimit = true;
        out.push_back(c);
    }
    {
        // A snake of more than one and a half stripes (15 deg) is a bump or a dent anyone sees; less is the lines bending
        // where the sections change (near the shoulder line, the ends), reported but passed.
        constexpr double kBump = 15;
        int bumps = 0;
        double worst = 0;
        for (const auto& [sp, name] : spots)
            if (sp.kind == "wobble") worst = std::max(worst, sp.size);
        // The body is built symmetric, so where the sections bend the lines bend the same on both sides (and on the centre
        // line); a bump or a dent made since is on one side: a big snake without its mirror image is one.
        auto mirrored = [&](const HighlightSpot& s) {
            if (std::fabs(s.at.y) < 0.05) return true;
            const ON_3dPoint m(s.at.x, -s.at.y, s.at.z);
            for (const auto& [o, n2] : spots)
                if (o.kind == "wobble" && o.at.DistanceTo(m) < 0.1 && std::fabs(o.size - s.size) < 0.2 * s.size) return true;
            return false;
        };
        for (const auto& [sp, name] : spots) bumps += sp.kind == "wobble" && sp.size > kBump && !mirrored(sp);
        // spots keeps the worst 12 a face; count every face's big ones from there.
        std::string t;
        if (wobbles == 0) t = "the highlight lines flow without snaking (" + std::to_string(stripes) + " stripes of 10 deg over the body): no bumps or dents";
        else if (bumps == 0)
            t = "no bumps or dents: the highlight lines bend by at most " + f2(worst, 1) + " deg in " + std::to_string(wobbles) +
                " places, the same on both sides (over " + f2(kBump, 0) + " deg only where the sections change: the windscreen, the rear glass, the roof's ends): " +
                list("wobble");
        else t = std::to_string(bumps) + " places where the highlight lines snake by more than " + f2(kBump, 0) + " deg (a bump or a dent): " + list("wobble");
        CheckItem c = item("highlight_wobbles", bumps == 0, t);
        c.value = worst, c.limit = kBump, c.hasValue = c.hasLimit = true;
        out.push_back(c);
    }
    {
        std::string t = std::to_string(signChanges) + " places where the Gaussian curvature changes sign";
        if (!signAt.empty()) {
            t += " (";
            for (size_t i = 0; i < signAt.size(); ++i) t += (i ? "; " : "") + signAt[i];
            t += ")";
        }
        t += ", " + std::to_string(inflections) + " inflections in the sections: where the zebra stripes turn over (saddles are meant at the windscreen's foot and the waist)";
        out.push_back(item("zebra", true, t, "info"));
    }
    // The wheels through their arches: rays from beside the vehicle at the tyre's outer face, at its middle height and
    // above; the body must not be met before the tyre.
    if (p.family == "car" || p.form == "bus" || p.form == "truck") {
        int wheels = 0, seen = 0, skirted = 0;
        std::string hidden;
        for (const Part& w : p.parts) {
            if (w.role != "wheel" || !w.geometry) continue;
            const ON_BoundingBox wb = w.geometry->BoundingBox();
            const bool left = wb.Center().y > 0;
            const double face = left ? wb.m_max.y : wb.m_min.y, r = (wb.m_max.z - wb.m_min.z) / 2;
            const ON_3dPoint c = wb.Center();
            ++wheels;
            int clear = 0;
            for (double dz : {0.0, 0.45 * r, -0.45 * r}) {
                const ON_3dPoint target(c.x, face, c.z + dz);
                const ON_3dVector dir(0, left ? -1 : 1, 0);
                const ON_3dPoint from = target - dir * 3.0;
                bool blocked = false;
                for (const Part* s : shells) {
                    const double t = rayToBrep(*ON_Brep::Cast(s->geometry.get()), from, dir, 3.0);
                    if (t >= 0 && t < 3.0 - 0.01) blocked = true;
                }
                clear += blocked ? 0 : 1;
            }
            if (clear >= 2) ++seen;
            else if (p.n("spats", 0) > 0.5 && c.x < p.n("wheelbase") * 0.5) ++seen, ++skirted;  // card 67D: skirted on purpose
            else hidden += (hidden.empty() ? "" : ", ") + w.name;
        }
        CheckItem c = item("wheels_visible", seen == wheels,
                           seen == wheels ? (skirted ? std::to_string(wheels - skirted) + " wheels show through their arches, " + std::to_string(skirted) +
                                                           " rear wheels skirted on purpose (spats)"
                                                     : "all " + std::to_string(wheels) + " wheels show through their arches")
                                          : "hidden behind the body: " + hidden);
        c.value = seen, c.limit = wheels, c.hasValue = c.hasLimit = true;
        out.push_back(c);
    }
    // Panel lines and glass: what was drawn.
    int seams = 0, windows = 0;
    for (const Part& x : p.parts) seams += x.role == "seam", windows += x.role == "window";
    out.push_back(item("panels", true,
                       std::to_string(seams) + " panel lines on the body (gaps " + f2(p.n("gap_w", 0.004) * 1000, 1) + " mm wide, " + f2(p.n("gap_d", 0.006) * 1000, 1) + " mm deep" +
                           (p.n("gap_cut", 0) > 0.5 ? ", cut in" : ", drawn; GapCut=1 cuts them") + "), " + std::to_string(windows) + " glass patches",
                       "info"));
    return out;
}

}  // namespace dn::vehicle
