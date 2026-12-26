// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SculptCut (docs/commands/sculpt_ai.md, card SCULPT-AI-H): a mesh cut by a plane or by a curve drawn out along a
// direction, on forms whose answers are known (a box, a ball, a ring, a slab): what is left has the volume it must have,
// nothing stands on the side cut off, the cut is closed (with a hole where the cut has one, with a wall right round a
// closed curve), and what cannot be cut is refused with the reason.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/Sculpt.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

const double kPi = 3.14159265358979323846;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
bool has(const std::string& text, const std::string& words) { return text.find(words) != std::string::npos; }

// The text from `words` on (all of it when they are not there).
std::string from(const std::string& text, const std::string& words)
{
    const size_t at = text.find(words);
    return at == std::string::npos ? text : text.substr(at);
}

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
    std::string line(const std::string& text)
    {
        said.clear();
        player.playTyped(text);
        return said;
    }
    const ON_Mesh* mesh(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    }
    dn::ObjectId made(const std::string& text)
    {
        line(text);
        return doc.objects().back().id;
    }
    dn::ObjectId add(const ON_Geometry& g) { return doc.add(g); }
    std::string cut(dn::ObjectId id, const std::string& words) { return line("SculptCut Id=" + std::to_string(id) + " " + words); }
    double volume(dn::ObjectId id) const { return std::abs(dn::meshVolume(*mesh(id))); }
    // The largest and smallest of a x + b y + c z over the mesh's vertices.
    void range(dn::ObjectId id, const ON_3dVector& n, double& lo, double& hi) const
    {
        lo = 1e300, hi = -1e300;
        const ON_Mesh* m = mesh(id);
        for (int i = 0; i < m->VertexCount(); ++i) {
            const double v = ON_3dVector(m->Vertex(i)) * n;
            lo = std::min(lo, v), hi = std::max(hi, v);
        }
    }
};

// A closed box of six quads, facing out.
ON_Mesh box(const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_Mesh m;
    const ON_3dPoint v[8] = {P(a.x, a.y, a.z), P(b.x, a.y, a.z), P(b.x, b.y, a.z), P(a.x, b.y, a.z), P(a.x, a.y, b.z), P(b.x, a.y, b.z), P(b.x, b.y, b.z), P(a.x, b.y, b.z)};
    for (int i = 0; i < 8; ++i) m.SetVertex(i, v[i]);
    const int f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeVertexNormals();
    return m;
}

// A ring round the z axis: the tube's middle at `R` from the axis, the tube `r` thick; quads, facing out.
ON_Mesh ring(double R, double r, int around, int across)
{
    ON_Mesh m;
    for (int i = 0; i < around; ++i)
        for (int j = 0; j < across; ++j) {
            const double a = 2 * kPi * i / around, b = 2 * kPi * j / across;
            m.SetVertex(m.VertexCount(), P((R + r * std::cos(b)) * std::cos(a), (R + r * std::cos(b)) * std::sin(a), r * std::sin(b)));
        }
    for (int i = 0; i < around; ++i)
        for (int j = 0; j < across; ++j) {
            const int i1 = (i + 1) % around, j1 = (j + 1) % across;
            m.SetQuad(m.FaceCount(), i * across + j, i1 * across + j, i1 * across + j1, i * across + j1);
        }
    m.ComputeVertexNormals();
    return m;
}

ON_PolylineCurve polyline(const std::vector<ON_3dPoint>& pts)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}

}  // namespace

// A box cut by a plane: what is left has exactly the volume it must have, is closed, has nothing on the other side; the
// cut line and the closing faces are the plane's own section. One undo step.
TEST(sculpt_cut_box_by_a_plane)
{
    Session s;
    const auto id = s.add(box(P(0, 0, 0), P(10, 10, 10)));
    CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 1000, 1e-9));
    std::string said = s.cut(id, "Plane=0,0,6;0,0,1");
    double lo, hi;
    s.range(id, ON_3dVector::ZAxis, lo, hi);
    CHECK(s.mesh(id)->IsValid() && s.mesh(id)->IsClosed());
    CHECK(near(s.volume(id), 600, 1e-9) && near(hi, 6, 1e-12) && near(lo, 0, 1e-12));
    CHECK(has(said, "1 closed loop, 40 long") && has(said, "(area 100)") && has(said, "volume 1000 -> 600 (40% cut off)") && has(said, "below the plane"));
    std::printf("  box 10 cut at z = 6: volume %.9f (600), highest point %.12f; %d faces\n  %s", s.volume(id), hi, s.mesh(id)->FaceCount(), said.c_str());
    s.line("Undo");
    CHECK(s.mesh(id)->FaceCount() == 6 && near(s.volume(id), 1000, 1e-9));

    // The other side; and by a point on the side to keep.
    s.cut(id, "Plane=0,0,6;0,0,1 Keep=Above");
    s.range(id, ON_3dVector::ZAxis, lo, hi);
    CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 400, 1e-9) && near(lo, 6, 1e-12));
    s.line("Undo");
    said = s.cut(id, "Plane=0,0,6;0,0,1 Keep=5,5,9");
    CHECK(near(s.volume(id), 400, 1e-9) && has(said, "the side of 5,5,9"));
    s.line("Undo");

    // Left open: the five faces that are left, no closing face.
    said = s.cut(id, "Plane=0,0,6;0,0,1 Cap=No");
    CHECK(!s.mesh(id)->IsClosed() && near(dn::meshArea(*s.mesh(id)), 100 + 4 * 60, 1e-9) && has(said, "left open (Cap=No)") && has(said, "it was closed before the cut"));
    s.line("Undo");

    // A slanting plane through the middle: half the box, the section a regular hexagon (side 10 / sqrt 2).
    said = s.cut(id, "Plane=5,5,5;1,1,1");
    s.range(id, ON_3dVector(1, 1, 1), lo, hi);
    CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 500, 1e-9) && near(hi, 15, 1e-9));
    CHECK(has(said, "(area 129.904)") && has(said, "1 closed loop, 42.4264 long"));
    std::printf("  box cut through its middle by the plane with normal 1,1,1: volume %.9f (500); %s", s.volume(id), from(said, "cut line").c_str());
}

// A ball cut by a plane: against the ball's own numbers (the mesh is a little inside the ball), nothing above the plane.
TEST(sculpt_cut_ball_and_ring)
{
    Session s;
    const auto ball = s.made("MeshSphere VerticalFaces=48 AroundFaces=96 0,0,0 10");
    const double whole = s.volume(ball);
    std::string said = s.cut(ball, "Plane=0,0,5;0,0,1");
    double lo, hi;
    s.range(ball, ON_3dVector::ZAxis, lo, hi);
    const double capVolume = kPi * 25 * (30 - 5) / 3;  // pi h^2 (3R - h) / 3, h = 5
    CHECK(s.mesh(ball)->IsValid() && s.mesh(ball)->IsClosed() && hi <= 5 + 1e-9);
    CHECK(near(whole - s.volume(ball), capVolume, 0.01 * capVolume));
    CHECK(has(said, "1 closed loop") && has(said, "closed with"));
    std::printf("  ball of 10 cut at z = 5: %.2f cut off (the ball's own cap: %.2f), highest point %.9f\n", whole - s.volume(ball), capVolume, hi);

    // A ring cut flat through its middle: the section is a band with a hole (area 4 pi R r); cut through its axis: two
    // discs (2 pi r^2). Both closed.
    const auto r1 = s.add(ring(6, 2, 96, 48));
    const double ringVolume = s.volume(r1);
    said = s.cut(r1, "Plane=0,0,0;0,0,1");
    CHECK(s.mesh(r1)->IsValid() && s.mesh(r1)->IsClosed() && near(s.volume(r1), 0.5 * ringVolume, 1e-6 * ringVolume));
    const double band = dn::meshArea(*s.mesh(r1)) - 0.5 * dn::meshArea(ring(6, 2, 96, 48));
    CHECK(has(said, "2 closed loops") && near(band, 4 * kPi * 6 * 2, 0.01 * 4 * kPi * 6 * 2));
    std::printf("  ring (6, 2) cut flat: the closing band's area %.3f (4 pi R r = %.3f), volume %.4f of %.4f\n", band, 4 * kPi * 6 * 2, s.volume(r1), ringVolume);
    const auto r2 = s.add(ring(6, 2, 96, 48));
    said = s.cut(r2, "Plane=0,0,0;0,1,0");
    const double discs = dn::meshArea(*s.mesh(r2)) - 0.5 * dn::meshArea(ring(6, 2, 96, 48));
    CHECK(s.mesh(r2)->IsClosed() && near(s.volume(r2), 0.5 * ringVolume, 1e-6 * ringVolume) && has(said, "2 closed loops") && near(discs, 2 * kPi * 4, 0.01 * 2 * kPi * 4));
    std::printf("  ring cut through its axis: the two closing discs' area %.3f (2 pi r^2 = %.3f)\n", discs, 2 * kPi * 4);
}

// A slab cut by curves drawn out along a direction: a circle's shape cut out (a wall right round), the hole it leaves,
// a rectangle, an open line with a corner, a line drawn out sideways.
TEST(sculpt_cut_by_a_curve)
{
    auto slab = [] { return box(P(-5, -5, 0), P(5, 5, 2)); };
    {
        Session s;
        const auto id = s.add(slab());
        const auto circle = s.add(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, 3)));
        const auto t0 = std::chrono::steady_clock::now();
        std::string said = s.cut(id, "Curve=" + std::to_string(circle) + " Keep=Inside");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(s.mesh(id)->IsValid() && s.mesh(id)->IsClosed());
        CHECK(near(s.volume(id), kPi * 9 * 2, 0.005 * kPi * 9 * 2));
        double far = 0;
        for (int i = 0; i < s.mesh(id)->VertexCount(); ++i) far = std::max(far, std::hypot(s.mesh(id)->Vertex(i).x, s.mesh(id)->Vertex(i).y));
        CHECK(far <= 3 + 1e-6 && has(said, "inside the curve") && has(said, "2 closed loops") && has(said, "closed with"));
        std::printf("  slab, a circle of 3 kept inside: volume %.4f (pi 9 2 = %.4f), furthest point from the axis %.6f; %.0f ms\n  %s", s.volume(id), kPi * 18, far, ms, said.c_str());
        s.line("Undo");
        CHECK(s.mesh(id)->FaceCount() == 6);
        said = s.cut(id, "Curve=" + std::to_string(circle) + " Keep=Outside");
        CHECK(s.mesh(id)->IsValid() && s.mesh(id)->IsClosed() && near(s.volume(id), 200 - kPi * 18, 0.005 * kPi * 18));
        std::printf("  the hole it leaves (Keep=Outside): volume %.4f (200 - pi 18 = %.4f)\n", s.volume(id), 200 - kPi * 18);
    }
    {
        // A rectangle (corners inside faces) and an open line with a corner: the faces are made finer at the corners.
        Session s;
        const auto id = s.add(slab());
        const auto rect = s.add(polyline({P(-2, -1, 0), P(3, -1, 0), P(3, 2, 0), P(-2, 2, 0), P(-2, -1, 0)}));
        std::string said = s.cut(id, "Curve=" + std::to_string(rect) + " Keep=Inside");
        CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 5 * 3 * 2, 0.001 * 30));
        // Its four corners are there, top and bottom, as points of the mesh: the wall turns at them.
        double corner = 0;
        for (const ON_3dPoint& q : {P(-2, -1, 2), P(3, -1, 2), P(3, 2, 2), P(-2, 2, 2), P(-2, -1, 0), P(3, -1, 0), P(3, 2, 0), P(-2, 2, 0)}) {
            double best = 1e300;
            for (int i = 0; i < s.mesh(id)->VertexCount(); ++i) best = std::min(best, s.mesh(id)->Vertex(i).DistanceTo(q));
            corner = std::max(corner, best);
        }
        CHECK(corner <= 1e-9);
        std::printf("  the rectangle's eight corners are points of the mesh to within %.3g\n", corner);
        std::printf("  slab, a rectangle 5 x 3 kept inside: volume %.4f (30)\n  %s", s.volume(id), from(said, "cut line").c_str());
        s.line("Undo");
        const auto bent = s.add(polyline({P(-6, -1, 0), P(0, 1, 0), P(6, -1, 0)}));
        said = s.cut(id, "Curve=" + std::to_string(bent) + " Direction=0,0,1 Keep=Left");
        // To the left of a line running +x is +y: the part with y above the line; its area is 48.3333 (see the card).
        CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 2 * (2 * (4 * 5 + 25.0 / 6)), 0.005 * 96.667));
        std::printf("  slab, left of a bent line: volume %.4f (96.6667)\n", s.volume(id));
        s.line("Undo");
        said = s.cut(id, "Curve=" + std::to_string(bent) + " Direction=0,0,1 Keep=Right");
        CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 200 - 96.6667, 0.005 * 96.667));
        s.line("Undo");
        // A straight line drawn out sideways (along y): a slanting roof; exact, as a plane's cut is.
        const auto roof = s.add(polyline({P(-6, 0, 1), P(6, 0, 1.5)}));
        said = s.cut(id, "Curve=" + std::to_string(roof) + " Direction=0,1,0 Keep=0,0,0.1");
        CHECK(s.mesh(id)->IsClosed() && near(s.volume(id), 125, 1e-6));
        std::printf("  slab, under a line drawn out along y: volume %.9f (125)\n", s.volume(id));
    }
}

// An open sheet: the cut does not close on itself, and the answer says so; a mask goes along; a large mesh in time.
TEST(sculpt_cut_open_mesh_and_size)
{
    Session s;
    ON_Mesh sheet;
    for (int j = 0; j <= 10; ++j)
        for (int i = 0; i <= 10; ++i) sheet.SetVertex(sheet.VertexCount(), P(-5 + i, -5 + j, 0));
    for (int j = 0; j < 10; ++j)
        for (int i = 0; i < 10; ++i) sheet.SetQuad(sheet.FaceCount(), j * 11 + i, j * 11 + i + 1, (j + 1) * 11 + i + 1, (j + 1) * 11 + i);
    sheet.ComputeVertexNormals();
    const auto id = s.add(sheet);
    const std::string said = s.cut(id, "Plane=0.5,0,0;1,0,0");
    double lo, hi;
    s.range(id, ON_3dVector::XAxis, lo, hi);
    CHECK(s.mesh(id)->IsValid() && near(hi, 0.5, 1e-12) && near(dn::meshArea(*s.mesh(id)), 55, 1e-9));
    CHECK(has(said, "0 closed loops and 1 open run") && has(said, "the mesh is open") && !has(said, "closed with"));
    std::printf("  an open sheet cut at x = 0.5: %s", from(said, "cut line").c_str());

    const auto big = s.made("MeshSphere VerticalFaces=350 AroundFaces=700 0,0,0 10");
    const int faces = s.mesh(big)->FaceCount();
    const auto t0 = std::chrono::steady_clock::now();
    const std::string bigSaid = s.cut(big, "Plane=0,0,2;0.2,0.1,1");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(s.mesh(big)->IsClosed() && has(bigSaid, "1 closed loop"));
    std::printf("  a ball of %d faces cut by a slanting plane and closed: %.0f ms (%d faces left)\n", faces, ms, s.mesh(big)->FaceCount());
}

// What is refused, each with the reason, nothing changed.
TEST(sculpt_cut_refusals)
{
    Session s;
    const auto id = s.add(box(P(0, 0, 0), P(10, 10, 10)));
    const auto circle = s.add(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, 3)));
    const auto line = s.add(polyline({P(-6, 0, 1), P(6, 0, 1.5)}));
    const auto sub = s.made("SubDSphere 30,0,0 5");
    auto refused = [&](const std::string& words, const std::string& reason) {
        const std::string said = s.cut(id, words);
        const bool ok = has(said, reason) && has(said, "Nothing was changed") && s.mesh(id)->FaceCount() == 6;
        if (!ok) std::printf("  not as expected for '%s': %s", words.c_str(), said.c_str());
        return ok;
    };
    CHECK(refused("Plane=0,0,20;0,0,1", "the cut does not reach it"));
    CHECK(refused("Plane=0,0,-3;0,0,1", "the cut would leave nothing"));
    CHECK(refused("Plane=0,0,5", "six numbers"));
    CHECK(refused("Plane=0,0,5;0,0,0", "a normal that is not zero"));
    CHECK(refused("Plane=0,0,5;0,0,1 Keep=Inside", "with a plane, Keep= is Below"));
    CHECK(refused("Plane=0,0,5;0,0,1 Keep=5,5,5", "a point on the cutting surface itself"));
    CHECK(refused("Plane=0,0,5;0,0,1 Curve=" + std::to_string(circle), "not both"));
    {
        // Without a cutting surface the command waits with its options shown; Enter then says what is missing.
        s.cut(id, "Keep=Above");
        CHECK(s.run.active());
        s.said.clear();
        s.run.input(dn::Input::enter());
        const std::string said = s.said;
        CHECK(has(said, "give the cutting surface") && has(said, "Nothing was changed") && s.mesh(id)->FaceCount() == 6 && !s.run.active());
    }
    CHECK(refused("Curve=" + std::to_string(circle), "say which side is kept: Keep=Inside or Outside"));
    CHECK(refused("Curve=" + std::to_string(line) + " Keep=Left", "a straight curve has no plane of its own"));
    CHECK(refused("Curve=" + std::to_string(id) + " Keep=Inside", "is the id of a curve"));
    CHECK(refused("Plane=0,0,5;0,0,1 Sideways", "not understood: Sideways"));
    CHECK(refused("Plane=0,0,5;0,0,1 Cap=Maybe", "Cap= is Yes or No"));
    const std::string said = s.line("SculptCut Id=" + std::to_string(sub) + " Plane=30,0,0;0,0,1");
    CHECK(has(said, "is not a mesh") && has(said, "Remesh"));
}
