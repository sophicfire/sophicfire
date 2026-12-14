// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDInset.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/SubDEdit.h"
#include "core/SubDPicking.h"

namespace dn {

namespace {

constexpr double kFar = 1e300;

double toSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector e = b - a;
    const double l2 = e * e;
    const double t = l2 > 0 ? std::clamp(((p - a) * e) / l2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * e);
}
double toRim(const SubDNet& net, const SubDInsetRegion& r, const ON_3dPoint& p)
{
    double best = kFar;
    for (const auto& [u, w] : r.rim) best = std::min(best, toSegment(p, net.pts[size_t(u)], net.pts[size_t(w)]));
    return best < kFar ? best : 0.0;
}

bool rayMeets(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double& t)
{
    const ON_3dVector e1 = b - a, e2 = c - a, h = ON_CrossProduct(d, e2);
    const double det = e1 * h;
    if (std::abs(det) < 1e-20) return false;
    const ON_3dVector s = o - a;
    const double u = (s * h) / det;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = (d * q) / det;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = (e2 * q) / det;
    return true;
}

// The place of segment a-b nearest the line o + s d, and how far off the line it is.
double nearLine(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, ON_3dPoint& at)
{
    const ON_3dVector e = b - a, w = a - o;
    const double ee = e * e, de = d * e, den = ee - de * de;
    const double t = std::clamp(ee < 1e-30 ? 0.0 : std::abs(den) < 1e-14 * ee ? 0.5 : (de * (d * w) - (e * w)) / den, 0.0, 1.0);
    at = a + t * e;
    return at.DistanceTo(o + ((at - o) * d) * d);
}

}  // namespace

int SubDInset::regionCount() const
{
    int n = 0;
    for (const auto& o : objects) n += int(o.regions.size());
    return n;
}
int SubDInset::faceCount() const
{
    int n = 0;
    for (const auto& o : objects)
        for (const auto& r : o.regions) n += int(r.faces.size());
    return n;
}

SubDInset subdInsetOf(const Document& doc)
{
    SubDInset out;
    out.most = kFar;
    for (const auto& [id, parts] : partsByObject(doc, SubDPickFaces)) {
        const Object* o = doc.find(id);
        const ON_SubD* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
        if (!s) continue;
        SubDInsetObject ob;
        ob.id = id;
        ob.geometry = o->geometry;
        ob.net = subdNet(*s);
        const NetParts picked = netParts(*s, parts);
        ob.picked = picked.faces;
        for (const auto& faces : faceRegions(ob.net, withSymmetricCopies(*s, ob.net, picked).faces, 0)) {
            SubDInsetRegion r;
            r.faces = faces;
            std::map<std::pair<int, int>, int> uses;
            for (int f : faces) {
                const auto& F = ob.net.faces[size_t(f)];
                for (size_t i = 0; i < F.size(); ++i) ++uses[SubDNet::key(F[i], F[(i + 1) % F.size()])];
            }
            for (const auto& [e, n] : uses)
                if (n == 1) r.rim.push_back(e);
            if (r.rim.empty()) continue;  // a whole closed surface: no rim to pull in
            out.most = std::min(out.most, insetWidthLimit(ob.net, faces));
            ob.regions.push_back(std::move(r));
        }
        if (ob.regions.empty()) continue;
        ob.skin = knifeSkin(ob.net, o->geometry, !subdNetShown(doc, *o));
        out.objects.push_back(std::move(ob));
    }
    if (out.objects.empty()) out.most = 0;
    return out;
}

double subdInsetHeld(const SubDInset& in, double width)
{
    return std::clamp(width, 0.0, 0.99 * in.most);  // just short of where a face shrinks to nothing
}

double subdInsetWidthAt(const SubDInset& in, const KnifeView& view, const ON_Line& ray,
                        const std::function<double(const ON_3dPoint&)>& pixel, ON_3dPoint* on)
{
    ON_3dVector d = ray.Direction();
    if (!d.Unitize()) return 0;
    const bool eye = view.set && view.perspective;
    const ON_3dPoint o = ray.from;
    struct Found {
        const SubDInsetObject* object = nullptr;
        const SubDInsetRegion* region = nullptr;
        int face = -1;
        ON_3dPoint at = ON_3dPoint::UnsetPoint;
        double order = kFar;
    } under, beside, edgeOn;
    for (const auto& ob : in.objects)
        for (const auto& r : ob.regions) {
            // How squarely the region is seen: its area as seen against its own.
            double seen = 0, area = 0;
            for (int f : r.faces)
                for (int i = ob.skin.from[size_t(f)]; i < ob.skin.from[size_t(f) + 1]; ++i) {
                    const auto& T = ob.skin.triangles[size_t(i)];
                    const ON_3dPoint &a = ob.skin.pts[size_t(T[0])], &b = ob.skin.pts[size_t(T[1])], &c = ob.skin.pts[size_t(T[2])];
                    const ON_3dVector n = ON_CrossProduct(b - a, c - a);
                    area += n.Length();
                    seen += std::abs(n * (view.set ? view.lookAt(a) : d));
                }
            if (!(area > 0)) continue;
            if (seen < 0.1 * area) {
                for (const auto& [u, w] : r.rim) {
                    const auto it = ob.skin.lineOf.find({u, w});
                    if (it == ob.skin.lineOf.end()) continue;
                    const auto& P = ob.skin.lines[size_t(it->second)].pts;
                    for (size_t j = 0; j + 1 < P.size(); ++j) {
                        ON_3dPoint at;
                        const double off = nearLine(o, d, P[j], P[j + 1], at);
                        if (eye && (at - o) * d <= 0) continue;
                        const double px = pixel ? pixel(at) : 0;
                        const double gap = px > 0 ? off / px : off;
                        if (gap < edgeOn.order) edgeOn = {&ob, &r, -1, at, gap};
                    }
                }
                continue;
            }
            for (int f : r.faces)
                for (int i = ob.skin.from[size_t(f)]; i < ob.skin.from[size_t(f) + 1]; ++i) {
                    const auto& T = ob.skin.triangles[size_t(i)];
                    const ON_3dPoint* c[3] = {&ob.skin.pts[size_t(T[0])], &ob.skin.pts[size_t(T[1])], &ob.skin.pts[size_t(T[2])]};
                    double z = 0;
                    if (rayMeets(o, d, *c[0], *c[1], *c[2], z) && (!eye || z > 0)) {
                        if (z < under.order) under = {&ob, &r, f, o + z * d, z};
                        continue;
                    }
                    if (under.region) continue;
                    for (int k = 0; k < 3; ++k) {
                        ON_3dPoint at;
                        double gap = nearLine(o, d, *c[k], *c[(k + 1) % 3], at);
                        const double depth = (at - o) * d;
                        if (eye && depth <= 0) continue;
                        if (eye) gap /= depth;  // as it looks from the eye
                        if (gap < beside.order) beside = {&ob, &r, f, at, gap};
                    }
                }
        }
    const Found& use = under.region ? under : beside;
    if (use.region) {
        if (on) *on = use.at;
        return toRim(use.object->net, *use.region, use.object->skin.onNet(use.object->net, use.face, use.at));
    }
    if (!edgeOn.region) return 0;
    if (on) *on = edgeOn.at;
    return edgeOn.at.DistanceTo(o + ((edgeOn.at - o) * d) * d);
}

double subdInsetWidthNear(const SubDInset& in, const ON_3dPoint& p)
{
    double best = kFar, width = 0;
    for (const auto& ob : in.objects)
        for (const auto& r : ob.regions) {
            SubDNet only;
            only.pts = ob.net.pts;
            for (int f : r.faces) only.faces.push_back(ob.net.faces[size_t(f)]);
            double off = 0;
            const KnifeSpot s = knifeLocate(only, p, 0, &off);
            if (s && off < best) best = off, width = toRim(ob.net, r, s.at);
        }
    return width;
}

std::vector<std::vector<ON_3dPoint>> subdInsetLook(const SubDInset& in, double width)
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (!(width > 0)) return out;
    for (const auto& ob : in.objects) {
        SubDNet net = ob.net;
        std::set<std::pair<int, int>> edges;
        for (const auto& r : ob.regions) {
            const std::set<std::pair<int, int>> rim(r.rim.begin(), r.rim.end());
            std::vector<int> all = insetRegion(net, r.faces, width);
            all.insert(all.end(), r.faces.begin(), r.faces.end());
            for (int f : all) {
                const auto& F = net.faces[size_t(f)];
                for (size_t i = 0; i < F.size(); ++i)
                    if (const auto k = SubDNet::key(F[i], F[(i + 1) % F.size()]); ob.skin.smooth || !rim.count(k)) edges.insert(k);
            }
        }
        const std::vector<std::pair<int, int>> list(edges.begin(), edges.end());
        if (!ob.skin.smooth) {
            for (const auto& [a, b] : list) out.push_back({net.pts[size_t(a)], net.pts[size_t(b)]});
            continue;
        }
        // Many edges: eight pieces to a line are enough to follow the mouse (the points are on the same curves).
        for (auto& l : netLimit(net, list, std::max(list.size() > 40 ? std::min(ob.skin.levels, 3) : ob.skin.levels, 2)).lines)
            if (l.size() >= 2) out.push_back(std::move(l));
    }
    return out;
}

bool subdInsetMake(Document& doc, const SubDInset& in, double width, std::string& why)
{
    std::vector<SubDPart> inner;
    for (const auto& ob : in.objects) {
        SubDNet net = ob.net;
        for (const auto& r : ob.regions) insetRegion(net, r.faces, width);
        const ON_SubD* made = nullptr;
        if (!replaceWithNet(doc, ob.id, net, why, &made)) return false;
        for (const SubDPart& p : partsFromNet(*made, ob.id, ob.picked)) inner.push_back(p);
    }
    doc.setSubDParts(inner);
    return !in.objects.empty();
}

}  // namespace dn
