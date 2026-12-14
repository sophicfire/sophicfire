// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Retopo, staged (docs/commands/remesh_retopo.md, 修正 2026-11-17). See RetopoStaged.h.
#include "core/RetopoStaged.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

#include "core/MeshWeld.h"
#include "core/Polygroups.h"
#include "core/ProjectToTarget.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

ProjectToTargetSettings fitting(const RetopoStagedSettings& s, const std::vector<std::vector<ON_3dPoint>>& guides)
{
    ProjectToTargetSettings p;
    p.keepOn = guides;
    p.iterations = 1;  // the subdividing is done here, a level at a time
    p.smooth = std::clamp(s.smooth, 0.0, 1.0);
    p.rounds = 12;
    p.keepCreases = false;      // card FIT-B's holds are ProjectToTarget's; Retopo fits as before
    p.keepMirrorPlane = false;
    return p;
}

}  // namespace

bool StagedRetopo::begin(const ON_Mesh& target, const std::vector<std::vector<ON_3dPoint>>& guides, const RetopoStagedSettings& s,
                         std::string* why, const std::function<bool(double)>& progress)
{
    return beginWith(target, guides, s, false, why, progress);
}

bool StagedRetopo::begin(const RetopoPrep& prep, const RetopoStagedSettings& s, std::string* why,
                         const std::function<bool(double)>& progress)
{
    static const std::vector<std::vector<ON_3dPoint>> none;
    const RetopoPreset pre = retopoPreset(prep.kind);
    const bool loops = s.keepPolygroups && (prep.ownGroups || pre.loopsFromAutoGroups);
    return beginWith(prep.target, loops ? prep.borders : none, s, pre.densityStrength > 0, why, progress);
}

bool StagedRetopo::beginWith(const ON_Mesh& target, const std::vector<std::vector<ON_3dPoint>>& guides,
                             const RetopoStagedSettings& s, bool density, std::string* why,
                             const std::function<bool(double)>& progress)
{
    auto part = [&](double a, double b) -> std::function<bool(double)> {
        if (!progress) return {};
        return [&progress, a, b](double f) { return progress(a + (b - a) * f); };
    };
    m_levels.clear();
    m_at = -1;
    m_s = s;
    m_guides = guides;
    m_s.levels = std::clamp(s.levels, 0, 6);
    m_target = std::make_shared<TriangleTree>(trianglesOfMeshes({&target}));
    if (m_target->empty()) {
        if (why) *why = "The target has no surface.";
        return false;
    }
    QuadRemeshSettings q;
    q.targetQuads = std::max(8, s.targetQuads);
    q.adaptiveSize = 0;  // an even cage: the levels refine it evenly
    q.detectHardEdges = s.detectHardEdges;
    q.hardAngle = s.hardAngle;
    q.symmetry = s.symmetry;
    q.guides = guides;
    q.densityPaint = density;  // the prepared density (the target's vertex colours)
    const QuadRemeshResult r = quadRemesh(target, q, part(0, 0.7));
    if (!r.ok) {
        if (why) *why = r.why;
        return false;
    }
    std::string w;
    auto cage = quadRemeshSubD(r, &w);
    if (!cage) {
        if (why) *why = w.empty() ? "The cage could not be made a SubD." : w;
        return false;
    }
    auto fitted = projectSubDToTarget(*cage, *m_target, fitting(m_s, m_guides), &w, part(0.7, 1));
    if (!fitted) {
        if (why) *why = w;
        return false;
    }
    m_levels.push_back(std::move(fitted));
    m_at = 0;
    return true;
}

bool StagedRetopo::next(std::string* why, const std::function<bool(double)>& progress)
{
    if (m_at < 0) return false;
    if (m_at + 1 < int(m_levels.size())) {
        ++m_at;
        return true;
    }
    if (m_at >= m_s.levels) {
        if (why) *why = "This is the last level (Levels=" + std::to_string(m_s.levels) + ").";
        return false;
    }
    ON_SubD finer(*m_levels[size_t(m_at)]);
    if (!finer.GlobalSubdivide(1)) {
        if (why) *why = "The SubD could not be subdivided.";
        return false;
    }
    // Only the new level kept: with the old one still in it, a creased cage's subdivision is not valid (HardSurface).
    finer.ClearInactiveLevels();
    finer.UpdateAllTagsAndSectorCoefficients(true);
    finer.ClearEvaluationCache();
    std::string w;
    auto fitted = projectSubDToTarget(finer, *m_target, fitting(m_s, m_guides), &w, progress);
    if (!fitted) {
        if (why) *why = w;
        return false;
    }
    m_levels.push_back(std::move(fitted));
    ++m_at;
    return true;
}

bool StagedRetopo::back()
{
    if (m_at <= 0) return false;
    --m_at;
    return true;
}

void StagedRetopo::setSmooth(double smooth)
{
    if (std::abs(smooth - m_s.smooth) < 1e-12) return;
    m_s.smooth = smooth;
    if (m_at >= 0) m_levels.resize(size_t(m_at) + 1);
}

void StagedRetopo::setLevels(int levels)
{
    m_s.levels = std::clamp(levels, 0, 6);
    if (int(m_levels.size()) > m_s.levels + 1) m_levels.resize(size_t(m_s.levels) + 1);
    if (m_at > m_s.levels) m_at = m_s.levels;
}

const ON_SubD* StagedRetopo::subd(int level) const
{
    if (level < 0 || level >= int(m_levels.size())) return nullptr;
    return m_levels[size_t(level)].get();
}

ON_Mesh StagedRetopo::mesh(int level) const
{
    const ON_SubD* s = subd(level);
    if (!s) return ON_Mesh();
    const SubDNet net = subdNet(*s);
    // Each control point's own point on the smooth surface (which the fitting put on the target): the nearest point of
    // the target would jump to the wrong side where the target is thin or folded.
    std::vector<ON_3dPoint> at(net.pts.size(), ON_3dPoint::UnsetPoint);
    {
        SubDIndex index = subdIndex(*s);
        for (size_t i = 0; i < index.vertexIds.size() && i < at.size(); ++i)
            if (const ON_SubDVertex* v = s->VertexFromId(index.vertexIds[i])) at[i] = v->SurfacePoint();
    }
    ON_Mesh m(int(net.faces.size()), int(net.pts.size()), true, false);
    for (size_t i = 0; i < net.pts.size(); ++i) m.SetVertex(int(i), at[i].IsValid() ? at[i] : net.pts[i]);
    int f = 0;
    for (const auto& F : net.faces) {
        if (F.size() == 4) m.SetQuad(f++, F[0], F[1], F[2], F[3]);
        else if (F.size() == 3) m.SetTriangle(f++, F[0], F[1], F[2]);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

std::pair<double, double> StagedRetopo::distance(int level) const
{
    const ON_SubD* s = subd(level);
    if (!s) return {0, 0};
    const ON_Mesh limit = subdSurfaceMesh(*s, level >= 2 ? 1 : 2);
    double sum = 0, worst = 0;
    for (int i = 0; i < limit.m_V.Count(); ++i) {
        const double d = m_target->nearest(limit.Vertex(i)).distance;
        sum += d;
        worst = std::max(worst, d);
    }
    return {limit.m_V.Count() ? sum / limit.m_V.Count() : 0, worst};
}

QuadMeshQuality StagedRetopo::quality(int level) const
{
    const ON_SubD* s = subd(level);
    return s ? quadMeshQuality(*s) : QuadMeshQuality();
}

// ---------------------------------------------------------------- kinds, groups and density

const char* retopoKindName(RetopoKind k)
{
    switch (k) {
    case RetopoKind::HardSurface: return "HardSurface";
    case RetopoKind::Cloth: return "Cloth";
    default: return "Organic";
    }
}

std::optional<RetopoKind> retopoKindNamed(const std::string& name)
{
    std::string n;
    for (char c : name) n += char(std::tolower(static_cast<unsigned char>(c)));
    if (n.empty()) return std::nullopt;
    for (RetopoKind k : {RetopoKind::Organic, RetopoKind::HardSurface, RetopoKind::Cloth}) {
        std::string full;
        for (const char* c = retopoKindName(k); *c; ++c) full += char(std::tolower(static_cast<unsigned char>(*c)));
        if (full.rfind(n, 0) == 0) return k;
    }
    return std::nullopt;
}

RetopoPreset retopoPreset(RetopoKind k)
{
    RetopoPreset p;
    switch (k) {
    case RetopoKind::HardSurface:  // panels: split at the hard edges, loops along them, creased; even quads
        p.groupAngle = 30;
        p.curvatureSplit = 0;
        p.smallGroup = 0.005;
        // No density: on flat panels the bend is all but nothing and its noise threw the cage off the box's corners.
        p.densityStrength = 0;
        p.hardEdges = true;
        p.loopsFromAutoGroups = true;
        p.smooth = 0.15;
        break;
    case RetopoKind::Cloth:  // folds: finer bulging / hollow regions, no creases, density from the folds
        p.groupAngle = 0;
        p.curvatureSplit = 0.4;
        p.smallGroup = 0.01;
        p.densityStrength = 0.8;
        p.hardEdges = false;
        p.smooth = 0.3;
        break;
    default:  // organic: broad bulging / hollow regions (the big forms), density from the detail
        p.groupAngle = 0;
        p.curvatureSplit = 0.75;
        p.smallGroup = 0.03;
        p.densityStrength = 1;
        p.hardEdges = false;
        p.smooth = 0.3;
        break;
    }
    return p;
}

namespace {

// Groups smaller than `part` of the area join the neighbour they share the most border with, until none is left.
void mergeSmallGroups(const ON_Mesh& m, std::vector<int>& g, double part)
{
    const int nf = m.m_F.Count();
    if (nf == 0) return;
    std::vector<double> area(static_cast<size_t>(nf));
    double total = 0;
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
        area[size_t(f)] = 0.5 * ON_CrossProduct(c - a, d - b).Length();
        total += area[size_t(f)];
    }
    const ON_MeshTopology& top = m.Topology();
    for (int round = 0; round < 50; ++round) {
        std::map<int, double> ga;
        for (int f = 0; f < nf; ++f) ga[g[size_t(f)]] += area[size_t(f)];
        // The smallest group under the limit.
        int small = -1;
        for (const auto& [id, a] : ga)
            if (a < part * total && ga.size() > 1 && (small < 0 || a < ga[small])) small = id;
        if (small < 0) break;
        std::map<int, int> shared;
        for (int e = 0; e < top.m_tope.Count(); ++e) {
            const ON_MeshTopologyEdge& E = top.m_tope[e];
            if (E.m_topf_count != 2) continue;
            const int a = g[size_t(E.m_topfi[0])], b = g[size_t(E.m_topfi[1])];
            if (a == small && b != small) ++shared[b];
            if (b == small && a != small) ++shared[a];
        }
        int into = -1;
        for (const auto& [id, n] : shared)
            if (into < 0 || n > shared[into]) into = id;
        if (into < 0) break;  // a piece of its own: stays
        for (int& x : g)
            if (x == small) x = into;
    }
    renumberPolygroups(g);
}

}  // namespace

RetopoPrep retopoPrepare(const ON_Mesh& target0, RetopoKind kind, const std::vector<int>& ownGroups, bool autoGroups,
                         int targetQuads)
{
    RetopoPrep P;
    P.kind = kind;
    const RetopoPreset pre = retopoPreset(kind);
    P.target = target0;
    ON_Mesh& m = P.target;
    const bool keepOwn = !ownGroups.empty() && int(ownGroups.size()) == m.m_F.Count();
    m.DestroyTopology();
    if (!keepOwn) {
        const double size = m.BoundingBox().Diagonal().Length();
        if (size > 0) weldMesh(m, 180, 1e-9 * size);
        m.DestroyTopology();
    }
    m.ComputeVertexNormals();
    const int nv = m.m_V.Count(), nf = m.m_F.Count();
    if (nv == 0 || nf == 0) return P;
    // Neighbours by place (a seam's two copies of a point count as one).
    const ON_MeshTopology& top = m.Topology();
    std::vector<std::vector<int>> nb(static_cast<size_t>(nv));
    double edge = 0;
    int ne = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& E = top.m_tope[e];
        const int a = top.m_topv[E.m_topvi[0]].m_vi[0], b = top.m_topv[E.m_topvi[1]].m_vi[0];
        for (int i = 0; i < top.m_topv[E.m_topvi[0]].m_v_count; ++i) nb[size_t(top.m_topv[E.m_topvi[0]].m_vi[i])].push_back(b);
        for (int i = 0; i < top.m_topv[E.m_topvi[1]].m_v_count; ++i) nb[size_t(top.m_topv[E.m_topvi[1]].m_vi[i])].push_back(a);
        edge += m.Vertex(a).DistanceTo(m.Vertex(b));
        ++ne;
    }
    edge = ne ? edge / ne : 1;
    const double size = std::max(m.BoundingBox().Diagonal().Length(), 1e-300);
    // How much the surface bends at each point: signed (from the neighbours' middle along the normal, over the edge length
    // squared, times the object's size: positive bulging), and how much (the normals' turn to the neighbours over the
    // edge, times the size).
    std::vector<double> bendSigned(static_cast<size_t>(nv), 0), bend(static_cast<size_t>(nv), 0);
    for (int i = 0; i < nv; ++i) {
        const auto& ns = nb[size_t(i)];
        if (ns.empty() || !m.HasVertexNormals()) continue;
        const ON_3dVector n(m.m_N[i]);
        ON_3dVector mid(0, 0, 0);
        double turn = 0;
        for (int j : ns) {
            mid += ON_3dVector(m.Vertex(j));
            const double l = std::max(m.Vertex(i).DistanceTo(m.Vertex(j)), 1e-300);
            turn = std::max(turn, (ON_3dVector(m.m_N[j]) - n).Length() / l);
        }
        mid /= double(ns.size());
        double local = 0;
        for (int j : ns) local += m.Vertex(i).DistanceTo(m.Vertex(j));
        local = std::max(local / double(ns.size()), 1e-300);  // its own edges (short round a pole)
        const ON_3dVector d = ON_3dPoint(mid) - m.Vertex(i);
        bendSigned[size_t(i)] = -(d * n) / (local * local) * size;
        bend[size_t(i)] = turn * size;
    }
    auto smooth = [&](std::vector<double>& v, int passes) {
        for (int k = 0; k < passes; ++k) {
            std::vector<double> nx(v);
            for (int i = 0; i < nv; ++i) {
                double sum = v[size_t(i)];
                for (int j : nb[size_t(i)]) sum += v[size_t(j)];
                nx[size_t(i)] = sum / double(nb[size_t(i)].size() + 1);
            }
            v.swap(nx);
        }
    };
    // ---- groups
    if (keepOwn) {
        P.groups = ownGroups;
        P.ownGroups = true;
    } else if (autoGroups) {
        std::vector<int> g(static_cast<size_t>(nf), 0);
        if (pre.groupAngle > 0) g = meshGroupsByAngle(m, pre.groupAngle);
        if (pre.curvatureSplit > 0) {
            // Bulging (1), hollow (2) or flat (0) regions, smoothed so they follow the big forms; each connected region of
            // one kind (within one angle group) a group.
            std::vector<double> c(bendSigned);
            smooth(c, 8);
            std::vector<double> sorted;
            for (double x : c) sorted.push_back(std::abs(x));
            std::sort(sorted.begin(), sorted.end());
            const double median = sorted[sorted.size() / 2];
            const double t = pre.curvatureSplit * median;  // the kind's part of the usual bend
            std::vector<int> label(static_cast<size_t>(nf), 0);
            for (int f = 0; f < nf; ++f) {
                const ON_MeshFace& F = m.m_F[f];
                double sum = 0;
                const int k = F.IsQuad() ? 4 : 3;
                for (int q = 0; q < k; ++q) sum += c[size_t(F.vi[q])];
                sum /= k;
                label[size_t(f)] = sum > t ? 1 : sum < -t ? 2 : 0;
            }
            // Connected regions of one label and one angle group.
            std::vector<int> region(static_cast<size_t>(nf), -1);
            int nr = 0;
            for (int f = 0; f < nf; ++f) {
                if (region[size_t(f)] >= 0) continue;
                std::vector<int> stack{f};
                region[size_t(f)] = nr;
                while (!stack.empty()) {
                    const int a = stack.back();
                    stack.pop_back();
                    for (int q = 0; q < (m.m_F[a].IsQuad() ? 4 : 3); ++q) {
                        const int e = top.m_topf[a].m_topei[q];
                        const ON_MeshTopologyEdge& E = top.m_tope[e];
                        for (int i = 0; i < E.m_topf_count; ++i) {
                            const int b = E.m_topfi[i];
                            if (region[size_t(b)] >= 0 || label[size_t(b)] != label[size_t(a)] || g[size_t(b)] != g[size_t(a)]) continue;
                            region[size_t(b)] = nr;
                            stack.push_back(b);
                        }
                    }
                }
                ++nr;
            }
            g = region;
        }
        renumberPolygroups(g);
        mergeSmallGroups(m, g, std::max(pre.smallGroup, 16.0 / std::max(8, targetQuads)));
        if (polygroupCount(g) > 1) P.groups = g;
    }
    if (!P.groups.empty()) {
        setMeshPolygroups(m, P.groups);
        P.borders = polygroupBorders(m);
        // Smoothed (borders of curvature regions only; those by angle run along real edges and corners): the mesh's
        // edges zig-zag along a border; the cage should follow the line they make, put back on the surface. A closed
        // border stays closed, an open one keeps its ends (where borders meet).
        TriangleTree tree(trianglesOfMeshes({&m}));
        const bool smoothBorders = !keepOwn && pre.curvatureSplit > 0;
        for (auto& line : P.borders) {
            if (!smoothBorders) break;
            if (line.size() < 3) continue;
            const bool closed = line.front().DistanceTo(line.back()) < 1e-9 * size;
            for (int pass = 0; pass < 6; ++pass) {
                std::vector<ON_3dPoint> next(line);
                const size_t n = line.size();
                for (size_t k = 0; k < n; ++k) {
                    if (!closed && (k == 0 || k + 1 == n)) continue;
                    const size_t a = k == 0 ? n - 2 : k - 1, b = k + 1 == n ? 1 : k + 1;
                    next[k] = 0.5 * line[k] + 0.25 * (line[a] + line[b]);
                }
                if (closed) next.back() = next.front();
                for (auto& p : next) {
                    const auto q = tree.nearest(p);
                    if (q.triangle >= 0) p = q.point;
                }
                line.swap(next);
            }
        }
    }
    // ---- density: log2 of the bend over the median, smoothed, halved and clamped (+1 twice the median and more: half
    // the size), times the kind's strength, kept within 0.6
    {
        std::vector<double> b(bend);
        smooth(b, 3);
        std::vector<double> sorted(b);
        std::sort(sorted.begin(), sorted.end());
        const double median = std::max(sorted[sorted.size() / 2], 1e-12);
        P.density.assign(static_cast<size_t>(nv), 0);
        for (int i = 0; i < nv; ++i)
            P.density[size_t(i)] = std::clamp(0.5 * std::log2(std::max(b[size_t(i)], 1e-12) / median), -1.0, 1.0) * pre.densityStrength;
        smooth(P.density, 6);
        // Within 0.6 (quads from about two thirds to one and a half times the size): a steeper change of size folds the
        // layout.
        for (double& d : P.density) d = std::clamp(d, -0.6, 0.6);
        m.m_C.SetCount(0);
        m.m_C.Reserve(nv);
        for (int i = 0; i < nv; ++i) {
            const double d = P.density[size_t(i)];
            m.m_C.Append(ON_Color(int(std::lround(128 + 127 * d)), 128, int(std::lround(128 - 127 * d))));
        }
    }
    return P;
}

namespace {

ON_Mesh facesOf(const ON_Mesh& m, const std::vector<int>& faces)
{
    ON_Mesh out;
    std::map<int, int> at;
    for (int f : faces) {
        const ON_MeshFace& F = m.m_F[f];
        int v[4];
        for (int k = 0; k < 4; ++k) {
            auto it = at.find(F.vi[k]);
            if (it == at.end()) {
                it = at.emplace(F.vi[k], out.m_V.Count()).first;
                out.SetVertex(out.m_V.Count(), m.Vertex(F.vi[k]));
            }
            v[k] = it->second;
        }
        if (F.IsQuad()) out.SetQuad(out.m_F.Count(), v[0], v[1], v[2], v[3]);
        else out.SetTriangle(out.m_F.Count(), v[0], v[1], v[2]);
    }
    out.ComputeFaceNormals();
    out.ComputeVertexNormals();
    return out;
}

}  // namespace

std::vector<std::pair<ON_Color, ON_Mesh>> retopoGroupPieces(const RetopoPrep& p)
{
    std::vector<std::pair<ON_Color, ON_Mesh>> out;
    if (p.groups.empty()) {
        std::vector<int> all(static_cast<size_t>(p.target.m_F.Count()));
        for (size_t f = 0; f < all.size(); ++f) all[f] = int(f);
        out.emplace_back(ON_Color(200, 200, 200), facesOf(p.target, all));
        return out;
    }
    std::map<int, std::vector<int>> by;
    for (size_t f = 0; f < p.groups.size(); ++f) by[p.groups[f]].push_back(int(f));
    for (const auto& [g, fs] : by) out.emplace_back(polygroupColour(g), facesOf(p.target, fs));
    return out;
}

std::vector<std::pair<ON_Color, ON_Mesh>> retopoDensityPieces(const RetopoPrep& p)
{
    std::vector<std::pair<ON_Color, ON_Mesh>> out;
    if (p.density.empty()) return out;
    static const ON_Color band[5] = {ON_Color(70, 110, 220), ON_Color(150, 180, 235), ON_Color(225, 225, 225),
                                     ON_Color(240, 160, 130), ON_Color(220, 70, 60)};
    std::vector<int> faces[5];
    for (int f = 0; f < p.target.m_F.Count(); ++f) {
        const ON_MeshFace& F = p.target.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        double d = 0;
        for (int q = 0; q < k; ++q) d += p.density[size_t(F.vi[q])];
        d /= k;
        faces[std::clamp(int(std::floor((d + 1) / 2 * 5)), 0, 4)].push_back(f);
    }
    for (int b = 0; b < 5; ++b)
        if (!faces[b].empty()) out.emplace_back(band[b], facesOf(p.target, faces[b]));
    return out;
}

}  // namespace dn
