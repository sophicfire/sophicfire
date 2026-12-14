// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card BASE-B (docs/commands/base_surface.md): check checks=["base_surface"]: core/BaseSurface.h's numbers on each SubD
// (or mesh cage) among the ids, one row an item, each pass / warn / fail with where. Warnings pass (they are listed in
// the row's "level" and "summary"); a fail is something that keeps the base from being a clean working base.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/BaseSurface.h"
#include "core/Modifiers.h"
#include "core/SectionCage.h"
#include "core/SubDNet.h"
#include "core/Document.h"
#include "core/FitDeviation.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/SubD.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.3g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string pt(const ON_3dPoint& p) { return "(" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + ")"; }
const char* axisName(int a) { return a == 0 ? "x" : a == 1 ? "y" : a == 2 ? "z" : "none"; }

Info idList(const std::vector<unsigned>& ids, size_t cap = 60)
{
    Info l = Info::listOf({});
    for (size_t i = 0; i < ids.size() && i < cap; ++i) l.list.push_back(Info::of(double(ids[i])));
    return l;
}

Info lineInfo(const BaseLine& L)
{
    Info m = Info::mapOf();
    m.set("edges", Info::of(int(L.edges.size())));
    m.set("edge_ids", idList(L.edges));
    m.set("closed", Info::of(L.closed));
    if (!L.closed) {
        m.set("start", Info::of(L.startEnd));
        m.set("end", Info::of(L.endEnd));
    }
    m.set("length", Info::of(L.length));
    m.set("bumps", Info::of(L.bumps));
    m.set("wiggles", Info::of(L.wiggles));
    m.set("roughness", Info::of(L.roughness));
    if (L.worstAt.IsValid()) m.set("at", Info::of(L.worstAt));
    return m;
}

struct Rows {
    std::vector<CheckRow> rows;
    ObjectId id = 0;
    void add(const char* item, const std::string& level, const std::string& summary, Info more)
    {
        CheckRow r;
        r.row = std::move(more);
        if (r.row.kind != Info::Kind::Map) r.row = Info::mapOf();
        Info head = Info::mapOf();
        head.set("check", Info::of("base_surface"));
        head.set("item", Info::of(item));
        head.set("id", Info::of(double(id)));
        head.set("level", Info::of(level));
        head.set("summary", Info::of(summary));
        for (auto& kv : r.row.map) head.set(kv.first, std::move(kv.second));
        r.row = std::move(head);
        r.pass = level != "fail";
        r.failLine = "base_surface " + std::string(item) + " object " + std::to_string(id) + ": " + summary;
        rows.push_back(std::move(r));
    }
};

std::string worst(const std::string& a, const std::string& b)
{
    auto rank = [](const std::string& l) { return l == "fail" ? 2 : l == "warn" ? 1 : 0; };
    return rank(a) >= rank(b) ? a : b;
}

}  // namespace

std::vector<CheckRow> baseSurfaceChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs, std::string& error)
{
    std::vector<CheckRow> out;
    const BaseSurfaceLimits lim = req.baseSurface.value_or(BaseSurfaceLimits{});
    int measured = 0;
    for (const Object* o : objs) {
        std::unique_ptr<ON_SubD> owned;
        const ON_SubD* s = ON_SubD::Cast(o->geometry.get());
        if (!s)
            if (const auto* m = ON_Mesh::Cast(o->geometry.get())) owned = subdFromMesh(*m, false), s = owned.get();
        if (!s) continue;
        const BaseSurfaceReport r = analyzeBaseSurface(*s, lim);
        Rows R;
        R.id = o->id;
        if (!r.ok) {
            R.add("measured", "fail", r.why, Info::mapOf());
            for (auto& x : R.rows) out.push_back(std::move(x));
            continue;
        }
        ++measured;
        const double diag = r.diagonal;

        // 1. openings
        {
            int small = 0;
            Info list = Info::listOf({});
            for (const auto& op : r.openings) {
                small += op.small ? 1 : 0;
                Info m = Info::mapOf();
                m.set("edges", Info::of(op.edges));
                m.set("closed", Info::of(op.closed));
                m.set("size", Info::of(op.size));
                m.set("centre", Info::of(op.centre));
                if (op.small) m.set("note", Info::of("small: a window, lamp, vent or panel cut belongs in the detail layer (ConformTo), not in the base"));
                list.list.push_back(std::move(m));
            }
            const int n = int(r.openings.size());
            std::string level = "pass";
            if (lim.openingsAllowed) level = n > *lim.openingsAllowed ? "fail" : "pass";
            else level = small > 0 ? "fail" : n > 4 ? "warn" : "pass";
            std::string sum = std::to_string(n) + " opening(s) in the base" + (small ? ", " + std::to_string(small) + " small (cut into the base: move them to the detail layer)" : "");
            if (lim.openingsAllowed) sum += "; " + std::to_string(*lim.openingsAllowed) + " allowed";
            else if (!small) sum += n ? " (only the big ones, as wheel arches: fine)" : " (one continuous skin)";
            Info more = Info::mapOf();
            more.set("count", Info::of(n));
            more.set("small", Info::of(small));
            more.set("openings", std::move(list));
            R.add("openings", level, sum, std::move(more));
        }
        // 2. feature lines end to end
        {
            int dangling = 0, broken = 0;
            Info list = Info::listOf({});
            for (const auto& L : r.features) {
                dangling += (L.startEnd == "dangling" ? 1 : 0) + (L.endEnd == "dangling" ? 1 : 0);
                broken += (L.startEnd == "broken" || L.startEnd == "missing edges") ? 1 : 0;
                list.list.push_back(lineInfo(L));
            }
            std::string level = broken ? "fail" : dangling ? "warn" : "pass";
            std::string sum = std::to_string(r.features.size()) + (lim.loops.empty() ? " creased feature line(s)" : " given loop(s)");
            if (r.features.empty()) sum += lim.loops.empty() ? " (none creased: give loops=[[edge ids], ...] to check yours)" : "";
            if (broken) sum += ", " + std::to_string(broken) + " not one connected run";
            if (dangling) sum += ", " + std::to_string(dangling) + " end(s) stopping in the middle of a panel (run them on to a border, the mirror plane or another line)";
            if (!broken && !dangling && !r.features.empty()) sum += ", each running end to end";
            Info more = Info::mapOf();
            more.set("lines", std::move(list));
            R.add("feature_lines", level, sum, std::move(more));
        }
        // 3. structure lines: through-running and fair
        {
            const int total = int(r.lines.size());
            int measuredLines = 0, wobbly = 0;
            std::vector<const BaseLine*> bad;
            const int maxW = lim.maxWobbles.value_or(2);
            for (const auto& L : r.lines) {
                if (L.length <= 0) continue;
                ++measuredLines;
                if (L.bumps > maxW || L.wiggles > maxW) ++wobbly, bad.push_back(&L);
            }
            std::sort(bad.begin(), bad.end(), [](const BaseLine* a, const BaseLine* b) { return a->bumps + a->wiggles > b->bumps + b->wiggles; });
            const double through = total ? double(r.linesThrough) / total : 1;
            Info list = Info::listOf({});
            for (size_t i = 0; i < bad.size() && i < 8; ++i) list.list.push_back(lineInfo(*bad[i]));
            const std::string levelThrough = through >= 0.8 ? "pass" : through >= 0.6 ? "warn" : "fail";
            std::string sum = std::to_string(r.linesThrough) + " of " + std::to_string(total) + " edge loops run end to end (" + num(100 * through) +
                              " %; the rest stop at a pole)";
            Info more = Info::mapOf();
            more.set("loops", Info::of(total));
            more.set("through", Info::of(r.linesThrough));
            R.add("loops_through", levelThrough, sum, std::move(more));
            const double share = measuredLines ? double(wobbly) / measuredLines : 0;
            const std::string levelFair = wobbly == 0 ? "pass" : share <= 0.1 ? "warn" : "fail";
            std::string fs = std::to_string(wobbly) + " of " + std::to_string(measuredLines) + " structure lines wobble (more than " + std::to_string(maxW) +
                             " sign changes of curvature across the surface (bumps) or along it (wiggles): what the zebra shows as broken stripes)";
            if (!bad.empty()) fs += "; worst near " + pt(bad.front()->worstAt) + ": fix the points there (AlignVertices, FormHandle, FitBase Fair)";
            Info m2 = Info::mapOf();
            m2.set("measured", Info::of(measuredLines));
            m2.set("wobbly", Info::of(wobbly));
            m2.set("max_wobbles", Info::of(maxW));
            m2.set("worst", std::move(list));
            R.add("fair_lines", levelFair, fs, std::move(m2));
        }
        // 4. spacing per panel
        {
            std::string level = "pass";
            Info list = Info::listOf({});
            int uneven = 0;
            for (const auto& p : r.panels) {
                if (p.faces < 4) continue;
                const std::string l = p.neighbourP95 > 4 ? "fail" : (p.neighbourP95 > 2.2 || p.areaCv > 0.7) ? "warn" : "pass";
                level = worst(level, l);
                if (l != "pass") ++uneven;
                if (list.list.size() < 12) {
                    Info m = Info::mapOf();
                    m.set("faces", Info::of(p.faces));
                    m.set("area_cv", Info::of(p.areaCv));
                    m.set("neighbour_ratio_p95", Info::of(p.neighbourP95));
                    m.set("neighbour_ratio_max", Info::of(p.neighbourMax));
                    m.set("centre", Info::of(p.centre));
                    m.set("level", Info::of(l));
                    list.list.push_back(std::move(m));
                }
            }
            std::string sum = std::to_string(r.panels.size()) + " panel(s) (split by creases and openings), " + std::to_string(uneven) +
                              " unevenly spaced (neighbouring faces more than 2.2x apart in size, or sizes spread over 70 %; denser only where it bends tight is fine)";
            Info more = Info::mapOf();
            more.set("panels", std::move(list));
            R.add("spacing", level, sum, std::move(more));
        }
        // 5. poles
        {
            int mid = 0;
            Info list = Info::listOf({});
            for (const auto& p : r.poles) {
                if (!p.corner) ++mid;
                if (!p.corner && list.list.size() < 20) {
                    Info m = Info::mapOf();
                    m.set("vertex", Info::of(double(p.vertex)));
                    m.set("valence", Info::of(p.valence));
                    m.set("at", Info::of(p.at));
                    list.list.push_back(std::move(m));
                }
            }
            const std::string level = mid == 0 ? "pass" : mid <= 3 ? "warn" : "fail";
            std::string sum = std::to_string(r.poles.size()) + " pole(s) (points with other than 4 edges), " + std::to_string(mid) +
                              " in the middle of a panel (away from creases, borders and tight bends: move them to a corner)";
            Info more = Info::mapOf();
            more.set("poles", Info::of(int(r.poles.size())));
            more.set("mid_panel", Info::of(mid));
            more.set("mid_panel_poles", std::move(list));
            R.add("poles", level, sum, std::move(more));
        }
        // 6. budget
        {
            const int budget = lim.budget.value_or(r.half ? 500 : 1000);
            const double poleShare = r.vertices ? double(r.poles.size()) / r.vertices : 0;
            std::string level = r.faces <= budget ? "pass" : r.faces <= budget * 3 / 2 ? "warn" : "fail";
            if (poleShare > 0.12) level = worst(level, "warn");
            int biggest = 0;
            for (const auto& p : r.panels) biggest = std::max(biggest, p.faces);
            std::string sum = std::to_string(r.vertices) + " points, " + std::to_string(r.faces) + " faces (" + std::to_string(budget) + " allowed" +
                              (lim.budget ? "" : r.half ? " for a half model" : " for a whole model") + "), " + std::to_string(r.features.size()) +
                              " feature line(s), " + std::to_string(r.openings.size()) + " opening(s), the largest panel " + std::to_string(biggest) +
                              " faces; poles " + num(100 * poleShare) + " % of the points";
            Info more = Info::mapOf();
            more.set("vertices", Info::of(r.vertices));
            more.set("faces", Info::of(r.faces));
            more.set("budget", Info::of(budget));
            more.set("pole_share", Info::of(poleShare));
            R.add("budget", level, sum, std::move(more));
        }
        // 7. symmetry
        {
            Info more = Info::mapOf();
            more.set("axis", Info::of(r.mirrorAxis >= 0 && r.mirrorAxis <= 2 ? axisName(r.mirrorAxis) : r.mirrorAxis == 3 ? "turned" : "none"));
            if (r.plane.found) {  // card CAGE2: the plane itself
                more.set("plane_origin", Info::of(r.plane.origin));
                more.set("plane_normal", Info::of(r.plane.normal));
                more.set("plane", Info::of(r.plane.words()));
            }
            more.set("half", Info::of(r.half));
            more.set("error", Info::of(r.mirrorError));
            std::string level = "pass", sum;
            if (r.mirrorAxis < 0) {
                level = "warn";
                sum = "no mirror plane found (looked through 0 and through the object's middle, along the world's axes and its own; a symmetric object: model half and mirror it)";
            } else if (r.half) {
                level = r.mirrorError <= 1e-3 * diag ? "pass" : "warn";
                sum = "a half model on " + r.plane.words() + "; its open edges on the plane within " + num(r.mirrorError);
            } else {
                level = r.mirrorError <= 1e-3 * diag ? "pass" : "warn";
                sum = "whole, symmetric about " + r.plane.words() + " within " + num(r.mirrorError);
            }
            R.add("symmetry", level, sum, std::move(more));
        }
        // 6b. card CAGE4: moderate density: the surface's turn per span and the faces' size steps, per region
        {
            const BaseDensityReport d = analyzeBaseDensity(*s, lim.density);
            if (d.ok) {
                const double goodShare = d.goodShare + d.supportShare;
                const std::string level = goodShare >= 0.85 ? "pass" : "warn";
                Info more = Info::mapOf();
                more.set("good_share", Info::of(goodShare));
                more.set("good_spans_share", Info::of(d.goodShare));
                more.set("support_share", Info::of(d.supportShare));
                more.set("coarse_share", Info::of(d.coarseShare));
                more.set("dense_share", Info::of(d.denseShare));
                more.set("median_deg_per_span", Info::of(d.medianAngle));
                more.set("p90_deg_per_span", Info::of(d.p90Angle));
                more.set("in_band_share", Info::of(d.inBandShare));
                more.set("grading_steps", Info::of(d.gradingSteps));
                more.set("grading_checked", Info::of(d.gradingChecked));
                more.set("grading_worst", Info::of(d.gradingWorst));
                Info lims = Info::mapOf();
                lims.set("coarse", Info::of(lim.density.coarseDeg));
                lims.set("good", Info::listOf({Info::of(lim.density.goodLo), Info::of(lim.density.goodHi)}));
                lims.set("dense", Info::of(lim.density.denseDeg));
                lims.set("grading", Info::of(lim.density.grading));
                lims.set("tiny", Info::of(lim.density.tinyShare));
                more.set("limits", std::move(lims));
                Info regions = Info::listOf({});
                for (const auto& g : d.regions) {
                    if (g.area <= 0) continue;
                    Info m = Info::mapOf();
                    m.set("region", Info::of(g.name));
                    m.set("verdict", Info::of(g.verdict));
                    m.set("faces", Info::of(g.faces));
                    m.set("coarse", Info::of(g.coarse));
                    m.set("good", Info::of(g.good + g.support));
                    m.set("dense", Info::of(g.dense));
                    m.set("grading_steps", Info::of(g.gradingSteps));
                    m.set("worst_deg_per_span", Info::of(g.worstAngle));
                    if (g.worstAt.IsValid()) m.set("worst_at", Info::of(g.worstAt));
                    if (!g.advice.empty()) m.set("advice", Info::of(g.advice));
                    regions.list.push_back(std::move(m));
                }
                more.set("regions", std::move(regions));
                Info advice = Info::listOf({});
                for (const auto& a : d.advice) advice.list.push_back(Info::of(a));
                more.set("advice", std::move(advice));
                R.add("density", level, baseDensitySummary(d, lim.density), std::move(more));
            }
        }
        // 7b. card CAGE2 (2): a SectionCage object's points moved on the cage itself, outside its table (a re-make of the
        // cage, a station or line edit, puts them back)
        {
            std::string spec;
            for (const auto& [k, v] : o->userStrings)
                if (k == "SectionCage") spec = v;
            CageSpec cs;
            std::string why;
            if (!spec.empty() && parseCageWords(spec, cs, why)) {
                const ON_SubD* base = s;
                if (o->modifiers && o->modifiers->base)
                    if (const ON_SubD* b = ON_SubD::Cast(o->modifiers->base.get())) base = b;
                int moved = 0, outside = 0;
                Info more = Info::mapOf();
                if (cageAbsorb(cs, subdNet(*base), why, &moved, &outside)) {
                    more.set("moved_table_points", Info::of(moved));
                    more.set("moved_other_points", Info::of(outside));
                    const bool off = moved + outside > 0;
                    R.add("table", off ? "warn" : "pass",
                          off ? std::to_string(moved + outside) + " control point(s) moved on the cage itself, outside its SectionCage table: a re-make or a station / line edit "
                                    "puts them back. SectionCage Id=" + std::to_string(o->id) + " Absorb=Yes folds the " + std::to_string(moved) +
                                    " table point(s) into the table" + (outside ? " (" + std::to_string(outside) + " are the caps', recesses' or support loops': shape those with the options)" : "")
                              : "the control net is its SectionCage table's (edits made in the table last)",
                          std::move(more));
                } else {
                    more.set("why", Info::of(why));
                    R.add("table", "warn", "its control net is no longer the SectionCage table's (" + why + "); edits by station or line would start from the table again", std::move(more));
                }
            }
        }
        // 8. proportions and deviation against a reference
        if (!req.against.empty()) {
            ON_BoundingBox ours = objectBox(doc, *o), ref;
            for (ObjectId a : req.against)
                if (const Object* x = doc.find(a)) ref.Union(objectBox(doc, *x));
            if (ours.IsValid() && ref.IsValid()) {
                ON_3dVector so = ours.Diagonal(), sr = ref.Diagonal();
                if (r.half && r.mirrorAxis >= 0 && r.mirrorAxis <= 2) {
                    const int k = r.mirrorAxis;
                    const double at = r.plane.origin[k];
                    so[k] = 2 * std::max(std::abs(ours.m_min[k] - at), std::abs(ours.m_max[k] - at));
                }
                const double mo = std::max({so.x, so.y, so.z}), mr = std::max({sr.x, sr.y, sr.z});
                double worstPct = 0;
                Info ratio = Info::listOf({});
                for (int k = 0; k < 3; ++k) {
                    const double a = so[k] / mo, b = sr[k] / mr;
                    worstPct = std::max(worstPct, 100 * std::abs(a - b));
                    ratio.list.push_back(Info::of(a / std::max(b, 1e-12)));
                }
                FitDeviationRequest fr;
                fr.ours = {o->id};
                fr.reference = req.against;
                fr.way = "both";
                if (r.half && r.mirrorAxis >= 0 && r.mirrorAxis <= 2) fr.halfAxis = r.mirrorAxis, fr.halfAt = r.plane.origin[r.mirrorAxis];
                const FitDeviationResult fd = measureFitDeviation(doc, fr);
                Info more = Info::mapOf();
                more.set("size", Info::of(so));
                more.set("reference_size", Info::of(sr));
                more.set("ratio_to_reference", std::move(ratio));
                more.set("proportion_off_percent", Info::of(worstPct));
                std::string sum = "proportions within " + num(worstPct) + " % of the reference's (each size over the longest)";
                std::string level = worstPct <= 3 ? "pass" : worstPct <= 6 ? "warn" : "fail";
                if (fd.to.all.done && fd.from.all.done) {
                    const double size = fd.size > 0 ? fd.size : diag;
                    const double p95 = std::max(fd.to.all.p95, fd.from.all.p95);
                    more.set("deviation_to_p95", Info::of(fd.to.all.p95));
                    more.set("deviation_from_p95", Info::of(fd.from.all.p95));
                    more.set("deviation_to_mean", Info::of(fd.to.all.mean));
                    more.set("deviation_from_mean", Info::of(fd.from.all.mean));
                    more.set("deviation_p95_percent", Info::of(100 * p95 / size));
                    if (!fd.half.empty()) more.set("half", Info::of(fd.half));
                    sum += "; deviation p95 " + num(fd.to.all.p95) + " (ours to it) / " + num(fd.from.all.p95) + " (it to ours) = " + num(100 * p95 / size) +
                           " % of its size";
                    level = worst(level, 100 * p95 / size <= 1.5 ? "pass" : 100 * p95 / size <= 3 ? "warn" : "fail");
                }
                R.add("proportions", level, sum, std::move(more));
            }
        }
        for (auto& x : R.rows) out.push_back(std::move(x));
    }
    if (!measured && out.empty()) error = "base_surface reads a SubD (or a mesh taken as its cage): give its id in ids.";
    return out;
}

}  // namespace dn
