// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card MTOOLS (docs/commands/model_tools.md): AlignVertices onto shapes (circle, ellipse, polygon, wave, zigzag) on SubD
// and mesh points, a SubD point's rounded bevel (Segments), MeshBevel, DrawCut Shape=Plane (a tilted cutting plane) and
// Mode=Gap (panels with a gap between them) on a box, a cylinder and a SubD.
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "core/AlignShapes.h"
#include "core/BevelSegments.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/Measure.h"
#include "core/Modifiers.h"
#include "core/SubD.h"
#include "core/SubDFieldSplit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDShape.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"

namespace {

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
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    dn::ObjectId last() const { return doc.objects().back().id; }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    void cut(dn::ObjectId id, const std::string& text)
    {
        said.clear();
        doc.setSelection({id});
        line(text);
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    // Picks the SubD's control points that pass the test.
    int pickPoints(dn::ObjectId id, const std::function<bool(const ON_3dPoint&)>& take)
    {
        const ON_SubD* s = subd(id);
        const auto pts = dn::subdControlPoints(*s);
        const dn::SubDIndex x = dn::subdIndex(*s);
        int n = 0;
        for (size_t i = 0; i < pts.size(); ++i)
            if (take(pts[i])) doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[i]}), ++n;
        return n;
    }
};

std::unique_ptr<ON_Brep> brepOf(const ON_Geometry* g)
{
    if (!g) return nullptr;
    if (auto* b = ON_Brep::Cast(g)) return std::make_unique<ON_Brep>(*b);
    if (auto* e = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

double volume(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    if (!o) return -1;
    if (auto* m = ON_Mesh::Cast(o->geometry.get())) return std::abs(dn::meshVolume(*m));
    auto b = brepOf(o->geometry.get());
    return b ? std::abs(dn::brepVolume(*b).value) : -1;
}

bool near(double a, double b, double e = 1e-3) { return std::abs(a - b) <= e * std::max(1.0, std::abs(b)); }

std::vector<ON_3dPoint> ring(int n, double r, double z, double noise = 0)
{
    std::vector<ON_3dPoint> p;
    for (int i = 0; i < n; ++i) {
        const double a = 2 * ON_PI * i / n + noise * std::sin(7.0 * i);
        const double rr = r * (1 + noise * std::cos(5.0 * i));
        p.emplace_back(10 + rr * std::cos(a), -4 + rr * std::sin(a), z + noise * std::sin(3.0 * i));
    }
    return p;
}

// The objects named name.panel<n> (or .slice<n>, .part<n>).
std::vector<dn::ObjectId> named(const dn::Document& doc, const std::string& part)
{
    std::vector<dn::ObjectId> out;
    for (const dn::Object& o : doc.objects())
        if (o.name.find(part) != std::string::npos) out.push_back(o.id);
    return out;
}

// An open mesh tube: `around` points round, `rings` rings (z 0, 10, 20 ...), radius r.
ON_Mesh meshTube(int around, int rings, double r)
{
    ON_Mesh m;
    for (int k = 0; k < rings; ++k)
        for (int i = 0; i < around; ++i) m.SetVertex(m.VertexCount(), ON_3dPoint(r * std::cos(2 * ON_PI * i / around), r * std::sin(2 * ON_PI * i / around), 10.0 * k));
    for (int k = 0; k + 1 < rings; ++k)
        for (int i = 0; i < around; ++i) {
            const int a = k * around + i, b = k * around + (i + 1) % around;
            m.SetQuad(m.FaceCount(), a, b, b + around, a + around);
        }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

ON_Mesh meshBox(double s)
{
    ON_Mesh m;
    const double c[8][3] = {{0, 0, 0}, {s, 0, 0}, {s, s, 0}, {0, s, 0}, {0, 0, s}, {s, 0, s}, {s, s, s}, {0, s, s}};
    for (int i = 0; i < 8; ++i) m.SetVertex(i, ON_3dPoint(c[i][0], c[i][1], c[i][2]));
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

int topVertexAt(const ON_Mesh& m, const ON_3dPoint& p)
{
    const ON_MeshTopology& t = m.Topology();
    for (int i = 0; i < t.m_topv.Count(); ++i)
        if (t.TopVertexPoint(i).DistanceTo(p) < 1e-4) return i;
    return -1;
}

}  // namespace

// 1. The shapes themselves: a noisy loop fitted to a circle (centre, radius, even spacing), an ellipse, a hexagon, a wave
// and a zigzag, an open arc kept in its order.
TEST(mtools_1_align_shapes)
{
    const auto noisy = ring(12, 5, 2, 0.04);
    bool closed = false;
    std::vector<std::pair<int, int>> links;
    for (int i = 0; i < 12; ++i) links.emplace_back(i, (i + 1) % 12);
    const auto order = dn::orderPoints(noisy, links, closed);
    CHECK(closed && order.size() == 12);
    std::vector<ON_3dPoint> ordered;
    for (int i : order) ordered.push_back(noisy[size_t(i)]);
    dn::AlignShapeOptions o;
    o.shape = dn::AlignShape::Circle;
    auto r = dn::alignToShape(ordered, true, o, ON_3dVector::ZAxis);
    CHECK(r.ok);
    std::printf("  circle fit: centre %.3f,%.3f,%.3f radius %.4f\n", r.plane.origin.x, r.plane.origin.y, r.plane.origin.z, r.radius);
    CHECK(r.plane.origin.DistanceTo(ON_3dPoint(10, -4, 2)) < 0.15 && std::abs(r.radius - 5) < 0.15);
    double minGap = 1e9, maxGap = 0;
    for (size_t i = 0; i < r.points.size(); ++i) {
        CHECK(std::abs(r.points[i].DistanceTo(r.plane.origin) - r.radius) < 1e-9);
        CHECK(std::abs(r.plane.plane_equation.ValueAt(r.points[i])) < 1e-9);
        const double g = r.points[i].DistanceTo(r.points[(i + 1) % r.points.size()]);
        minGap = std::min(minGap, g), maxGap = std::max(maxGap, g);
    }
    CHECK(maxGap - minGap < 1e-9);  // even
    // Radius= sets it.
    o.radius = 8;
    r = dn::alignToShape(ordered, true, o, ON_3dVector::ZAxis);
    CHECK(r.ok && std::abs(r.points[3].DistanceTo(r.plane.origin) - 8) < 1e-9);
    // Ellipse Ratio=0.5: x²/a² + y²/b² = 1 in its plane, b = a/2.
    o = {};
    o.shape = dn::AlignShape::Ellipse;
    o.ratio = 0.5;
    r = dn::alignToShape(ordered, true, o, ON_3dVector::ZAxis);
    CHECK(r.ok && std::abs(r.radius2 / r.radius - 0.5) < 1e-9);
    // Hexagon: every point on one of its six sides (between the corners' circle and the sides' middles' circle), six
    // of them on the corners (12 points evenly round a hexagon).
    o = {};
    o.shape = dn::AlignShape::Polygon;
    o.sides = 6;
    r = dn::alignToShape(ordered, true, o, ON_3dVector::ZAxis);
    CHECK(r.ok);
    int corners = 0;
    for (const ON_3dPoint& p : r.points) {
        const double d = p.DistanceTo(r.plane.origin);
        CHECK(d <= r.radius + 1e-9 && d >= r.radius * std::cos(ON_PI / 6) - 1e-9);
        corners += std::abs(d - r.radius) < 1e-6;
    }
    std::printf("  hexagon: %d of 12 points on corners\n", corners);
    CHECK(corners == 6);
    // Wave: Count=3 Amplitude=1: the distance from the centre goes between R-1 and R+1.
    o = {};
    o.shape = dn::AlignShape::Wave;
    o.count = 3;
    o.amplitude = 1;
    r = dn::alignToShape(ring(24, 5, 0), true, o, ON_3dVector::ZAxis);
    CHECK(r.ok);
    double lo = 1e9, hi = 0;
    for (const ON_3dPoint& p : r.points) lo = std::min(lo, p.DistanceTo(r.plane.origin)), hi = std::max(hi, p.DistanceTo(r.plane.origin));
    std::printf("  wave: radius %.3f, %.3f..%.3f\n", r.radius, lo, hi);
    CHECK(near(hi - lo, 2, 1e-2) && near(r.amplitude, 1));
    // Along the normal: in and out of the plane by the amplitude, the radius kept.
    o.alongNormal = true;
    r = dn::alignToShape(ring(24, 5, 0), true, o, ON_3dVector::ZAxis);
    double zlo = 1e9, zhi = -1e9;
    for (const ON_3dPoint& p : r.points) zlo = std::min(zlo, p.z), zhi = std::max(zhi, p.z);
    CHECK(r.ok && near(zhi - zlo, 2, 1e-2));
    // ZigZag on an open line: points on a straight line moved sideways, alternately up and down by the amplitude.
    std::vector<ON_3dPoint> lineP;
    for (int i = 0; i <= 8; ++i) lineP.emplace_back(i * 2.0, 0.1 * std::sin(double(i)), 0);
    o = {};
    o.shape = dn::AlignShape::ZigZag;
    o.count = 4;
    o.amplitude = 1.5;
    r = dn::alignToShape(lineP, false, o, ON_3dVector::ZAxis);
    CHECK(r.ok && !r.closed);
    double ylo = 1e9, yhi = -1e9;
    for (const ON_3dPoint& p : r.points) ylo = std::min(ylo, p.y), yhi = std::max(yhi, p.y);
    std::printf("  zigzag: y %.3f..%.3f\n", ylo, yhi);
    CHECK(near(yhi - ylo, 3, 2e-2));
    // An open arc (a third of a circle): a circle's arc through them, in their order, ends where they were nearly.
    std::vector<ON_3dPoint> arc;
    for (int i = 0; i <= 6; ++i) arc.emplace_back(5 * std::cos(i * ON_PI / 9) + 0.05 * (i % 2), 5 * std::sin(i * ON_PI / 9), 0);
    o = {};
    o.shape = dn::AlignShape::Circle;
    r = dn::alignToShape(arc, false, o, ON_3dVector::ZAxis);
    CHECK(r.ok && std::abs(r.radius - 5) < 0.2 && r.points.front().DistanceTo(arc.front()) < 0.3 && r.points.back().DistanceTo(arc.back()) < 0.3);
}

// 2. AlignVertices on a SubD cylinder's middle ring: a circle of radius 20, then a hexagon; one undo each.
TEST(mtools_2_align_ring)
{
    Session s;
    s.line("SubDCylinder AroundFaces=12 VerticalFaces=2 Caps=No 0,0,0 10 20");
    const dn::ObjectId id = s.last();
    CHECK(s.subd(id) != nullptr);
    if (!s.subd(id)) return;
    double midZ = 0;
    {
        const auto pts = dn::subdControlPoints(*s.subd(id));
        double zmin = 1e9, zmax = -1e9;
        for (const auto& p : pts) zmin = std::min(zmin, p.z), zmax = std::max(zmax, p.z);
        midZ = 0.5 * (zmin + zmax);
    }
    auto onRing = [&](const ON_3dPoint& p) { return std::abs(p.z - midZ) < 1e-6; };
    CHECK(s.pickPoints(id, onRing) == 12);
    testing::Stopwatch w;
    s.line("AlignVertices Target=Circle Radius=20");
    std::printf("  AlignVertices circle: %.1f ms\n", (1000 * w.wall()));
    {
        const auto pts = dn::subdControlPoints(*s.subd(id));
        int n = 0;
        for (const auto& p : pts)
            if (onRing(p)) {
                ++n;
                CHECK(std::abs(std::hypot(p.x, p.y) - 20) < 1e-6);
            }
        CHECK(n == 12);
    }
    CHECK(s.saidText("radius"));
    s.doc.undo();
    {
        const auto pts = dn::subdControlPoints(*s.subd(id));
        for (const auto& p : pts)
            if (onRing(p)) CHECK(std::hypot(p.x, p.y) < 19);
    }
    s.doc.clearPointSelection();
    CHECK(s.pickPoints(id, onRing) == 12);
    s.said.clear();
    s.line("AlignVertices Target=Polygon Sides=6");
    std::printf("  said: %s", s.said.c_str());
    {
        const auto pts = dn::subdControlPoints(*s.subd(id));
        double lo = 1e9, hi = 0;
        for (const auto& p : pts)
            if (onRing(p)) lo = std::min(lo, std::hypot(p.x, p.y)), hi = std::max(hi, std::hypot(p.x, p.y));
        std::printf("  hexagon ring: %.4f..%.4f (cos30 = %.4f)\n", lo, hi, lo / hi);
        CHECK(near(lo / hi, std::cos(ON_PI / 6), 1e-3));
        CHECK(s.subd(id)->IsValid());
    }
}

// 3. AlignVertices on a mesh's vertices (selected as points): a ring of a tube on a circle, then a wave.
TEST(mtools_3_align_polygon_points)
{
    Session s;
    ON_Mesh tube = meshTube(16, 3, 10);
    for (int i = 16; i < 32; ++i) {
        const ON_3dPoint p = tube.Vertex(i);
        tube.SetVertex(i, ON_3dPoint(p.x * (1 + 0.2 * std::cos(2.0 * i)), p.y, p.z));
    }
    tube.m_FN.Destroy();
    tube.m_N.Destroy();
    tube.ComputeFaceNormals();
    tube.ComputeVertexNormals();
    const dn::ObjectId id = s.doc.add(tube);
    CHECK(id != 0);
    if (!id) return;
    const ON_Mesh* m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    s.doc.setPointsOn(id, true);
    for (int i = 16; i < 32; ++i) s.doc.selectPoint(id, topVertexAt(*m, ON_3dPoint(m->m_V[i])));
    CHECK(s.doc.selectedPoints().size() == 1 && s.doc.selectedPoints().begin()->second.size() == 16);
    s.said.clear();
    s.line("AlignVertices Target=Circle");
    std::printf("  said: %s", s.said.c_str());
    m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    double lo = 1e9, hi = 0;
    ON_3dPoint mid(0, 0, 0);  // the fitted circle's centre: the points' middle (evenly round it)
    for (int i = 16; i < 32; ++i) mid += ON_3dPoint(m->m_V[i]) / 16.0;
    for (int i = 16; i < 32; ++i) {
        const double d = ON_3dPoint(m->m_V[i]).DistanceTo(mid);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    std::printf("  mesh ring on a circle: %.4f..%.4f\n", lo, hi);
    CHECK(hi - lo < 1e-3 && m->IsValid());
    s.doc.undo();
    m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    CHECK(std::abs(m->m_V[16].x - tube.m_V[16].x) < 1e-6);
    // A wave along the normal on the same ring.
    s.doc.setPointsOn(id, true);
    for (int i = 16; i < 32; ++i) s.doc.selectPoint(id, topVertexAt(*m, ON_3dPoint(m->m_V[i])));
    s.line("AlignVertices Target=Wave Count=4 Amplitude=2 Direction=Normal");
    m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    double zlo = 1e9, zhi = -1e9;
    for (int i = 16; i < 32; ++i) zlo = std::min(zlo, double(m->m_V[i].z)), zhi = std::max(zhi, double(m->m_V[i].z));
    std::printf("  mesh wave: z %.3f..%.3f\n", zlo, zhi);
    CHECK(near(zhi - zlo, 4, 2e-2));
}

// 4. A SubD box corner bevelled with Segments=3: a rounded patch of quads (and one small corner face), still closed.
TEST(mtools_4_vertex_bevel)
{
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
    const dn::ObjectId id = s.last();
    CHECK(s.pickPoints(id, [](const ON_3dPoint& p) { return p.DistanceTo(ON_3dPoint(10, 10, 10)) < 1e-6; }) == 1);
    // The limit surface before: the patch must not stand out of it (no knob) nor sink far into it (no dimple).
    const dn::LimitPoints before = dn::limitPoints(*s.subd(id));
    ON_3dPoint cornerLimit;
    for (size_t i = 0; i < before.p.size(); ++i)
        if (dn::subdNet(*s.subd(id)).pts[i].DistanceTo(ON_3dPoint(10, 10, 10)) < 1e-6) cornerLimit = before.p[i];
    double surfaceTop = 0;  // how far out along the diagonal the old surface reaches
    {
        ON_3dVector n(1, 1, 1);
        n.Unitize();
        const ON_Mesh m = dn::subdSurfaceMesh(*s.subd(id), 4);
        surfaceTop = -1e9;
        for (int i = 0; i < m.VertexCount(); ++i) surfaceTop = std::max(surfaceTop, (ON_3dPoint(m.m_V[i]) - ON_3dPoint(5, 5, 5)) * n);
    }
    s.line("Bevel Segments=3 2");
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid());
    if (!sd) return;
    {
        ON_3dVector n(1, 1, 1);
        n.Unitize();
        const ON_Mesh m = dn::subdSurfaceMesh(*sd, 4);
        double top = -1e9;
        for (int i = 0; i < m.VertexCount(); ++i) top = std::max(top, (ON_3dPoint(m.m_V[i]) - ON_3dPoint(5, 5, 5)) * n);
        std::printf("  SubD vertex bevel: the surface reaches %.4f along the corner's diagonal (before %.4f, corner limit %.4f)\n", top,
                    surfaceTop, (cornerLimit - ON_3dPoint(5, 5, 5)) * n);
        // Rounder, never a knob: at most a hair out; and convex: well out of a flat cut (which sits 2 / sqrt 3 = 1.155 in).
        CHECK(top <= surfaceTop + 1e-3 && top > surfaceTop - 0.7);
    }
    const dn::SubDNet net = dn::subdNet(*sd);
    int quads = 0, other = 0;
    for (const auto& f : net.faces) (f.size() == 4 ? quads : other)++;
    std::printf("  vertex bevel: %zu faces (%d quads, %d others), %zu points\n", net.faces.size(), quads, other, net.pts.size());
    // The patch's quads and its middle (a triangle for a corner of three); the three faces round the corner get a side
    // more (five-sided), as a corner cut off always gives them.
    CHECK(other == 4 && quads == 9);
    CHECK(net.faces.size() > 6 + 3);
    // Closed: every edge has two faces.
    for (const auto& [e, n] : net.edges()) CHECK(n == 2);
    // The rounded corner sits inside the old corner.
    for (const auto& p : net.pts) CHECK(p.DistanceTo(ON_3dPoint(10, 10, 10)) > 0.5);
    // The core function: segments 1 gives a flat cap (one triangle).
    dn::SubDNet box = dn::subdNet(*s.subd(id));
    s.doc.undo();
    dn::SubDNet orig = dn::subdNet(*s.subd(id));
    int corner = -1;
    for (size_t i = 0; i < orig.pts.size(); ++i)
        if (orig.pts[i].DistanceTo(ON_3dPoint(10, 10, 10)) < 1e-6) corner = int(i);
    std::string why;
    auto made = dn::bevelVerticesRound(orig.pts, orig.faces, {corner}, 2, 1, &why);
    CHECK(made.size() == 1 && orig.faces.size() == 7);
    // Segments is remembered between runs: back to 1 so later tests (subd_edit_3) get the plain bevel.
    s.doc.clearSelection();
    s.line("Bevel Segments=1");
    if (s.run.active()) s.run.escapeKey();
}

// 4b. BevelVertex (2026-12-12): the same result as Bevel on a SubD's picked point; a mesh's point and a SubD's in one run;
// the width from a point; one undo; the preview has wires.
TEST(mtools_4b_bevel_vertex)
{
    // The SubD box's corner with the largest x, y and z.
    auto pickCorner = [](Session& t, dn::ObjectId id, double x) {
        CHECK(t.pickPoints(id, [x](const ON_3dPoint& p) { return p.DistanceTo(ON_3dPoint(x, 10, 10)) < 1e-6; }) == 1);
    };
    auto facesAfter = [&](const char* command) {
        Session s;
        s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10");
        const dn::ObjectId id = s.doc.objects().back().id;
        s.doc.clearSelection();
        pickCorner(s, id, 10);
        s.line(command);
        CHECK(!s.run.active());
        return dn::subdNet(*s.subd(id)).pts;
    };
    const auto a = facesAfter("Bevel Segments=1 2"), b = facesAfter("BevelVertex Segments=1 2");
    CHECK(a.size() == b.size() && a.size() == 10);
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) CHECK(a[i].DistanceTo(b[i]) < 1e-9);

    // A mesh's corner and a SubD's corner together, the width from a point 2 off the mesh's corner.
    Session s;
    s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 30,0,0 40,10,0 10");
    const dn::ObjectId sub = s.doc.objects().back().id;
    const ON_Mesh box = meshBox(10);
    const dn::ObjectId mesh = s.doc.add(box);
    const int v = topVertexAt(box, ON_3dPoint(10, 10, 10));
    s.doc.clearSelection();
    s.doc.setPointsOn(mesh, true);
    s.doc.selectPoint(mesh, v, true);
    pickCorner(s, sub, 40);
    s.run.typed("BevelVertex");
    CHECK(s.run.active());
    // The mouse looking down at the construction plane, far under the corners: the width is how far the cursor is from the
    // corner as seen, so it grows as the mouse moves off.
    auto look = [&](double x) {
        s.run.setCursorRay(ON_Line(ON_3dPoint(x, 10, 100), ON_3dPoint(x, 10, 0)), {});
        return std::stod(s.run.preview(ON_3dPoint(x, 10, 0)).readout);
    };
    CHECK(near(look(11), 1) && near(look(12.5), 2.5) && near(look(60), 4.5));  // 4.5: the widest
    s.run.setCursorRay(std::nullopt, {});
    const dn::Preview pv = s.run.preview(ON_3dPoint(10, 10, 12));
    CHECK(pv.shapes.size() >= 6 && pv.shapes.size() < 200);
    s.run.input(dn::Input::picked(ON_3dPoint(10, 10, 12)));
    CHECK(!s.run.active());
    const ON_Mesh* m = ON_Mesh::Cast(s.doc.find(mesh)->geometry.get());
    CHECK(m && m->IsClosed() && m->FaceCount() > 6);
    CHECK(topVertexAt(*m, ON_3dPoint(10, 10, 8)) >= 0);
    CHECK(dn::subdNet(*s.subd(sub)).pts.size() == 10);
    s.doc.undo();
    CHECK(dn::subdNet(*s.subd(sub)).pts.size() == 8 && ON_Mesh::Cast(s.doc.find(mesh)->geometry.get())->FaceCount() == 6);

    // Mesh points clicked inside the command; a click again takes one out.
    s.doc.clearSelection();
    s.run.typed("BevelVertex");
    s.run.input(dn::Input::pickedEdge(mesh, v, ON_3dPoint(10, 10, 10)));
    s.run.input(dn::Input::pickedEdge(mesh, 0, box.Topology().TopVertexPoint(0)));
    s.run.input(dn::Input::pickedEdge(mesh, 0, box.Topology().TopVertexPoint(0)));
    s.run.input(dn::Input::enter());
    s.run.typed("2");
    CHECK(!s.run.active() && s.saidText("1 vertex bevelled"));

    // Bevel on an edge and MeshBevel: the width follows the mouse the same way, and a click takes what the preview shows.
    Session e;
    const dn::ObjectId em = e.doc.add(box);
    e.run.typed("MeshBevel");
    e.run.typed("Parts=Vertices");
    e.run.typed("Segments=1");
    e.run.input(dn::Input::pickedEdge(em, v, ON_3dPoint(10, 10, 10)));
    e.run.input(dn::Input::enter());
    e.run.setCursorRay(ON_Line(ON_3dPoint(13, 10, 100), ON_3dPoint(13, 10, 0)), {});
    CHECK(e.run.preview(ON_3dPoint(13, 10, 0)).readout.rfind("width 3,", 0) == 0);
    e.run.input(dn::Input::picked(ON_3dPoint(13, 10, 0)));
    CHECK(!e.run.active() && topVertexAt(*ON_Mesh::Cast(e.doc.find(em)->geometry.get()), ON_3dPoint(10, 10, 7)) >= 0);
    e.run.typed("MeshBevel");
    e.run.typed("Parts=Edges");
    e.run.typed("Segments=3");
    e.run.escapeKey();
}

// 5. MeshBevel: a mesh box's top edge bevelled 3 segments; vertex bevel of a corner; the mesh stays closed.
TEST(mtools_5_poly_bevel)
{
    const ON_Mesh box = meshBox(10);
    const int a = topVertexAt(box, ON_3dPoint(0, 0, 10)), b = topVertexAt(box, ON_3dPoint(10, 0, 10));
    testing::Stopwatch w;
    auto r = dn::bevelMeshEdges(box, {{a, b}}, 2, 3);
    std::printf("  MeshBevel edge: %d -> %d faces, %.1f ms (%s)\n", r.facesBefore, r.facesAfter, (1000 * w.wall()), r.why.c_str());
    CHECK(r.ok && r.facesAfter == 6 + 3);
    CHECK(r.mesh.IsValid() && r.mesh.IsClosed());
    CHECK(std::abs(std::abs(dn::meshVolume(r.mesh)) - 1000) < 40 && std::abs(dn::meshVolume(r.mesh)) < 1000);
    auto v = dn::bevelMeshVertices(box, {topVertexAt(box, ON_3dPoint(10, 10, 10))}, 2, 3);
    std::printf("  MeshBevel vertex: %d -> %d faces (%s)\n", v.facesBefore, v.facesAfter, v.why.c_str());
    CHECK(v.ok && v.facesAfter > 7 && v.mesh.IsValid() && v.mesh.IsClosed());
    // The command: edges picked, Enter, the width typed; one undo.
    Session s;
    const dn::ObjectId id = s.doc.add(box);
    const ON_Mesh* m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    const ON_MeshTopology& t = m->Topology();
    int edge = -1;
    for (int e = 0; e < t.m_tope.Count(); ++e) {
        const ON_3dPoint p = t.TopVertexPoint(t.m_tope[e].m_topvi[0]), q = t.TopVertexPoint(t.m_tope[e].m_topvi[1]);
        if (p.z > 9 && q.z > 9 && p.y < 1 && q.y < 1) edge = e;
    }
    CHECK(edge >= 0);
    s.run.typed("MeshBevel");
    s.run.typed("Segments=4");
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint(5, 0, 10)));
    s.run.input(dn::Input::enter());
    s.run.typed("1.5");
    if (s.run.active()) s.run.input(dn::Input::enter());
    std::printf("  MeshBevel said: %s", s.said.c_str());
    m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    if (m && !m->IsClosed()) {
        const ON_MeshTopology& tt = m->Topology();
        for (int e = 0; e < tt.m_tope.Count(); ++e)
            if (tt.m_tope[e].m_topf_count != 2) {
                const ON_3dPoint p = tt.TopVertexPoint(tt.m_tope[e].m_topvi[0]), q = tt.TopVertexPoint(tt.m_tope[e].m_topvi[1]);
                std::printf("  open edge %d: %.3f,%.3f,%.3f - %.3f,%.3f,%.3f (%d faces)\n", e, p.x, p.y, p.z, q.x, q.y, q.z, tt.m_tope[e].m_topf_count);
            }
    }
    std::printf("  MeshBevel command: %d mesh faces, %d n-gons, closed %d\n", m ? m->FaceCount() : -1, m ? m->NgonCount() : -1, m ? int(m->IsClosed()) : -1);
    CHECK(s.saidText("faces 6 -> 10") && m && m->IsClosed());
    s.doc.undo();
    CHECK(ON_Mesh::Cast(s.doc.find(id)->geometry.get())->FaceCount() == 6);
}

// 6. DrawCut Shape=Plane: a box's side cut off by a plane through a line on its top, leaned 45 degrees; the volume and
// the new face's slope; Slice keeps both; a live cutter's Tilt changed afterwards.
TEST(mtools_6_plane_cut)
{
    Session s;
    s.line("Box 0,0 100,100 100");
    const dn::ObjectId b = s.last();
    testing::Stopwatch w;
    s.cut(b, "DrawCut Mode=Cut Shape=Plane Face=top Points=-60,0;60,0 Tilt=45");
    std::printf("  plane cut: %.1f ms, said: %s", (1000 * w.wall()), s.said.c_str());
    // The line runs along x through the top's middle (y 50); the plane leans 45 degrees towards +y: the wedge above
    // y = 150 - z (y 50..100, z 50..100) taken away: 100 x 1250.
    CHECK(near(volume(s.doc, b), 1e6 - 125000, 1e-3));
    {
        auto br = brepOf(s.doc.find(b)->geometry.get());
        int slanted = 0;
        for (int f = 0; br && f < br->m_F.Count(); ++f) {
            ON_Plane fp;
            if (!br->m_F[f].IsPlanar(&fp, 1e-6)) continue;
            ON_3dVector n = fp.zaxis;
            if (br->m_F[f].m_bRev) n = -n;
            if (std::abs(std::abs(n.z) - std::sqrt(0.5)) < 1e-6 && std::abs(std::abs(n.y) - std::sqrt(0.5)) < 1e-6) ++slanted;
        }
        CHECK(slanted == 1);
    }
    // Live: the cutter's Tilt changed to 0 cuts the half away.
    const auto cs = dn::cuttersOf(s.doc, b);
    CHECK(cs.size() == 1);
    if (!cs.empty()) {
        auto spec = dn::cutSpecOf(*s.doc.find(cs.back()));
        CHECK(spec && spec->shape == dn::CutShape::Plane && near(spec->tilt, 45));
        spec->tilt = 0;
        std::string why;
        s.doc.beginUndo("EditCutters");
        CHECK(dn::rebuildCutter(s.doc, cs.back(), *spec, &why));
        s.doc.endUndo();
        CHECK(near(volume(s.doc, b), 5e5, 1e-3));
        s.doc.undo();
        CHECK(near(volume(s.doc, b), 1e6 - 125000, 1e-3));
    }
    s.doc.undo();
    CHECK(near(volume(s.doc, b), 1e6, 1e-6));
    // Slice: both sides kept (the piece its own object), Flip the other side.
    s.cut(b, "DrawCut Mode=Slice Shape=Plane Face=top Points=-60,0;60,0 Tilt=-30 Flip=Yes");
    const auto slices = named(s.doc, ".slice");
    CHECK(slices.size() == 1);
    if (!slices.empty()) {
        std::printf("  slice: %.0f + %.0f\n", volume(s.doc, b), volume(s.doc, slices[0]));
        CHECK(near(volume(s.doc, b) + volume(s.doc, slices[0]), 1e6, 1e-3));
    }
}

// 7. DrawCut Mode=Gap on a box: a line across the top splits it into two panels 2 apart, named .panel1 and .panel2,
// both following the cutter; Depth a value only grooves; undo.
TEST(mtools_7_gap_box)
{
    Session s;
    s.line("Box 0,0 100,100 100");
    const dn::ObjectId b = s.last();
    s.doc.setObjectName(b, "shell");
    testing::Stopwatch w;
    s.cut(b, "DrawCut Mode=Gap Face=top Points=-60,0;60,0 Gap=2");
    std::printf("  gap box: %.1f ms, said: %s", (1000 * w.wall()), s.said.c_str());
    const auto panels = named(s.doc, "shell.panel");
    CHECK(panels.size() == 2);
    if (panels.size() == 2) {
        // The panels' corners (a box's pieces: their vertices say where they are).
        auto corners = [&](dn::ObjectId id) {
            ON_BoundingBox bb;
            if (auto br = brepOf(s.doc.find(id)->geometry.get()))
                for (int v = 0; v < br->m_V.Count(); ++v) bb.Set(br->m_V[v].point, bb.IsValid());
            return bb;
        };
        const ON_BoundingBox p1 = corners(panels[0]), p2 = corners(panels[1]);
        double gap = -1e9;  // apart along the axis they do not overlap on
        for (int k = 0; k < 3; ++k) gap = std::max(gap, std::max(p2.m_min[k] - p1.m_max[k], p1.m_min[k] - p2.m_max[k]));
        std::printf("  panels: %.1f and %.1f, gap %.4f\n", volume(s.doc, panels[0]), volume(s.doc, panels[1]), gap);
        CHECK(near(gap, 2, 1e-6));
        CHECK(near(volume(s.doc, panels[0]), 490000) && near(volume(s.doc, panels[1]), 490000));
        CHECK(s.doc.find(panels[1])->layer == s.doc.find(b)->layer);
    }
    // The cutter moved (Gap 4): both panels follow.
    const auto cs = dn::cuttersOf(s.doc, b);
    CHECK(!cs.empty());
    if (!cs.empty()) {
        auto spec = dn::cutSpecOf(*s.doc.find(cs.back()));
        spec->gap = 4;
        std::string why;
        s.doc.beginUndo("EditCutters");
        CHECK(dn::rebuildCutter(s.doc, cs.back(), *spec, &why));
        s.doc.endUndo();
        const auto ps = named(s.doc, "shell.panel");
        double total = 0;
        for (auto p : ps) total += volume(s.doc, p);
        std::printf("  gap 4: total %.1f\n", total);
        CHECK(ps.size() == 2 && near(total, 960000));
        s.doc.undo();
    }
    // Undo: the box whole, no panels.
    s.doc.undo();
    CHECK(near(volume(s.doc, b), 1e6, 1e-6) && named(s.doc, ".panel2").empty());
    // Depth=5: a groove, not split.
    s.cut(b, "DrawCut Mode=Gap Face=top Points=-60,0;60,0 Gap=2 Depth=5");
    CHECK(named(s.doc, ".panel2").empty() && near(volume(s.doc, b), 1e6 - 100 * 2 * 5));
}

// 8. Gap on a curved polysurface (a cylinder) and with a bent line: three panels from a two-cut polyline.
TEST(mtools_8_gap_cylinder)
{
    Session s;
    s.line("Cylinder 0,0,0 30 50");
    const dn::ObjectId c = s.last();
    const double v0 = volume(s.doc, c);
    s.cut(c, "DrawCut Mode=Gap Face=top Points=-40,-10;40,-10 Gap=1");
    std::printf("  cylinder gap said: %s", s.said.c_str());
    const auto panels = named(s.doc, ".panel");
    CHECK(panels.size() == 2);
    double total = 0;
    for (auto p : panels) total += volume(s.doc, p);
    // The slot's volume: its chord at y=-10 (2 sqrt(30²-10²)), 1 wide, 50 high.
    const double slot = 2 * std::sqrt(900.0 - 100.0) * 1 * 50;
    std::printf("  cylinder: %.1f -> %.1f (slot about %.1f)\n", v0, total, slot);
    CHECK(near(v0 - total, slot, 2e-2));
}

// 9. A SubD shell: Gap splits it into two SubD panels 1 apart (lips creased), Shape=Plane slices it; undo; a Rect cut is
// still refused on a SubD.
TEST(mtools_9_gap_plane_on_cage)
{
    Session s;
    s.line("SubDBox XFaces=4 YFaces=4 ZFaces=2 0,0,0 10,10,0 6");
    const dn::ObjectId id = s.last();
    s.doc.setObjectName(id, "mech");
    CHECK(s.subd(id) != nullptr);
    if (!s.subd(id)) return;
    const int facesBefore = s.subd(id)->FaceCount();
    testing::Stopwatch w;
    s.cut(id, "DrawCut Mode=Gap Center=5,5,6 Points=-8,0.3;8,0.3 Gap=1");
    std::printf("  subd gap: %.1f ms, said: %s", (1000 * w.wall()), s.said.c_str());
    const auto panels = named(s.doc, "mech.panel");
    CHECK(panels.size() == 2);
    if (panels.size() == 2) {
        const ON_SubD* a = s.subd(panels[0]);
        const ON_SubD* b = s.subd(panels[1]);
        CHECK(a && b && a->IsValid() && b->IsValid());
        if (a && b) {
            const ON_BoundingBox ba = dn::subdSurfaceMesh(*a, 3).BoundingBox(), bb = dn::subdSurfaceMesh(*b, 3).BoundingBox();
            const double gap = std::max(bb.m_min.y - ba.m_max.y, ba.m_min.y - bb.m_max.y);
            std::printf("  subd panels: %d + %d faces (from %d), surface gap %.4f\n", a->FaceCount(), b->FaceCount(), facesBefore, gap);
            CHECK(std::abs(gap - 1) < 0.02);
            for (const ON_SubD* p : {a, b}) {
                const dn::SubDNet n = dn::subdNet(*p);
                for (const auto& [e, k] : n.edges()) CHECK(k == 2);  // closed: the cut capped
            }
        }
    }
    s.doc.undo();
    CHECK(named(s.doc, ".panel").empty() && s.subd(id) && s.subd(id)->FaceCount() == facesBefore);
    // Plane slice: two SubDs.
    s.cut(id, "DrawCut Mode=Slice Shape=Plane Center=5,5,6 Points=-8,2;8,2 Tilt=30");
    std::printf("  subd plane said: %s", s.said.c_str());
    CHECK(named(s.doc, ".slice").size() == 1);
    s.doc.undo();
    // Still refused: a Rect cut on a SubD.
    s.cut(id, "DrawCut Face=0 Center=0,0,6 Size=2,2 Depth=2");
    CHECK(s.saidText("SubD"));
    // The core split: a plane through the middle of a closed SubD net gives one closed piece each side.
    const dn::SubDNet net = dn::subdNet(*s.subd(id));
    std::string why;
    const auto left = dn::subdSide(net, dn::planeField(ON_Plane(ON_3dPoint(5, 5, 3), ON_3dVector::XAxis)), 0, +1, true, true, &why);
    CHECK(left.size() == 1);
    for (const auto& piece : left)
        for (const auto& p : piece.pts) CHECK(p.x >= 5 - 1e-9);
}

// 10. A wave on a straight row of points (a seam line across a SubD's top): the row's fitted plane means nothing, so the
// wave goes along the surface's normal (Direction=Normal: up and down) or sideways along the surface (Plane), evenly, at
// the amplitude asked. Also a row with a speck of noise across it (nearly on a line) and loose points with no normal.
TEST(mtools_10_wave_straight_row)
{
    auto run = [](const char* direction, double noise, double& outZ, double& outY, double& outX) {
        Session s;
        s.line("SubDBox XFaces=8 YFaces=2 ZFaces=1 0,0,0 40,10,0 10");
        const dn::ObjectId id = s.last();
        auto onRow = [](const ON_3dPoint& p) { return std::abs(p.y - 5) < 1e-6 && std::abs(p.z - 10) < 1e-6; };
        if (noise != 0) {  // one point of the row nudged across it
            dn::SubDNet net = dn::subdNet(*s.subd(id));
            for (auto& p : net.pts)
                if (onRow(p) && std::abs(p.x - 20) < 1e-6) p.y += noise;
            const auto sd = dn::subdOfNet(net, s.subd(id));
            CHECK(sd && s.doc.replace(id, *sd));
        }
        auto onRowLoose = [&](const ON_3dPoint& p) { return std::abs(p.y - 5) < 1e-3 && std::abs(p.z - 10) < 1e-6; };
        const int picked = s.pickPoints(id, onRowLoose);
        CHECK(picked == 9);
        s.line(std::string("AlignVertices Target=Wave Count=2 Amplitude=3 Direction=") + direction);
        outZ = outY = outX = 0;
        int n = 0;
        for (const auto& p : dn::subdControlPoints(*s.subd(id))) {
            if (p.z < 5 || std::abs(p.y - 5) > 3.5 || p.x < -1 || p.x > 41) continue;
            // the row's points: on the top (z near 10 +- 3) and near the middle (y near 5 +- 3)
            if (std::abs(p.y) < 1e-6 || std::abs(p.y - 10) < 1e-6) continue;
            ++n;
            outZ = std::max(outZ, std::abs(p.z - 10));
            outY = std::max(outY, std::abs(p.y - 5));
            // the wave's value at this x: 3 sin(2 pi 2 x / 40), out along +z (the top's normal) or +y (z x the row)
            outX = std::max(outX, std::abs((direction[0] == 'N' ? p.z - 10 : p.y - 5) - 3 * std::sin(2 * ON_PI * 2 * p.x / 40)));
        }
        CHECK(n == 9);
    };
    double z = 0, y = 0, off = 0;
    run("Normal", 0, z, y, off);
    std::printf("  straight row, Normal: out %.4f (z), across %.6f (y), off the sine %.4f\n", z, y, off);
    CHECK(std::abs(z - 3) < 0.05 && y < 1e-6 && off < 0.05);
    run("Plane", 0, z, y, off);
    std::printf("  straight row, Plane: out %.6f (z), across %.4f (y), off the sine %.4f\n", z, y, off);
    CHECK(z < 1e-6 && std::abs(y - 3) < 0.05 && off < 0.05);
    run("Normal", 1e-4, z, y, off);
    std::printf("  nearly straight row (1e-4 across), Normal: out %.4f, across %.6f, off the sine %.4f\n", z, y, off);
    CHECK(std::abs(z - 3) < 0.05 && y < 1e-3 && off < 0.05);
    // Loose points (no surface normal): sideways in the construction plane, which is the plane's z crossed with the row.
    dn::AlignShapeOptions o;
    o.shape = dn::AlignShape::Wave, o.count = 2, o.amplitude = 3;
    std::vector<ON_3dPoint> row;
    for (int i = 0; i <= 8; ++i) row.push_back(ON_3dPoint(5 * i, 5, 10));
    const auto r = dn::alignToShape(row, false, o, ON_3dVector::ZAxis);
    double maxY = 0, maxZ = 0;
    for (const auto& p : r.points) maxY = std::max(maxY, std::abs(p.y - 5)), maxZ = std::max(maxZ, std::abs(p.z - 10));
    std::printf("  loose row: across %.4f in the plane, out %.6f (%s)\n", maxY, maxZ, r.why.c_str());
    CHECK(r.ok && std::abs(maxY - 3) < 0.05 && maxZ < 1e-9);
}

// 11. Vertex bevel shape: convex like a fillet. On a cube corner every new point is on the outer side of the cut and
// inside the old corner, rings rise steadily to the middle, the middle stands about half way from the cut to the corner;
// a mesh's sides are split too (rounder).
TEST(mtools_11_vertex_bevel_convex)
{
    for (int segs : {1, 2, 4}) {
        for (bool split : {false, true}) {
            dn::SubDNet box;
            for (const auto& c : {std::array<double, 3>{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 10}, {10, 0, 10}, {10, 10, 10}, {0, 10, 10}})
                box.pts.push_back(ON_3dPoint(c[0], c[1], c[2]));
            box.faces = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
            const size_t before = box.pts.size();
            std::string why;
            const auto made = dn::bevelVerticesRound(box.pts, box.faces, {6}, 3, segs, &why, split);
            CHECK(!made.empty());
            const ON_3dPoint V(10, 10, 10), mid(9, 9, 9);
            ON_3dVector n(1, 1, 1);
            n.Unitize();
            const double H = V.DistanceTo(mid);
            double top = 0, low = 1e9;
            for (size_t i = before; i < box.pts.size(); ++i) {
                const ON_3dPoint& p = box.pts[i];
                const double h = (p - mid) * n;
                low = std::min(low, h), top = std::max(top, h);
                CHECK(p.x <= 10 + 1e-9 && p.y <= 10 + 1e-9 && p.z <= 10 + 1e-9);
            }
            std::printf("  corner bevel segments %d split %d: %zu new points, %zu faces, height over the cut %.3f..%.3f of %.3f\n", segs,
                        int(split), box.pts.size() - before, made.size(), low, top, H);
            CHECK(low > -1e-9);
            if (segs > 1) CHECK(top > 0.35 * H && top < 0.6 * H);
            // Closed: every edge used twice (the old corner point is left unused).
            std::map<std::pair<int, int>, int> e;
            for (const auto& f : box.faces)
                for (size_t j = 0; j < f.size(); ++j) {
                    const int a = f[j], b = f[(j + 1) % f.size()];
                    e[{std::min(a, b), std::max(a, b)}]++;
                }
            bool twice = true;
            for (const auto& [k, c] : e) twice = twice && c == 2;
            CHECK(twice);
        }
    }
}

// ---- MTOOLS follow-up (docs/commands/model_tools.md, "The cutting plane's gizmo"): the plane cutter's handles dragged
// (along its normal, in it, turned about its x and y, spun, flipped by a click on the side taken away), Shift's 5-degree
// steps, a number typed after a drag, Tilt=, Roll=, Spin= and Offset= on the command line, and no Thickness message.

namespace {

void dragArrow(Session& s, int part, const ON_Line& ray, int arrow = -1)
{
    s.run.setCursorRay(ray, nullptr);
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = part;
    if (arrow >= 0) in.text = "arrow " + std::to_string(arrow);
    in.point = ray.from;
    s.run.input(in);
}
void dragFromTo(Session& s, int arrow, const ON_Line& from, const ON_Line& to)
{
    dragArrow(s, 0, from, arrow);
    dragArrow(s, 1, to);
    dragArrow(s, 2, to);
}
// The plane the gizmo shows: its middle and normal from the normal's arrow (the shaft starts 0.35 of the gizmo's size
// behind the middle and ends its size past it), its x from the spin ring's handle point.
struct ShownPlane {
    ON_3dPoint c;
    ON_3dVector n, x;
    int handles = 0;
};
ShownPlane shownPlane(const Session& s)
{
    ShownPlane out;
    const dn::Prompt p = s.run.prompt();
    out.handles = int(p.moreHandles.size());
    if (p.moreHandles.size() < 5) return out;
    const auto& arrow = p.moreHandles[p.moreHandles.size() - 2];
    const auto& spin = p.moreHandles[p.moreHandles.size() - 5];
    const ON_3dVector a = arrow.tip - arrow.base;
    out.c = arrow.base + a * (0.35 / 1.35);
    out.n = a, out.n.Unitize();
    out.x = spin.tip - out.c, out.x.Unitize();
    return out;
}
bool sameVec(const ON_3dVector& a, const ON_3dVector& b, double e = 1e-6) { return (a - b).Length() < e; }
// DrawCut on a 100 box's top, a plane through the line along x across the middle (y 50), standing straight down: its
// normal +y (the side y > 50 taken away), the gizmo's middle (50, 50, 100).
dn::ObjectId startPlane(Session& s, const std::string& mode = "Cut")
{
    s.line("Box 0,0 100,100 100");
    const dn::ObjectId b = s.last();
    s.said.clear();
    s.doc.setSelection({b});
    s.run.typed("DrawCut");
    s.run.typed("Mode=" + mode);
    s.run.typed("Shape=Plane");
    s.run.typed("Face=top");
    s.run.typed("Points=-60,0;60,0");
    return b;
}
const double kH = 0.5 * std::sqrt(2.0);

}  // namespace

// 12. Each handle dragged: the normal's arrow moves the plane along it (and a number typed after sets that move), the
// square slides it in itself (the normal kept), the red arc turns it about x, the green about y, the blue ring spins it
// (the normal kept, x turned), a click on the red side flips it; Shift turns in 5-degree steps; the cut made after.
TEST(mtools_12_plane_gizmo_drags)
{
    {
        Session s;
        const auto b = startPlane(s);
        ShownPlane g = shownPlane(s);
        std::printf("  gizmo: %d handles, middle %.2f,%.2f,%.2f, normal %.3f,%.3f,%.3f\n", g.handles, g.c.x, g.c.y, g.c.z, g.n.x, g.n.y, g.n.z);
        CHECK(s.run.active() && g.handles >= 6);
        if (g.handles < 6) {
            std::printf("%s", s.said.c_str());
            return;
        }
        CHECK(g.c.DistanceTo(ON_3dPoint(50, 50, 100)) < 1e-6 && sameVec(g.n, ON_3dVector(0, 1, 0)));
        const int n = g.handles;
        // The handles' looks: areas first, then the ring, two arcs (red, green), the arrow and the square.
        const dn::Prompt p = s.run.prompt();
        CHECK(p.moreHandles[0].style == 4 && p.moreHandles[size_t(n - 5)].style == 1 && p.moreHandles[size_t(n - 5)].color == 2);
        CHECK(p.moreHandles[size_t(n - 4)].color == 0 && p.moreHandles[size_t(n - 3)].color == 1);
        CHECK(p.moreHandles[size_t(n - 2)].style == 3 && p.moreHandles[size_t(n - 1)].style == 2);
        // Along the normal: 10.
        dragFromTo(s, n - 2, ON_Line(ON_3dPoint(50, 50, 200), ON_3dPoint(50, 50, 0)), ON_Line(ON_3dPoint(50, 60, 200), ON_3dPoint(50, 60, 0)));
        g = shownPlane(s);
        CHECK(g.c.DistanceTo(ON_3dPoint(50, 60, 100)) < 1e-6 && sameVec(g.n, ON_3dVector(0, 1, 0)));
        // A number typed now sets that drag: 15 from where it started.
        s.run.typed("15");
        g = shownPlane(s);
        CHECK(g.c.DistanceTo(ON_3dPoint(50, 65, 100)) < 1e-6);
        const std::string ro = s.run.preview(ON_3dPoint(0, 0, 0)).readout;
        std::printf("  readout: %s\n", ro.c_str());
        CHECK(ro.find("offset 15") != std::string::npos);
        // In the plane (y 65): by (20, 0, -10), the normal kept.
        dragFromTo(s, n - 1, ON_Line(ON_3dPoint(50, 0, 100), ON_3dPoint(50, 100, 100)), ON_Line(ON_3dPoint(70, 0, 90), ON_3dPoint(70, 100, 90)));
        g = shownPlane(s);
        CHECK(g.c.DistanceTo(ON_3dPoint(70, 65, 90)) < 1e-6 && sameVec(g.n, ON_3dVector(0, 1, 0)));
        // The cut there: the side y > 65 taken away.
        s.run.input(dn::Input::enter());
        CHECK(!s.run.active() && near(volume(s.doc, b), 6.5e5, 1e-6));
        s.doc.undo();
        CHECK(near(volume(s.doc, b), 1e6, 1e-9));
    }
    {
        Session s;
        startPlane(s);
        const int n = shownPlane(s).handles;
        CHECK(n >= 6);
        if (n < 6) return;
        // About x (the line), from straight down (0, 0, -10 off the middle) to (0, 10, -10): 45 degrees; the normal
        // turns from +y to (0, .707, .707).
        dragFromTo(s, n - 4, ON_Line(ON_3dPoint(0, 50, 90), ON_3dPoint(100, 50, 90)), ON_Line(ON_3dPoint(0, 60, 90), ON_3dPoint(100, 60, 90)));
        ShownPlane g = shownPlane(s);
        std::printf("  about x: normal %.3f,%.3f,%.3f\n", g.n.x, g.n.y, g.n.z);
        CHECK(sameVec(g.n, ON_3dVector(0, kH, kH)) && g.c.DistanceTo(ON_3dPoint(50, 50, 100)) < 1e-6);
        // Typed: 30 about x instead.
        s.run.typed("30");
        g = shownPlane(s);
        CHECK(sameVec(g.n, ON_3dVector(0, std::cos(ON_PI / 6), std::sin(ON_PI / 6))));
        s.run.typed("Tilt=0");
        g = shownPlane(s);
        CHECK(sameVec(g.n, ON_3dVector(0, 1, 0)));
        // About y (down): from (10, 0) to (10, 10) on the top: the normal turns to (-.707, .707, 0).
        dragFromTo(s, n - 3, ON_Line(ON_3dPoint(60, 50, 200), ON_3dPoint(60, 50, 0)), ON_Line(ON_3dPoint(60, 60, 200), ON_3dPoint(60, 60, 0)));
        g = shownPlane(s);
        std::printf("  about y: normal %.3f,%.3f,%.3f; %s\n", g.n.x, g.n.y, g.n.z, s.run.preview(ON_3dPoint(0, 0, 0)).readout.c_str());
        CHECK(sameVec(g.n, ON_3dVector(-kH, kH, 0)));
        // Shift held: 5-degree steps (a turn of 47.7 degrees about y becomes 50).
        s.run.typed("Roll=0");
        s.run.typed("Spin=0");
        s.run.setHeldKeys([] { return unsigned(dn::CommandContext::HeldShift); });
        const double a = 47.7 * ON_PI / 180;
        const ON_3dPoint q(50 + 10 * std::cos(a), 50 + 10 * std::sin(a), 0);
        dragFromTo(s, n - 3, ON_Line(ON_3dPoint(60, 50, 200), ON_3dPoint(60, 50, 0)), ON_Line(q + ON_3dVector(0, 0, 200), q));
        s.run.setHeldKeys(nullptr);
        g = shownPlane(s);
        const double b50 = 50 * ON_PI / 180;
        std::printf("  shift: normal %.4f,%.4f,%.4f\n", g.n.x, g.n.y, g.n.z);
        CHECK(sameVec(g.n, ON_3dVector(-std::sin(b50), std::cos(b50), 0)));
        s.run.input(dn::Input::escape());
        s.run.input(dn::Input::escape());
        s.run.input(dn::Input::escape());
    }
    {
        Session s;
        startPlane(s);
        const int n = shownPlane(s).handles;
        CHECK(n >= 6);
        if (n < 6) return;
        // Spin about the normal (+y): from (10, 0, 0) off the middle to (10, 0, -10): x turns to (.707, 0, -.707), the
        // normal kept.
        dragFromTo(s, n - 5, ON_Line(ON_3dPoint(60, 0, 100), ON_3dPoint(60, 100, 100)), ON_Line(ON_3dPoint(60, 0, 90), ON_3dPoint(60, 100, 90)));
        const ShownPlane g = shownPlane(s);
        std::printf("  spin: x %.3f,%.3f,%.3f normal %.3f,%.3f,%.3f\n", g.x.x, g.x.y, g.x.z, g.n.x, g.n.y, g.n.z);
        CHECK(sameVec(g.n, ON_3dVector(0, 1, 0)) && sameVec(g.x, ON_3dVector(kH, 0, -kH)));
        s.run.input(dn::Input::escape());
        s.run.input(dn::Input::escape());
        s.run.input(dn::Input::escape());
    }
    {
        // A click on the side taken away flips it (the normal -y); Enter cuts the half y < 50 away; undo.
        Session s;
        const auto b = startPlane(s);
        dragArrow(s, 0, ON_Line(ON_3dPoint(80, 80, 200), ON_3dPoint(80, 80, 0)), 0);
        const ShownPlane g = shownPlane(s);
        CHECK(sameVec(g.n, ON_3dVector(0, -1, 0)));
        s.run.input(dn::Input::enter());
        CHECK(!s.run.active() && near(volume(s.doc, b), 5e5, 1e-6));
        const auto kept = brepOf(s.doc.find(b)->geometry.get());
        // The side y > 50 kept: its faces' outward normals, one -y (the cut) and one +y (the box's own side at y 100).
        int cutFace = 0;
        for (int f = 0; kept && f < kept->m_F.Count(); ++f) {
            ON_Plane fp;
            if (!kept->m_F[f].IsPlanar(&fp, 1e-6)) continue;
            ON_3dVector fn = fp.zaxis;
            if (kept->m_F[f].m_bRev) fn = -fn;
            if (fn.y < -0.999 && std::abs(fp.origin.y - 50) < 1e-6) ++cutFace;
        }
        CHECK(cutFace == 1);
        s.doc.undo();
        CHECK(near(volume(s.doc, b), 1e6, 1e-9));
        if (testing::failed) std::printf("%s", s.said.c_str());
    }
}

// 13. Tilt=, Roll=, Spin= and Offset= on the command line: the cutter's plane, kept in its recipe (and the live cutter
// rebuilt from it); the same turns back through setPlaneAngles from its axes; Slice and Intersect moved by Offset.
TEST(mtools_13_plane_options)
{
    Session s;
    s.line("Box 0,0 100,100 100");
    const dn::ObjectId b = s.last();
    s.cut(b, "DrawCut Mode=Cut Shape=Plane Face=top Points=-60,0;60,0 Tilt=20 Roll=30 Spin=10 Offset=5");
    std::printf("  said: %s", s.said.c_str());
    const double v = volume(s.doc, b);
    CHECK(!s.run.active() && v > 1e5 && v < 1e6 - 1);
    const auto cs = dn::cuttersOf(s.doc, b);
    CHECK(cs.size() == 1);
    if (cs.empty()) return;
    const auto spec = dn::cutSpecOf(*s.doc.find(cs.back()));
    CHECK(spec && near(spec->tilt, 20) && near(spec->roll, 30) && near(spec->spin, 10) && near(spec->offset, 5));
    if (!spec) return;
    ON_Plane pl;
    CHECK(dn::cutPlaneOf(*spec, pl));
    // The base frame: x along the line (+x), y down (-z), n = +y; turned about x by 20, then the new y by 30, then n by 10.
    ON_3dVector x(1, 0, 0), y(0, 0, -1), z(0, 1, 0);
    const auto turn = [](ON_3dVector& w, double deg, const ON_3dVector& axis) {
        ON_Xform r;
        r.Rotation(deg * ON_PI / 180, axis, ON_3dPoint::Origin);
        w.Transform(r);
    };
    turn(y, 20, x), turn(z, 20, x);
    turn(x, 30, y), turn(z, 30, y);
    turn(x, 10, z), turn(y, 10, z);
    std::printf("  normal %.4f,%.4f,%.4f (expected %.4f,%.4f,%.4f), origin %.3f,%.3f,%.3f\n", pl.zaxis.x, pl.zaxis.y, pl.zaxis.z, z.x, z.y, z.z, pl.origin.x,
                pl.origin.y, pl.origin.z);
    CHECK(sameVec(pl.zaxis, z, 1e-9) && sameVec(pl.xaxis, x, 1e-9));
    CHECK(pl.origin.DistanceTo(ON_3dPoint(50, 50, 100) + 5 * z) < 1e-9);
    // setPlaneAngles from these axes gives the same turns back.
    dn::CutSpec back = *spec;
    back.tilt = back.roll = back.spin = 0;
    CHECK(dn::setPlaneAngles(back, x, y) && near(back.tilt, 20, 1e-9) && near(back.roll, 30, 1e-9) && near(back.spin, 10, 1e-9));
    // Live: the turns and Offset taken back afterwards cut the half away.
    dn::CutSpec edited = *spec;
    edited.roll = 0, edited.spin = 0, edited.tilt = 0, edited.offset = 0;
    std::string why;
    s.doc.beginUndo("EditCutters");
    CHECK(dn::rebuildCutter(s.doc, cs.back(), edited, &why));
    s.doc.endUndo();
    CHECK(near(volume(s.doc, b), 5e5, 1e-6));
    s.doc.undo();
    CHECK(near(volume(s.doc, b), v, 1e-6));
    s.doc.undo();
    CHECK(near(volume(s.doc, b), 1e6, 1e-9));
    // Slice and Intersect with Offset: the plane y = 70 (the side y > 70 kept apart, or kept alone).
    s.cut(b, "DrawCut Mode=Slice Shape=Plane Face=top Points=-60,0;60,0 Offset=20");
    CHECK(near(volume(s.doc, b), 7e5, 1e-6));
    s.doc.undo();
    s.cut(b, "DrawCut Mode=Intersect Shape=Plane Face=top Points=-60,0;60,0 Offset=20");
    CHECK(near(volume(s.doc, b), 3e5, 1e-6));
    if (testing::failed) std::printf("%s", s.said.c_str());
}

// 14. The line drawn as a polyline and Enter (no Thickness): the message once, however often Enter is pressed; then
// Shape=Plane takes that line (no message) and the gizmo shows; a plane's line never asks for Thickness.
TEST(mtools_14_plane_no_thickness_message)
{
    Session s;
    s.line("Box 0,0 100,100 100");
    const dn::ObjectId b = s.last();
    s.doc.setSelection({b});
    s.run.typed("DrawCut");
    s.run.typed("Mode=Cut");
    s.run.typed("Shape=Polyline");
    s.run.typed("Thickness=0");
    s.run.typed("Closed=No");
    s.run.typed("Face=top");
    s.run.input(dn::Input::picked(ON_3dPoint(-10, 50, 100)));
    s.run.input(dn::Input::picked(ON_3dPoint(110, 50, 100)));
    s.said.clear();
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::enter());
    size_t count = 0;
    for (size_t at = s.said.find("Thickness="); at != std::string::npos; at = s.said.find("Thickness=", at + 1)) ++count;
    std::printf("  said (Enter three times): %s", s.said.c_str());
    CHECK(count == 1);
    s.said.clear();
    s.run.typed("Shape=Plane");
    const ShownPlane g = shownPlane(s);
    std::printf("  after Shape=Plane: %d handles, normal %.3f,%.3f,%.3f; said: %s\n", g.handles, g.n.x, g.n.y, g.n.z, s.said.c_str());
    CHECK(g.handles >= 6 && std::abs(g.n.y) > 1 - 1e-9);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && near(volume(s.doc, b), 5e5, 1e-6));
    CHECK(s.said.find("Thickness") == std::string::npos);
    // Drawn as a plane from the start (Face= typed: the line from the face's middle): the gizmo at its second point,
    // no message; Enter cuts.
    s.doc.undo();
    s.said.clear();
    s.doc.setSelection({b});
    s.run.typed("DrawCut");
    s.run.typed("Shape=Plane");
    s.run.typed("Face=top");
    s.run.input(dn::Input::picked(ON_3dPoint(110, 50, 100)));
    CHECK(s.run.active() && shownPlane(s).handles >= 6);
    s.run.input(dn::Input::enter());
    std::printf("  drawn as a plane: said %s", s.said.c_str());
    CHECK(s.said.find("Thickness") == std::string::npos && !s.run.active() && near(volume(s.doc, b), 5e5, 1e-6));
}

// ---- DrawCut follow-up 2 (docs/commands/model_tools.md, "Mirror frame"): Mirror's X, Y, Z in the object's own frame.

namespace {

// The ellipsoid's own frame after Rotate 37 about Z, Rotate3D 20 about X (world) and a move: where its local point p is.
struct Turned {
    ON_Xform xf = ON_Xform::IdentityTransformation;
    ON_3dPoint world(const ON_3dPoint& p) const { return xf * p; }
    ON_3dPoint local(const ON_3dPoint& w) const
    {
        ON_Xform inv = xf;
        inv.Invert();
        return inv * w;
    }
};

Turned turnedEllipsoid(Session& s, dn::ObjectId& id)
{
    s.line("Ellipsoid 0,0,0 40,0,0 0,28,0 22");
    id = s.last();
    s.doc.setSelection({id});
    s.line("Rotate 0,0,0 37");
    s.doc.setSelection({id});
    s.line("Rotate3D 0,0,0 1,0,0 20");
    s.doc.setSelection({id});
    s.line("Move 0,0,0 30,-10,5");
    Turned t;
    ON_Xform rz, rx, mv;
    rz.Rotation(37 * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    rx.Rotation(20 * ON_PI / 180, ON_3dVector::XAxis, ON_3dPoint::Origin);
    mv = ON_Xform::TranslationTransformation(30, -10, 5);
    t.xf = mv * rx * rz;
    return t;
}

// The cutter's copies' places (the drawn one first), as its recipe gives them.
std::vector<ON_3dPoint> copyPlaces(const dn::Document& doc, dn::ObjectId target)
{
    std::vector<ON_3dPoint> out;
    const auto cs = dn::cuttersOf(doc, target);
    if (cs.empty()) return out;
    const auto spec = dn::cutSpecOf(*doc.find(cs.back()));
    if (!spec) return out;
    for (const ON_Xform& x : dn::cutCopyTransforms(*spec, nullptr, doc.absoluteTolerance())) out.push_back(x * spec->plane.origin);
    return out;
}

}  // namespace

// Turned 37 about Z and 20 about X (and moved): Mirror=X puts the copy at the object's own -x, to 1e-6; World mirrors
// across the world's X instead; a part made leaning (no frame of its own) finds its axes from its shape.
TEST(mtools_15_mirror_frame)
{
    Session s;
    dn::ObjectId e = 0;
    const Turned t = turnedEllipsoid(s, e);
    const dn::Object* o = s.doc.find(e);
    CHECK(o != nullptr);
    if (!o) return;
    // The object's own frame: its axes turned with it, its middle where the centre went.
    const ON_Plane f = dn::cutFrameFor(*o, dn::CutFrame::Object, ON_Plane::World_xy);
    CHECK(f.origin.DistanceTo(t.world(ON_3dPoint::Origin)) < 1e-6);
    ON_3dVector wx = t.xf * ON_3dVector::XAxis;
    wx.Unitize();
    CHECK(std::abs(f.xaxis * wx) > 1 - 1e-9);
    std::printf("  the frame the object keeps: x %.6f,%.6f,%.6f (turned with it: %s)\n", o->frame.xaxis.x, o->frame.xaxis.y, o->frame.xaxis.z,
                std::abs(o->frame.xaxis * wx) > 1 - 1e-9 ? "yes" : "no");
    // A small round cut on the top at local (20, 10, z), mirrored across the object's X.
    const double z = 22 * std::sqrt(1 - 0.25 - (10.0 / 28) * (10.0 / 28));
    const ON_3dPoint at = t.world(ON_3dPoint(20, 10, z));
    char cmd[200];
    std::snprintf(cmd, sizeof cmd, "DrawCut Mode=Cut Shape=Circle Radius=2 Center=%.12g,%.12g,%.12g Depth=3 Mirror=X", at.x, at.y, at.z);
    s.cut(e, cmd);
    auto places = copyPlaces(s.doc, e);
    CHECK(places.size() == 2);
    if (places.size() == 2) {
        const ON_3dPoint a = t.local(places[0]), b = t.local(places[1]);
        std::printf("  object frame: drawn at local %.6f,%.6f,%.6f, mirrored at %.6f,%.6f,%.6f\n", a.x, a.y, a.z, b.x, b.y, b.z);
        CHECK(std::abs(a.x + b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6 && std::abs(a.z - b.z) < 1e-6);
    }
    if (testing::failed) std::printf("%s", s.said.c_str());
    // MirrorFrame=World: across the world's X through the box middle (no longer the object's symmetry).
    const auto cs = dn::cuttersOf(s.doc, e);
    CHECK(cs.size() == 1);
    if (cs.empty()) return;
    s.doc.setSelection({cs.back()});
    s.said.clear();
    s.line("EditCutters MirrorFrame=World");
    const auto spec = dn::cutSpecOf(*s.doc.find(cs.back()));
    CHECK(spec && spec->modFrame == dn::CutFrame::World && spec->mirrors.size() == 1);
    if (spec && spec->mirrors.size() == 1) CHECK(std::abs(spec->mirrors[0].zaxis * ON_3dVector::XAxis) > 1 - 1e-9);
    places = copyPlaces(s.doc, e);
    if (places.size() == 2) {
        const ON_3dPoint a = t.local(places[0]), b = t.local(places[1]);
        CHECK(std::abs(a.x + b.x) > 1e-3);  // not the object's own mirror
    }
    // And back: the object's frame again, the same places as first.
    s.doc.setSelection({cs.back()});
    s.line("EditCutters MirrorFrame=Object");
    places = copyPlaces(s.doc, e);
    if (places.size() == 2) {
        const ON_3dPoint a = t.local(places[0]), b = t.local(places[1]);
        CHECK(std::abs(a.x + b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6);
    }
    // The recipe keeps it: MirrorFrame=World written, Object (the default) left out, the frame turned with the object.
    s.doc.setSelection({cs.back()});
    s.line("EditCutters MirrorFrame=World");
    const auto recipe = dn::cutSpecText(*dn::cutSpecOf(*s.doc.find(cs.back())));
    CHECK(recipe.find("MirrorFrame=World") != std::string::npos && recipe.find("Frame=") != std::string::npos);

    // Made leaning (its frame is the world's): the axes come from its shape.
    Session s2;
    const double c = std::cos(37 * ON_PI / 180), sn = std::sin(37 * ON_PI / 180);
    std::snprintf(cmd, sizeof cmd, "Ellipsoid 5,5,0 %.12g,%.12g,0 %.12g,%.12g,0 22", 5 + 40 * c, 5 + 40 * sn, 5 - 28 * sn, 5 + 28 * c);
    s2.line(cmd);
    const dn::Object* o2 = s2.doc.find(s2.last());
    CHECK(o2 != nullptr);
    if (!o2) return;
    const ON_Plane f2 = dn::cutFrameFor(*o2, dn::CutFrame::Object, ON_Plane::World_xy);
    std::printf("  made leaning: frame x %.6f,%.6f,%.6f at %.6f,%.6f,%.6f\n", f2.xaxis.x, f2.xaxis.y, f2.xaxis.z, f2.origin.x, f2.origin.y, f2.origin.z);
    CHECK(std::abs(f2.xaxis * ON_3dVector(c, sn, 0)) > 1 - 1e-6);
    CHECK(f2.origin.DistanceTo(ON_3dPoint(5, 5, 0)) < 1e-6);
    // A box keeps the world's axes and its box middle.
    Session s3;
    s3.line("Box 0,0 100,60 40");
    const ON_Plane f3 = dn::cutFrameFor(*s3.doc.find(s3.last()), dn::CutFrame::Object, ON_Plane::World_xy);
    CHECK(std::abs(f3.xaxis * ON_3dVector::XAxis) > 1 - 1e-12 && f3.origin.DistanceTo(ON_3dPoint(50, 30, 20)) < 1e-9);
}
