// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDMirrorEdit.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <set>

#include "core/ControlPoints.h"
#include "core/SoftTransform.h"
#include "core/SubD.h"
#include "core/SubDPicking.h"
#include "core/SubDView.h"

namespace dn {

namespace {

MirrorEditState& state()
{
    static MirrorEditState s;
    return s;
}

ON_BoundingBox boxOf(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox b;
    for (const ON_3dPoint& p : pts) b.Set(p, true);
    return b;
}

// One SubD object as the search needs it.
struct Side {
    ObjectId id = 0;
    const ON_SubD* s = nullptr;
    SubDNet net;
    SubDIndex x;
    ON_BoundingBox box;
    ON_Xform mirror = ON_Xform::IdentityTransformation;
};

struct Ref {
    size_t side = 0;
    int point = -1;
    explicit operator bool() const { return point >= 0; }
};

class Search {
public:
    Search(const Document& doc, const MirrorEditState& st) : m_doc(doc), m_state(st) {}

    size_t sideOf(ObjectId id)
    {
        for (size_t i = 0; i < m_sides.size(); ++i)
            if (m_sides[i].id == id) return i;
        const Object* o = m_doc.find(id);
        Side s;
        s.id = id;
        s.s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (s.s) {
            s.net = subdNet(*s.s);
            s.x = subdIndex(*s.s);
            s.box = boxOf(s.net.pts);
            s.mirror = mirrorXform(m_state.axis, m_state.local, s.box.IsValid() ? s.box.Center() : ON_3dPoint::Origin, o->frame);
        }
        m_sides.push_back(std::move(s));
        return m_sides.size() - 1;
    }
    Side& side(size_t i) { return m_sides[i]; }
    // The sides searched for a part of `src`: every shown SubD (World), or its own (Local).
    std::vector<size_t> candidates(size_t src)
    {
        if (m_state.local) return {src};
        if (!m_all) {
            for (const Object& o : m_doc.objects())
                if (ON_SubD::Cast(o.geometry.get()) && m_doc.isVisible(o)) sideOf(o.id);
            m_all = true;
        }
        std::vector<size_t> out;
        for (size_t i = 0; i < m_sides.size(); ++i)
            if (m_sides[i].s) out.push_back(i);
        return out;
    }
    double tol(size_t a, size_t b) { return mirrorTolerance(m_sides[a].box, m_sides[b].box); }
    // The point across the mirror from point v of `src` (itself when it lies on the plane).
    Ref partner(size_t src, int v)
    {
        Side& S = m_sides[src];
        const ON_3dPoint p = S.net.pts[size_t(v)];
        if (onMirrorPlane(S.mirror, p, tol(src, src) * 0.25)) return {src, v};
        const ON_3dPoint q = S.mirror * p;
        Ref best;
        double bestD = 1e300;
        for (size_t c : candidates(src)) {
            const double t = tol(src, c);
            const auto& pts = m_sides[c].net.pts;
            for (size_t i = 0; i < pts.size(); ++i) {
                if (c == src && int(i) == v) continue;
                const double d = pts[i].DistanceTo(q);
                if (d <= t && d < bestD) bestD = d, best = {c, int(i)};
            }
        }
        return best;
    }

private:
    const Document& m_doc;
    MirrorEditState m_state;
    std::deque<Side> m_sides;  // references stay good as sides are added
    bool m_all = false;
};

double avgEdge(const SubDNet& net, const std::vector<int>& F)
{
    double s = 0;
    for (size_t i = 0; i < F.size(); ++i) s += net.pts[size_t(F[i])].DistanceTo(net.pts[size_t(F[(i + 1) % F.size()])]);
    return F.empty() ? 0 : s / double(F.size());
}

int faceWithPoints(const SubDNet& net, std::vector<int> pts)
{
    std::sort(pts.begin(), pts.end());
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (net.faces[f].size() != pts.size()) continue;
        auto v = net.faces[f];
        std::sort(v.begin(), v.end());
        if (v == pts) return int(f);
    }
    return -1;
}

}  // namespace

const MirrorEditState& mirrorEdit() { return state(); }

void setMirrorEdit(const MirrorEditState& s)
{
    state() = s;
    // Kept where the SubD panel reads it (core/SubDView.h), so the panel shows it.
    rememberOption("Symmetry", "Axis", mirrorAxisName(s.axis));
    rememberOption("Symmetry", "Frame", s.local ? "Local" : "World");
    if (mirrorEditChanged()) mirrorEditChanged()();
}

std::function<void()>& mirrorEditChanged()
{
    static std::function<void()> f;
    return f;
}

const char* mirrorAxisName(MirrorAxis a)
{
    switch (a) {
    case MirrorAxis::X: return "X";
    case MirrorAxis::Y: return "Y";
    case MirrorAxis::Z: return "Z";
    default: return "Off";
    }
}

ON_Xform mirrorXform(MirrorAxis axis, bool local, const ON_3dPoint& middle, const ON_Plane& frame)
{
    if (axis == MirrorAxis::Off) return ON_Xform::IdentityTransformation;
    const int k = axis == MirrorAxis::X ? 0 : axis == MirrorAxis::Y ? 1 : 2;
    ON_3dVector n = local ? (k == 0 ? frame.xaxis : k == 1 ? frame.yaxis : frame.zaxis)
                          : (k == 0 ? ON_3dVector::XAxis : k == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis);
    if (!n.Unitize()) n = k == 0 ? ON_3dVector::XAxis : k == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis;
    ON_Xform m;
    m.Mirror(local ? middle : ON_3dPoint::Origin, n);
    return m;
}

ON_Xform mirrorXformFor(const Document& doc, ObjectId id, const MirrorEditState& st)
{
    const Object* o = doc.find(id);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    const ON_BoundingBox box = s ? boxOf(subdControlPoints(*s)) : ON_BoundingBox();
    return mirrorXform(st.axis, st.local, box.IsValid() ? box.Center() : ON_3dPoint::Origin, o ? o->frame : ON_Plane::World_xy);
}

bool onMirrorPlane(const ON_Xform& m, const ON_3dPoint& p, double tol) { return (m * p).DistanceTo(p) <= 2 * tol; }

ON_3dPoint ontoMirrorPlane(const ON_Xform& m, const ON_3dPoint& p) { return 0.5 * (p + m * p); }

double mirrorTolerance(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    const double da = a.IsValid() ? a.Diagonal().Length() : 0, db = b.IsValid() ? b.Diagonal().Length() : 0;
    return std::max(1e-6, 0.02 * std::max(da, db));
}

MirrorFound mirrorPartners(const Document& doc, const std::vector<SubDPart>& parts, const MirrorEditState& st)
{
    MirrorFound out;
    if (!st.on()) return out;
    Search search(doc, st);
    std::set<SubDPart> have(parts.begin(), parts.end());
    auto add = [&](const SubDPart& p) {
        if (have.insert(p).second) out.partners.push_back(p);
    };
    for (const SubDPart& part : parts) {
        const size_t src = search.sideOf(part.id);
        Side& S = search.side(src);
        if (!S.s) continue;
        if (part.kind == SubDPartVertex) {
            const int v = S.x.point(part.comp);
            if (v < 0) continue;
            const Ref r = search.partner(src, v);
            if (!r) ++out.missing;
            else if (!(r.side == src && r.point == v)) add({search.side(r.side).id, SubDPartVertex, search.side(r.side).x.vertexIds[size_t(r.point)]});
        } else if (part.kind == SubDPartEdge) {
            const auto [a, b] = S.x.edge(part.comp);
            if (a < 0) continue;
            const Ref ra = search.partner(src, a), rb = search.partner(src, b);
            if (ra && rb && ra.side == rb.side)
                if (const unsigned e = search.side(ra.side).x.edgeId(ra.point, rb.point)) {
                    add({search.side(ra.side).id, SubDPartEdge, e});
                    continue;
                }
            // Nearest edge by its middle (and length) to where the mirrored edge would be.
            const ON_3dPoint ma = S.mirror * S.net.pts[size_t(a)], mb = S.mirror * S.net.pts[size_t(b)];
            const ON_3dPoint mid = 0.5 * (ma + mb);
            const double len = ma.DistanceTo(mb);
            double best = 1e300;
            SubDPart found;
            for (size_t c : search.candidates(src)) {
                const Side& C = search.side(c);
                const double limit = 3 * search.tol(src, c);
                for (const auto& [id, ends] : C.x.edges) {
                    const ON_3dPoint p = C.net.pts[size_t(ends.first)], q = C.net.pts[size_t(ends.second)];
                    const double score = (0.5 * (p + q)).DistanceTo(mid) + 0.35 * std::abs(p.DistanceTo(q) - len);
                    if (score < limit && score < best) best = score, found = {C.id, SubDPartEdge, id};
                }
            }
            if (found.id) add(found);
            else ++out.missing;
        } else {
            const int f = S.x.face(part.comp);
            if (f < 0) continue;
            const auto& F = S.net.faces[size_t(f)];
            std::vector<int> mapped;
            size_t side = 0;
            bool one = true;
            for (int v : F) {
                const Ref r = search.partner(src, v);
                if (!r || (!mapped.empty() && r.side != side)) {
                    one = false;
                    break;
                }
                side = r.side;
                mapped.push_back(r.point);
            }
            if (one && !mapped.empty())
                if (const int g = faceWithPoints(search.side(side).net, mapped); g >= 0) {
                    add({search.side(side).id, SubDPartFace, search.side(side).x.faceIds[size_t(g)]});
                    continue;
                }
            const ON_3dPoint centre = S.mirror * S.net.center(f);
            const double edge = avgEdge(S.net, F);
            double best = 1e300;
            SubDPart found;
            for (size_t c : search.candidates(src)) {
                const Side& C = search.side(c);
                const double limit = 4 * search.tol(src, c);
                for (size_t g = 0; g < C.net.faces.size(); ++g) {
                    if (C.net.faces[g].size() != F.size()) continue;
                    const double score = C.net.center(int(g)).DistanceTo(centre) + 0.4 * std::abs(avgEdge(C.net, C.net.faces[g]) - edge);
                    if (score < limit && score < best) best = score, found = {C.id, SubDPartFace, C.x.faceIds[g]};
                }
            }
            if (found.id) add(found);
            else ++out.missing;
        }
    }
    return out;
}

std::map<ObjectId, std::vector<SubDPart>> editParts(const Document& doc, unsigned kinds, bool withMirror, int* missing)
{
    auto out = partsByObject(doc, kinds);
    if (missing) *missing = 0;
    if (!withMirror || !mirrorEdit().on() || out.empty()) return out;
    std::vector<SubDPart> all;
    for (const auto& [id, parts] : out) all.insert(all.end(), parts.begin(), parts.end());
    const MirrorFound found = mirrorPartners(doc, all, mirrorEdit());
    for (const SubDPart& p : found.partners)
        if (kinds & subdPickBit(p.kind)) out[p.id].push_back(p);
    if (missing) *missing = found.missing;
    return out;
}

NetParts mirrorNetParts(const SubDNet& net, NetParts parts, const MirrorEditState& st, const ON_Plane& frame)
{
    if (!st.on() || net.pts.empty()) return parts;
    const ON_BoundingBox box = boxOf(net.pts);
    const ON_Xform m = mirrorXform(st.axis, st.local, box.Center(), frame);
    const double tol = mirrorTolerance(box, box);
    auto partner = [&](int v) {
        const ON_3dPoint p = net.pts[size_t(v)];
        if (onMirrorPlane(m, p, tol * 0.25)) return v;
        const ON_3dPoint q = m * p;
        int best = -1;
        double bestD = tol;
        for (size_t i = 0; i < net.pts.size(); ++i)
            if (const double d = net.pts[i].DistanceTo(q); d <= bestD && int(i) != v) bestD = d, best = int(i);
        return best;
    };
    std::set<int> points(parts.points.begin(), parts.points.end());
    for (int v : parts.points)
        if (const int w = partner(v); w >= 0) points.insert(w);
    std::set<std::pair<int, int>> exists;
    for (const auto& [k, n] : net.edges()) exists.insert(k);
    std::set<std::pair<int, int>> edges;
    for (const auto& [a, b] : parts.edges) {
        edges.insert(SubDNet::key(a, b));
        const int pa = partner(a), pb = partner(b);
        if (pa >= 0 && pb >= 0 && exists.count(SubDNet::key(pa, pb))) edges.insert(SubDNet::key(pa, pb));
    }
    std::set<int> faces(parts.faces.begin(), parts.faces.end());
    for (int f : parts.faces) {
        std::vector<int> mapped;
        for (int v : net.faces[size_t(f)]) {
            const int w = partner(v);
            if (w < 0) {
                mapped.clear();
                break;
            }
            mapped.push_back(w);
        }
        if (!mapped.empty())
            if (const int g = faceWithPoints(net, mapped); g >= 0) faces.insert(g);
    }
    parts.points.assign(points.begin(), points.end());
    parts.edges.assign(edges.begin(), edges.end());
    parts.faces.assign(faces.begin(), faces.end());
    return parts;
}

std::string mirrorMissingText(int missing)
{
    if (missing <= 0) return {};
    return " " + std::to_string(missing) + (missing == 1 ? " part had" : " parts had") +
           " no partner across the mirror; only this side changed there.";
}

// ---- moving points

namespace {

struct MovePlan {
    std::map<ObjectId, std::set<int>> moving;
    std::map<ObjectId, ON_Xform> mirrorOf;                   // the moving objects' mirrors
    std::map<ObjectId, std::map<int, ON_Xform>> partners;    // points following across the mirror, with the mirror
};

MovePlan movePlan(const Document& doc)
{
    MovePlan plan;
    if (!mirrorEdit().on()) return plan;
    Search search(doc, mirrorEdit());
    for (const auto& [id, idx] : doc.selectedPoints()) {
        const Object* o = doc.find(id);
        if (!o || !ON_SubD::Cast(o->geometry.get()) || !movesPointsOnly(doc, id)) continue;
        plan.moving[id].insert(idx.begin(), idx.end());
    }
    for (const auto& [id, idx] : plan.moving) {
        const size_t src = search.sideOf(id);
        plan.mirrorOf[id] = search.side(src).mirror;
        for (int v : idx) {
            if (v < 0 || size_t(v) >= search.side(src).net.pts.size()) continue;
            const Ref r = search.partner(src, v);
            if (!r || (r.side == src && r.point == v)) continue;
            const ObjectId pid = search.side(r.side).id;
            if (plan.moving.count(pid) && plan.moving.at(pid).count(r.point)) continue;
            plan.partners[pid].emplace(r.point, search.side(src).mirror);
        }
    }
    return plan;
}

}  // namespace

std::vector<ObjectId> mirrorTransformTargets(const Document& doc)
{
    std::vector<ObjectId> out;
    for (const auto& [id, pts] : movePlan(doc).partners) out.push_back(id);
    return out;
}

std::unique_ptr<ON_Geometry> mirrorTransformed(const Document& doc, ObjectId id, const ON_Xform& xf)
{
    if (!mirrorEdit().on()) return nullptr;
    const MovePlan plan = movePlan(doc);
    const auto mv = plan.moving.find(id);
    const auto pt = plan.partners.find(id);
    if (mv == plan.moving.end() && pt == plan.partners.end()) return nullptr;
    const auto* s = ON_SubD::Cast(doc.find(id)->geometry.get());
    std::vector<ON_3dPoint> pts = subdControlPoints(*s);
    const std::vector<ON_3dPoint> before = pts;
    const double tol = mirrorTolerance(boxOf(before), boxOf(before));
    if (mv != plan.moving.end()) {
        const ON_Xform& m = plan.mirrorOf.at(id);
        for (int i : mv->second) {
            if (i < 0 || size_t(i) >= pts.size()) continue;
            pts[size_t(i)] = xf * before[size_t(i)];
            if (onMirrorPlane(m, before[size_t(i)], tol * 0.25)) pts[size_t(i)] = ontoMirrorPlane(m, pts[size_t(i)]);
        }
    }
    if (pt != plan.partners.end())
        for (const auto& [i, m] : pt->second)
            if (i >= 0 && size_t(i) < pts.size()) pts[size_t(i)] = m * (xf * (m * before[size_t(i)]));
    // Soft transform (docs/commands/soft_transform.md): the points round both sides follow, each side by its transform;
    // points on the mirror stay on it.
    if (activeSoftTransform().on) {
        std::vector<std::pair<std::vector<int>, ON_Xform>> groups;
        if (mv != plan.moving.end()) groups.push_back({std::vector<int>(mv->second.begin(), mv->second.end()), xf});
        if (pt != plan.partners.end() && !pt->second.empty()) {
            std::vector<int> idx;
            for (const auto& [i, m] : pt->second) idx.push_back(i);
            const ON_Xform& m = pt->second.begin()->second;
            groups.push_back({idx, m * xf * m});
        }
        softSpreadGroups(doc, *s, before, pts, groups);
        const auto mirrorIt = plan.mirrorOf.find(id);
        const ON_Xform m = mirrorIt != plan.mirrorOf.end() ? mirrorIt->second : pt->second.begin()->second;
        for (size_t i = 0; i < pts.size(); ++i)
            if (pts[i] != before[i] && onMirrorPlane(m, before[i], tol * 0.25)) pts[i] = ontoMirrorPlane(m, pts[i]);
    }
    return subdWithControlPoints(*s, pts);
}

std::vector<PartPlace> partPlaces(const Document& doc, const std::vector<SubDPart>& parts)
{
    std::vector<PartPlace> out;
    for (const SubDPart& p : parts) {
        const Object* o = doc.find(p.id);
        const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) continue;
        const auto pts = subdControlPoints(*s);
        PartPlace place;
        place.kind = p.kind;
        for (int i : subdPartPoints(*s, {p})) place.pts.push_back(pts[size_t(i)]);
        if (!place.pts.empty()) out.push_back(std::move(place));
    }
    return out;
}

std::vector<SubDPart> partsAtPlaces(const Document& doc, const std::vector<PartPlace>& places)
{
    std::vector<SubDPart> out;
    for (const Object& o : doc.objects()) {
        const auto* s = ON_SubD::Cast(o.geometry.get());
        if (!s) continue;
        const SubDNet net = subdNet(*s);
        const SubDIndex x = subdIndex(*s);
        const ON_BoundingBox box = boxOf(net.pts);
        const double tol = std::max(1e-9, 1e-7 * (box.IsValid() ? box.Diagonal().Length() : 1));
        auto at = [&](const ON_3dPoint& p) {
            for (size_t i = 0; i < net.pts.size(); ++i)
                if (net.pts[i].DistanceTo(p) <= tol) return int(i);
            return -1;
        };
        for (const PartPlace& place : places) {
            std::vector<int> idx;
            for (const ON_3dPoint& p : place.pts)
                if (const int i = at(p); i >= 0) idx.push_back(i);
            if (idx.size() != place.pts.size() || idx.empty()) continue;
            if (place.kind == SubDPartVertex) out.push_back({o.id, SubDPartVertex, x.vertexIds[size_t(idx[0])]});
            else if (place.kind == SubDPartEdge && idx.size() == 2) {
                if (const unsigned e = x.edgeId(idx[0], idx[1])) out.push_back({o.id, SubDPartEdge, e});
            } else if (place.kind == SubDPartFace) {
                if (const int f = faceWithPoints(net, idx); f >= 0) out.push_back({o.id, SubDPartFace, x.faceIds[size_t(f)]});
            }
        }
    }
    return out;
}

std::unique_ptr<ON_SubD> subdMirrored(const ON_SubD& s, const ON_Xform& mirror)
{
    auto out = std::make_unique<ON_SubD>(s);
    if (!out->Transform(mirror)) return nullptr;
    if (mirror.Determinant() < 0) out->ReverseOrientation();
    return out;
}

}  // namespace dn
