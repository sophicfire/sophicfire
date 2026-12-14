// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 34A (docs/commands/ai_freeform.md, "AI 的眼睛"): check's surface-quality checks: continuity, reflection (the
// numeric zebra), curvature, fairness and draft. The measuring is core/SurfaceQuality; here each object is turned into a
// polysurface (a SubD through its NURBS form), the results into check's rows, and the sampling's accuracy said.

#include <algorithm>
#include <cmath>
#include <memory>
#include <sstream>

#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/SubD.h"
#include "core/SurfaceQuality.h"

namespace dn {

namespace {

std::string fmt(double v)
{
    std::ostringstream s;
    s.precision(6);
    s << sig6(v);
    return s.str();
}
std::string fmt(const ON_3dPoint& p) { return "[" + fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z) + "]"; }
std::string pct(double share) { return fmt(100 * share) + " %"; }

Info rowOf(const char* check, ObjectId id)
{
    Info r = Info::mapOf();
    r.set("check", Info::of(check));
    r.set("id", Info::of(double(id)));
    return r;
}
Info ints(const std::vector<int>& v)
{
    std::vector<Info> l;
    for (int x : v) l.push_back(Info::of(x));
    return Info::listOf(std::move(l));
}
Info points(const std::vector<ON_3dPoint>& v)
{
    std::vector<Info> l;
    for (const auto& p : v) l.push_back(Info::of(p));
    return Info::listOf(std::move(l));
}

// An object as a polysurface: a brep as it is, an extrusion's or a surface's polysurface, a SubD's NURBS form.
struct Measured {
    const ON_Brep* brep = nullptr;
    std::unique_ptr<ON_Brep> holder;
    const ON_Curve* curve = nullptr;
    bool fromSubD = false;
    std::string why;  // when neither
};
Measured measuredOf(const Object& o, double tol)
{
    Measured m;
    const ON_Geometry* g = o.geometry.get();
    if (const auto* c = ON_Curve::Cast(g)) {
        m.curve = c;
        return m;
    }
    if ((m.brep = polysurfaceOf(o, m.holder))) return m;
    if (const auto* s = ON_Surface::Cast(g)) {
        m.holder.reset(ON_Brep::New());
        ON_Surface* copy = s->DuplicateSurface();
        if (copy && m.holder->Create(copy)) m.brep = m.holder.get();
        else delete copy;
        if (m.brep) return m;
    }
    if (const auto* sd = ON_SubD::Cast(g)) {
        std::string why;
        m.holder = subdToBrep(*sd, tol, nullptr, &why);
        if (m.holder) {
            m.brep = m.holder.get();
            m.fromSubD = true;
            return m;
        }
        m.why = "its NURBS form could not be made: " + why;
        return m;
    }
    if (ON_Mesh::Cast(g)) m.why = "a mesh has no exact curvature or continuity (it is flat between its vertices); check a surface, polysurface or SubD";
    else m.why = "not a surface, polysurface, SubD or curve";
    return m;
}

const char* const kSubDNote =
    "measured on the SubD's NURBS form (ToNURBS: a patch per control-net face); edge and face numbers are the patches', not "
    "the SubD's";

Info seamInfo(const SeamQuality& q, bool between)
{
    Info s = Info::mapOf();
    s.set("edge", Info::of(q.edge));
    if (between) s.set("edge_b", Info::of(q.edgeB));
    s.set("faces", ints({q.faceA, q.faceB}));
    s.set("level", Info::of(q.level));
    if (!q.measured) return s;
    s.set("gap", Info::of(q.gap));
    s.set("angle_degrees", Info::of(q.angle));
    s.set("curvature_difference", Info::of(q.curvature));
    s.set("radius_a", Info::of(q.radiusA));
    s.set("radius_b", Info::of(q.radiusB));
    const ON_3dPoint at = q.level == "gap" ? q.gapAt : q.level == "G0" ? q.angleAt : q.curvatureAt;
    s.set("at", Info::of(at.IsValid() ? at : q.gapAt));
    return s;
}

std::string radiusText(double r) { return r > 0 ? "radius " + fmt(r) : "flat"; }

struct SeamSummary {
    int counts[5] = {0, 0, 0, 0, 0};  // G2, G1, G0, gap, open
    int unmeasured = 0;
    const SeamQuality *gap = nullptr, *angle = nullptr, *curv = nullptr, *jump = nullptr, *turn = nullptr;
    int below = 0;  // under the level required
    const SeamQuality* firstBelow = nullptr;
};
SeamSummary summarise(const std::vector<SeamQuality>& seams, const std::optional<std::string>& level)
{
    SeamSummary s;
    for (const auto& q : seams) {
        if (q.open) {
            ++s.counts[4];
            continue;
        }
        if (!q.measured) {
            ++s.unmeasured;
            continue;
        }
        const int k = q.level == "G2" ? 0 : q.level == "G1" ? 1 : q.level == "G0" ? 2 : 3;
        ++s.counts[k];
        if (!s.gap || q.gap > s.gap->gap) s.gap = &q;
        if (!s.angle || q.angle > s.angle->angle) s.angle = &q;
        if (!s.curv || q.curvature > s.curv->curvature) s.curv = &q;
        if (!s.jump || q.reflectionJump > s.jump->reflectionJump) s.jump = &q;
        if (!s.turn || q.reflectionTurn > s.turn->reflectionTurn) s.turn = &q;
        if (level && !levelAtLeast(q.level, *level)) {
            ++s.below;
            if (!s.firstBelow) s.firstBelow = &q;
        }
    }
    return s;
}

// The rows' common part: counts, the worst of each and where, the seams (worst first, at most 100).
void putSeams(Info& r, const std::vector<SeamQuality>& seams, const SeamSummary& s, bool between, bool reflection)
{
    r.set("seams", Info::of(int(seams.size()) - s.counts[4]));
    Info counts = Info::mapOf();
    counts.set("G2", Info::of(s.counts[0]));
    counts.set("G1", Info::of(s.counts[1]));
    counts.set("G0", Info::of(s.counts[2]));
    counts.set("gap", Info::of(s.counts[3]));
    r.set("levels", counts);
    if (s.counts[4]) r.set("open_edges", Info::of(s.counts[4]));
    if (s.unmeasured) r.set("not_measured", Info::of(s.unmeasured));
    if (!reflection) {
        if (s.gap) r.set("max_gap", Info::of(s.gap->gap)), r.set("max_gap_at", Info::of(s.gap->gapAt));
        if (s.angle) r.set("max_angle_degrees", Info::of(s.angle->angle)), r.set("max_angle_at", Info::of(s.angle->angleAt));
        if (s.curv) {
            r.set("max_curvature_difference", Info::of(s.curv->curvature));
            r.set("max_curvature_difference_at", Info::of(s.curv->curvatureAt));
            r.set("radii_there", Info::listOf({Info::of(s.curv->radiusA), Info::of(s.curv->radiusB)}));
        }
    } else {
        if (s.jump) r.set("max_stripe_jump_degrees", Info::of(s.jump->reflectionJump)), r.set("max_stripe_jump_at", Info::of(s.jump->reflectionAt));
        if (s.turn) r.set("max_stripe_turn_change", Info::of(s.turn->reflectionTurn)), r.set("max_stripe_turn_change_at", Info::of(s.turn->reflectionAt));
    }
    // Worst first: by level, then by how far from the next level.
    std::vector<const SeamQuality*> order;
    for (const auto& q : seams)
        if (!q.open) order.push_back(&q);
    auto rank = [](const SeamQuality* q) { return q->level == "gap" ? 0 : q->level == "G0" ? 1 : q->level == "G1" ? 2 : q->level == "G2" ? 3 : 4; };
    std::stable_sort(order.begin(), order.end(), [&](const SeamQuality* a, const SeamQuality* b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (reflection) return a->reflectionJump + a->reflectionTurn > b->reflectionJump + b->reflectionTurn;
        return a->gap + a->angle + a->curvature > b->gap + b->angle + b->curvature;
    });
    std::vector<Info> list;
    for (const SeamQuality* q : order) {
        if (list.size() >= 100) break;
        Info si = seamInfo(*q, between);
        if (reflection && q->measured) {
            Info x = Info::mapOf();
            x.set("edge", Info::of(q->edge));
            if (between) x.set("edge_b", Info::of(q->edgeB));
            x.set("faces", ints({q->faceA, q->faceB}));
            x.set("stripes", Info::of(q->level == "G2" ? "continuous and smooth" : q->level == "G1" ? "continuous, kinked" : "broken"));
            x.set("stripe_jump_degrees", Info::of(q->reflectionJump));
            x.set("stripe_turn_change", Info::of(q->reflectionTurn));
            x.set("at", Info::of(q->reflectionAt));
            si = std::move(x);
        }
        list.push_back(std::move(si));
    }
    r.set(reflection ? "stripes_by_seam" : "seam_list", Info::listOf(std::move(list)));
    if (order.size() > 100) r.set("seam_list_note", Info::of("the 100 worst of " + std::to_string(order.size()) + " seams"));
}

std::string seamSummaryText(const SeamSummary& s, int seams, bool reflection)
{
    if (!seams) return s.counts[4] ? "no joined seams (" + std::to_string(s.counts[4]) + " open edges)" : "no seams";
    std::string t = std::to_string(seams) + (seams == 1 ? " seam: " : " seams: ") + std::to_string(s.counts[0]) + " G2, " +
                    std::to_string(s.counts[1]) + " G1, " + std::to_string(s.counts[2]) + " G0";
    if (s.counts[3]) t += ", " + std::to_string(s.counts[3]) + " with a gap";
    if (reflection) {
        if (s.jump) t += "; stripes jump at most " + fmt(s.jump->reflectionJump) + "° (at " + fmt(s.jump->reflectionAt) + ")";
        if (s.turn) t += ", their turning changes at most " + fmt(s.turn->reflectionTurn) + "° per unit length";
        return t;
    }
    if (s.gap) t += "; max gap " + fmt(s.gap->gap);
    if (s.angle) t += ", max angle " + fmt(s.angle->angle) + "° at " + fmt(s.angle->angleAt);
    if (s.curv && s.curv->curvature > 0)
        t += ", max curvature difference " + pct(s.curv->curvature) + " at " + fmt(s.curv->curvatureAt) + " (" + radiusText(s.curv->radiusA) +
             " against " + radiusText(s.curv->radiusB) + ")";
    return t;
}

Info curvatureInfo(Info r, const FaceCurvature& c)
{
    r.set("shape", Info::of(c.shape));
    r.set("gaussian_sign", Info::of(c.gaussianSign));
    r.set("gaussian", Info::listOf({Info::of(c.gaussMin), Info::of(c.gaussMax)}));
    r.set("mean", Info::listOf({Info::of(c.meanMin), Info::of(c.meanMax)}));
    r.set("radius_min", Info::of(c.radiusMin));
    if (c.radiusMinAt.IsValid() && c.radiusMin > 0) r.set("radius_min_at", Info::of(c.radiusMinAt));
    if (c.radiusMax > 0) r.set("radius_max", Info::of(c.radiusMax));
    else r.set("radius_max", Info::of("flat in some direction"));
    r.set("sign_changes", Info::of(c.signChanges));
    if (!c.signChangeAt.empty()) r.set("sign_change_at", points(c.signChangeAt));
    return r;
}

std::string curvatureText(const FaceCurvature& c)
{
    if (c.shape == "flat") return "flat";
    std::string t = c.shape + ", Gaussian " + c.gaussianSign + " (" + fmt(c.gaussMin) + " .. " + fmt(c.gaussMax) + "), mean " + fmt(c.meanMin) +
                    " .. " + fmt(c.meanMax);
    if (c.radiusMin > 0) t += ", smallest radius " + fmt(c.radiusMin) + " at " + fmt(c.radiusMinAt);
    if (c.signChanges) t += ", the curvature changes sign in " + std::to_string(c.signChanges) + " places (one at " + fmt(c.signChangeAt.front()) + ")";
    return t;
}

}  // namespace

std::vector<CheckRow> surfaceQualityChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs,
                                           const std::vector<const Object*>& others, const std::vector<std::string>& want,
                                           std::string& error)
{
    std::vector<CheckRow> out;
    auto wants = [&](const char* k) { return std::find(want.begin(), want.end(), k) != want.end(); };
    const double absTol = std::max(doc.absoluteTolerance(), 1e-9);
    if (req.level) {
        std::string l = *req.level;
        for (char& ch : l) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        if (l != "G0" && l != "G1" && l != "G2") {
            error = "level is G0, G1 or G2.";
            return out;
        }
    }
    std::optional<std::string> level;
    if (req.level) {
        level = *req.level;
        for (char& ch : *level) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    }
    QualityLimits lim;
    lim.distance = req.tol.value_or(10 * absTol);
    lim.angleDegrees = req.angleTol.value_or(2.0);
    lim.curvature = req.curvatureTol.value_or(0.05);
    ON_BoundingBox all;
    for (const Object* o : objs) all.Union(objectBox(doc, *o));
    for (const Object* o : others) all.Union(objectBox(doc, *o));
    lim.size = all.IsValid() ? all.Diagonal().Length() : 0;
    ON_3dVector view = req.direction.value_or(ON_3dVector::ZeroVector);
    if (req.direction && !view.Unitize()) {
        error = "direction is not all 0.";
        return out;
    }
    if (req.direction) lim.view = &view;
    auto limitsInfo = [&] {
        Info l = Info::mapOf();
        l.set("G0_distance", Info::of(lim.distance));
        l.set("G1_angle_degrees", Info::of(lim.angleDegrees));
        l.set("G2_curvature_share", Info::of(lim.curvature));
        return l;
    };

    std::vector<Measured> ms;
    ms.reserve(objs.size());
    for (const Object* o : objs) ms.push_back(measuredOf(*o, absTol));
    std::vector<Measured> msOthers;
    if (wants("continuity") || wants("reflection"))
        for (const Object* o : others) msOthers.push_back(measuredOf(*o, absTol));
    auto notMeasured = [&](const char* check, const Object& o, const std::string& why) {
        Info r = rowOf(check, o.id);
        r.set("summary", Info::of("not measured: " + why));
        out.push_back({std::move(r), false, std::string(check) + ", object " + std::to_string(o.id) + ": not measured: " + why});
    };

    // ---- Continuity and reflection: each object's own seams.
    for (const bool reflection : {false, true}) {
        const char* check = reflection ? "reflection" : "continuity";
        if (!wants(check)) continue;
        for (size_t i = 0; i < objs.size(); ++i) {
            const Object& o = *objs[i];
            const Measured& m = ms[i];
            if (!m.brep) {
                if (m.curve) notMeasured(check, o, "a curve (GCon compares two curves' ends; for a polysurface or surfaces give their ids)");
                else notMeasured(check, o, m.why);
                continue;
            }
            const int edges = m.brep->m_E.Count();
            const int density = edges > 4000 ? 6 : edges > 1000 ? 10 : 16;
            const std::vector<SeamQuality> seams = polysurfaceSeams(*m.brep, lim, density);
            const SeamSummary s = summarise(seams, level);
            const int joined = int(seams.size()) - s.counts[4];
            // A single surface among others: its open edges are compared with theirs below, not listed here.
            if (!joined && (objs.size() + others.size() >= 2)) continue;
            Info r = rowOf(check, o.id);
            putSeams(r, seams, s, false, reflection);
            r.set("limits", limitsInfo());
            if (level) r.set("required", Info::of(*level));
            if (m.fromSubD) r.set("measured_on", Info::of(kSubDNote));
            if (reflection) r.set("view", Info::of(req.direction ? "the direction given" : "head-on at each point (along the first face's normal)"));
            r.set("accuracy", Info::of("each seam compared at " + std::to_string(density) +
                                       " points along it (the gap, the angle between the tangent planes and the normal curvature across it, "
                                       "exact at those points); a change between them can be missed" +
                                       std::string(reflection ? "; stripe_turn_change is in degrees per unit length across the seam (0: the stripes "
                                                                "bend alike on both sides)"
                                                              : "")));
            std::string summary = seamSummaryText(s, joined, reflection);
            // Batch 35 (34F issue 7): G1 seams whose two sides are both nearly flat across them (flat against a radius
            // over a hundred times the model's size: BlendEdge strips meeting over a G2 joint, the fit's own bend) are
            // said apart, so a client does not take them for a real curvature jump.
            if (!reflection && lim.size > 0) {
                int nearFlat = 0;
                for (const auto& q : seams)
                    if (q.measured && q.level == "G1" && (q.radiusA == 0 || q.radiusA > 100 * lim.size) &&
                        (q.radiusB == 0 || q.radiusB > 100 * lim.size))
                        ++nearFlat;
                if (nearFlat)
                    summary += "; " + std::to_string(nearFlat) + " of the G1 seams are nearly flat on both sides (radius over 100 x the model's size: G2 in practice)";
            }
            bool pass = s.counts[3] == 0;
            if (level) {
                pass = s.below == 0;
                if (s.below)
                    summary += "; " + std::to_string(s.below) + " below " + *level + " (edge " + std::to_string(s.firstBelow->edge) + " is " +
                               s.firstBelow->level + ")";
            } else if (reflection && s.counts[2] > 0) {
                // Card 58G (item 13): a crease (a G0 seam: two faces at an angle) breaks the reflection lines: not a pass,
                // a warning, said as one (right only where an edge is meant sharp).
                pass = false;
                r.set("level", Info::of("warn"));
                summary += "; WARN: " + std::to_string(s.counts[2]) + (s.counts[2] == 1 ? " seam is a crease" : " seams are creases") +
                           " (G0): the reflection lines break there" + (s.angle ? " (worst " + fmt(s.angle->angle) + "° at " + fmt(s.angle->angleAt) + ")" : "") +
                           "; fine only where an edge is meant to be sharp";
            }
            r.set("summary", Info::of(summary));
            out.push_back({std::move(r), pass, std::string(check) + ", object " + std::to_string(o.id) + ": " + summary});
        }
        // Between separate objects: their open edges lying along each other.
        std::vector<std::pair<size_t, size_t>> pairs;  // into objs, and into objs or (+ objs.size()) others
        if (!others.empty()) {
            for (size_t a = 0; a < objs.size(); ++a)
                for (size_t b = 0; b < others.size(); ++b)
                    if (objs[a] != others[b]) pairs.push_back({a, objs.size() + b});
        } else if (objs.size() >= 2 && objs.size() <= 30) {
            for (size_t a = 0; a < objs.size(); ++a)
                for (size_t b = a + 1; b < objs.size(); ++b) pairs.push_back({a, b});
        }
        const bool asked = !others.empty() || objs.size() == 2;
        for (const auto& [ia, ib] : pairs) {
            const Object* a = objs[ia];
            const Object* b = ib < objs.size() ? objs[ib] : others[ib - objs.size()];
            const Measured& ma = ms[ia];
            const Measured& mb = ib < objs.size() ? ms[ib] : msOthers[ib - objs.size()];
            if (!ma.brep || !mb.brep) continue;
            const double reach = std::max(lim.distance * 100, 1e-3 * lim.size);
            const std::vector<SeamQuality> seams = seamsBetween(*ma.brep, *mb.brep, lim, reach);
            if (seams.empty() && !asked) continue;
            const SeamSummary s = summarise(seams, level);
            Info r = Info::mapOf();
            r.set("check", Info::of(check));
            r.set("ids", Info::listOf({Info::of(double(a->id)), Info::of(double(b->id))}));
            if (seams.empty()) {
                const std::string t = "objects " + std::to_string(a->id) + " and " + std::to_string(b->id) + " do not meet along an open edge (within " +
                                      fmt(reach) + ")";
                r.set("summary", Info::of(t));
                out.push_back({std::move(r), !level, std::string(check) + ": " + t});
                continue;
            }
            putSeams(r, seams, s, true, reflection);
            r.set("limits", limitsInfo());
            if (level) r.set("required", Info::of(*level));
            r.set("note", Info::of("edge is object " + std::to_string(a->id) + "'s open edge, edge_b object " + std::to_string(b->id) +
                                   "'s; compared where they overlap"));
            std::string summary = "between " + std::to_string(a->id) + " and " + std::to_string(b->id) + ": " +
                                  seamSummaryText(s, int(seams.size()), reflection);
            bool pass = s.counts[3] == 0;
            if (level) {
                pass = s.below == 0;
                if (s.below) summary += "; " + std::to_string(s.below) + " below " + *level;
            }
            r.set("summary", Info::of(summary));
            out.push_back({std::move(r), pass, std::string(check) + ": " + summary});
        }
    }

    // ---- Curvature.
    if (wants("curvature"))
        for (size_t i = 0; i < objs.size(); ++i) {
            const Object& o = *objs[i];
            const Measured& m = ms[i];
            if (!m.brep) {
                notMeasured("curvature", o, m.curve ? "a curve (fairness reads a curve's curvature comb)" : m.why);
                continue;
            }
            const int nf = m.brep->m_F.Count();
            const int grid = std::clamp(int(std::sqrt(60000.0 / std::max(nf, 1))), 4, 14);
            std::vector<FaceCurvature> faces;
            const int flip = outwardSign(*m.brep);
            for (int fi = 0; fi < nf; ++fi) faces.push_back(faceCurvature(*m.brep, fi, grid, lim.size, flip));
            const FaceCurvature c = combineCurvature(faces);
            if (!c.measured) {
                notMeasured("curvature", o, c.why);
                continue;
            }
            Info r = curvatureInfo(rowOf("curvature", o.id), c);
            Info shares = Info::mapOf();
            shares.set("convex", Info::of(c.convex));
            shares.set("concave", Info::of(c.concave));
            shares.set("saddle", Info::of(c.saddle));
            shares.set("single_curved", Info::of(c.single));
            shares.set("flat", Info::of(c.flat));
            r.set("shares", shares);
            if (nf > 1) {
                std::vector<Info> fl;
                for (int fi = 0; fi < nf && fl.size() < 100; ++fi) {
                    if (!faces[size_t(fi)].measured) continue;
                    Info f = Info::mapOf();
                    f.set("face", Info::of(fi));
                    fl.push_back(curvatureInfo(std::move(f), faces[size_t(fi)]));
                }
                r.set("faces", Info::listOf(std::move(fl)));
                if (nf > 100) r.set("faces_note", Info::of("the first 100 of " + std::to_string(nf) + " faces"));
            }
            if (m.fromSubD) r.set("measured_on", Info::of(kSubDNote));
            r.set("samples", Info::of(c.samples));
            r.set("accuracy", Info::of("principal curvatures, exact at " + std::to_string(c.samples) + " points (" + std::to_string(grid) + " x " +
                                       std::to_string(grid) + " a face, no more than about " + fmt(c.spacing) +
                                       " apart); convex is positive (bulging out along the face's normal); a curvature under 1e-3 / size "
                                       "counts as flat; radius_min is 1 / the largest curvature found"));
            std::string summary = curvatureText(c);
            bool pass = true;
            if (req.minRadius) {
                r.set("required_min_radius", Info::of(*req.minRadius));
                pass = c.radiusMin <= 0 || c.radiusMin >= *req.minRadius - lim.distance;
                summary += pass ? "; no radius below " + fmt(*req.minRadius) : "; tighter than the " + fmt(*req.minRadius) + " allowed";
            }
            r.set("summary", Info::of(summary));
            out.push_back({std::move(r), pass, "curvature, object " + std::to_string(o.id) + ": " + summary});
        }

    // ---- Fairness.
    if (wants("fairness"))
        for (size_t i = 0; i < objs.size(); ++i) {
            const Object& o = *objs[i];
            const Measured& m = ms[i];
            Fairness f;
            std::vector<Fairness> parts;
            int sections = 9;
            if (m.curve) {
                f = curveFairness(*m.curve);
            } else if (m.brep) {
                const int nf = m.brep->m_F.Count();
                sections = std::clamp(int(60 / std::sqrt(std::max(nf, 1))), 2, 9);
                for (int fi = 0; fi < nf; ++fi) parts.push_back(faceFairness(*m.brep, fi, sections, 60));
                f = combineFairness(parts);
            } else {
                notMeasured("fairness", o, m.why);
                continue;
            }
            if (!f.measured) {
                notMeasured("fairness", o, f.why);
                continue;
            }
            Info r = rowOf("fairness", o.id);
            // Card 59E-1 (a_fluid_10, a_fluid_13): the two counts named so they cannot be mixed up: the total over every
            // section (inflections, kept for old readers, and inflections_total) and the most in any one section.
            r.set("inflections", Info::of(f.inflections));
            r.set("inflections_total", Info::of(f.inflections));
            r.set("sections", Info::of(f.sections));
            r.set("sections_with_inflections", Info::of(f.sectionsWithInflections));
            r.set("most_in_one_section", Info::of(f.mostInflections));
            if (f.mostInflections) r.set("most_at", Info::of(f.mostAt));
            if (!f.inflectionAt.empty()) r.set("inflection_at", points(f.inflectionAt));
            r.set("variation", Info::of(f.variation));
            r.set("worst_section_variation", Info::of(f.worstVariation));
            if (f.worstAt.IsValid()) r.set("worst_section_at", Info::of(f.worstAt));
            if (parts.size() > 1) {
                std::vector<Info> fl;
                for (size_t fi = 0; fi < parts.size() && fl.size() < 100; ++fi) {
                    if (!parts[fi].measured) continue;
                    Info x = Info::mapOf();
                    x.set("face", Info::of(int(fi)));
                    x.set("inflections", Info::of(parts[fi].inflections));
                    x.set("variation", Info::of(parts[fi].variation));
                    fl.push_back(std::move(x));
                }
                r.set("faces", Info::listOf(std::move(fl)));
            }
            if (m.fromSubD) r.set("measured_on", Info::of(kSubDNote));
            r.set("samples", Info::of(f.samples));
            r.set("accuracy",
                  Info::of(std::string(m.curve ? "the curve's curvature at " + std::to_string(f.samples) + " points along it"
                                               : std::to_string(sections) + " iso-curves each way across each face, 60 points along each") +
                           "; an inflection is the comb crossing over between values clear of the noise (2 % of the section's largest); "
                           "variation is each section's total change of curvature times its length, averaged (0 for lines and arcs; "
                           "lower is fairer: Fair, Rebuild with fewer points or Smooth lower it)"));
            std::string summary = std::to_string(f.inflections) + (f.inflections == 1 ? " inflection" : " inflections") + " in all over " +
                                  std::to_string(f.sections) + (f.sections == 1 ? " section" : " sections") + ", at most " +
                                  std::to_string(f.mostInflections) + " in one section";
            if (f.mostInflections) summary += " (at " + fmt(f.mostAt) + ")";
            summary += ", variation " + fmt(f.variation);
            r.set("limits", Info::of("max_inflections limits most_in_one_section (the most in any one section); max_inflections_total "
                                     "limits inflections_total (all the sections together)"));
            bool pass = true;
            // Card 37E: max_inflections is per section (as most_in_one_section reads: "a section with at most 1"); the total
            // over all the sections has its own limit, max_inflections_total.
            if (req.maxInflections) {
                r.set("required_max_inflections", Info::of(*req.maxInflections));
                if (f.mostInflections > *req.maxInflections) {
                    pass = false;
                    summary += "; a section has " + std::to_string(f.mostInflections) + ", more than the " + std::to_string(*req.maxInflections) +
                               " allowed in one section";
                } else {
                    summary += "; within max_inflections " + std::to_string(*req.maxInflections) + " (per section; the " +
                               std::to_string(f.inflections) + " in all are limited only by max_inflections_total)";
                }
            }
            if (req.maxInflectionsTotal) {
                r.set("required_max_inflections_total", Info::of(*req.maxInflectionsTotal));
                if (f.inflections > *req.maxInflectionsTotal) {
                    pass = false;
                    summary += "; " + std::to_string(f.inflections) + " in all, more than the " + std::to_string(*req.maxInflectionsTotal) + " allowed in all";
                }
            }
            r.set("summary", Info::of(summary));
            out.push_back({std::move(r), pass, "fairness, object " + std::to_string(o.id) + ": " + summary});
        }

    // ---- Draft.
    if (wants("draft")) {
        ON_3dVector pull = req.direction.value_or(ON_3dVector::ZAxis);
        pull.Unitize();
        for (size_t i = 0; i < objs.size(); ++i) {
            const Object& o = *objs[i];
            const Measured& m = ms[i];
            if (!m.brep) {
                notMeasured("draft", o, m.curve ? "a curve" : m.why);
                continue;
            }
            const DraftResult d = draftOf(*m.brep, pull, req.minDraft.value_or(0), 10);
            if (!d.measured) {
                notMeasured("draft", o, d.why);
                continue;
            }
            Info r = rowOf("draft", o.id);
            r.set("pull", Info::of(pull));
            r.set("min_draft_degrees", Info::of(d.minDraft));
            r.set("min_at", Info::of(d.minAt));
            r.set("min_face", Info::of(d.minFace));
            r.set("max_draft_degrees", Info::of(d.maxDraft));
            if (req.minDraft) {
                r.set("required_degrees", Info::of(*req.minDraft));
                r.set("below_share", Info::of(d.belowShare));
                r.set("faces_below", ints(d.facesBelow));
            }
            r.set("samples", Info::of(d.samples));
            r.set("accuracy", Info::of("the angle between each face and the pull at 10 x 10 points a face; two-sided: a face turned "
                                       "away from the pull is drawn by the other half (0: a wall along the pull, 90: across it)"));
            std::string summary = "smallest draft " + fmt(d.minDraft) + "° at " + fmt(d.minAt) + " (face " + std::to_string(d.minFace) + ")";
            bool pass = true;
            if (req.minDraft) {
                pass = d.minDraft >= *req.minDraft - 1e-6;
                summary += pass ? ", at least the " + fmt(*req.minDraft) + "° required"
                                : ", under " + fmt(*req.minDraft) + "° on " + pct(d.belowShare) + " of the surface (" +
                                      std::to_string(d.facesBelow.size()) + " faces)";
            }
            r.set("summary", Info::of(summary));
            out.push_back({std::move(r), pass, "draft, object " + std::to_string(o.id) + ": " + summary});
        }
    }
    return out;
}

std::vector<std::string> qualityLines(const Document& doc, const std::vector<ObjectId>& ids, const std::vector<ObjectId>& others,
                                      const std::string& check, const std::optional<std::string>& level)
{
    std::vector<const Object*> a, b;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) a.push_back(o);
    for (ObjectId id : others)
        if (const Object* o = doc.find(id)) b.push_back(o);
    CheckRequest req;
    req.level = level;
    std::string error;
    std::vector<std::string> out;
    if (a.empty()) return out;
    for (const CheckRow& r : surfaceQualityChecks(doc, req, a, b, {check}, error))
        if (const Info* s = r.row.get("summary")) out.push_back("check " + check + ": " + s->text);
    if (!error.empty()) out.push_back("check " + check + ": " + error);
    return out;
}

}  // namespace dn
