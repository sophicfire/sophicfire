// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 42A: residential sunlight to the code, facade patches, the year's wind (AnalysisCode.h).
#include "core/AnalysisCode.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

#include "../../nodepacks/environment/Solar.h"  // own code: the NOAA / Meeus sun position (header only)
#include "core/Meshing.h"
#include "core/nodes/Attributes.h"

namespace dn {

using Tri = std::array<ON_3dPoint, 3>;

// ---------------------------------------------------------------- the standard days

const std::vector<SunlightStandard>& sunlightStandards()
{
    // GB 50180-2018: 大寒日 (about 20 January) with 8:00-16:00, 冬至日 (about 22 December) with 9:00-15:00, true solar time.
    static const std::vector<SunlightStandard> s = {{"dahan", "大寒日", 1, 20, 8, 16}, {"dongzhi", "冬至日", 12, 22, 9, 15}};
    return s;
}

const SunlightStandard* sunlightStandard(const std::string& id)
{
    for (const auto& s : sunlightStandards())
        if (id == s.id) return &s;
    return nullptr;
}

// ---------------------------------------------------------------- triangles and a ray tree

std::vector<Tri> geometryTriangles(const std::vector<std::shared_ptr<const ON_Geometry>>& gs)
{
    std::vector<Tri> tris;
    auto addMesh = [&](const std::vector<ON_3dPoint>& v, const std::vector<std::array<int, 4>>& f) {
        for (const auto& q : f) {
            tris.push_back({v[size_t(q[0])], v[size_t(q[1])], v[size_t(q[2])]});
            if (q[2] != q[3]) tris.push_back({v[size_t(q[0])], v[size_t(q[2])], v[size_t(q[3])]});
        }
    };
    auto addBrep = [&](const ON_Brep& b) {
        const DisplayMesh dm = meshBrep(b);
        std::vector<std::array<int, 4>> f;
        for (const auto& q : dm.faces) f.push_back({q[0], q[1], q[2], q[3]});
        addMesh(dm.vertices, f);
    };
    for (const auto& g : gs) {
        if (!g) continue;
        if (const auto* b = ON_Brep::Cast(g.get())) addBrep(*b);
        else if (const auto* e = ON_Extrusion::Cast(g.get())) {
            std::unique_ptr<ON_Brep> bb(e->BrepForm());
            if (bb) addBrep(*bb);
        } else if (const auto* m = ON_Mesh::Cast(g.get())) {
            std::vector<ON_3dPoint> v;
            for (int i = 0; i < m->m_V.Count(); ++i) v.push_back(ON_3dPoint(m->m_V[i]));
            std::vector<std::array<int, 4>> f;
            for (int i = 0; i < m->m_F.Count(); ++i) f.push_back({m->m_F[i].vi[0], m->m_F[i].vi[1], m->m_F[i].vi[2], m->m_F[i].vi[3]});
            addMesh(v, f);
        }
    }
    return tris;
}

namespace {

// A bounding volume tree over triangles (median splits), for "does this ray meet anything".
class RayTree {
public:
    explicit RayTree(std::vector<Tri> t) : m_t(std::move(t))
    {
        m_idx.resize(m_t.size());
        for (size_t i = 0; i < m_idx.size(); ++i) m_idx[i] = int(i);
        if (!m_t.empty()) build(0, int(m_t.size()));
    }
    // Card 46B: each triangle's owner (an index; a ray can leave one owner out).
    RayTree(std::vector<Tri> t, std::vector<int> owners) : RayTree(std::move(t)) { m_owner = std::move(owners); }
    bool blocked(const ON_3dPoint& o, const ON_3dVector& d, double tmax, int except = -1) const
    {
        if (m_nodes.empty()) return false;
        const double inv[3] = {1 / (std::fabs(d.x) > 1e-300 ? d.x : 1e-300), 1 / (std::fabs(d.y) > 1e-300 ? d.y : 1e-300),
                               1 / (std::fabs(d.z) > 1e-300 ? d.z : 1e-300)};
        int stack[128];
        int sp = 0;
        stack[sp++] = 0;
        while (sp) {
            const Node& n = m_nodes[size_t(stack[--sp])];
            double t0 = 0, t1 = tmax;
            bool miss = false;
            for (int a = 0; a < 3 && !miss; ++a) {
                double ta = (n.lo[a] - o[a]) * inv[a], tb = (n.hi[a] - o[a]) * inv[a];
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta), t1 = std::min(t1, tb);
                miss = t0 > t1;
            }
            if (miss) continue;
            if (n.count) {
                for (int k = n.first; k < n.first + n.count; ++k) {
                    const size_t ti = size_t(m_idx[size_t(k)]);
                    if (except >= 0 && ti < m_owner.size() && m_owner[ti] == except) continue;
                    if (hit(m_t[ti], o, d, tmax)) return true;
                }
            } else if (sp < 126) {
                stack[sp++] = n.left, stack[sp++] = n.right;
            }
        }
        return false;
    }

private:
    struct Node {
        double lo[3], hi[3];
        int left = 0, right = 0, first = 0, count = 0;
    };
    static bool hit(const Tri& t, const ON_3dPoint& a, const ON_3dVector& d, double tmax)
    {
        const ON_3dVector e1 = t[1] - t[0], e2 = t[2] - t[0];
        const ON_3dVector p = ON_CrossProduct(d, e2);
        const double det = e1 * p;
        if (std::fabs(det) < 1e-14) return false;
        const ON_3dVector s = a - t[0];
        const double u = (s * p) / det;
        if (u < 0 || u > 1) return false;
        const ON_3dVector q = ON_CrossProduct(s, e1);
        const double v = (d * q) / det;
        if (v < 0 || u + v > 1) return false;
        const double tt = (e2 * q) / det;
        return tt > 1e-9 && tt < tmax;
    }
    int build(int first, int count)
    {
        const int id = int(m_nodes.size());
        m_nodes.push_back({});
        Node n;
        for (int a = 0; a < 3; ++a) n.lo[a] = 1e300, n.hi[a] = -1e300;
        for (int k = first; k < first + count; ++k)
            for (const auto& p : m_t[size_t(m_idx[size_t(k)])])
                for (int a = 0; a < 3; ++a) n.lo[a] = std::min(n.lo[a], p[a]), n.hi[a] = std::max(n.hi[a], p[a]);
        if (count <= 4) {
            n.first = first, n.count = count;
            m_nodes[size_t(id)] = n;
            return id;
        }
        int axis = 0;
        for (int a = 1; a < 3; ++a)
            if (n.hi[a] - n.lo[a] > n.hi[axis] - n.lo[axis]) axis = a;
        auto c = [&](int i) {
            const Tri& t = m_t[size_t(i)];
            return t[0][axis] + t[1][axis] + t[2][axis];
        };
        const int mid = first + count / 2;
        std::nth_element(m_idx.begin() + first, m_idx.begin() + mid, m_idx.begin() + first + count, [&](int x, int y) { return c(x) < c(y); });
        m_nodes[size_t(id)] = n;
        const int l = build(first, mid - first);
        const int r = build(mid, first + count - mid);
        m_nodes[size_t(id)].left = l;
        m_nodes[size_t(id)].right = r;
        return id;
    }
    std::vector<Tri> m_t;
    std::vector<int> m_idx;
    std::vector<Node> m_nodes;
    std::vector<int> m_owner;
};

ON_3dVector triNormal(const Tri& t)
{
    ON_3dVector n = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
    return n.Unitize() ? n : ON_3dVector::UnsetVector;
}

// Coplanar triangles of one building, with a frame in their plane: u along, v up (vertical faces) or north (roofs),
// both seen from outside.
struct PlaneGroup {
    ON_3dVector n, u, v;
    ON_3dPoint o;
    std::vector<Tri> tris;
    double umin = 1e300, umax = -1e300, vmin = 1e300, vmax = -1e300;
};

std::vector<PlaneGroup> planeGroups(const std::vector<Tri>& tris, double unit)
{
    std::map<std::array<long long, 4>, size_t> at;
    std::vector<PlaneGroup> out;
    for (const Tri& t : tris) {
        const ON_3dVector n = triNormal(t);
        if (!n.IsValid()) continue;
        // Area too small to matter (a sliver of the mesher).
        if (ON_CrossProduct(t[1] - t[0], t[2] - t[0]).Length() < 1e-10 * unit * unit) continue;
        const double d = n * ON_3dVector(t[0]);
        const std::array<long long, 4> key = {std::llround(n.x * 60), std::llround(n.y * 60), std::llround(n.z * 60), std::llround(d / (0.05 * unit))};
        auto it = at.find(key);
        if (it == at.end()) {
            PlaneGroup g;
            g.n = n;
            g.u = std::fabs(n.z) < 0.99 ? ON_CrossProduct(ON_3dVector::ZAxis, n) : ON_3dVector::XAxis;
            g.u.Unitize();
            g.v = ON_CrossProduct(n, g.u);
            g.v.Unitize();
            g.o = t[0];
            it = at.emplace(key, out.size()).first;
            out.push_back(std::move(g));
        }
        PlaneGroup& g = out[it->second];
        g.tris.push_back(t);
        for (const auto& p : t) {
            const ON_3dVector r = p - g.o;
            g.umin = std::min(g.umin, r * g.u), g.umax = std::max(g.umax, r * g.u);
            g.vmin = std::min(g.vmin, r * g.v), g.vmax = std::max(g.vmax, r * g.v);
        }
    }
    return out;
}

bool insideGroup(const PlaneGroup& g, double u, double v, double eps)
{
    for (const Tri& t : g.tris) {
        double x[3], y[3];
        for (int k = 0; k < 3; ++k) {
            const ON_3dVector r = t[size_t(k)] - g.o;
            x[k] = r * g.u, y[k] = r * g.v;
        }
        const double d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2]);
        if (std::fabs(d) < 1e-18) continue;
        const double a = ((y[1] - y[2]) * (u - x[2]) + (x[2] - x[1]) * (v - y[2])) / d;
        const double b = ((y[2] - y[0]) * (u - x[2]) + (x[0] - x[2]) * (v - y[2])) / d;
        if (a >= -eps && b >= -eps && 1 - a - b >= -eps) return true;
    }
    return false;
}

ON_3dVector turnNorth(const ON_3dVector& d, double north)
{
    const double a = north * ON_PI / 180, c = std::cos(a), s = std::sin(a);
    return ON_3dVector(d.x * c - d.y * s, d.x * s + d.y * c, d.z);
}

}  // namespace

// ---------------------------------------------------------------- sunlight

std::vector<ON_3dVector> sunlightVectors(const SunlightParams& p, double* minutesEach)
{
    std::vector<ON_3dVector> out;
    const double step = std::clamp(p.stepMinutes, 0.25, 30.0);
    if (minutesEach) *minutesEach = step;
    const int n = int(std::lround((p.end - p.start) * 60 / step));
    // True solar time to local standard time: the equation of time at noon (it moves under a second over the day).
    const sfenv::SunPosition noon = sfenv::sunPosition(p.latitude, p.longitude, p.timeZone, p.year, p.month, p.day, 12, false);
    const double shift = (noon.equationOfTime + 4 * p.longitude - 60 * p.timeZone) / 60;  // solar = local + shift
    for (int i = 0; i < n; ++i) {
        const double solar = p.start + (i + 0.5) * step / 60;
        const sfenv::SunPosition s = sfenv::sunPosition(p.latitude, p.longitude, p.timeZone, p.year, p.month, p.day, solar - shift, false);
        if (s.altitude <= 0) continue;
        out.push_back(turnNorth(ON_3dVector(s.x, s.y, s.z), p.north));
    }
    return out;
}

namespace {

double hoursAt(const ON_3dPoint& p, const ON_3dVector& n, const RayTree& tree, const std::vector<ON_3dVector>& suns, double each, double mpu)
{
    const ON_3dPoint o = p + n * (0.05 / mpu);
    const double far = 3000 / mpu;
    int lit = 0;
    for (const auto& s : suns)
        if (n * s > 1e-9 && !tree.blocked(o, s, far)) ++lit;
    return lit * each / 60;
}

}  // namespace

double sunlightHoursAt(const ON_3dPoint& p, const ON_3dVector& n, const std::vector<std::array<ON_3dPoint, 3>>& blockers, const SunlightParams& params)
{
    double each = 1;
    const auto suns = sunlightVectors(params, &each);
    const RayTree tree(blockers);
    ON_3dVector nn = n;
    nn.Unitize();
    return hoursAt(p, nn, tree, suns, each, std::max(1e-12, params.metersPerUnit));
}

std::vector<double> sunlightHoursAtPoints(const std::vector<ON_3dPoint>& points, const std::vector<ON_3dVector>& normals,
                                          const std::vector<std::shared_ptr<const ON_Geometry>>& blockers, const SunlightParams& p,
                                          const std::atomic<bool>* cancel)
{
    std::vector<double> hours(points.size(), 0.0);
    if (points.empty()) return hours;
    const double mpu = std::max(1e-12, p.metersPerUnit);
    double each = 1;
    const auto suns = sunlightVectors(p, &each);
    const RayTree tree(geometryTriangles(blockers));
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (;;) {
            if (cancel && cancel->load()) return;
            const size_t i = next.fetch_add(16);
            if (i >= points.size()) return;
            for (size_t k = i; k < std::min(i + 16, points.size()); ++k) {
                ON_3dVector n = k < normals.size() ? normals[k] : ON_3dVector::ZeroVector;
                if (!n.Unitize()) continue;  // no facing: no sun counted
                hours[k] = hoursAt(points[k], n, tree, suns, each, mpu);
            }
        }
    };
    const unsigned nt = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < nt && t * 64 < points.size(); ++t) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    return hours;
}

namespace {

// Card 46B: whether p lies on one of the triangles (within tol of its plane, inside it).
bool onTriangles(const ON_3dPoint& p, const std::vector<Tri>& tris, double tol)
{
    for (const Tri& t : tris) {
        ON_3dVector n = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
        if (!n.Unitize()) continue;
        if (std::fabs((p - t[0]) * n) > tol) continue;
        if (ON_CrossProduct(t[1] - t[0], p - t[0]) * n >= -tol * (t[1] - t[0]).Length() && ON_CrossProduct(t[2] - t[1], p - t[1]) * n >= -tol * (t[2] - t[1]).Length() &&
            ON_CrossProduct(t[0] - t[2], p - t[2]) * n >= -tol * (t[0] - t[2]).Length())
            return true;
    }
    return false;
}

}  // namespace

std::vector<std::array<ON_3dPoint, 3>> sunlightBlankFaces(const ON_Geometry& g, const void* attrsIn)
{
    namespace at = dn::nodes::attr;
    std::vector<Tri> out;
    at::AttrPtr own;
    const at::Attributes* a = static_cast<const at::Attributes*>(attrsIn);
    if (!a) {
        own = at::loadFromGeometry(g);
        a = own.get();
    }
    if (!a) return out;
    std::unique_ptr<ON_Brep> made;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const auto* e = ON_Extrusion::Cast(&g)) made.reset(e->BrepForm()), b = made.get();
    const ON_Mesh* mesh = ON_Mesh::Cast(&g);
    const size_t nf = b ? size_t(b->m_F.Count()) : mesh ? size_t(mesh->m_F.Count()) : 0;
    auto faceCol = [&](const char* name) {
        const at::Column* c = a->find(name);
        return c && c->domain == at::Domain::Face && c->size() == nf ? c : nullptr;
    };
    const at::Column* cw = faceCol("window");
    const at::Column* cp = faceCol("party");
    const at::Column* cb = faceCol("blank");
    if (!nf || (!cw && !cp && !cb)) return out;
    for (size_t i = 0; i < nf; ++i) {
        bool isBlank = (cp && cp->numberAt(i) != 0) || (cb && cb->numberAt(i) != 0);
        if (!isBlank && cw) {
            if (cw->type == at::AType::Text) {
                std::string w = cw->txt[i];
                std::transform(w.begin(), w.end(), w.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
                isBlank = w == "none" || w == "blank" || w == "solid" || w == "wall" || w == "实墙" || w == "无";
            } else {
                isBlank = std::llround(cw->numberAt(i)) == 0;
            }
        }
        if (!isBlank) continue;
        if (b) {
            std::unique_ptr<ON_Brep> f(b->DuplicateFace(int(i), false));
            if (!f) continue;
            const auto t = geometryTriangles({std::shared_ptr<const ON_Geometry>(f.release())});
            out.insert(out.end(), t.begin(), t.end());
        } else {
            const ON_MeshFace& q = mesh->m_F[int(i)];
            out.push_back({ON_3dPoint(mesh->m_V[q.vi[0]]), ON_3dPoint(mesh->m_V[q.vi[1]]), ON_3dPoint(mesh->m_V[q.vi[2]])});
            if (q.IsQuad()) out.push_back({ON_3dPoint(mesh->m_V[q.vi[0]]), ON_3dPoint(mesh->m_V[q.vi[2]]), ON_3dPoint(mesh->m_V[q.vi[3]])});
        }
    }
    return out;
}

SunlightResult computeSunlight(const std::vector<std::shared_ptr<const ON_Geometry>>& buildings, const std::vector<std::shared_ptr<const ON_Geometry>>& blockers,
                               const SunlightParams& p, const std::atomic<bool>* cancel, const std::function<void(double)>& progress)
{
    const auto t0 = std::chrono::steady_clock::now();
    SunlightResult r;
    r.params = p;
    const double mpu = std::max(1e-12, p.metersPerUnit), m = 1 / mpu;  // one metre in model units
    double each = 1;
    const auto suns = sunlightVectors(p, &each);
    // The blockers' triangles, each knowing whose it is (a building's own faces are left out of its party-wall probe).
    std::vector<Tri> all;
    std::vector<int> owners;
    for (size_t k = 0; k < blockers.size(); ++k) {
        const auto t = geometryTriangles({blockers[k]});
        all.insert(all.end(), t.begin(), t.end());
        owners.insert(owners.end(), t.size(), int(k));
    }
    const RayTree tree(std::move(all), std::move(owners));
    const double fh = std::max(1.0, p.floorHeight) * m, sill = std::clamp(p.sill, 0.0, p.floorHeight) * m, spacing = std::max(0.5, p.spacing) * m;
    for (size_t b = 0; b < buildings.size(); ++b) {
        r.names.push_back(std::to_string(b + 1) + "#");
        if (!buildings[b]) continue;
        ON_BoundingBox box;
        buildings[b]->GetBoundingBox(box, false);
        if (!box.IsValid()) continue;
        const int floors = std::max(1, int(std::floor((box.m_max.z - box.m_min.z) / fh + 1e-6)));
        const std::vector<Tri>* blank = b < p.blank.size() && !p.blank[b].empty() ? &p.blank[b] : nullptr;
        int self = -1;
        for (size_t k = 0; k < blockers.size() && self < 0; ++k)
            if (blockers[k].get() == buildings[b].get()) self = int(k);
        for (const PlaneGroup& g : planeGroups(geometryTriangles({buildings[b]}), m)) {
            if (std::fabs(g.n.z) > 0.15) continue;  // roofs and soffits: no windows
            // Only the facades that could get the hours with nothing in the way (a north wall in winter gets none).
            int could = 0;
            for (const auto& s : suns) could += g.n * s > 1e-9;
            if (could * each / 60 < p.required - 1e-9) continue;
            const double W = g.umax - g.umin;
            const int nu = std::max(1, int(std::lround(W / spacing)));
            // Card 46B: a party wall (another building against it) or a blank wall gets no window points.
            int kept = 0, party = 0, blanked = 0;
            for (int k = 0; k < floors; ++k) {
                const double z = box.m_min.z + k * fh + sill;
                for (int j = 0; j < nu; ++j) {
                    const double u = g.umin + (j + 0.5) * W / nu;
                    // the point on the plane at height z: v measured from o along the plane's up
                    const double vz = g.v.z;
                    if (std::fabs(vz) < 1e-9) continue;
                    const double v = (z - g.o.z - u * g.u.z) / vz;
                    if (!insideGroup(g, u, v, 1e-9)) continue;
                    SunlightSample s;
                    s.p = g.o + g.u * u + g.v * v;
                    s.n = g.n;
                    s.building = int(b), s.floor = k + 1;
                    if (blank && onTriangles(s.p, *blank, 0.02 * m)) {
                        ++blanked;
                        continue;
                    }
                    if (p.skipParty && self >= 0 && tree.blocked(s.p - s.n * (0.05 * m), s.n, 0.35 * m, self)) {
                        ++party;
                        continue;
                    }
                    ++kept;
                    r.samples.push_back(s);
                }
            }
            if (!kept && blanked >= party && blanked) ++r.blankFacades;
            else if (!kept && party) ++r.partyFacades;
            else r.partyPoints += party;
        }
    }
    // The hours, the samples shared out over the cores.
    std::atomic<size_t> next{0}, doneCount{0};
    auto work = [&](bool report) {
        for (;;) {
            if (cancel && cancel->load()) return;
            const size_t i = next.fetch_add(16);
            if (i >= r.samples.size()) return;
            for (size_t k = i; k < std::min(i + 16, r.samples.size()); ++k) r.samples[k].hours = hoursAt(r.samples[k].p, r.samples[k].n, tree, suns, each, mpu);
            const size_t d = doneCount.fetch_add(std::min<size_t>(16, r.samples.size() - i)) + 16;
            if (report && progress) progress(std::min(1.0, double(d) / double(std::max<size_t>(1, r.samples.size()))));
        }
    };
    const unsigned nt = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < nt; ++t) pool.emplace_back(work, false);
    work(true);
    for (auto& t : pool) t.join();
    // The table: each building's floors, the worst point of each.
    std::map<std::pair<int, int>, SunlightRow> rows;
    for (const auto& s : r.samples) {
        SunlightRow& row = rows[{s.building, s.floor}];
        if (row.samples == 0) row.building = s.building, row.floor = s.floor, row.minHours = s.hours;
        row.minHours = std::min(row.minHours, s.hours);
        ++row.samples;
        if (s.hours < p.required - 1e-9) ++row.failing;
    }
    for (auto& [k, row] : rows) {
        row.pass = row.failing == 0;
        r.rows.push_back(row);
    }
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

std::string sunlightTable(const SunlightResult& r)
{
    std::string s = "building\tfloor\tmin_hours\tpoints\tfailing\tpass\n";
    char b[160];
    for (const auto& row : r.rows) {
        const std::string name = row.building < int(r.names.size()) ? r.names[size_t(row.building)] : std::to_string(row.building + 1);
        std::snprintf(b, sizeof b, "%s\t%d\t%.2f\t%d\t%d\t%s\n", name.c_str(), row.floor, row.minHours, row.samples, row.failing, row.pass ? "yes" : "no");
        s += b;
    }
    // Card 46B: what got no window points.
    if (r.partyFacades || r.blankFacades || r.partyPoints) {
        std::snprintf(b, sizeof b, "# skipped: %d facades against another building (party walls), %d blank walls, %d more points touching a neighbour\n",
                      r.partyFacades, r.blankFacades, r.partyPoints);
        s += b;
    }
    return s;
}

// ---------------------------------------------------------------- facade patches

FacadePatches facadePatches(const std::vector<std::shared_ptr<const ON_Geometry>>& buildings, double size)
{
    FacadePatches out;
    size = std::max(size, 1e-9);
    for (size_t b = 0; b < buildings.size(); ++b) {
        if (!buildings[b]) continue;
        ON_BoundingBox box;
        buildings[b]->GetBoundingBox(box, false);
        const double unit = std::max(1e-9, box.Diagonal().Length() / 100);
        for (const PlaneGroup& g : planeGroups(geometryTriangles({buildings[b]}), std::min(unit, size))) {
            if (g.n.z < -0.3) continue;  // looking down: no sun
            const double W = g.umax - g.umin, H = g.vmax - g.vmin;
            const int nu = std::max(1, int(std::ceil(W / size - 1e-6))), nv = std::max(1, int(std::ceil(H / size - 1e-6)));
            if (nu * nv == 1 || g.tris.size() == 1) {
                // A small face (a facet of a curved one): its triangles as they are.
                for (const Tri& t : g.tris) {
                    out.rings.push_back({t[0], t[1], t[2]});
                    out.centres.push_back(ON_3dPoint((t[0].x + t[1].x + t[2].x) / 3, (t[0].y + t[1].y + t[2].y) / 3, (t[0].z + t[1].z + t[2].z) / 3));
                    out.normals.push_back(g.n);
                    out.owner.push_back(int(b));
                }
                continue;
            }
            const double du = W / nu, dv = H / nv;
            auto at = [&](double u, double v) { return g.o + g.u * u + g.v * v; };
            for (int j = 0; j < nv; ++j)
                for (int i = 0; i < nu; ++i) {
                    const double u0 = g.umin + i * du, v0 = g.vmin + j * dv;
                    if (!insideGroup(g, u0 + du / 2, v0 + dv / 2, 1e-9)) continue;
                    out.rings.push_back({at(u0, v0), at(u0 + du, v0), at(u0 + du, v0 + dv), at(u0, v0 + dv)});
                    out.centres.push_back(at(u0 + du / 2, v0 + dv / 2));
                    out.normals.push_back(g.n);
                    out.owner.push_back(int(b));
                }
        }
    }
    return out;
}

std::shared_ptr<ON_Mesh> facadeMesh(const FacadePatches& p)
{
    auto m = std::make_shared<ON_Mesh>();
    for (const auto& r : p.rings) {
        const int v0 = m->m_V.Count();
        for (const auto& q : r) m->m_V.Append(ON_3fPoint(q));
        ON_MeshFace f;
        f.vi[0] = v0, f.vi[1] = v0 + 1, f.vi[2] = v0 + 2, f.vi[3] = r.size() == 4 ? v0 + 3 : v0 + 2;
        m->m_F.Append(f);
    }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// ---------------------------------------------------------------- the year's wind

namespace {

int sectorOf(double from, int sectors)
{
    double a = std::fmod(from, 360.0);
    if (a < 0) a += 360;
    return int(std::lround(a / (360.0 / sectors))) % sectors;
}

}  // namespace

bool windClimateFromEpw(const std::string& path, int sectors, WindClimate& c, std::string* why)
{
    std::ifstream f(path);
    if (!f) {
        if (why) *why = "cannot open the EPW file " + path;
        return false;
    }
    c = WindClimate{};
    c.sectors = sectors;
    c.frequency.assign(size_t(sectors), 0);
    c.speeds.assign(size_t(sectors), {});
    c.source = "EPW";
    std::string line;
    int lineNo = 0, hours = 0, calm = 0;
    while (std::getline(f, line)) {
        if (++lineNo <= 8) continue;  // the header
        std::vector<std::string> fields;
        std::stringstream ss(line);
        std::string x;
        while (std::getline(ss, x, ',')) fields.push_back(x);
        if (fields.size() < 22) continue;
        char* e1 = nullptr;
        char* e2 = nullptr;
        const double dir = std::strtod(fields[20].c_str(), &e1), spd = std::strtod(fields[21].c_str(), &e2);
        if (e1 == fields[20].c_str() || e2 == fields[21].c_str() || !std::isfinite(dir) || !std::isfinite(spd) || dir > 360 || dir < 0 || spd < 0 || spd >= 40)
            continue;  // missing (999) or unreadable
        ++hours;
        if (spd < 0.5) {
            ++calm;
            continue;
        }
        c.speeds[size_t(sectorOf(dir, sectors))].push_back(spd);
    }
    if (hours < 24) {
        if (why) *why = "the EPW file has no usable hourly wind";
        return false;
    }
    for (int s = 0; s < sectors; ++s) c.frequency[size_t(s)] = double(c.speeds[size_t(s)].size()) / hours;
    c.calm = double(calm) / hours;
    double sum = 0, n = 0;
    for (const auto& v : c.speeds)
        for (double x : v) sum += x, ++n;
    c.mean = n > 0 ? sum / n : 0;
    for (auto& v : c.speeds) std::sort(v.begin(), v.end());
    return true;
}

WindClimate windClimateGiven(int sectors, const std::vector<double>& freq, double mean)
{
    WindClimate c;
    c.sectors = sectors;
    c.mean = mean;
    c.frequency.assign(size_t(sectors), 1.0 / sectors);
    c.source = "even";
    double sum = 0;
    for (double f : freq) sum += std::isfinite(f) && f > 0 ? f : 0;
    if (int(freq.size()) == sectors && sum > 0) {
        for (int s = 0; s < sectors; ++s) c.frequency[size_t(s)] = std::isfinite(freq[size_t(s)]) && freq[size_t(s)] > 0 ? freq[size_t(s)] / sum : 0;
        c.source = "given";
    }
    return c;
}

double windExceedance(const WindClimate& c, const std::vector<double>& ratio, double speed)
{
    double p = 0;
    const double scale = c.mean / 0.886226925452758;  // Weibull k = 2: mean = c * Gamma(1.5)
    for (int s = 0; s < c.sectors && s < int(ratio.size()); ++s) {
        const double f = c.frequency[size_t(s)], r = ratio[size_t(s)];
        if (!(f > 0) || !(r > 1e-9) || !std::isfinite(r)) continue;
        const double x = speed / r;  // the reference speed that gives `speed` here
        double above;
        if (!c.speeds.empty() && !c.speeds[size_t(s)].empty()) {
            const auto& v = c.speeds[size_t(s)];
            above = double(v.end() - std::upper_bound(v.begin(), v.end(), x)) / double(v.size());
        } else {
            above = scale > 0 ? std::exp(-(x / scale) * (x / scale)) : 0;
        }
        p += f * above;
    }
    return p;
}

double windSpeedExceeded(const WindClimate& c, const std::vector<double>& ratio, double share)
{
    if (windExceedance(c, ratio, 1e-9) < share) return 0;
    double lo = 0, hi = 1;
    while (windExceedance(c, ratio, hi) > share && hi < 1e3) hi *= 2;
    for (int i = 0; i < 50; ++i) {
        const double mid = (lo + hi) / 2;
        (windExceedance(c, ratio, mid) > share ? lo : hi) = mid;
    }
    return (lo + hi) / 2;
}

int windPrevailing(const WindClimate& c)
{
    int best = 0;
    for (int s = 1; s < int(c.frequency.size()); ++s)
        if (c.frequency[size_t(s)] > c.frequency[size_t(best)] + 1e-12) best = s;
    return best;
}

}  // namespace dn
