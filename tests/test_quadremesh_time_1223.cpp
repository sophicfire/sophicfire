// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh: where its time goes (QuadRemeshResult::timings, quadRemeshTimeLine), 2026-12-23: the user's bust of
// 174,574 faces took 431 s for 20,000 quads. Record: docs/commands/quadremesh_speed.md.
//
// The second test runs only with a file given and is the measuring tool for that record (same input before and after):
//   DNURBS_QUADREMESH_FILE=<.glb | .obj>  DNURBS_QUADREMESH_TARGET=20000  [DNURBS_QUADREMESH_REF=<.glb | .obj>]
//   [DNURBS_QUADREMESH_OUT=<.obj>] [DNURBS_QUADREMESH_HARD=1: DetectHardEdges]  ./dnurbs_tests quadremesh_1223_file
// DNURBS_QUADREMESH_CG=1 solves the whole-surface grid by iteration, as before 2026-12-24 (to compare with).
// DNURBS_QUADREMESH_COPYAFTER=1 makes the voxel copy after the input's layouts, as before 2026-12-24.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/Gltf.h"
#include "core/Import.h"
#include "core/MeshPrimitives.h"
#include "core/QuadRemesh.h"
#include "core/VoxelField.h"
#include "core/VoxelRemesh.h"
#include "testing.h"

namespace {

bool endsWith(const std::string& s, const char* e)
{
    const std::string t(e);
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

// A mesh file's meshes as one mesh, in millimetres (glTF is in metres; an OBJ is taken as it is).
bool readMesh(const std::string& path, ON_Mesh& out)
{
    out = ON_Mesh();
    if (endsWith(path, ".glb") || endsWith(path, ".gltf")) {
        std::vector<dn::GltfMesh> ms;
        std::string err;
        if (!dn::readGltf(path, ms, &err)) return std::printf("    %s: %s\n", path.c_str(), err.c_str()), false;
        for (auto& m : ms) {
            m.mesh.Scale(1000);
            out.Append(m.mesh);
        }
    } else {
        std::vector<std::pair<std::string, ON_Mesh>> ms;
        if (!dn::readObj(path, ms)) return std::printf("    %s: not read\n", path.c_str()), false;
        for (auto& m : ms) out.Append(m.second);
    }
    return out.m_F.Count() > 0;
}

// How far `pts` are from the triangles of `tree`: mean, the 95th of a hundred, the most.
struct Off {
    double mean = 0, p95 = 0, max = 0;
};
Off offOf(const std::vector<ON_3dPoint>& pts, const dn::TriangleTree& tree)
{
    std::vector<double> d;
    d.reserve(pts.size());
    for (const auto& p : pts) d.push_back(tree.nearest(p).distance);
    Off o;
    if (d.empty()) return o;
    std::sort(d.begin(), d.end());
    for (double x : d) o.mean += x;
    o.mean /= double(d.size());
    o.p95 = d[std::min(d.size() - 1, size_t(0.95 * double(d.size())))];
    o.max = d.back();
    return o;
}

// Points spread over a result's faces by area: every corner, every face's middle, and its edges' middles.
std::vector<ON_3dPoint> spread(const dn::QuadRemeshResult& r)
{
    std::vector<ON_3dPoint> out(r.pts);
    for (const auto& f : r.faces) {
        ON_3dPoint c(0, 0, 0);
        for (int v : f) c += r.pts[size_t(v)];
        out.push_back(c / double(f.size()));
        for (size_t a = 0; a < f.size(); ++a) out.push_back(0.5 * (r.pts[size_t(f[a])] + r.pts[size_t(f[(a + 1) % f.size()])]));
    }
    return out;
}

}  // namespace

// The time line: every layout made is there with its seconds, under what it was made on; the parts add up to the whole.
TEST(quadremesh_1223_time_line)
{
    ON_Plane pl = ON_xy_plane;
    ON_Mesh ball = *dn::meshEllipsoid(pl, 10, 8, 6, 60, 90);
    dn::QuadRemeshSettings s;
    s.targetQuads = 600;
    s.detectHardEdges = false;
    s.symmetry = 0;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::QuadRemeshResult r = dn::quadRemesh(ball, s);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.ok);
    CHECK(!r.timings.empty());
    if (r.timings.empty()) return;
    CHECK(r.timings.front().what.rfind("layouts on the input", 0) == 0);
    CHECK(r.timings.back().what == "all");
    CHECK(r.timings.back().seconds <= took + 0.01);
    int layouts = 0;
    double inLayouts = 0, groups = 0;
    for (const auto& t : r.timings) {
        if (t.what.rfind("  ", 0) == 0) {
            ++layouts;
            inLayouts += t.seconds;
            CHECK(!t.stages.empty());
            double st = 0;
            for (const auto& x : t.stages) st += x.second;
            CHECK(st <= t.seconds + 0.01);        // a layout's stages are within it
            // and leave nothing much out (a layout stopped because another was already good ends inside a stage)
            if (t.what.find("(stopped)") == std::string::npos && t.what.find("(not made)") == std::string::npos) CHECK(st >= 0.9 * t.seconds - 0.01);
        } else if (t.what != "all") {
            groups += t.seconds;
        }
    }
    CHECK(layouts >= 1);
    // Every step is inside the whole; nothing is counted that did not happen.
    CHECK(groups <= r.timings.back().seconds + 0.01);
    CHECK(groups >= 0.9 * r.timings.back().seconds - 0.05);
    const std::string line = dn::quadRemeshTimeLine(r);
    std::printf("    %s\n", line.c_str());
    CHECK(line.rfind("Time ", 0) == 0);
    CHECK(line.find("layouts on the input") != std::string::npos);
    CHECK(line.find('\n') == std::string::npos);
    CHECK(dn::quadRemeshTimeLine(dn::QuadRemeshResult()).empty());
}

// A file measured: the time line, the result's numbers, how far it is from the input and from a reference.
// 2026-12-24: the voxel copy is made beside the input's layouts for an input folded over itself (here asked for with
// DNURBS_QUADREMESH_COPYBESIDE, the ball having no fold). A copy that turns out not to be needed is stopped, and the
// result is the one made without it. QuadRemeshSettings::phase is told what is being made.
TEST(quadremesh_1224_copy_beside_not_needed)
{
    ON_Plane pl = ON_xy_plane;
    ON_Mesh ball = *dn::meshEllipsoid(pl, 10, 8, 6, 60, 90);
    dn::QuadRemeshSettings s;
    s.targetQuads = 600;
    s.detectHardEdges = false;
    s.symmetry = 0;
    std::vector<std::string> said;
    s.phase = [&](const std::string& what) { said.push_back(what); };
    const dn::QuadRemeshResult plain = dn::quadRemesh(ball, s);
    CHECK(plain.ok);
    CHECK(said.size() == 1 && said[0] == "layouts on the input");
    said.clear();
    setenv("DNURBS_QUADREMESH_COPYBESIDE", "1", 1);
    const auto t0 = std::chrono::steady_clock::now();
    const dn::QuadRemeshResult beside = dn::quadRemesh(ball, s);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    unsetenv("DNURBS_QUADREMESH_COPYBESIDE");
    CHECK(beside.ok);
    CHECK(said.size() == 1);
    // Beside only where there are four cores and the memory for four layouts at once: said so then.
    const bool was = !said.empty() && said[0] == "layouts on the input, a voxel copy of it beside them";
    CHECK(was || (!said.empty() && said[0] == "layouts on the input"));
    std::printf("    the copy %s; %.2f s with it\n", was ? "was made beside the layouts and stopped" : "was not made beside (cores or memory)", took);
    CHECK(beside.faces == plain.faces);
    CHECK(beside.pts.size() == plain.pts.size());
    double off = 0;
    for (size_t i = 0; i < beside.pts.size() && i < plain.pts.size(); ++i) off = std::max(off, beside.pts[i].DistanceTo(plain.pts[i]));
    CHECK(off < 1e-9);
    for (const auto& t : beside.timings) CHECK(t.what.find("voxel copy") == std::string::npos);
}

// The voxel copy alone, of the file given (as QuadRemesh makes it for that target: voxels a third of a quad, smoothed
// once): its seconds, its size and a sum of its points, to see that a faster way makes the same copy.
//   DNURBS_QUADREMESH_FILE=<.glb | .obj>  DNURBS_QUADREMESH_TARGET=20000  [DNURBS_VOXELREMESH_DEBUG=1]
TEST(quadremesh_1224_voxel_copy_file)
{
    const char* file = std::getenv("DNURBS_QUADREMESH_FILE");
    if (!file || !*file) return;
    const char* tq = std::getenv("DNURBS_QUADREMESH_TARGET");
    const int target = tq && *tq ? std::atoi(tq) : 20000;
    ON_Mesh in;
    CHECK(readMesh(file, in));
    if (in.m_F.Count() == 0) return;
    double area = 0;
    for (int f = 0; f < in.m_F.Count(); ++f) {
        const ON_MeshFace& F = in.m_F[f];
        const ON_3dPoint a = in.m_V[F.vi[0]], b = in.m_V[F.vi[1]], c = in.m_V[F.vi[2]], d = in.m_V[F.vi[3]];
        area += 0.5 * ON_CrossProduct(b - a, c - a).Length();
        if (F.IsQuad()) area += 0.5 * ON_CrossProduct(c - a, d - a).Length();
    }
    dn::VoxelRemeshSettings vs;
    vs.voxelSize = std::sqrt(area / std::max(8, target)) / 3;
    vs.smooth = 1;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::VoxelRemeshResult v = dn::voxelRemesh({&in}, vs, {});
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(v.ok);
    double sum = 0;
    for (int i = 0; i < v.mesh.m_V.Count(); ++i) sum += double(v.mesh.m_V[i].x) * 1.0 + double(v.mesh.m_V[i].y) * 1.7 + double(v.mesh.m_V[i].z) * 2.3;
    long fsum = 0;
    for (int f = 0; f < v.mesh.m_F.Count(); ++f) fsum = (fsum * 31 + v.mesh.m_F[f].vi[0] + 7L * v.mesh.m_F[f].vi[1] + 13L * v.mesh.m_F[f].vi[2]) % 1000000007L;
    std::printf("    voxel copy of %s for %d quads: %.2f s, %d points, %d faces, voxel %.5f, points' sum %.6f, faces' sum %ld\n", file, target, took,
                v.mesh.m_V.Count(), v.mesh.m_F.Count(), v.voxel, sum, fsum);
}

TEST(quadremesh_1223_file)
{
    const char* path = std::getenv("DNURBS_QUADREMESH_FILE");
    if (!path || !*path) return;
    ON_Mesh in;
    CHECK(readMesh(path, in));
    if (in.m_F.Count() == 0) return;
    std::printf("    the input: %s\n", dn::describeQuality(dn::quadMeshQuality(in)).c_str());
    if (std::getenv("DNURBS_QUADREMESH_INPUT_ONLY")) return;
    dn::QuadRemeshSettings s;
    const char* tq = std::getenv("DNURBS_QUADREMESH_TARGET");
    s.targetQuads = tq ? std::atoi(tq) : 20000;
    s.adaptiveSize = 50;
    s.detectHardEdges = std::getenv("DNURBS_QUADREMESH_HARD") != nullptr;
    s.symmetry = 0;
    const auto t0 = std::chrono::steady_clock::now();
    const dn::QuadRemeshResult r = dn::quadRemesh(in, s);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    %s: %d faces -> target %d: %s, %.2f s\n", path, in.m_F.Count(), s.targetQuads, r.ok ? "made" : r.why.c_str(), took);
    CHECK(r.ok);
    if (!r.ok) return;
    std::printf("    standing: asked %d, quad %.4g, deviation mean %.4g max %.4g, fold faults %d; the input folded %d of %d edges\n    %s\n", r.standing.asked,
                r.standing.quad, r.standing.devMean, r.standing.devMax, r.standing.foldFaults, r.standing.inputFolded, r.standing.inputEdges,
                r.poor.empty() ? "(not poor)" : r.poor.c_str());
    std::printf("    %d quads, %d triangles, %d other\n    %s\n    %s\n", r.quads, r.triangles, r.others,
                dn::describeQuality(dn::quadMeshQuality(r.pts, r.faces)).c_str(), dn::quadRemeshTimeLine(r).c_str());
    if (!r.note.empty()) std::printf("    note: %s\n", r.note.c_str());
    for (const auto& t : r.timings) {
        std::printf("      %-58s %7.2f s", t.what.c_str(), t.seconds);
        for (const auto& x : t.stages) std::printf("  | %s %.2f", x.first.c_str(), x.second);
        std::printf("\n");
    }
    const std::vector<ON_3dPoint> pts = spread(r);
    {
        const dn::TriangleTree tree(dn::trianglesOfMeshes({&in}));
        const Off o = offOf(pts, tree);
        std::printf("    from the input:     mean %.3f, 95 of 100 within %.3f, most %.3f\n", o.mean, o.p95, o.max);
        // The other way: the input's points from the result (what the result left out).
        const ON_Mesh out = dn::quadRemeshMesh(r);
        const dn::TriangleTree rt(dn::trianglesOfMeshes({&out}));
        std::vector<ON_3dPoint> ip;
        for (int i = 0; i < in.m_V.Count(); ++i) ip.push_back(in.Vertex(i));
        const Off b = offOf(ip, rt);
        std::printf("    the input from it:  mean %.3f, 95 of 100 within %.3f, most %.3f\n", b.mean, b.p95, b.max);
    }
    if (const char* ref = std::getenv("DNURBS_QUADREMESH_REF"); ref && *ref) {
        ON_Mesh rm;
        if (readMesh(ref, rm)) {
            const dn::TriangleTree tree(dn::trianglesOfMeshes({&rm}));
            const Off o = offOf(pts, tree);
            std::printf("    from the reference: mean %.3f, 95 of 100 within %.3f, most %.3f\n", o.mean, o.p95, o.max);
        }
    }
    if (const char* outPath = std::getenv("DNURBS_QUADREMESH_OUT"); outPath && *outPath) {
        if (FILE* f = std::fopen(outPath, "w")) {
            for (const auto& p : r.pts) std::fprintf(f, "v %.6f %.6f %.6f\n", p.x, p.y, p.z);
            for (const auto& fc : r.faces) {
                std::fprintf(f, "f");
                for (int v : fc) std::fprintf(f, " %d", v + 1);
                std::fprintf(f, "\n");
            }
            std::fclose(f);
        }
    }
}
