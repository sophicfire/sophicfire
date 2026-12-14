// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59E-2 (docs/commands/batch59_curved_architecture.md "59E 给 AI" item 3): check's curved-architecture check,
// checks=["curved"]. On each mass (a closed polysurface, extrusion, SubD or mesh; a building's piece stands for the
// masses it was built on, hidden or not), five items, each pass or fail and by how much:
//   fairness        the surface's sections (check fairness's count: at most max_inflections in one section, default 2)
//   min_radius      the tightest radius of curvature (check curvature's; at least min_radius, default 1 m)
//   panels          the surface cut into panels about `panel` (default 1.5 m) each counted flat, cold-bent (its corners
//                   off one plane by at most bend_limit % of its diagonal, default 1.5) or folded; panels made by Crumple /
//                   Planarize (flow.panel) counted by their own tags; at most max_folded of them folded (default 0)
//   headroom        each floor (the building's storeys, else every storey_height) cut 1.2 m up as 51A does, the part with
//                   less than min_headroom clear (default 2.2 m) over the floor area: at most max_low (default 0.1)
//   walkable_roof   the up-facing sloped faces: their steepest slope against max_slope (default 1:12); a walkable one
//                   needs railings (the building's) along 95 % of its open edge (card 59G); walkable=true requires a
//                   walkable roof
// Card 59G: headroom on the building's storeys (the attic slab under a sloped roof left out), else 51A's floors on
// the mass, else not measured (said) unless storey_height= is given; a crumpled form's rough mass is left to its
// skin's panels.
// Read only. Our own code, on the checks already there (ModelCheckSurface.cpp) and 51A's floor cut (Floors.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/SubD.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"

namespace dn {

namespace {

std::string fmtN(double v, int digits = 3)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", digits, std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

std::string userString(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

std::string uuidText(const ON_UUID& u)
{
    char b[64];
    ON_UuidToString(u, b);
    return b;
}

bool isMassGeometry(const Object& o)
{
    if (!o.geometry || arch::isArch(o)) return false;
    const ON_Geometry* g = o.geometry.get();
    if (const ON_Brep* b = ON_Brep::Cast(g)) return b->IsSolid();
    if (const ON_Extrusion* e = ON_Extrusion::Cast(g)) return e->IsCapped() == 3 || e->IsSolid();
    if (ON_SubD::Cast(g)) return true;
    if (const ON_Mesh* m = ON_Mesh::Cast(g)) return m->IsClosed();
    return false;
}

// Card 59G: a crumpled form's rough mass (the building is cut from it; the panels over it are the skin): its own
// surface is neither fairness's nor the panels' business (scoring 59E-2 failed a crumpled hall on it).
bool isRough(const Object& o) { return o.name.find("(rough: build on it)") != std::string::npos; }

// Card 59G: a mass lofted through sections: FlowLoft's, or a 59D form made by lofting (flow, ruled, sweep, peak).
constexpr int kLoftedInflections = 16;
bool isLofted(const Object& o)
{
    if (userString(o, "flow.made") == "FlowLoft") return true;
    const std::string f = userString(o, "mass.form");
    return f == "flow" || f == "ruled" || f == "sweep" || f == "peak";
}

const ON_Brep* brepOf(const Object& o, std::unique_ptr<ON_Brep>& holder, double tol)
{
    if (const ON_Brep* b = polysurfaceOf(o, holder)) return b;
    if (const auto* sd = ON_SubD::Cast(o.geometry.get())) {
        holder = subdToBrep(*sd, tol, nullptr, nullptr);
        return holder.get();
    }
    return nullptr;
}

// The panels' corners off one plane: the gap between the two diagonals over the shorter diagonal.
double warpOf(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    const ON_Line d1(a, c), d2(b, d);
    double s = 0, t = 0;
    if (!ON_IntersectLineLine(d1, d2, &s, &t, 0.0, false)) return 0;  // parallel diagonals: a flat (degenerate) panel
    const double gap = d1.PointAt(s).DistanceTo(d2.PointAt(t));
    const double len = std::min(d1.Length(), d2.Length());
    return len > 0 ? gap / len : 0;
}

struct PanelCount {
    int flat = 0, bent = 0, folded = 0;
    double worst = 0;
    ON_3dPoint worstAt = ON_3dPoint::UnsetPoint;
    int all() const { return flat + bent + folded; }
};

void countFace(const ON_BrepFace& f, double panel, double flatLimit, double bendLimit, PanelCount& pc, double tol)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return;
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    // The face's size each way (along its middle iso-curves).
    auto length = [&](int dir) {
        double L = 0;
        ON_3dPoint prev = ON_3dPoint::UnsetPoint;
        for (int k = 0; k <= 24; ++k) {
            const double t = (dir == 0 ? du : dv).ParameterAt(k / 24.0);
            const ON_3dPoint p = dir == 0 ? s->PointAt(t, dv.Mid()) : s->PointAt(du.Mid(), t);
            if (prev.IsValid()) L += prev.DistanceTo(p);
            prev = p;
        }
        return L;
    };
    const int nu = std::clamp(int(std::ceil(length(0) / panel)), 1, 120), nv = std::clamp(int(std::ceil(length(1) / panel)), 1, 120);
    if (f.IsPlanar(nullptr, tol)) {
        pc.flat += nu * nv;
        return;
    }
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const double u0 = du.ParameterAt(double(i) / nu), u1 = du.ParameterAt(double(i + 1) / nu);
            const double v0 = dv.ParameterAt(double(j) / nv), v1 = dv.ParameterAt(double(j + 1) / nv);
            const ON_3dPoint a = s->PointAt(u0, v0), b = s->PointAt(u1, v0), c = s->PointAt(u1, v1), d = s->PointAt(u0, v1);
            if (a.DistanceTo(c) < tol && b.DistanceTo(d) < tol) continue;  // a collapsed cell (a pole)
            const double w = warpOf(a, b, c, d);
            if (w <= flatLimit) ++pc.flat;
            else if (w <= bendLimit) ++pc.bent;
            else ++pc.folded;
            if (w > pc.worst) pc.worst = w, pc.worstAt = s->PointAt(0.5 * (u0 + u1), 0.5 * (v0 + v1));
        }
}

std::string pct(double share) { return fmtN(share * 100, 3) + " %"; }

// Card 59G: how much of the walkable faces' open edge the railings run along. An edge is open where the face next to
// it falls away (a wall going down half a metre or more) or there is none; a wall rising over it bounds it. Points
// every half metre along the open edges, each railed when a railing's edge passes within a metre of it in plan,
// between half a metre under and 1.6 m over it (the building's railings stand on its roof, a slab inside the mass).
struct RailCover {
    double open = 0, covered = 0;
    ON_3dPoint gapAt = ON_3dPoint::UnsetPoint;
};
// A face's own box: a flat one by its edges (its plane's box reaches past its trims), a curved one by its surface.
ON_BoundingBox faceBox(const ON_BrepFace& f)
{
    ON_BoundingBox t;
    if (f.IsPlanar()) {
        for (int li = 0; li < f.LoopCount(); ++li)
            if (const ON_BrepLoop* lp = f.Loop(li))
                for (int ti = 0; ti < lp->TrimCount(); ++ti)
                    if (const ON_BrepTrim* tr = lp->Trim(ti); tr && tr->Edge()) tr->Edge()->GetTightBoundingBox(t, t.IsValid());
    } else if (const ON_Surface* s = f.SurfaceOf()) {
        s->GetTightBoundingBox(t, t.IsValid());
    }
    return t.IsValid() ? t : f.BoundingBox();
}

double edgeLength(const ON_BrepEdge& e)
{
    double L = 0;
    ON_3dPoint prev = e.PointAtStart();
    for (int k = 1; k <= 32; ++k) {
        const ON_3dPoint q = e.PointAt(e.Domain().ParameterAt(k / 32.0));
        L += prev.DistanceTo(q);
        prev = q;
    }
    return L;
}
RailCover railCover(const ON_Brep& b, const std::vector<int>& faces, const std::vector<const Object*>& rails, double M)
{
    RailCover rc;
    std::vector<ON_3dPoint> railPts;
    for (const Object* r : rails) {
        std::unique_ptr<ON_Brep> h;
        const ON_Brep* rb = polysurfaceOf(*r, h);
        if (!rb) continue;
        for (int ei = 0; ei < rb->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = rb->m_E[ei];
            const double len = edgeLength(e);
            const int n = std::clamp(int(std::ceil(len / (0.25 * M))), 1, 2000);
            for (int k = 0; k <= n; ++k) railPts.push_back(e.PointAt(e.Domain().ParameterAt(double(k) / n)));
        }
    }
    for (int fi : faces) {
        const ON_BrepFace& f = b.m_F[fi];
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* lp = f.Loop(li);
            if (!lp) continue;
            for (int ti = 0; ti < lp->TrimCount(); ++ti) {
                const ON_BrepTrim* t = lp->Trim(ti);
                const ON_BrepEdge* e = t ? t->Edge() : nullptr;
                if (!e) continue;
                const ON_BoundingBox eb = e->BoundingBox();
                bool open = e->TrimCount() < 2;
                for (int k = 0; k < e->TrimCount(); ++k) {
                    const ON_BrepTrim* o = e->Trim(k);
                    if (!o || o == t || !o->Face() || o->Face() == &f) continue;
                    if (std::find(faces.begin(), faces.end(), o->Face()->m_face_index) != faces.end()) continue;  // walkable on
                    const ON_BoundingBox nb = faceBox(*o->Face());
                    if (nb.m_max.z > eb.m_max.z + 0.3 * M) continue;                 // a wall rising over it
                    if (nb.m_min.z < eb.m_min.z - 0.5 * M) open = true;              // falling away
                }
                if (!open) continue;
                const double len = edgeLength(*e);
                const int n = std::clamp(int(std::ceil(len / (0.5 * M))), 1, 4000);
                for (int k = 0; k < n; ++k) {
                    const ON_3dPoint p = e->PointAt(e->Domain().ParameterAt((k + 0.5) / n));
                    bool hit = false;
                    for (const ON_3dPoint& q : railPts)
                        if (std::hypot(q.x - p.x, q.y - p.y) <= 1.0 * M && q.z >= p.z - 0.5 * M && q.z <= p.z + 1.6 * M) {
                            hit = true;
                            break;
                        }
                    rc.open += len / n;
                    if (hit) rc.covered += len / n;
                    else if (!rc.gapAt.IsValid()) rc.gapAt = p;
                }
            }
        }
    }
    return rc;
}

}  // namespace

std::vector<CheckRow> curvedChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objsIn, std::string& error)
{
    std::vector<CheckRow> out;
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double tol = std::max(doc.absoluteTolerance(), 1e-9);
    const CurvedLimits L = req.curved.value_or(CurvedLimits{});
    const double minRadius = L.minRadius ? *L.minRadius : req.minRadius ? *req.minRadius : 1.0 * M;
    const int maxInflDefault = L.maxInflections ? *L.maxInflections : req.maxInflections ? *req.maxInflections : 2;
    const double panel = L.panel.value_or(1.5 * M), bendLimit = L.bendLimit.value_or(1.5) / 100, flatLimit = std::min(bendLimit, 0.001);
    const double maxFolded = L.maxFolded.value_or(0), maxLow = L.maxLow.value_or(0.1);
    const double headroom = L.minHeadroom.value_or(2.2 * M), maxSlope = L.maxSlope.value_or(1.0 / 12);
    const double storeyH = L.storeyHeight.value_or(3.5 * M);

    // ---- The masses: the objects given (a building's piece: its masses), or every mass in the model and the ones
    // buildings were made on (hidden once built on).
    std::vector<const Object*> masses;
    std::set<ObjectId> seen;
    auto addMass = [&](const Object* o) {
        if (o && seen.insert(o->id).second) masses.push_back(o);
    };
    auto massesOfRun = [&](const Object& piece) {
        std::stringstream ss(userString(piece, "mass.building.masses"));
        for (std::string item; std::getline(ss, item, ';');)
            if (const Object* m = doc.findUuid(ON_UuidFromString(item.c_str())); m && isMassGeometry(*m)) addMass(m);
    };
    std::vector<const Object*> panels;
    if (!req.ids.empty()) {
        for (const Object* o : objsIn) {
            if (!userString(*o, "mass.building.run").empty()) massesOfRun(*o);
            else if (!userString(*o, "flow.panel").empty()) panels.push_back(o);
            else if (isMassGeometry(*o)) addMass(o);
            else if (std::unique_ptr<ON_Brep> h; polysurfaceOf(*o, h)) addMass(o);  // an open skin: its surface checked
        }
    } else {
        for (const Object& o : doc.objects()) {
            if (!o.geometry || o.reference) continue;
            if (!userString(o, "flow.panel").empty()) {
                if (!o.hidden) panels.push_back(&o);
                continue;
            }
            if (!userString(o, "mass.building.run").empty()) {
                massesOfRun(o);
                continue;
            }
            if (o.hidden || !doc.layerShown(o.layer) || !isMassGeometry(o) || o.name.rfind("Building", 0) == 0) continue;
            if (!userString(o, "struct.layout.run").empty()) continue;  // 52C's structure, not a mass (scoring 59E-2)
            addMass(&o);
        }
    }
    // Card 59G: a rough mass given (or found through its building) brings the crumpled skin's panels with it.
    if (panels.empty() && std::any_of(masses.begin(), masses.end(), [](const Object* o) { return isRough(*o); }))
        for (const Object& o : doc.objects())
            if (o.geometry && !o.hidden && !userString(o, "flow.panel").empty()) panels.push_back(&o);
    if (masses.empty() && panels.empty()) {
        error = "curved: no mass to check (give ids of masses, a building's piece or panels; or make a mass: intent op=mass)";
        return out;
    }

    // The building pieces on each mass (railings, slabs), by the mass's lasting id.
    auto piecesOn = [&](const Object& mass, const char* part, const char* kind) {
        std::vector<const Object*> v;
        const std::string key = uuidText(mass.uuid);
        for (const Object& o : doc.objects()) {
            if (userString(o, "mass.building.run").empty()) continue;
            if (userString(o, "mass.building.masses").find(key) == std::string::npos) continue;
            if (part && userString(o, "building.part") != part) continue;
            if (kind && userString(o, "building.kind") != kind) continue;
            v.push_back(&o);
        }
        return v;
    };

    auto row = [&](const char* item, ObjectId id) {
        Info r = Info::mapOf();
        r.set("check", Info::of("curved"));
        r.set("item", Info::of(item));
        r.set("id", Info::of(double(id)));
        return r;
    };
    auto push = [&](Info r, bool pass, const std::string& summary, ObjectId id, const char* item) {
        r.set("summary", Info::of(summary));
        out.push_back({std::move(r), pass, std::string("curved ") + item + ", object " + std::to_string(id) + ": " + summary});
    };

    // ---- fairness and the tightest radius: the surface checks, read as items of this one.
    {
        // Card 59G: the default by form. A form lofted through rounded sections (59B's FlowLoft, 59D's flow, ruled,
        // sweep, peak) reaches 12 to 16 inflections a section round its plan (the rebuilt straight sides wave a little
        // between the rounded corners; 59B says so): its default is 16, so the item fails on a wave beyond the loft's
        // own; boxes and 59A's forms keep 2. max_inflections= given sets both.
        const bool given = L.maxInflections || req.maxInflections;
        std::vector<const Object*> groups[2];
        for (const Object* o : masses)
            if (!ON_Mesh::Cast(o->geometry.get()) && !isRough(*o)) groups[isLofted(*o) ? 1 : 0].push_back(o);
        for (int gi = 0; gi < 2; ++gi) {
            const std::vector<const Object*>& surf = groups[gi];
            if (surf.empty()) continue;
            const int maxInfl = given || gi == 0 ? maxInflDefault : kLoftedInflections;
            const std::string byForm = given ? std::string() : gi == 1 ? " (the default for a lofted form)" : std::string();
            CheckRequest q = req;
            q.maxInflections = maxInfl;
            q.maxInflectionsTotal.reset();
            q.minRadius = minRadius;
            std::string why;
            auto rows = surfaceQualityChecks(doc, q, surf, {}, {"fairness", "curvature"}, why);
            if (!why.empty()) return error = why, out;
            for (auto& r : rows) {
                const Info* c = r.row.get("check");
                const bool fair = c && c->text == "fairness";
                r.row.set("item", Info::of(fair ? "fairness" : "min_radius"));
                r.row.set("check", Info::of("curved"));
                std::string summary;
                if (const Info* s = r.row.get("summary")) summary = s->text;
                if (!fair) {
                    const Info* rm = r.row.get("radius_min");
                    if (rm && rm->kind == Info::Kind::Number && rm->number > 0) {
                        const double by = rm->number - minRadius;
                        summary = "tightest radius " + fmtN(rm->number, 4) + (r.pass ? ", " + fmtN(by, 3) + " more than the " : ", " + fmtN(-by, 3) + " under the ") +
                                  fmtN(minRadius, 4) + " allowed";
                        if (const Info* at = r.row.get("radius_min_at"); at && at->kind == Info::Kind::List && at->list.size() == 3)
                            summary += " (at " + fmtN(at->list[0].number, 6) + ", " + fmtN(at->list[1].number, 6) + ", " + fmtN(at->list[2].number, 6) + ")";
                    } else if (r.pass) {
                        summary = "no curved place (flat faces only): nothing tighter than " + fmtN(minRadius, 4);
                    }
                    r.row.set("required_min_radius", Info::of(minRadius));
                    r.row.set("summary", Info::of(summary));
                } else {
                    const Info* most = r.row.get("most_in_one_section");
                    const int m = most && most->kind == Info::Kind::Number ? int(most->number) : 0;
                    summary = (r.pass ? "fair: " : "not fair: ") + std::to_string(m) + " inflections at most in one section (" +
                              (r.pass ? std::to_string(maxInfl - m) + " fewer than" : std::to_string(m - maxInfl) + " more than") + " the " +
                              std::to_string(maxInfl) + " allowed" + byForm + "); " + summary;
                    r.row.set("required_max_inflections", Info::of(maxInfl));
                    r.row.set("summary", Info::of(summary));
                }
                const Info* id = r.row.get("id");
                r.failLine = std::string("curved ") + (fair ? "fairness" : "min_radius") + ", object " + (id ? fmtN(id->number, 12) : std::string("?")) + ": " + summary;
                out.push_back(std::move(r));
            }
        }
    }

    // ---- panels
    for (const Object* o : masses) {
        if (isRough(*o) && !panels.empty()) continue;  // card 59G: under a crumpled skin its panels are counted, not the rough form's
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = brepOf(*o, holder, tol);
        Info r = row("panels", o->id);
        if (!b) {
            push(std::move(r), true, "not counted: a mesh is flat between its vertices (its faces are its panels)", o->id, "panels");
            continue;
        }
        PanelCount pc;
        for (int fi = 0; fi < b->m_F.Count(); ++fi) countFace(b->m_F[fi], panel, flatLimit, bendLimit, pc, tol);
        const int n = std::max(pc.all(), 1);
        const double foldedShare = double(pc.folded) / n;
        r.set("panel_size", Info::of(panel));
        r.set("flat", Info::of(pc.flat)), r.set("cold_bent", Info::of(pc.bent)), r.set("folded", Info::of(pc.folded));
        r.set("bend_limit_pct", Info::of(bendLimit * 100));
        r.set("worst_warp_pct", Info::of(pc.worst * 100));
        if (pc.worstAt.IsValid()) r.set("worst_at", Info::of(pc.worstAt));
        const bool pass = foldedShare <= maxFolded + 1e-12;
        std::string s = std::to_string(pc.all()) + " panels about " + fmtN(panel, 4) + ": " + std::to_string(pc.flat) + " flat, " + std::to_string(pc.bent) +
                        " cold-bent (corners within " + fmtN(bendLimit * 100, 3) + " % of the diagonal off a plane), " + std::to_string(pc.folded) + " folded";
        s += "; the worst " + fmtN(pc.worst * 100, 3) + " %";
        if (pass) s += "; folded " + pct(foldedShare) + ", within the " + pct(maxFolded) + " allowed";
        else s += "; folded " + pct(foldedShare) + ", over the " + pct(maxFolded) + " allowed by " + pct(foldedShare - maxFolded) +
                  " (a larger bend_limit, smaller panels, Planarize, or a smoother form)";
        push(std::move(r), pass, s, o->id, "panels");
    }
    if (!panels.empty()) {
        int flat = 0, bent = 0, folded = 0;
        for (const Object* p : panels) {
            const std::string t = userString(*p, "flow.panel");
            (t == "fold" || t == "folded" ? folded : t == "bendable" ? bent : flat)++;
        }
        const int n = flat + bent + folded;
        const double share = n ? double(folded) / n : 0;
        Info r = row("panels", panels.front()->id);
        r.set("flat", Info::of(flat)), r.set("cold_bent", Info::of(bent)), r.set("folded", Info::of(folded));
        r.set("made_panels", Info::of(n));
        const bool pass = share <= maxFolded + 1e-12;
        std::string s = std::to_string(n) + " panels made (Crumple / Planarize, their flow.panel tags): " + std::to_string(flat) + " flat, " + std::to_string(bent) +
                        " cold-bent, " + std::to_string(folded) + " folded; folded " + pct(share) +
                        (pass ? ", within the " + pct(maxFolded) + " allowed" : ", over the " + pct(maxFolded) + " allowed by " + pct(share - maxFolded) + " (max_folded= to allow folds)");
        push(std::move(r), pass, s, panels.front()->id, "panels");
    }

    // ---- headroom: each floor cut 1.2 m up, its low part
    for (const Object* o : masses) {
        if (!arch::floors::isMass(*o->geometry)) continue;
        const ON_BoundingBox bb = o->geometry->BoundingBox();
        std::vector<double> floorsZ;
        // Card 59G: the building's storeys only: the slab over the top storey under a sloped roof ("RF", the attic's
        // floor) is no storey, and the band under the slope is no low floor.
        for (const Object* s : piecesOn(*o, "slab", nullptr))
            if (s->name.find("/ RF /") == std::string::npos) floorsZ.push_back(s->geometry->BoundingBox().m_max.z);
        std::sort(floorsZ.begin(), floorsZ.end());
        floorsZ.erase(std::unique(floorsZ.begin(), floorsZ.end(), [&](double a, double b) { return std::abs(a - b) < 0.3 * M; }), floorsZ.end());
        const bool fromBuilding = !floorsZ.empty();
        // Card 59G: no storeys guessed before a building is there: 51A's floors on the mass if it has them, else asked
        // for (storey_height= measures every so often on purpose).
        bool from51A = false;
        if (!fromBuilding) {
            floorsZ = arch::floors::massFloorLevels(doc, o->uuid);
            from51A = !floorsZ.empty();
        }
        if (!fromBuilding && !from51A) {
            if (!L.storeyHeight) {
                Info r = row("headroom", o->id);
                r.set("measured", Info::of(false));
                push(std::move(r), true,
                     "not measured: no storeys yet (no building on this mass, no 51A floors); BuildingFromMass (intent op=mass building=true) or FloorsFromMass "
                     "makes them, or curved={\"storey_height\": ...} measures every so often",
                     o->id, "headroom");
                continue;
            }
            for (double z = bb.m_min.z; z + 1.2 * M < bb.m_max.z && floorsZ.size() < 400; z += storeyH) floorsZ.push_back(z);
        }
        arch::floors::CutSettings cs;
        cs.cut = 1.2 * M, cs.headroom = headroom, cs.thickness = 0.2 * M, cs.unit = M;
        double area = 0, low = 0, worstShare = 0, worstZ = 0, attic = 0, atticArea = 0;
        const std::vector<const ON_Geometry*> gs{o->geometry.get()};
        for (size_t i = 0; i < floorsZ.size(); ++i) {
            const double zNext = i + 1 < floorsZ.size() ? floorsZ[i + 1] : 1e300;
            const arch::floors::FloorCut fc = arch::floors::cutFloor(gs, floorsZ[i], zNext, cs, tol);
            double a = 0, l = 0;
            for (const auto& p : fc.pieces) a += p.area, l += p.lowArea;
            // Card 59G: the top storey's band under a sloped or curved roof is an attic band, said apart and not
            // counted as low floor (scoring 59E-2 rebuilt a walkable-roof house three times over it), unless the
            // storey is mostly that band.
            if (i + 1 == floorsZ.size() && (fromBuilding || from51A) && l > 0 && a > 0 && l / a <= 0.5) {
                attic += l, atticArea += a;
                continue;
            }
            area += a, low += l;
            if (a > 0 && l / a > worstShare) worstShare = l / a, worstZ = floorsZ[i];
        }
        Info r = row("headroom", o->id);
        const double share = area > 0 ? low / area : 0, m2 = M * M;
        r.set("floors", Info::of(int(floorsZ.size())));
        r.set("floor_area_m2", Info::of(area / m2)), r.set("low_area_m2", Info::of(low / m2)), r.set("low_share", Info::of(share));
        r.set("min_headroom", Info::of(headroom));
        const bool pass = share <= maxLow + 1e-12;
        r.set("floors_from", Info::of(fromBuilding ? "building" : from51A ? "51A floors" : "storey_height"));
        std::string s = std::to_string(floorsZ.size()) +
                        (fromBuilding ? " floors (the building's storeys)" : from51A ? " floors (51A's, on this mass)" : " floors every " + fmtN(storeyH, 4)) + ": " +
                        fmtN(low / m2, 4) + " m2 of " + fmtN(area / m2, 5) + " m2 under " + fmtN(headroom, 4) + " clear (" + pct(share) + ")";
        if (worstShare > 0) s += ", most on the floor at " + fmtN(worstZ, 6) + " (" + pct(worstShare) + ")";
        if (attic > 0) {
            r.set("attic_band_m2", Info::of(attic / m2));
            s += "; the top storey's " + fmtN(attic / m2, 4) + " m2 under the roof's slope (of its " + fmtN(atticArea / m2, 5) + " m2) is an attic band, not counted";
        }
        s += pass ? "; within the " + pct(maxLow) + " allowed" : "; over the " + pct(maxLow) + " allowed by " + pct(share - maxLow);
        push(std::move(r), pass, s, o->id, "headroom");
    }

    // ---- walkable roof: the up-facing sloped faces
    for (const Object* o : masses) {
        std::unique_ptr<ON_Brep> holder;
        const ON_Brep* b = brepOf(*o, holder, tol);
        if (!b) continue;
        const ON_BoundingBox bb = b->BoundingBox();
        double steepest = -1, gentlest = 1e300, roofArea = 0;
        ON_3dPoint steepAt = ON_3dPoint::UnsetPoint;
        std::vector<int> walkFaces;  // card 59G: the walkable faces, whose open edges want railings
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& f = b->m_F[fi];
            const ON_Interval du = f.Domain(0), dv = f.Domain(1);
            double fs = 0, fmin = 1e300;
            bool up = true, any = false;
            ON_3dPoint at = ON_3dPoint::UnsetPoint;
            double zTop = -1e300;
            for (int i = 0; i <= 6 && up; ++i)
                for (int j = 0; j <= 6; ++j) {
                    const double u = du.ParameterAt(i / 6.0), v = dv.ParameterAt(j / 6.0);
                    ON_3dVector nrm = f.NormalAt(u, v);
                    if (f.m_bRev) nrm = -nrm;
                    const ON_3dPoint p = f.PointAt(u, v);
                    zTop = std::max(zTop, p.z);
                    if (nrm.z <= 0.5) {  // steeper than about 60 degrees, or facing down: a wall or a soffit, not a roof
                        up = false;
                        break;
                    }
                    const double slope = std::hypot(nrm.x, nrm.y) / nrm.z;
                    if (slope > fs) fs = slope, at = p;
                    fmin = std::min(fmin, slope);
                    any = true;
                }
            if (!up || !any || fs < 0.01) continue;              // flat (under 1:100) or not facing up
            if (zTop < bb.m_min.z + 2.0 * M) continue;           // a step at the foot, not a roof
            ON_BoundingBox fb;
            f.GetTightBoundingBox(fb);
            roofArea += (fb.m_max.x - fb.m_min.x) * (fb.m_max.y - fb.m_min.y);
            if (fs > steepest) steepest = fs, steepAt = at;
            gentlest = std::min(gentlest, fmin);
            if (fs <= maxSlope * 1.0001) walkFaces.push_back(fi);
        }
        Info r = row("walkable_roof", o->id);
        r.set("max_slope", Info::of(maxSlope));
        std::string s;
        bool pass = true;
        if (steepest < 0) {
            pass = !L.walkable.value_or(false);
            s = "no sloped roof (the roof is flat, or there is none facing up)" + std::string(pass ? "" : "; walkable=true asks for a walkable sloped roof");
        } else {
            r.set("steepest_slope", Info::of(steepest));
            if (steepAt.IsValid()) r.set("steepest_at", Info::of(steepAt));
            const bool walk = steepest <= maxSlope * 1.0001;
            r.set("walkable", Info::of(walk));
            s = "sloped roof 1:" + fmtN(1 / steepest, 3) + " at its steepest";
            if (walk) {
                const auto rails = piecesOn(*o, nullptr, "railing");
                r.set("railings", Info::of(int(rails.size())));
                s += ", walkable (no steeper than 1:" + fmtN(1 / maxSlope, 3) + ", " + fmtN((maxSlope - steepest) / maxSlope * 100, 3) + " % to spare)";
                // Card 59G: the railings cover the whole open edge (a drop of half a metre or more off the walkable
                // faces: the sides, and the ends standing over the ground), not only some of it.
                const RailCover rc = railCover(*b, walkFaces, rails, M);
                r.set("open_edge", Info::of(rc.open)), r.set("railed_edge", Info::of(rc.covered));
                const double share = rc.open > 0 ? rc.covered / rc.open : 1;
                r.set("railed_share", Info::of(share));
                if (rails.empty()) {
                    pass = false;
                    s += "; no railing along it (BuildingFromMass adds them on a walkable slope)";
                } else {
                    pass = share >= 0.95;
                    s += "; railings (" + std::to_string(rails.size()) + ") along " + fmtN(rc.covered, 5) + " of its " + fmtN(rc.open, 5) + " open edge (" + pct(share) + ")";
                    if (!pass && rc.gapAt.IsValid())
                        s += "; not railed at " + fmtN(rc.gapAt.x, 6) + ", " + fmtN(rc.gapAt.y, 6) + ", " + fmtN(rc.gapAt.z, 6) + " (95 % wanted)";
                }
            } else {
                pass = !L.walkable.value_or(false);
                s += ", not walkable: steeper than 1:" + fmtN(1 / maxSlope, 3) + " by " + fmtN((steepest - maxSlope) / maxSlope * 100, 3) + " %";
                if (steepAt.IsValid()) s += " (at " + fmtN(steepAt.x, 6) + ", " + fmtN(steepAt.y, 6) + ", " + fmtN(steepAt.z, 6) + ")";
                if (gentlest <= maxSlope) s += "; parts are walkable (1:" + fmtN(1 / std::max(gentlest, 1e-9), 3) + " at the gentlest)";
                if (!pass) s += "; walkable=true asks for one";
            }
        }
        push(std::move(r), pass, s, o->id, "walkable_roof");
    }
    return out;
}

}  // namespace dn
