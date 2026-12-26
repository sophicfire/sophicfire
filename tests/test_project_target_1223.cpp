// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ProjectToTarget on a mesh that starts far from its target (2026-12-23, the user: a ball projected straight onto a
// bust came out as spikes and fans, and Direction=ClosestPoint at times answered "Nothing was projected."). Record:
// docs/commands/remesh_retopo.md, "ProjectToTarget from far away".
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <chrono>
#include <cstdlib>
#include <string>

#include "core/CommandRunner.h"
#include "core/Gltf.h"
#include "core/MeshPrimitives.h"
#include "core/Document.h"
#include "core/ProjectToTarget.h"
#include "core/ToolsFiles.h"
#include "core/VoxelField.h"
#include "core/VoxelRemesh.h"
#include "testing.h"

namespace {

ON_Mesh ballOfTriangles(const ON_3dPoint& c, double r, int nu, int nv)
{
    ON_Plane pl = ON_xy_plane;
    pl.SetOrigin(c);
    ON_Mesh m = *dn::meshEllipsoid(pl, r, r, r, nu, nv);
    m.ConvertQuadsToTriangles();
    m.DestroyTopology();
    return m;
}

// A block with corners and edges: every point outside it near a corner's direction has that corner as its nearest.
ON_Mesh block(double half)
{
    ON_Mesh m;
    const double h = half;
    const ON_3dPoint p[8] = {ON_3dPoint(-h, -h, -h), ON_3dPoint(h, -h, -h), ON_3dPoint(h, h, -h), ON_3dPoint(-h, h, -h),
                             ON_3dPoint(-h, -h, h),  ON_3dPoint(h, -h, h),  ON_3dPoint(h, h, h),  ON_3dPoint(-h, h, h)};
    for (const auto& q : p) m.SetVertex(m.m_V.Count(), q);
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : f) m.SetQuad(m.m_F.Count(), q[0], q[1], q[2], q[3]);
    m.ConvertQuadsToTriangles();
    m.ComputeVertexNormals();
    return m;
}

struct Faces {
    int all = 0;
    int collapsed = 0;  // two corners at one place (as stored), or no area
    int slivers = 0;    // longest edge more than ten times the height on it
};
Faces facesOf(const ON_Mesh& m)
{
    Faces o;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        ++o.all;
        bool same = false;
        double longest = 0, area2 = 0;
        for (int i = 0; i < k; ++i) {
            const ON_3fPoint a = m.m_V[F.vi[i]], b = m.m_V[F.vi[(i + 1) % k]];
            if (a == b) same = true;
            longest = std::max(longest, ON_3dPoint(a).DistanceTo(ON_3dPoint(b)));
        }
        for (int i = 1; i + 1 < k; ++i)
            area2 += ON_CrossProduct(ON_3dPoint(m.m_V[F.vi[i]]) - ON_3dPoint(m.m_V[F.vi[0]]), ON_3dPoint(m.m_V[F.vi[i + 1]]) - ON_3dPoint(m.m_V[F.vi[0]])).Length();
        if (same || area2 <= 1e-12 * longest * longest) ++o.collapsed;
        else if (longest * longest > 10 * area2 / (k == 4 ? 2 : 1)) ++o.slivers;
    }
    return o;
}

double meanDistance(const ON_Mesh& m, const dn::TriangleTree& t)
{
    double s = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) s += t.nearest(m.Vertex(i)).distance;
    return m.m_V.Count() ? s / m.m_V.Count() : 0;
}

}  // namespace

// A ball four times the block's size, to the nearest point: what comes back can be stored (a valid mesh, no face
// collapsed to a point or a line), lies on the block, and its faces are spread over it, not gathered at its corners.
TEST(project_1223_far_nearest_point_is_a_mesh)
{
    const ON_Mesh target = block(100);
    const dn::TriangleTree tree(dn::trianglesOfMeshes({&target}));
    const ON_Mesh ball = ballOfTriangles(ON_3dPoint(7, -4, 11), 400, 60, 90);
    dn::ProjectToTargetSettings ps;
    ps.iterations = 1;
    ps.smooth = 0.3;
    ps.alongNormal = false;
    const ON_Mesh out = dn::projectMeshToTarget(ball, tree, ps);
    const Faces before = facesOf(ball), after = facesOf(out);
    std::printf("    nearest point: %d faces, %d collapsed, %d slivers (the ball: %d, %d); valid %d; mean distance %.4f\n", after.all, after.collapsed,
                after.slivers, before.collapsed, before.slivers, int(out.IsValid()), meanDistance(out, tree));
    CHECK(out.m_F.Count() > 0);
    CHECK(out.IsValid());
    CHECK(after.collapsed == 0);
    CHECK(after.slivers <= after.all / 20);
    CHECK(meanDistance(out, tree) < 0.5);
}

// The same along the normal, and on a target with a hollow (two blocks side by side: the ball's faces over the gap
// have nothing straight under them).
TEST(project_1223_far_along_normal_is_a_mesh)
{
    ON_Mesh target = block(100);
    ON_Mesh second = block(60);
    second.Translate(ON_3dVector(190, 0, 0));
    target.Append(second);
    const dn::TriangleTree tree(dn::trianglesOfMeshes({&target}));
    const ON_Mesh ball = ballOfTriangles(ON_3dPoint(60, 0, 0), 420, 60, 90);
    dn::ProjectToTargetSettings ps;
    ps.iterations = 1;
    ps.smooth = 0.3;
    ps.alongNormal = true;
    const ON_Mesh out = dn::projectMeshToTarget(ball, tree, ps);
    const Faces after = facesOf(out);
    std::printf("    along the normal: %d faces, %d collapsed, %d slivers; valid %d; mean distance %.4f\n", after.all, after.collapsed, after.slivers,
                int(out.IsValid()), meanDistance(out, tree));
    CHECK(out.m_F.Count() > 0);
    CHECK(out.IsValid());
    CHECK(after.collapsed == 0);
}

// A mesh already near its target is projected as before: its points go to the nearest point, nothing is moved about.
TEST(project_1223_near_stays_as_it_was)
{
    const ON_Mesh target = ballOfTriangles(ON_3dPoint(0, 0, 0), 100, 80, 120);
    const dn::TriangleTree tree(dn::trianglesOfMeshes({&target}));
    const ON_Mesh near = ballOfTriangles(ON_3dPoint(0, 0, 0), 101, 40, 60);
    dn::ProjectToTargetSettings ps;
    ps.iterations = 1;
    ps.smooth = 0;
    const ON_Mesh out = dn::projectMeshToTarget(near, tree, ps);
    CHECK(out.m_V.Count() == near.m_V.Count());
    double most = 0;
    for (int i = 0; i < out.m_V.Count(); ++i) most = std::max(most, out.Vertex(i).DistanceTo(tree.nearest(near.Vertex(i)).point));
    std::printf("    near: the furthest point is %.5f from the nearest point of where it was\n", most);
    CHECK(most < 1e-3);
    CHECK(out.IsValid());
}

// The command: a ball far from a block. Its answer says the mesh started far and what was done; what is stored is a
// mesh the model takes; the projected mesh is selected afterwards. Remesh=No keeps every face. A run that ends without
// projecting leaves the mesh selected again (typed again, the same line runs).
TEST(project_1223_command)
{
    struct Session {
        dn::Document doc;
        dn::CommandRunner run{doc};
        dn::CommandFilePlayer player{run};
        std::string said;
        Session()
        {
            run.onMessage([this](const std::string& m) { said += m + "\n"; });
            player.onMessage([this](const std::string& m) { said += m + "\n"; });
            run.onFinished([this](const std::string&) { player.commandEnded(true); });
            run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        }
        bool line(const std::string& text)
        {
            said.clear();
            player.play(dn::commandFileLines(text), "test");
            return !player.playing() && player.stoppedAt() == -1 && !run.active();
        }
    };
    Session s;
    const ON_Mesh target = block(100);
    const dn::TriangleTree tree(dn::trianglesOfMeshes({&target}));
    const auto tid = s.doc.add(target);
    const ON_Mesh ball = ballOfTriangles(ON_3dPoint(7, -4, 11), 400, 60, 90);
    const auto bid = s.doc.add(ball);
    CHECK(tid && bid);
    const std::string T = std::to_string(tid);

    // Nothing to project onto: said so, and the ball is selected again.
    s.doc.setSelection({bid});
    s.line("ProjectToTarget Iterations=1 Smooth=0.3 Direction=ClosestPoint Target=999");
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("Target 999 is not a mesh") != std::string::npos);
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{bid});

    // Remesh=No: every face kept, the mesh valid, and the answer says it started far.
    CHECK(s.line("ProjectToTarget Iterations=1 Smooth=0.3 Direction=ClosestPoint Remesh=No Target=" + T));
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("Projected 1 object") != std::string::npos);
    CHECK(s.said.find("started far from the target") != std::string::npos);
    CHECK(s.said.find("every face kept") != std::string::npos);
    // 2026-12-24: and what is better done (the big form first, projected once the mesh is near).
    CHECK(s.said.find("better brought near its target first") != std::string::npos);
    {
        const auto* m = ON_Mesh::Cast(s.doc.find(bid)->geometry.get());
        CHECK(m && m->IsValid() && m->m_F.Count() == ball.m_F.Count());
        if (m) CHECK(meanDistance(*m, tree) < 0.5);
    }
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{bid});

    // The same line again, the mesh now on the target: projected again, nothing said about far.
    CHECK(s.line("ProjectToTarget Iterations=1 Smooth=0.3 Direction=ClosestPoint Target=" + T));
    CHECK(s.said.find("Projected 1 object") != std::string::npos);
    CHECK(s.said.find("started far") == std::string::npos);
    CHECK(s.said.find("better brought near") == std::string::npos);

    // Remesh starts from Auto at every run (the No above is not remembered): a far ball is made of even triangles.
    const auto b2 = s.doc.add(ball);
    s.doc.setSelection({b2});
    s.run.typed("ProjectToTarget");
    bool autoAgain = false;
    for (const auto& o : s.run.prompt().options)
        if (o.name == "Remesh") autoAgain = o.value == "Auto";
    CHECK(autoAgain);
    s.run.escapeKey();
    s.doc.setSelection({b2});
    CHECK(s.line("ProjectToTarget Iterations=1 Smooth=0.3 Direction=ClosestPoint Target=" + T));
    std::printf("%s", s.said.c_str());
    CHECK(s.said.find("made of even triangles again on the way") != std::string::npos);
    {
        const auto* m = ON_Mesh::Cast(s.doc.find(b2)->geometry.get());
        CHECK(m && m->IsValid());
        if (m) {
            const Faces f = facesOf(*m);
            CHECK(f.collapsed == 0);
            CHECK(f.slivers <= f.all / 50);
            CHECK(meanDistance(*m, tree) < 0.5);
        }
    }
}

// A ball let down onto a mesh from a file (the measuring tool for the record; runs only with a file given):
//   DNURBS_PROJECT_TARGET=<.glb>  [DNURBS_PROJECT_DIRECTION=Normal]  [DNURBS_PROJECT_OUT=<.obj>]  ./dnurbs_tests project_1223_file
// The ball stands in the middle of the target's box, half its height in radius, about 69,000 triangles.
TEST(project_1223_file)
{
    const char* path = std::getenv("DNURBS_PROJECT_TARGET");
    if (!path || !*path) return;
    std::vector<dn::GltfMesh> ms;
    std::string err;
    CHECK(dn::readGltf(path, ms, &err));
    ON_Mesh target;
    for (auto& g : ms) {
        g.mesh.Scale(1000);
        target.Append(g.mesh);
    }
    if (target.m_F.Count() == 0) return;
    const ON_BoundingBox box = target.BoundingBox();
    const dn::TriangleTree tree(dn::trianglesOfMeshes({&target}));
    // Even triangles, as Sculpt's Remesh gives them (voxels of 8: about 69,000 triangles on a ball of 400).
    const ON_Mesh round = ballOfTriangles(box.Center(), 0.5 * (box.m_max.z - box.m_min.z), 60, 90);
    dn::VoxelRemeshSettings vs;
    vs.voxelSize = 0.01 * (box.m_max.z - box.m_min.z);
    vs.smooth = 1;
    const dn::VoxelRemeshResult vr = dn::voxelRemesh({&round}, vs);
    CHECK(vr.ok);
    if (!vr.ok) return;
    ON_Mesh ball = vr.mesh;
    ball.ConvertQuadsToTriangles();
    ball.DestroyTopology();
    dn::ProjectToTargetSettings ps;
    ps.iterations = 1;
    ps.smooth = 0.3;
    if (const char* rm = std::getenv("DNURBS_PROJECT_REMESH")) ps.remesh = std::string(rm) == "No" ? -1 : std::string(rm) == "Yes" ? 1 : 0;
    const char* dir = std::getenv("DNURBS_PROJECT_DIRECTION");
    ps.alongNormal = dir && std::string(dir) == "Normal";
    dn::ProjectMeshReport rep;
    const auto t0 = std::chrono::steady_clock::now();
    const ON_Mesh out = dn::projectMeshToTarget(ball, tree, ps, {}, &rep);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const Faces after = facesOf(out);
    // How much of the target the mesh covers: the target's points from the mesh.
    const dn::TriangleTree ot(dn::trianglesOfMeshes({&out}));
    std::vector<double> d;
    for (int i = 0; i < target.m_V.Count(); ++i) d.push_back(ot.nearest(target.Vertex(i)).distance);
    std::sort(d.begin(), d.end());
    double mean = 0;
    for (double x : d) mean += x;
    mean /= double(std::max<size_t>(1, d.size()));
    std::printf("    %s, %s: %d faces of the ball -> %d, %.2f s; far %d, %d steps, started %.1f off with edges of %.2f\n", path,
                ps.alongNormal ? "along the normal" : "nearest point", ball.m_F.Count(), out.m_F.Count(), took, int(rep.far), rep.steps, rep.startedOff,
                rep.edge);
    std::printf("    collapsed taken out %d, without area left %d, long and thin (over 10:1) %d, over 6:1 %d (before %d, landed %d); remeshed %d; valid %d\n",
                rep.collapsed, after.collapsed, after.slivers, rep.longAfter, rep.longBefore, rep.longLanded, int(rep.remeshed), int(out.IsValid()));
    std::printf("    the target from it: mean %.3f, 95 of 100 within %.3f, most %.3f\n", mean, d.empty() ? 0 : d[size_t(0.95 * double(d.size() - 1))],
                d.empty() ? 0 : d.back());
    CHECK(out.IsValid());
    if (const char* o = std::getenv("DNURBS_PROJECT_OUT"); o && *o)
        if (FILE* f = std::fopen(o, "w")) {
            for (int i = 0; i < out.m_V.Count(); ++i) std::fprintf(f, "v %.5f %.5f %.5f\n", out.Vertex(i).x, out.Vertex(i).y, out.Vertex(i).z);
            for (int i = 0; i < out.m_F.Count(); ++i) {
                const ON_MeshFace& F = out.m_F[i];
                if (F.IsQuad()) std::fprintf(f, "f %d %d %d %d\n", F.vi[0] + 1, F.vi[1] + 1, F.vi[2] + 1, F.vi[3] + 1);
                else std::fprintf(f, "f %d %d %d\n", F.vi[0] + 1, F.vi[1] + 1, F.vi[2] + 1);
            }
            std::fclose(f);
        }
}
