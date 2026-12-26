// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The hard-surface brushes and dynamic topology for the brushes that build up or cut (docs/commands/sculpt_ai.md, card
// SCULPT-AI-H, section 10): the card's acceptance rows (after Trim nothing stands above the plane; two polished faces
// meet at the angle given; Line's groove has the depth and the width asked; on a coarse mesh Clay reaches its depth with
// dynamic topology and not without), each on a form whose answer is known, and what is refused.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/Sculpt.h"
#include "core/SculptStroke.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }
bool has(const std::string& text, const std::string& words) { return text.find(words) != std::string::npos; }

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
        dn::rememberedSculpt() = dn::SculptSettings{};
    }
    std::string line(const std::string& text)
    {
        said.clear();
        player.playTyped(text);
        return said;
    }
    const ON_Geometry* geometry(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
    const ON_Mesh* mesh(dn::ObjectId id) const { return ON_Mesh::Cast(geometry(id)); }
    dn::ObjectId made(const std::string& text)
    {
        line(text);
        const dn::ObjectId id = doc.objects().back().id;
        doc.setSelection({id});
        return id;
    }
    dn::ObjectId add(const ON_Geometry& g)
    {
        const dn::ObjectId id = doc.add(g);
        doc.setSelection({id});
        return id;
    }
    // The last stroke's report for the object.
    dn::SculptStrokeReport report(dn::ObjectId id) const
    {
        for (const auto& [i, r] : dn::lastSculptStroke().reports)
            if (i == id) return r;
        return {};
    }
    std::vector<ON_3dPoint> vertices(dn::ObjectId id) const
    {
        std::vector<ON_3dPoint> out;
        if (const ON_Mesh* m = mesh(id))
            for (int i = 0; i < m->VertexCount(); ++i) out.push_back(m->Vertex(i));
        return out;
    }
    // Where the object's surface is met going down the z axis at (x, y) (its height there); 1e300: nowhere.
    double height(dn::ObjectId id, double x, double y) const
    {
        const auto net = dn::sculptNetOf(*geometry(id));
        if (!net) return 1e300;
        const auto hit = dn::sculptRayHit(*net, ON_Line(P(x, y, 100), P(x, y, -100)));
        return hit ? hit->point.z : 1e300;
    }
};

// A square grid of n x n quads over [-half, half]^2 with the height z(x, y), facing up.
ON_Mesh grid(double half, int n, const std::function<double(double, double)>& z)
{
    ON_Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const double x = -half + 2 * half * i / n, y = -half + 2 * half * j / n;
            m.SetVertex(m.VertexCount(), P(x, y, z(x, y)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m.SetQuad(m.FaceCount(), a, a + 1, a + n + 2, a + n + 1);
        }
    m.ComputeVertexNormals();
    return m;
}

// A little unevenness that repeats (no random numbers: the same every run).
double rough(double x, double y) { return std::sin(7.3 * x + 1.1) * std::cos(5.9 * y + 0.4) + 0.5 * std::sin(13.1 * (x + y)); }

// The groove cut along y = y0 as seen in the section at x: its depth below z = 0, its width (where the surface is more
// than `tiny` under z = 0), and its depth half way between the middle and each rim.
struct Section {
    double depth = 0, width = 0, halfLeft = 0, halfRight = 0, bottomAt = 0;
};
Section sectionAt(const Session& s, dn::ObjectId id, double x, double y0, double halfWidth, double tiny)
{
    Section out;
    const auto net = dn::sculptNetOf(*s.geometry(id));
    if (!net) return out;
    auto z = [&](double y) {
        const auto hit = dn::sculptRayHit(*net, ON_Line(P(x, y, 100), P(x, y, -100)));
        return hit ? hit->point.z : 0.0;
    };
    double left = 1e300, right = -1e300;
    const double step = halfWidth / 400;
    for (double y = y0 - 2 * halfWidth; y <= y0 + 2 * halfWidth; y += step) {
        const double h = z(y);
        if (-h > out.depth) out.depth = -h, out.bottomAt = y;
        if (h < -tiny) left = std::min(left, y), right = std::max(right, y);
    }
    out.width = right > left ? right - left + step : 0;
    out.halfLeft = -z(y0 - 0.5 * halfWidth), out.halfRight = -z(y0 + 0.5 * halfWidth);
    return out;
}

}  // namespace

// Section 10, acceptance row 1: after Trim no point under the brush stands above the plane (within 1e-6 x the radius),
// and what lay below it is where it was.
TEST(sculpt_hard_trim_leaves_nothing_above_the_plane)
{
    Session s;
    const auto id = s.made("MeshSphere VerticalFaces=48 AroundFaces=96 0,0,0 10");
    const auto before = s.vertices(id);
    const std::string said = s.line("SculptStroke Brush=Trim Points=0,0,10 Radius=6 Plane=0,0,9;0,0,1");
    const auto after = s.vertices(id);
    CHECK(before.size() == after.size());
    double highest = -1e300, belowMoved = 0;
    int cut = 0;
    for (size_t i = 0; i < after.size() && i < before.size(); ++i) {
        if (after[i].DistanceTo(P(0, 0, 10)) <= 6) highest = std::max(highest, after[i].z - 9);
        if (before[i].z <= 9) belowMoved = std::max(belowMoved, before[i].DistanceTo(after[i]));
        else {
            ++cut;
            CHECK(near(after[i].z, 9, 6e-6) && near(after[i].x, before[i].x, 1e-9) && near(after[i].y, before[i].y, 1e-9));
        }
    }
    std::printf("  Trim, plane z = 9 on a ball of 10: highest point under the brush %.3g over the plane; %d points cut; what lay below moved %.3g\n", highest, cut,
                belowMoved);
    CHECK(highest <= 6e-6);
    CHECK(cut > 50 && belowMoved == 0);
    const auto r = s.report(id);
    CHECK(r.plane.has && r.plane.highest <= 6e-6 && r.plane.lowest < -0.1);
    CHECK(has(said, "plane: through 0,0,9, normal 0,0,1"));
    CHECK(r.volume.measured && r.volume.after < r.volume.before);
    // The cut's rim is a hard edge: the ball's side meets the flat there at acos(0.9) = 25.8 degrees.
    CHECK(r.edge.has && r.edge.turn > 12 && r.edge.turn < 40 && r.edge.convex);
    CHECK(has(said, "sharpest turn under the stroke"));
    // One undo step.
    s.line("Undo");
    CHECK(s.vertices(id) == before);

    // Without Plane=: the plane of the surface under the first point, Depth= under it; a stroke of several points.
    const std::string side = s.line("SculptStroke Brush=Trim Points=10,0,-2;10,0,2 Radius=4 Depth=-1");
    const auto r2 = s.report(id);
    CHECK(r2.plane.has && r2.plane.highest <= 4e-6);
    CHECK(near(r2.plane.normal * (ON_3dVector(10, 0, -2) / std::sqrt(104.0)), 1, 0.01));
    double over = -1e300;
    for (const auto& p : s.vertices(id))
        if (p.x > 0 && std::hypot(p.x - 10, p.y) <= 3.4 && std::abs(p.z) <= 2) over = std::max(over, (p - r2.plane.at) * r2.plane.normal);
    std::printf("  Trim Depth=-1 along the ball's side: highest point %.3g over its plane (%s)\n", over, side.substr(0, side.find('\n')).c_str());
    CHECK(over <= 4e-6);
    s.line("Undo");

    // Inverted it fills: a pit's points under the plane are raised onto it, what stands above stays.
    Session t;
    const auto pit = t.add(grid(6, 60, [](double x, double y) { return x > 3 ? 0.4 : -0.8 * std::exp(-(x * x + y * y) / 2.0); }));
    const auto was = t.vertices(pit);
    t.line("SculptStroke Brush=Trim Points=0,0,0 Radius=2.5 Plane=0,0,0;0,0,1 Invert=Yes On=Space");
    const auto now = t.vertices(pit);
    double lowest = 1e300;
    for (size_t i = 0; i < now.size(); ++i) {
        if (now[i].DistanceTo(P(0, 0, 0)) <= 2.4) lowest = std::min(lowest, now[i].z);
        if (was[i].z > 0) {
            CHECK(was[i] == now[i]);
        }
    }
    CHECK(lowest >= -2.5e-6);
    // Masked points stay where they are.
    Session m;
    const auto ball = m.made("MeshSphere VerticalFaces=48 AroundFaces=96 0,0,0 10");
    m.line("MaskByRange Axis=X From=0");
    const auto held = m.vertices(ball);
    m.line("SculptStroke Brush=Trim Points=0,0,10 Radius=6 Plane=0,0,9;0,0,1");
    const auto then = m.vertices(ball);
    double heldMoved = 0, freeTop = -1e300;
    for (size_t i = 0; i < then.size(); ++i) {
        if (held[i].x > 0.5) heldMoved = std::max(heldMoved, held[i].DistanceTo(then[i]));
        if (held[i].x < -0.5) freeTop = std::max(freeTop, then[i].z);
    }
    CHECK(heldMoved == 0 && freeTop <= 9 + 6e-6);
}

// Planar presses both sides onto the plane.
TEST(sculpt_hard_planar_presses_onto_the_plane)
{
    Session s;
    const auto id = s.add(grid(6, 80, [](double x, double y) { return 0.3 * std::sin(1.3 * x) * std::cos(1.7 * y); }));
    const std::string said = s.line("SculptStroke Brush=Planar Points=-3,0,0;3,0,0 Radius=1.5 Plane=0,0,0.1;0,0,1");
    const auto r = s.report(id);
    std::printf("  Planar onto z = 0.1: under the stroke the surface lies from %.3g to %.3g of the plane\n", r.plane.lowest, r.plane.highest);
    CHECK(r.plane.has && r.plane.highest <= 1.5e-6 && r.plane.lowest >= -1.5e-6);
    int on = 0;
    for (const auto& p : s.vertices(id))
        if (std::abs(p.x) <= 3 && std::abs(p.y) <= 1.2) {
            CHECK(near(p.z, 0.1, 1.5e-6));
            ++on;
        }
    CHECK(on > 300);
    CHECK(has(said, "Planar"));
    // Without Plane= and Depth=: the plane of the surface under the first point.
    s.line("Undo");
    s.line("SculptStroke Brush=Planar Points=0,0,0;2,0,0 Radius=1");
    const auto r2 = s.report(id);
    CHECK(r2.plane.has && r2.plane.highest <= 1e-6 && r2.plane.lowest >= -1e-6);
}

// Section 10, acceptance row 2: two polished faces meet at the angle given (within 2 degrees).
TEST(sculpt_hard_polish_two_faces_meet_at_the_angle)
{
    const double slope = std::tan(30 * ON_PI / 180);
    // A roof with rough sides, 30 degrees each: the two sides turn 60 degrees at the ridge.
    auto roof = [&](double x, double y) { return -std::abs(x) * slope + 0.04 * rough(x, y); };
    const ON_3dVector left(-std::sin(30 * ON_PI / 180), 0, std::cos(30 * ON_PI / 180)), right(std::sin(30 * ON_PI / 180), 0, std::cos(30 * ON_PI / 180));
    for (int given = 1; given >= 0; --given) {
        Session s;
        const auto id = s.add(grid(6, 96, roof));
        const std::string a = "SculptStroke Brush=Polish Radius=1.6 Points=-1.3,-4," + std::to_string(-1.3 * slope) + ";-1.3,4," + std::to_string(-1.3 * slope);
        const std::string b = "SculptStroke Brush=Polish Radius=1.6 Points=1.3,-4," + std::to_string(-1.3 * slope) + ";1.3,4," + std::to_string(-1.3 * slope);
        s.line(a + (given ? " Normal=-0.5,0,0.8660254" : ""));
        const auto ra = s.report(id);
        const std::string said = s.line(b + (given ? " Normal=0.5,0,0.8660254" : ""));
        const auto rb = s.report(id);
        CHECK(ra.plane.has && rb.plane.has);
        const double between = std::acos(std::clamp(ra.plane.normal * rb.plane.normal, -1.0, 1.0)) * 180 / ON_PI;
        // The faces as they are now, either side of the ridge: the planes that their triangles lie in.
        const ON_Mesh* m = s.mesh(id);
        ON_3dVector nl(0, 0, 0), nr(0, 0, 0);
        double worstL = 0, worstR = 0;
        for (int f = 0; m && f < m->FaceCount(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            const ON_3dPoint p0 = m->Vertex(F.vi[0]), p1 = m->Vertex(F.vi[1]), p2 = m->Vertex(F.vi[2]), p3 = m->Vertex(F.vi[3]);
            const ON_3dPoint mid = (p0 + p1 + p2 + p3) / 4;
            if (std::abs(mid.y) > 3 || std::abs(mid.x) < 0.2 || std::abs(mid.x) > 1.2) continue;
            ON_3dVector n = ON_CrossProduct(p2 - p0, p3 - p1);
            if (!n.Unitize()) continue;
            if (mid.x < 0) nl += n, worstL = std::max(worstL, std::acos(std::clamp(n * ra.plane.normal, -1.0, 1.0)) * 180 / ON_PI);
            else nr += n, worstR = std::max(worstR, std::acos(std::clamp(n * rb.plane.normal, -1.0, 1.0)) * 180 / ON_PI);
        }
        nl.Unitize(), nr.Unitize();
        const double measured = std::acos(std::clamp(nl * nr, -1.0, 1.0)) * 180 / ON_PI;
        std::printf("  Polish, two sides of a rough roof (%s): planes turn %.3f degrees, the faces as made %.3f (asked 60); no face off its plane by more than "
                    "%.3f / %.3f degrees; the report's sharpest turn %.2f degrees\n",
                    given ? "Normal= given" : "fitted", between, measured, worstL, worstR, rb.edge.turn);
        CHECK(near(measured, 60, 2));
        CHECK(near(between, 60, given ? 0.01 : 2));
        CHECK(worstL < 0.5 && worstR < 0.5);
        // The second face's own points lie on its plane, and nothing under the stroke stands above it.
        CHECK(rb.plane.highest <= 1.6e-6 && rb.plane.lowest >= -1.6e-6);
        // The report says the edge the two faces make: its turn within 2 degrees of 60.
        CHECK(rb.edge.has && near(rb.edge.turn, 60, 2) && rb.edge.convex);
        CHECK(has(said, "sharpest turn under the stroke") && has(said, "a convex edge of"));
        if (given) CHECK(near(ra.plane.normal * left, 1, 1e-9) && near(rb.plane.normal * right, 1, 1e-9));
    }
    // A round form is not a face: the note says so and points to Trim.
    Session b;
    const auto ball = b.made("MeshSphere VerticalFaces=48 AroundFaces=96 0,0,0 10");
    const std::string round = b.line("SculptStroke Brush=Polish Points=0,0,10 Radius=5");
    CHECK(has(round, "was not flat") && has(round, "Trim cuts a flat face"));
    (void)ball;
    // No face that way: refused, nothing changed.
    Session c;
    const auto flat = c.add(grid(4, 20, [](double, double) { return 0.0; }));
    const auto was = c.vertices(flat);
    const std::string none = c.line("SculptStroke Brush=Polish Points=0,0,0 Radius=1 Normal=1,0,0");
    CHECK(has(none, "there is no such face there to polish") && c.vertices(flat) == was);
}

// Section 10, acceptance row 3: Line Depth=-0.3 Width=0.2 makes a groove whose depth and width, measured on the result,
// are within 10 % of that; whatever the faces were like.
TEST(sculpt_hard_line_depth_and_width)
{
    struct Case {
        const char* what;
        int n;  // the grid over [-5, 5]^2 has n x n quads
        std::string points;
        double y0;
    };
    const Case cases[] = {
        {"coarse faces (edge 0.5)", 20, "-3,0.13,0;3,0.13,0", 0.13},
        {"faces the groove's size (edge 0.1)", 100, "-3,0.13,0;3,0.13,0", 0.13},
        {"fine faces (edge 0.025)", 400, "-1.5,0.13,0;1.5,0.13,0", 0.13},
    };
    for (const Case& c : cases) {
        Session s;
        const auto id = s.add(grid(5, c.n, [](double, double) { return 0.0; }));
        const int facesBefore = s.mesh(id)->FaceCount();
        const auto t0 = std::chrono::steady_clock::now();
        const std::string said = s.line("SculptStroke Brush=Line Points=" + c.points + " Depth=-0.3 Width=0.2");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const auto r = s.report(id);
        double worstDepth = 0, worstWidth = 0, worstHalf = 0;
        Section first;
        for (double x : {-1.234, -0.371, 0.0, 0.5123, 1.19}) {
            const Section sec = sectionAt(s, id, x, c.y0, 0.1, 0.003);
            if (x == -1.234) first = sec;
            worstDepth = std::max(worstDepth, std::abs(sec.depth - 0.3) / 0.3);
            worstWidth = std::max(worstWidth, std::abs(sec.width - 0.2) / 0.2);
            worstHalf = std::max({worstHalf, std::abs(sec.halfLeft - 0.15) / 0.15, std::abs(sec.halfRight - 0.15) / 0.15});
        }
        std::printf("  Line Depth=-0.3 Width=0.2 on %s: depth %.4f, width %.4f at x = -1.234; over five sections depth off by at most %.1f%%, width %.1f%%, "
                    "half-way depth %.1f%%; %d -> %d faces; report: %.4g deep, %.4g wide, %d + %d points on line and rims; %.0f ms\n",
                    c.what, first.depth, first.width, worstDepth * 100, worstWidth * 100, worstHalf * 100, facesBefore, s.mesh(id)->FaceCount(), r.line.depth,
                    r.line.width, r.line.onLine, r.line.onRims, ms);
        CHECK(worstDepth <= 0.10 && worstWidth <= 0.10 && worstHalf <= 0.10);
        CHECK(r.line.has && near(r.line.depth, 0.3, 1e-9) && near(r.line.width, 0.2, 1e-6));
        CHECK(r.normal.measured && near(r.normal.middle, -0.3, 0.03));
        CHECK(has(said, "groove: 0.3 deep, 0.2 wide"));
        CHECK(r.pointsAdded > 0 && has(said, "were cut to the groove's line and rims"));
        // Outside the groove nothing moved: the surface is still at z = 0 a width away.
        CHECK(near(s.height(id, 0.3, c.y0 + 0.25), 0, 1e-9) && near(s.height(id, 0.3, c.y0 - 0.25), 0, 1e-9));
        // The bottom is a hard edge: the two walls turn 2 x atan(0.3 / 0.1) = 143 degrees.
        CHECK(r.edge.has && r.edge.turn > 120 && !r.edge.convex);
        s.line("Undo");
        CHECK(s.mesh(id)->FaceCount() == facesBefore);
    }
    // A slanting line across the faces, and a ridge (a positive depth).
    {
        Session s;
        const auto id = s.add(grid(5, 40, [](double, double) { return 0.0; }));
        s.line("SculptStroke Brush=Line Points=-2,-1.3,0;2,1.1,0 Depth=0.25 Width=0.3");
        const auto r = s.report(id);
        const double top = s.height(id, 0, -0.1);  // on the line: y = -1.3 + 2 * 0.6
        std::printf("  Line Depth=0.25 Width=0.3 slanting: the ridge is %.4f high on the line\n", top);
        CHECK(near(top, 0.25, 0.025) && near(r.line.depth, -0.25, 1e-9));
        CHECK(near(s.height(id, 0, -0.1 + 0.3), 0, 1e-9));
    }
    // On a ball, along its side: the bottom lies the depth inside the ball. Measured at the bottom's own points (the
    // deepest point near each of three places along it). The bottom line itself is where the stroke's path lies: the
    // straight piece between the two given points brought onto the ball's flat faces, which between two points 45 degrees
    // apart strays up to 0.025 to the side of the great circle (more points along a round path keep it closer).
    {
        Session s;
        const auto id = s.made("MeshSphere VerticalFaces=48 AroundFaces=96 0,0,0 10");
        s.line("SculptStroke Brush=Line Points=10,0,0;7.0710678,7.0710678,0 Depth=-0.3 Width=0.2");
        double worst = 0, aside = 0;
        for (double a : {10.0, 20.0, 33.0}) {
            double least = 1e300, z = 0;
            for (const auto& p : s.vertices(id)) {
                const double at = std::atan2(p.y, p.x) * 180 / ON_PI;
                if (std::abs(at - a) <= 2 && std::abs(p.z) < 0.2 && ON_3dVector(p).Length() < least) least = ON_3dVector(p).Length(), z = p.z;
            }
            worst = std::max(worst, std::abs((10 - least) - 0.3));
            aside = std::max(aside, std::abs(z));
        }
        std::printf("  Line on a ball's side: the bottom's depth is off by at most %.4f (asked 0.3); the bottom line lies up to %.4f to the side of the great circle\n", worst,
                    aside);
        // (The ball's own faces lie up to 0.0054 inside the ball: that much is the mesh, not the groove.)
        CHECK(worst <= 0.007);
        CHECK(aside <= 0.03);
    }
    // Mirrored: the same groove either side.
    {
        Session s;
        const auto id = s.add(grid(5, 40, [](double, double) { return 0.0; }));
        s.line("SculptStroke Brush=Line Points=1,-2,0;2.5,2,0 Depth=-0.2 Width=0.2 Symmetry=X");
        const double a = s.height(id, 1.75, 0), b = s.height(id, -1.75, 0);
        CHECK(near(a, -0.2, 0.02) && near(b, -0.2, 0.02));
        CHECK(s.report(id).copies == 2);
    }
    // DynamicTopology=No: the faces stay; the note says what that costs.
    {
        Session s;
        const auto id = s.add(grid(5, 100, [](double, double) { return 0.0; }));
        const int faces = s.mesh(id)->FaceCount();
        const std::string said = s.line("SculptStroke Brush=Line Points=-3,0.13,0;3,0.13,0 Depth=-0.3 Width=0.2 DynamicTopology=No");
        CHECK(s.mesh(id)->FaceCount() == faces && has(said, "DynamicTopology=No: the groove is pressed into the points there are"));
        CHECK(s.report(id).pointsAdded == 0);
    }
    // A SubD has only its control points: it runs, and the note says so.
    {
        Session s;
        const auto id = s.made("SubDSphere 0,0,0 10");
        const std::string said = s.line("SculptStroke Brush=Line Points=10,0,0;0,10,0 Depth=-0.3 Width=0.2");
        CHECK(has(said, "A groove this narrow needs points of its own"));
        (void)id;
    }
}

// Section 10, acceptance row 4: on a coarse mesh Clay Depth=0.5 with a small brush is reached with dynamic topology and
// not without (a note says why, and how).
TEST(sculpt_hard_dynamic_topology_for_the_depth_brushes)
{
    const char* brushes[] = {"Clay", "Standard", "Inflate", "Crease"};
    for (const char* brush : brushes) {
        // (Crease is narrow: at this radius it goes 0.3 deep, not 0.5; the answer says so when asked for more.)
        const double want = std::string(brush) == "Crease" ? -0.3 : 0.5;
        const std::string stroke = std::string("SculptStroke Brush=") + brush + " Points=0.3,0.2,0;1.4,0.9,0 Radius=0.4 Depth=" + (want > 0 ? "0.5" : "-0.3");
        Session s;
        const auto id = s.add(grid(5, 10, [](double, double) { return 0.0; }));  // edges 1 long: the brush is smaller than a face
        const int faces = s.mesh(id)->FaceCount();
        const std::string without = s.line(stroke);
        const auto r0 = s.report(id);
        const bool reached0 = r0.normal.measured && near(r0.normal.middle, want, 0.05 * std::abs(want));
        CHECK(!reached0);
        CHECK(has(without, "Coarse here") && has(without, "DynamicTopology=Yes"));
        CHECK(s.mesh(id)->FaceCount() == faces);
        if (r0.changed) s.line("Undo");
        const auto t0 = std::chrono::steady_clock::now();
        const std::string with = s.line(stroke + " DynamicTopology=Yes");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const auto r1 = s.report(id);
        // Measured on the result itself: the surface's height over the stroke's middle line.
        double worst = 0;
        for (double k : {0.3, 0.4, 0.5, 0.6, 0.7}) worst = std::max(worst, std::abs(s.height(id, 0.3 + 1.1 * k, 0.2 + 0.7 * k) - want));
        CHECK(r1.normal.measured && near(r1.normal.middle, want, 0.05 * std::abs(want)));
        CHECK(worst <= 0.15 * std::abs(want));
        std::printf("  %s Depth=%+.1f, radius 0.4 on faces 1 across: without dynamic topology the middle went %+.3f; with it %+.3f in %d tries (the result's own "
                    "height along the stroke's middle part off by at most %.3f), %+d points, edges %.3f -> %.3f (Detail %.3f); %.0f ms\n",
                    brush, want, r0.normal.measured ? r0.normal.middle : 0.0, r1.normal.middle, r1.tries, worst, r1.pointsAdded, r1.edgeBefore, r1.edgeNow, r1.detail, ms);
        CHECK(r1.pointsAdded > 20 && r1.detail > 0 && near(r1.detail, 0.4 / 5, 1e-9) && r1.edgeNow < 0.5);
        CHECK(has(with, "Dynamic topology changed the mesh's faces under the brush") && !has(with, "Coarse here"));
        // Away from the stroke the mesh is as it was.
        CHECK(near(s.height(id, -3.3, -3.1), 0, 1e-12) && near(s.height(id, 3.7, -2.2), 0, 1e-12));
        s.line("Undo");
        CHECK(s.mesh(id)->FaceCount() == faces);
    }
    // Detail= is the edge length aimed at, in model units.
    {
        Session s;
        const auto id = s.add(grid(5, 10, [](double, double) { return 0.0; }));
        s.line("SculptStroke Brush=Clay Points=0.3,0.2,0 Radius=0.8 Depth=0.3 DynamicTopology=Yes Detail=0.2");
        const auto r = s.report(id);
        std::printf("  Detail=0.2: the edges under the brush are %.3f long on average now\n", r.edgeNow);
        CHECK(near(r.detail, 0.2, 1e-12) && r.edgeNow > 0.1 && r.edgeNow < 0.3);
    }
    // Trim takes it too; a brush that does not is told so only by nothing happening to the faces.
    {
        Session s;
        const auto id = s.add(grid(5, 10, [](double x, double y) { return std::exp(-(x * x + y * y)); }));
        s.line("SculptStroke Brush=Trim Points=0,0,1 Radius=0.6 Plane=0,0,0.7;0,0,1 DynamicTopology=Yes");
        const auto r = s.report(id);
        CHECK(r.pointsAdded > 0 && r.plane.highest <= 0.6e-6);
        std::printf("  Trim with dynamic topology on faces 1 across: %+d points, highest point under the brush %.3g over the plane\n", r.pointsAdded, r.plane.highest);
        (void)id;
    }
    // Without DynamicTopology=Yes nothing about a stroke's faces changes (as before this card).
    {
        Session s;
        const auto id = s.add(grid(5, 40, [](double, double) { return 0.0; }));
        const int faces = s.mesh(id)->FaceCount();
        s.line("SculptStroke Brush=Clay Points=0,0,0;2,0,0 Radius=1 Depth=0.3");
        CHECK(s.mesh(id)->FaceCount() == faces && s.report(id).pointsAdded == 0);
    }
}

// What is refused, with the reason and nothing changed.
TEST(sculpt_hard_refusals)
{
    Session s;
    const auto id = s.add(grid(5, 40, [](double, double) { return 0.0; }));
    const auto was = s.vertices(id);
    auto refused = [&](const std::string& line, const std::string& words) {
        const std::string said = s.line(line);
        const bool ok = has(said, words) && s.vertices(id) == was;
        if (!ok) std::printf("  not refused as expected: %s\n    -> %s\n", line.c_str(), said.c_str());
        return ok;
    };
    CHECK(refused("SculptStroke Brush=Line Points=0,0,0;1,0,0 Width=0.2", "Line needs Depth="));
    CHECK(refused("SculptStroke Brush=Clay Points=0,0,0 Radius=1 Depth=0.2 Width=0.2", "Width= is for Line"));
    CHECK(refused("SculptStroke Brush=Clay Points=0,0,0 Radius=1 Depth=0.2 Plane=0,0,0;0,0,1", "Plane= is for Trim and Planar"));
    CHECK(refused("SculptStroke Brush=Trim Points=0,0,0 Radius=1 Plane=0,0,0;0,0,0", "Plane= is ox,oy,oz;nx,ny,nz"));
    CHECK(refused("SculptStroke Brush=Trim Points=0,0,0 Radius=1 Plane=0,0,0", "Plane= is ox,oy,oz;nx,ny,nz"));
    CHECK(refused("SculptStroke Brush=Trim Points=0,0,0 Radius=1 Plane=0,0,0;0,0,1 Depth=-0.1", "not both"));
    CHECK(refused("SculptStroke Brush=Clay Points=0,0,0 Radius=1 Depth=0.2 Normal=0,0,1", "Normal= is for Polish"));
    CHECK(refused("SculptStroke Brush=Polish Points=0,0,0 Radius=1 Angle=120", "Angle= is in degrees, from 1 to 89"));
    CHECK(refused("SculptStroke Brush=Chisel Points=0,0,0 Radius=1", "Trim, Polish, Line, Planar"));
    // Dry: the same report, nothing changed.
    const std::string dry = s.line("SculptStroke Brush=Line Points=-1,0.07,0;1,0.07,0 Depth=-0.3 Width=0.2 Dry=Yes");
    CHECK(has(dry, "groove: 0.3 deep, 0.2 wide") && s.vertices(id) == was);
}

// The brushes in Sculpt itself (dragged): Trim and Planar against the plane of the place the stroke began at, Line a
// groove that going over again does not deepen, Polish a flat face.
TEST(sculpt_hard_brushes_in_sculpt)
{
    auto down = [](double x, double y) { return ON_Line(P(x, y, 50), P(x, y, -50)); };
    struct Drag {
        dn::Document doc;
        dn::CommandRunner run{doc};
        Drag() { dn::rememberedSculpt() = dn::SculptSettings{}; }
        void type(std::initializer_list<const char*> words)
        {
            for (const char* w : words) run.typed(w);
        }
        void stroke(const std::vector<ON_Line>& rays)
        {
            for (size_t k = 0; k <= rays.size(); ++k) {
                run.setCursorRay(rays[std::min(k, rays.size() - 1)], {});
                dn::Input in;
                in.kind = dn::Input::Kind::Drag;
                in.part = k == 0 ? 0 : k == rays.size() ? 2 : 1;
                run.input(in);
            }
        }
        std::vector<ON_3dPoint> vertices(dn::ObjectId id) const
        {
            std::vector<ON_3dPoint> out;
            const dn::Object* o = doc.find(id);
            if (const ON_Mesh* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr)
                for (int i = 0; i < m->VertexCount(); ++i) out.push_back(m->Vertex(i));
            return out;
        }
    };
    // Planar: a bumpy sheet under the stroke comes onto one plane (that of the place it began at).
    {
        Drag s;
        const auto id = s.doc.add(grid(6, 80, [](double x, double y) { return 0.2 * std::sin(1.3 * x) * std::cos(1.7 * y); }));
        s.doc.setSelection({id});
        s.type({"Sculpt", "Symmetry=Off", "Brush=Planar", "Radius=1.5", "Strength=50"});
        std::vector<ON_Line> rays;
        for (double x = -3; x <= 3.001; x += 0.2) rays.push_back(down(x, 0));
        s.stroke(rays);
        s.type({"Enter"});
        // The points along the stroke's middle lie in one plane.
        std::vector<ON_3dPoint> under;
        for (const auto& p : s.vertices(id))
            if (std::abs(p.x) <= 2.5 && std::abs(p.y) <= 0.8) under.push_back(p);
        CHECK(under.size() > 100);
        ON_Plane fit;
        double worst = 0;
        if (under.size() > 3) {
            fit = ON_Plane::FromPointList(under.size(), under.data());
            for (const auto& p : under) worst = std::max(worst, std::abs(fit.DistanceTo(p)));
        }
        std::printf("  Sculpt, Planar dragged over a bumpy sheet (bumps 0.2): the points under it lie within %.3g of one plane\n", worst);
        CHECK(worst < 1e-4);
    }
    // Trim: what stands above the plane a little under the place it began at is cut; what lies below is not raised.
    {
        Drag s;
        const auto id = s.doc.add(grid(6, 80, [](double x, double y) { return 0.5 * std::exp(-(x * x + y * y) / 4.0); }));
        s.doc.setSelection({id});
        const auto was = s.vertices(id);
        s.type({"Sculpt", "Symmetry=Off", "Brush=Trim", "Radius=2", "Strength=50"});
        s.stroke({down(0, 0), down(0.2, 0), down(0.4, 0)});
        s.type({"Enter"});
        const auto now = s.vertices(id);
        double top = -1e300, raised = 0;
        for (size_t i = 0; i < now.size(); ++i) {
            if (std::hypot(now[i].x, now[i].y) < 1.2) top = std::max(top, now[i].z);
            raised = std::max(raised, now[i].z - was[i].z);
        }
        std::printf("  Sculpt, Trim on a bump 0.5 high (radius 2, strength 50: the plane 0.4 under its top): the top is now at %.4f; nothing was raised (%.3g)\n", top,
                    raised);
        CHECK(top < 0.2 && top > 0.0 && raised <= 1e-12);
    }
    // Line: a groove as deep as the strength says (50: the radius), not deeper where the stroke goes over itself.
    {
        Drag s;
        const auto id = s.doc.add(grid(3, 240, [](double, double) { return 0.0; }));
        s.doc.setSelection({id});
        s.type({"Sculpt", "Symmetry=Off", "Brush=Line", "Radius=0.2", "Strength=50"});
        std::vector<ON_Line> rays;
        for (double x = -1.5; x <= 1.5001; x += 0.02) rays.push_back(down(x, 0));
        for (double x = 1.5; x >= -1.5001; x -= 0.02) rays.push_back(down(x, 0));  // and back over it
        s.stroke(rays);
        s.type({"Enter"});
        double deepest = 0, atRim = 0;
        for (const auto& p : s.vertices(id)) {
            if (std::abs(p.x) < 1) deepest = std::min(deepest, p.z);
            if (std::abs(p.x) < 1 && std::abs(std::abs(p.y) - 0.3) < 0.01) atRim = std::min(atRim, p.z);
        }
        std::printf("  Sculpt, Line dragged there and back (radius 0.2, strength 50): deepest %.4f (the radius: 0.2); outside the groove %.3g\n", deepest, atRim);
        CHECK(near(deepest, -0.2, 0.02) && atRim == 0);
    }
    // DynamicTopology=All: Clay adds faces under a brush smaller than they are.
    {
        Drag s;
        const auto id = s.doc.add(grid(5, 10, [](double, double) { return 0.0; }));
        s.doc.setSelection({id});
        const int faces = ON_Mesh::Cast(s.doc.find(id)->geometry.get())->FaceCount();
        s.type({"Sculpt", "Symmetry=Off", "Brush=Clay", "Radius=0.8", "Strength=100", "DynamicTopology=All"});
        s.stroke({down(0.5, 0.5), down(0.7, 0.5), down(0.9, 0.5), down(1.1, 0.5), down(1.3, 0.5)});
        s.type({"Enter"});
        const int now = ON_Mesh::Cast(s.doc.find(id)->geometry.get())->FaceCount();
        std::printf("  Sculpt, Clay with DynamicTopology=All on faces 1 across (radius 0.8): %d -> %d faces\n", faces, now);
        CHECK(now > faces);
        CHECK(dn::rememberedSculpt().dynTopoAll);
        // On again (not All): only SnakeHook, as before.
        s.type({"Sculpt", "DynamicTopology=On", "Enter"});
        CHECK(dn::rememberedSculpt().dynTopo && !dn::rememberedSculpt().dynTopoAll);
    }
    // The names.
    CHECK(dn::sculptBrushNamed("trim") == dn::SculptBrush::Trim && dn::sculptBrushNamed("Polish") == dn::SculptBrush::Polish);
    CHECK(dn::sculptBrushNamed("line") == dn::SculptBrush::Line && dn::sculptBrushNamed("planar") == dn::SculptBrush::Planar);
    CHECK(std::string(dn::sculptBrushName(dn::SculptBrush::Planar)) == "Planar");
}
