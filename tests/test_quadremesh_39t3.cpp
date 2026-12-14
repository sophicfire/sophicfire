// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39T3 (docs/commands/batch39_plan.md): QuadRemesh keeps the shape. A stepped open rim is evened out at the quads'
// size (no teeth), tips stay pointed (the evening out moves points in the tangent plane), the result has no points a
// hair apart and no faces without area, and Import keeps a mesh with a few bad faces (only those are left out).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Import.h"
#include "core/QuadRemesh.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

using P = ON_3dPoint;

std::string tempFile(const char* name)
{
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "test_quadremesh_39t3";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / name).string();
}

// A wavy sheet cut from a grid of unit cells along a ragged round outline (the cells whose middle is inside): its open
// edge runs in steps, as 39T's open_patch.
ON_Mesh steppedPatch()
{
    ON_Mesh m;
    const int n = 50;
    auto inside = [](double x, double y) {
        const double t = std::atan2(y, x), r = std::hypot(x, y);
        return r < 18 + 2.5 * std::sin(3 * t) + 1.5 * std::cos(5 * t + 1);
    };
    std::map<std::pair<int, int>, int> at;
    auto vid = [&](int i, int j) {
        auto it = at.find({i, j});
        if (it != at.end()) return it->second;
        const double x = i - n / 2.0, y = j - n / 2.0;
        const int k = m.m_V.Count();
        m.SetVertex(k, P(x, y, 1.5 * std::sin(x / 5) * std::cos(y / 6)));
        at[{i, j}] = k;
        return k;
    };
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            if (!inside(i + 0.5 - n / 2.0, j + 0.5 - n / 2.0)) continue;
            const int a = vid(i, j), b = vid(i + 1, j), c = vid(i + 1, j + 1), d = vid(i, j + 1);
            m.SetTriangle(m.m_F.Count(), a, b, c);
            m.SetTriangle(m.m_F.Count(), a, c, d);
        }
    return m;
}

// The open edges of a result, as loops; how many of their points turn more than `deg` degrees.
int rimTurns(const dn::QuadRemeshResult& r, double deg)
{
    std::map<std::pair<int, int>, int> uses;
    for (const auto& F : r.faces)
        for (size_t a = 0; a < F.size(); ++a) {
            const int x = F[a], y = F[(a + 1) % F.size()];
            ++uses[{std::min(x, y), std::max(x, y)}];
        }
    std::map<int, std::vector<int>> nb;
    for (const auto& [e, n] : uses)
        if (n == 1) nb[e.first].push_back(e.second), nb[e.second].push_back(e.first);
    int turns = 0;
    const double c = std::cos(deg * ON_PI / 180);
    for (const auto& [v, w] : nb) {
        if (w.size() != 2) continue;
        ON_3dVector d0 = r.pts[size_t(v)] - r.pts[size_t(w[0])], d1 = r.pts[size_t(w[1])] - r.pts[size_t(v)];
        d0.Unitize();
        d1.Unitize();
        turns += d0 * d1 < c;
    }
    return turns;
}

std::vector<dn::Triangle3> trianglesOf(const dn::QuadRemeshResult& r)
{
    std::vector<dn::Triangle3> t;
    for (const auto& F : r.faces)
        for (size_t a = 1; a + 1 < F.size(); ++a) t.push_back({r.pts[size_t(F[0])], r.pts[size_t(F[a])], r.pts[size_t(F[a + 1])]});
    return t;
}

// A spindle (both tips cut off by about 1.4 quads before card 39T3): turned round z, radius 4 sin(pi t) for t from 0 to 1 over a length of 20, pointed at both ends (cones of
// about 32 degrees).
ON_Mesh spindle()
{
    ON_Mesh m;
    const int rings = 80, seg = 48;
    m.SetVertex(0, P(0, 0, 0));
    for (int i = 1; i < rings; ++i) {
        const double t = double(i) / rings, r = 4 * std::sin(ON_PI * t);
        for (int k = 0; k < seg; ++k) {
            const double a = 2 * ON_PI * k / seg;
            m.SetVertex(m.m_V.Count(), P(r * std::cos(a), r * std::sin(a), 20 * t));
        }
    }
    const int top = m.m_V.Count();
    m.SetVertex(top, P(0, 0, 20));
    auto at = [&](int ring, int k) { return 1 + (ring - 1) * seg + (k % seg); };
    for (int k = 0; k < seg; ++k) m.SetTriangle(m.m_F.Count(), 0, at(1, k + 1), at(1, k));
    for (int i = 1; i + 1 < rings; ++i)
        for (int k = 0; k < seg; ++k) m.SetQuad(m.m_F.Count(), at(i, k), at(i, k + 1), at(i + 1, k + 1), at(i + 1, k));
    for (int k = 0; k < seg; ++k) m.SetTriangle(m.m_F.Count(), top, at(rings - 1, k), at(rings - 1, k + 1));
    return m;
}

dn::QuadRemeshSettings settings(int quads)
{
    dn::QuadRemeshSettings s;
    s.targetQuads = quads;
    s.adaptiveSize = 50;
    s.detectHardEdges = false;
    s.keepPolygroups = false;
    s.outputSubD = false;
    return s;
}

}  // namespace

TEST(quadremesh_39t3_stepped_rim_evened)
{
    dn::initOpenNurbs();
    const ON_Mesh patch = steppedPatch();
    CHECK(patch.FaceCount() > 1500);
    const dn::QuadRemeshSettings s = settings(400);
    setenv("DNURBS_QUADREMESH_RIMS", "0", 1);
    const dn::QuadRemeshResult before = dn::quadRemesh(patch, s);
    unsetenv("DNURBS_QUADREMESH_RIMS");
    const dn::QuadRemeshResult after = dn::quadRemesh(patch, s);
    CHECK(before.ok && after.ok);
    const int tb = rimTurns(before, 50), ta = rimTurns(after, 50);
    std::printf("  stepped rim: %d points turning over 50 degrees as it was, %d evened out (%zu / %zu faces)\n", tb, ta, before.faces.size(),
                after.faces.size());
    CHECK(ta * 3 <= tb);
    CHECK(ta <= 6);
    // Still the sheet: every result point on it, and its whole rim covered (no point of the input far from the result).
    const dn::TriangleTree in(dn::trianglesOfMeshes({&patch})), out(trianglesOf(after));
    double off = 0, uncovered = 0;
    for (const auto& p : after.pts) off = std::max(off, in.nearest(p).distance);
    for (int i = 0; i < patch.m_V.Count(); ++i) uncovered = std::max(uncovered, out.nearest(ON_3dPoint(patch.m_V[i])).distance);
    std::printf("  result off the sheet at most %.3f, sheet off the result at most %.3f (cells of 1)\n", off, uncovered);
    CHECK(off < 0.5);
    CHECK(uncovered < 2.5);
    const dn::QuadMeshQuality q = dn::quadMeshQuality(after.pts, after.faces);
    CHECK(q.degenerateFaces == 0 && q.nonManifoldEdges == 0);
}

TEST(quadremesh_39t3_smooth_rim_as_before)
{
    dn::initOpenNurbs();
    // A rim with no steps (a disc's) is left exactly as it was.
    ON_Mesh disc;
    const int rings = 20, seg = 64;
    disc.SetVertex(0, P(0, 0, 0));
    for (int i = 1; i <= rings; ++i)
        for (int k = 0; k < seg; ++k) {
            const double r = 10.0 * i / rings, a = 2 * ON_PI * k / seg;
            disc.SetVertex(disc.m_V.Count(), P(r * std::cos(a), r * std::sin(a), 0.02 * r * r));
        }
    auto at = [&](int ring, int k) { return ring == 0 ? 0 : 1 + (ring - 1) * seg + (k % seg); };
    for (int k = 0; k < seg; ++k) disc.SetTriangle(disc.m_F.Count(), 0, at(1, k), at(1, k + 1));
    for (int i = 1; i < rings; ++i)
        for (int k = 0; k < seg; ++k) disc.SetQuad(disc.m_F.Count(), at(i, k), at(i, k + 1), at(i + 1, k + 1), at(i + 1, k));
    const dn::QuadRemeshSettings s = settings(300);
    setenv("DNURBS_QUADREMESH_RIMS", "0", 1);
    const dn::QuadRemeshResult a = dn::quadRemesh(disc, s);
    unsetenv("DNURBS_QUADREMESH_RIMS");
    const dn::QuadRemeshResult b = dn::quadRemesh(disc, s);
    CHECK(a.ok && b.ok);
    CHECK(a.faces == b.faces);
    bool same = a.pts.size() == b.pts.size();
    for (size_t i = 0; same && i < a.pts.size(); ++i) same = a.pts[i] == b.pts[i];
    CHECK(same);
}

TEST(quadremesh_39t3_tips_kept)
{
    dn::initOpenNurbs();
    const ON_Mesh m = spindle();
    double area = 0;
    for (const auto& t : dn::trianglesOfMeshes({&m})) area += 0.5 * ON_CrossProduct(t[1] - t[0], t[2] - t[0]).Length();
    const double quad = std::sqrt(area / 600);
    auto tips = [&](const dn::QuadRemeshResult& r) {
        const dn::TriangleTree out(trianglesOf(r));
        return std::max(out.nearest(P(0, 0, 0)).distance, out.nearest(P(0, 0, 20)).distance);
    };
    setenv("DNURBS_QUADREMESH_TANGENT", "0", 1);
    setenv("DNURBS_QUADREMESH_TIPS", "0", 1);
    const dn::QuadRemeshResult before = dn::quadRemesh(m, settings(600));
    unsetenv("DNURBS_QUADREMESH_TANGENT");
    unsetenv("DNURBS_QUADREMESH_TIPS");
    const dn::QuadRemeshResult after = dn::quadRemesh(m, settings(600));
    CHECK(before.ok && after.ok);
    const double tb = tips(before), ta = tips(after);
    std::printf("  spindle tips off the result: %.3f as before, %.3f now (quad %.3f)\n", tb, ta, quad);
    CHECK(tb > 0.5 * quad);
    CHECK(ta < 0.05 * quad);
    const dn::QuadMeshQuality q = dn::quadMeshQuality(after.pts, after.faces);
    CHECK(q.closedManifold() && q.foldedEdges == 0);
}

TEST(quadremesh_39t3_import_keeps_mesh_with_bad_faces)
{
    dn::initOpenNurbs();
    // A 3 x 3 grid of quads, then a quad with two corners at one place (points 17 and 18 written alike) and a face with
    // a point twice: 39T's remeshed OBJ came in as "Imported 0 meshes"; now only the bad faces go.
    const std::string path = tempFile("bad_faces.obj");
    {
        std::ofstream f(path);
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i) f << "v " << i << " " << j << " 0\n";
        f << "v 5 0 0\nv 5 1 0\nv 5 1 0\n";  // 17, 18, 19 (18 and 19 at one place)
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                const int a = 1 + j * 4 + i;
                f << "f " << a << " " << a + 1 << " " << a + 5 << " " << a + 4 << "\n";
            }
        f << "f 4 17 18 19\n";  // two corners at one place: becomes the triangle 4 17 18
        f << "f 8 18 18\n";     // a point twice: dropped
        f << "f 4 17 4\n";      // a point twice: dropped
    }
    dn::Document doc;
    std::vector<dn::ObjectId> ids;
    std::string report;
    CHECK(dn::importFile(doc, path, ON_Xform::IdentityTransformation, ids, report));
    std::printf("  %s\n", report.c_str());
    CHECK(ids.size() == 1);
    const auto* mesh = ids.empty() ? nullptr : ON_Mesh::Cast(doc.find(ids[0])->geometry.get());
    CHECK(mesh && mesh->IsValid());
    CHECK(mesh && mesh->FaceCount() == 10);
    CHECK(report.find("Left out") != std::string::npos);
    // A sound mesh is left exactly as it is.
    ON_Mesh sound;
    for (int i = 0; i < 4; ++i) sound.SetVertex(i, P(i % 2, i / 2, 0));
    sound.SetQuad(0, 0, 1, 3, 2);
    int mended = -1;
    CHECK(dn::mendMeshFaces(sound, &mended) == 0 && mended == 0 && sound.FaceCount() == 1 && sound.VertexCount() == 4);
}
