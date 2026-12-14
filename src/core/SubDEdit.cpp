// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDEdit.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "core/SubD.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"
#include "core/SubDMirrorEdit.h"

namespace dn {

std::map<ObjectId, std::vector<SubDPart>> partsByObject(const Document& doc, unsigned kinds)
{
    std::map<ObjectId, std::vector<SubDPart>> out;
    for (const SubDPart& p : doc.subdParts())
        if (kinds & subdPickBit(p.kind)) out[p.id].push_back(p);
    return out;
}

std::vector<ObjectId> selectedSubDs(const Document& doc)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && ON_SubD::Cast(o->geometry.get())) out.push_back(id);
    return out;
}

NetParts netParts(const ON_SubD& s, const std::vector<SubDPart>& parts)
{
    const SubDIndex x = subdIndex(s);
    NetParts out;
    for (const SubDPart& p : parts) {
        if (p.kind == SubDPartVertex) {
            if (const int i = x.point(p.comp); i >= 0) out.points.push_back(i);
        } else if (p.kind == SubDPartEdge) {
            if (const auto e = x.edge(p.comp); e.first >= 0) out.edges.push_back(e);
        } else if (const int f = x.face(p.comp); f >= 0) {
            out.faces.push_back(f);
        }
    }
    return out;
}

NetParts withSymmetricCopies(const ON_SubD& s, const SubDNet& net, NetParts parts)
{
    // Symmetry editing (docs/commands/subd_symmetry_edit.md): the partners across its mirror in this SubD.
    if (mirrorEdit().on()) parts = mirrorNetParts(net, std::move(parts), mirrorEdit());
    const ON_Symmetry sym = subdSymmetry(s);
    if (!sym.IsSet()) return parts;
    const auto partners = symmetryPartners(net.pts, sym);
    std::set<int> points(parts.points.begin(), parts.points.end());
    for (int v : parts.points)
        for (int w : partners[size_t(v)])
            if (w >= 0) points.insert(w);
    std::set<std::pair<int, int>> edges;
    const auto all = net.edges();
    std::set<std::pair<int, int>> exists;
    for (const auto& [k, n] : all) exists.insert(k);
    for (const auto& [a, b] : parts.edges) {
        edges.insert(SubDNet::key(a, b));
        for (size_t k = 0; k < partners[size_t(a)].size(); ++k) {
            const int pa = partners[size_t(a)][k], pb = partners[size_t(b)][k];
            if (pa >= 0 && pb >= 0 && exists.count(SubDNet::key(pa, pb))) edges.insert(SubDNet::key(pa, pb));
        }
    }
    std::map<std::vector<int>, int> faceOf;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        auto v = net.faces[f];
        std::sort(v.begin(), v.end());
        faceOf[v] = int(f);
    }
    std::set<int> faces(parts.faces.begin(), parts.faces.end());
    for (int f : parts.faces) {
        const size_t copies = net.faces[size_t(f)].empty() ? 0 : partners[size_t(net.faces[size_t(f)][0])].size();
        for (size_t k = 0; k < copies; ++k) {
            std::vector<int> v;
            for (int p : net.faces[size_t(f)]) v.push_back(partners[size_t(p)][k]);
            std::sort(v.begin(), v.end());
            if (const auto it = faceOf.find(v); it != faceOf.end()) faces.insert(it->second);
        }
    }
    parts.points.assign(points.begin(), points.end());
    parts.edges.assign(edges.begin(), edges.end());
    parts.faces.assign(faces.begin(), faces.end());
    return parts;
}

bool replaceWithNet(Document& doc, ObjectId id, const SubDNet& net, std::string& why, const ON_SubD** made)
{
    const Object* o = doc.find(id);
    const auto* old = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    if (!old) {
        why = "That is not a SubD object.";
        return false;
    }
    auto s = subdOfNet(net, old, &why);
    if (!s) return false;
    if (subdSymmetry(*old).IsSet() && !subdSymmetry(*s).IsSet() && why.empty())
        why = "The change broke its symmetry, so the symmetry was removed.";
    if (!doc.replace(id, *s)) {
        why = "The SubD could not be replaced.";
        return false;
    }
    if (made) *made = ON_SubD::Cast(doc.find(id)->geometry.get());
    return true;
}

std::vector<SubDPart> partsFromNet(const ON_SubD& made, ObjectId id, const std::vector<int>& faces,
                                   const std::vector<std::pair<int, int>>& edges, const std::vector<int>& points)
{
    const SubDIndex x = subdIndex(made);
    std::vector<SubDPart> out;
    for (int f : faces)
        if (f >= 0 && size_t(f) < x.faceIds.size()) out.push_back({id, SubDPartFace, x.faceIds[size_t(f)]});
    for (const auto& [a, b] : edges)
        if (const unsigned e = x.edgeId(a, b)) out.push_back({id, SubDPartEdge, e});
    for (int v : points)
        if (v >= 0 && size_t(v) < x.vertexIds.size()) out.push_back({id, SubDPartVertex, x.vertexIds[size_t(v)]});
    return out;
}

std::string deleteSubDParts(Document& doc)
{
    int faces = 0, edges = 0, objects = 0;
    std::string why;
    int missing = 0;  // parts with no partner across the symmetry editing mirror
    for (const auto& [id, parts] : editParts(doc, SubDPickAll, true, &missing)) {
        const Object* o = doc.find(id);
        const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) continue;
        SubDNet net = subdNet(*s);
        const NetParts np = withSymmetricCopies(*s, net, netParts(*s, parts));
        std::set<int> gone(np.faces.begin(), np.faces.end());
        for (int v : np.points)
            for (size_t f = 0; f < net.faces.size(); ++f)
                if (std::find(net.faces[f].begin(), net.faces[f].end(), v) != net.faces[f].end()) gone.insert(int(f));
        // Edges: the two faces either side merged, one edge at a time (faces being deleted are left alone).
        for (const auto& [a, b] : np.edges) {
            const auto fs = net.facesOf(a, b);
            if (fs.size() != 2 || gone.count(fs[0].first) || gone.count(fs[1].first)) continue;
            SubDNet trial = net;
            // Deleting faces later goes by index: merge only while nothing is marked gone yet.
            if (!gone.empty()) continue;
            if (mergeFaces(trial, {fs[0].first, fs[1].first}, &why)) net = trial, ++edges;
        }
        faces += int(gone.size());
        if (!gone.empty()) deleteFaces(net, {gone.begin(), gone.end()});
        if (net.faces.empty()) {
            doc.remove(id);
            ++objects;
            continue;
        }
        std::string w;
        if (replaceWithNet(doc, id, net, w)) ++objects;
        else why = w;
    }
    doc.clearPointSelection();
    if (!objects) return why;
    std::string out;
    if (faces) out += std::to_string(faces) + (faces == 1 ? " SubD face" : " SubD faces") + " deleted";
    if (edges) out += (out.empty() ? "" : ", ") + std::to_string(edges) + (edges == 1 ? " SubD edge" : " SubD edges") + " dissolved";
    return (out.empty() ? "SubD changed." : out + ".") + mirrorMissingText(missing);
}

// ---- symmetry makers

std::unique_ptr<ON_SubD> subdReflected(const ON_SubD& s, const ON_Plane& plane, std::string* why)
{
    SubDNet net = subdNet(s);
    const ON_3dVector n = plane.zaxis;
    const double d = -(n * ON_3dVector(plane.origin));
    auto side = [&](const ON_3dPoint& p) { return n * ON_3dVector(p) + d; };
    const double tol = symmetryTolerance(net.pts);
    // Keep the side with more of the SubD (by face area); the positive side when even.
    double pos = 0, neg = 0;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const double h = side(net.center(int(f)));
        double area = 0;
        const auto& F = net.faces[f];
        for (size_t i = 1; i + 1 < F.size(); ++i)
            area += ON_CrossProduct(net.pts[size_t(F[i])] - net.pts[size_t(F[0])], net.pts[size_t(F[i + 1])] - net.pts[size_t(F[0])]).Length() / 2;
        (h >= 0 ? pos : neg) += area;
    }
    const double sign = pos + 1e-12 >= neg ? 1 : -1;
    std::vector<std::vector<int>> kept;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (sign * side(net.center(int(f))) > tol) kept.push_back(net.faces[f]);
    if (kept.empty()) {
        if (why) *why = "No part of the SubD lies on the side kept.";
        return nullptr;
    }
    net.faces = kept;
    net.compact();
    // Points across or on the plane put on it.
    std::vector<bool> on(net.pts.size(), false);
    for (size_t i = 0; i < net.pts.size(); ++i)
        if (sign * side(net.pts[i]) <= tol) {
            net.pts[i] = net.pts[i] - side(net.pts[i]) * n;
            on[i] = true;
        }
    ON_Xform mirror;
    mirror.Mirror(plane.origin, n);
    std::vector<int> twin(net.pts.size());
    const size_t count = net.pts.size();
    for (size_t i = 0; i < count; ++i) {
        if (on[i]) {
            twin[i] = int(i);
            continue;
        }
        twin[i] = int(net.pts.size());
        net.pts.push_back(mirror * net.pts[i]);
    }
    const size_t faces = net.faces.size();
    for (size_t f = 0; f < faces; ++f) {
        std::vector<int> F;
        for (int v : net.faces[f]) F.push_back(twin[size_t(v)]);
        std::reverse(F.begin(), F.end());
        net.faces.push_back(F);
    }
    const auto creases = net.creases;
    for (const auto& [a, b] : creases) net.creases.insert(SubDNet::key(twin[size_t(a)], twin[size_t(b)]));
    const auto corners = net.corners;
    for (int v : corners) {
        if (on[size_t(v)]) net.corners.erase(v);  // joined across the plane now
        else net.corners.insert(twin[size_t(v)]);
    }
    // Edges along the plane were open; they join the two halves now and are smooth.
    auto out = subdOfNet(net, &s, why);
    if (!out) return nullptr;
    ON_PlaneEquation e;
    e.Create(plane.origin, sign * n);
    setSubDSymmetry(*out, ON_Symmetry::CreateReflectSymmetry(e, ON_Symmetry::Coordinates::Object));
    return out;
}

std::unique_ptr<ON_SubD> subdRadiated(const ON_SubD& s, const ON_Line& axis, const ON_3dVector& zeroDir, int count, std::string* why)
{
    if (count < 2 || count > 64 || !axis.IsValid() || axis.Length() <= 0) {
        if (why) *why = "Radiate needs an axis and 2 to 64 copies.";
        return nullptr;
    }
    SubDNet net = subdNet(s);
    ON_3dVector a = axis.Direction();
    a.Unitize();
    ON_3dVector u = zeroDir - (zeroDir * a) * a;
    if (!u.Unitize()) u.PerpendicularTo(a), u.Unitize();
    const ON_3dVector v = ON_CrossProduct(a, u);
    const double wedge = 2 * ON_PI / count;
    auto angleOf = [&](const ON_3dPoint& p) {
        const ON_3dVector r = p - axis.from;
        double t = std::atan2(r * v, r * u);
        if (t < 0) t += 2 * ON_PI;
        return t;
    };
    auto radius = [&](const ON_3dPoint& p) {
        const ON_3dVector r = p - axis.from;
        return (r - (r * a) * a).Length();
    };
    const double tol = symmetryTolerance(net.pts);
    std::vector<std::vector<int>> kept;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint c = net.center(int(f));
        if (radius(c) <= tol) continue;
        const double t = angleOf(c);
        if (t >= 0 && t < wedge) kept.push_back(net.faces[f]);
    }
    if (kept.empty()) {
        if (why) *why = "No faces lie in the first slice round the axis.";
        return nullptr;
    }
    net.faces = kept;
    net.compact();
    // Mean edge length, for how near a point must be to the slice's sides to be put on them.
    double mean = 0;
    const auto edges = net.edges();
    for (const auto& [k, c] : edges) mean += net.pts[size_t(k.first)].DistanceTo(net.pts[size_t(k.second)]);
    mean = edges.empty() ? 1 : mean / double(edges.size());
    const double near = 0.25 * mean;
    ON_Xform turn;
    turn.Rotation(wedge, a, axis.from);
    // Points on the axis go onto it; points near the start side onto it; points near the end side onto the turned
    // place of the start side's point they meet (so the copies join exactly).
    std::vector<int> startSide;
    for (size_t i = 0; i < net.pts.size(); ++i) {
        ON_3dPoint& p = net.pts[i];
        if (radius(p) <= near * 0.5) {
            p = axis.ClosestPointTo(p);
            continue;
        }
        const ON_3dVector r = p - axis.from;
        if (std::abs(r * v) <= near && r * u > 0) {
            p = p - (r * v) * v;
            startSide.push_back(int(i));
        }
    }
    const ON_3dVector endNormal = ON_CrossProduct(a, turn * u - ON_3dPoint::Origin);  // across the end side
    (void)endNormal;
    for (size_t i = 0; i < net.pts.size(); ++i) {
        if (std::find(startSide.begin(), startSide.end(), int(i)) != startSide.end()) continue;
        int best = -1;
        double bestD = near;
        for (int sIdx : startSide) {
            const double dd = (turn * net.pts[size_t(sIdx)]).DistanceTo(net.pts[i]);
            if (dd < bestD) bestD = dd, best = sIdx;
        }
        if (best >= 0) net.pts[i] = turn * net.pts[size_t(best)];
    }
    SubDNet all = net;
    for (int k = 1; k < count; ++k) {
        SubDNet copy = net;
        ON_Xform r;
        r.Rotation(wedge * k, a, axis.from);
        for (ON_3dPoint& p : copy.pts) p = r * p;
        all.append(copy);
    }
    // Copies meet where their sides touch, and on the axis.
    weldPoints(all, tol, false);
    // Open edges now inside are smooth; corners on the joins are let go.
    auto out = subdOfNet(all, &s, why);
    if (!out) return nullptr;
    setSubDSymmetry(*out, ON_Symmetry::CreateRotateSymmetry(axis, unsigned(count), ON_Symmetry::Coordinates::Object));
    return out;
}

ON_Symmetry findRadiate(const ON_SubD& s, const std::vector<ON_3dVector>& directions)
{
    const auto pts = subdControlPoints(s);
    if (pts.size() < 3) return ON_Symmetry::Unset;
    ON_3dPoint mid(0, 0, 0);
    for (const auto& p : pts) mid += p;
    mid = mid / double(pts.size());
    ON_Symmetry best = ON_Symmetry::Unset;
    unsigned bestCount = 1;
    for (ON_3dVector dir : directions) {
        if (!dir.Unitize()) continue;
        const ON_Line axis(mid, mid + dir);
        for (unsigned n = 64; n >= 2 && n > bestCount; --n) {
            const ON_Symmetry sym = ON_Symmetry::CreateRotateSymmetry(axis, n, ON_Symmetry::Coordinates::Object);
            if (sym.IsSet() && pointsSymmetric(pts, sym)) {
                best = sym, bestCount = n;
                break;
            }
        }
    }
    return best;
}

}  // namespace dn
