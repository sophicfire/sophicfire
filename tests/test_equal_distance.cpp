// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// EqualDistance (docs/commands/equal_distance.md): its distances, lines, strips and relief, then the command.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>

#include <unistd.h>

#include "core/CommandRunner.h"
#include "core/EqualDistance.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "testing.h"

namespace {

using namespace dn;

std::shared_ptr<const ON_Geometry> plate(double a, double b, double z = 0)
{
    return std::make_shared<ON_PlaneSurface>([&] {
        ON_PlaneSurface p(ON_Plane(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis));
        p.SetExtents(0, ON_Interval(0, a), true);
        p.SetExtents(1, ON_Interval(0, b), true);
        return p;
    }());
}
std::shared_ptr<const ON_Geometry> ball(double r) { return std::shared_ptr<const ON_Geometry>(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, r))); }
std::shared_ptr<const ON_Geometry> box(double a)
{
    ON_3dPoint c[8];
    for (int i = 0; i < 8; ++i) c[i] = ON_3dPoint(((i + 1) / 2) % 2 ? a : 0, (i / 2) % 2 ? a : 0, i > 3 ? a : 0);
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}
// Triangles and quads (cut in two), summed.
template <class F>
double overTriangles(const ON_Mesh& m, F f)
{
    double sum = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& q = m.m_F[i];
        sum += f(m.Vertex(q.vi[0]), m.Vertex(q.vi[1]), m.Vertex(q.vi[2]));
        if (q.IsQuad()) sum += f(m.Vertex(q.vi[0]), m.Vertex(q.vi[2]), m.Vertex(q.vi[3]));
    }
    return sum;
}
double areaOf(const ON_Mesh& m)
{
    return overTriangles(m, [](ON_3dPoint a, ON_3dPoint b, ON_3dPoint c) { return ON_CrossProduct(b - a, c - a).Length() / 2; });
}
double volumeOf(const ON_Mesh& m)
{
    return overTriangles(m, [](ON_3dPoint a, ON_3dPoint b, ON_3dPoint c) { return ON_3dVector(a) * ON_CrossProduct(ON_3dVector(b), ON_3dVector(c)) / 6; });
}
double msSince(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

}  // namespace

// On a flat plate the lines about a point are circles; between two points they fold on the line halfway.
TEST(equal_distance_1_flat)
{
    for (double k : {1.0, 0.001}) {  // millimetres, metres
        const auto b = equalDistanceBase(plate(200 * k, 100 * k), 10 * k);
        EqualDistanceStarts s;
        s.starts = {{ON_3dPoint(50 * k, 50 * k, 0)}};
        auto f = equalDistanceField(b, s, 0);
        double worst = 0;
        for (size_t i = 0; i < f.mesh.v.size(); ++i) worst = std::max(worst, std::abs(f.distance[i] - f.mesh.v[i].DistanceTo(s.starts[0][0])));
        std::printf("  flat: %zu triangles, worst %.4f of 158\n", f.mesh.t.size(), worst / k);
        CHECK(worst < 0.3 * k);
        s.starts.push_back({ON_3dPoint(150 * k, 50 * k, 0)});
        f = equalDistanceField(b, s, 0);
        CHECK(std::abs(f.farthest - std::hypot(50, 50) * k) < 0.5 * k);
        int folds = 0;
        for (const auto& l : equalDistanceLines(f, 10 * k))
            for (const auto& p : l.points) {
                const double d = std::min(p.DistanceTo(s.starts[0][0]), p.DistanceTo(s.starts[1][0]));
                CHECK(std::abs(d - l.level * 10 * k) < 0.6 * k);
                if (std::abs(p.x - 100 * k) < 0.05 * k) ++folds;
            }
        CHECK(folds >= 4);  // the lines at 50 and 60, above and below, or one point where 50 touches
    }
}

TEST(equal_distance_2_ball_and_box)
{
    auto t = std::chrono::steady_clock::now();
    const auto b = equalDistanceBase(ball(50), 5);
    std::printf("  ball base %.0f ms, %zu triangles\n", msSince(t), b.mesh.t.size());
    EqualDistanceStarts s;
    s.starts = {{ON_3dPoint(0, 0, 50)}};
    t = std::chrono::steady_clock::now();
    const auto f = equalDistanceField(b, s, 0);
    std::printf("  field %.0f ms, farthest %.3f (%.3f)\n", msSince(t), f.farthest, ON_PI * 50);
    CHECK(std::abs(f.farthest - ON_PI * 50) < 1.5);
    EqualDistanceOptions o;
    o.spacing = 10;
    t = std::chrono::steady_clock::now();
    const auto lines = equalDistanceLines(f, 10);
    std::printf("  lines %.0f ms\n", msSince(t));
    CHECK(lines.size() == 15);
    t = std::chrono::steady_clock::now();
    for (const auto& l : lines) {
        CHECK(l.closed);
        const auto c = equalDistanceCurve(l, b);
        CHECK(c && c->IsClosed());
        for (int i = 0; c && i < 100; ++i) CHECK(std::abs(c->PointAt(c->Domain().ParameterAt(i / 100.0)).DistanceTo(ON_3dPoint::Origin) - 50) < 0.02);
    }
    std::printf("  curves %.0f ms\n", msSince(t));
    t = std::chrono::steady_clock::now();
    auto strips = equalDistanceStrips(f, o);
    std::printf("  strips %.0f ms\n", msSince(t));
    CHECK(strips.size() == 16);
    double area = 0;
    for (const auto& x : strips) {
        area += areaOf(x.mesh);
        CHECK(x.mesh.IsManifold());
    }
    CHECK(std::abs(area - 4 * ON_PI * 2500) < 40);
    o.thickness = 1;
    strips = equalDistanceStrips(f, o);
    for (const auto& x : strips) CHECK(x.mesh.IsClosed() && volumeOf(x.mesh) > 0);
    o.thickness = 0;
    for (double h : {2.0, -2.0})
        for (auto p : {EqualDistanceProfile::Square, EqualDistanceProfile::Round}) {
            o.height = h, o.profile = p;
            const ON_Mesh r = equalDistanceRelief(f, o);
            CHECK(r.IsClosed() && r.IsManifold());
            const double extra = std::abs(volumeOf(r)) - 4.0 / 3 * ON_PI * 125000;
            const double half = 4 * ON_PI * 2500 * 0.5 * h * (p == EqualDistanceProfile::Round ? ON_PI / 4 : 1.0);
            std::printf("  relief %.0f: %.0f (%.0f)\n", h, extra, half);
            CHECK(std::abs(extra - half) < 0.1 * std::abs(half));
        }
    // A box: the distance runs over its edges.
    const auto bb = equalDistanceBase(box(100), 10);
    s.starts = {{ON_3dPoint(50, 50, 100)}};
    const auto bf = equalDistanceField(bb, s, 0);
    std::printf("  box farthest %.2f, %zu triangles\n", bf.farthest, bb.mesh.t.size());
    CHECK(bf.farthest > 150 && bf.farthest < 215);
    CHECK(equalDistanceRelief(bf, o).IsClosed());
}

TEST(equal_distance_3_open_relief_with_a_back)
{
    const auto b = equalDistanceBase(plate(200, 100), 10);
    EqualDistanceStarts s;
    s.edges = true;
    s.starts = {{ON_3dPoint(60, 50, 0)}, {ON_3dPoint(130, 40, 0), ON_3dPoint(130, 60, 0)}};
    for (double smooth : {0.0, 40.0}) {
        const auto t = std::chrono::steady_clock::now();
        const auto f = equalDistanceField(b, s, smooth);
        std::printf("  smooth %.0f: %.0f ms, farthest %.2f\n", smooth, msSince(t), f.farthest);
        CHECK(std::abs(f.farthest - 36.2) < 3);  // smoothing rounds the folds, the distances stay about the same
        CHECK(!f.empty());
        EqualDistanceOptions o;
        o.spacing = 6, o.thickness = 3;
        for (double h : {1.5, -1.5})
            for (auto p : {EqualDistanceProfile::Square, EqualDistanceProfile::Round}) {
                o.height = h, o.profile = p;
                const ON_Mesh r = equalDistanceRelief(f, o);
                CHECK(r.IsClosed());
                CHECK(r.IsManifold());
                CHECK(volumeOf(r) > 0);
            }
    }
}

// Times on a file of one's own: DNURBS_EQD_FILE=<a .3dm> (its largest object). Not run otherwise.
TEST(equal_distance_bench)
{
    const char* path = std::getenv("DNURBS_EQD_FILE");
    if (!path) return;
    dn::Document doc;
    CHECK(dn::read3dm(doc, path));
    std::shared_ptr<const ON_Geometry> g;
    double most = 0;
    for (const auto& o : doc.objects())
        if (ON_Brep::Cast(o.geometry.get()) || ON_Mesh::Cast(o.geometry.get()))
            if (const double v = o.geometry->BoundingBox().Volume(); v > most && doc.layers()[size_t(o.layer)].name.find("Cutters") == std::string::npos) most = v, g = o.geometry;
    if (!g) return;
    auto t = std::chrono::steady_clock::now();
    auto lap = [&](const char* what) { std::printf("  %-8s %.0f ms\n", what, msSince(t)), t = std::chrono::steady_clock::now(); };
    const double D = g->BoundingBox().Diagonal().Length();
    for (int i = std::getenv("DNURBS_EQD_LOOP") ? 6 : 0; i > 0; --i) equalDistanceBase(g, D / 90);
    const auto b = equalDistanceBase(g, D / 90);
    std::printf("  %zu triangles, edge %.4f\n", b.mesh.t.size(), b.edge);
    lap("base");
    EqualDistanceStarts s;
    const auto box = g->BoundingBox();
    s.starts = {{box.Center()}, {box.Max()}, {box.Min()}};
    const auto f = equalDistanceField(b, s, 0);
    lap("field");
    EqualDistanceOptions o;
    o.spacing = D / 90;
    const auto lines = equalDistanceLines(f, o.spacing);
    lap("lines");
    nodes::measure::parallelFor(lines.size(), 0, nullptr, [&](size_t i) { equalDistanceCurve(lines[i], b); });
    lap("curves");
    const auto strips = equalDistanceStrips(f, o);
    lap("strips");
    for (auto p : {EqualDistanceProfile::Square, EqualDistanceProfile::Round}) {
        o.profile = p;
        const auto r = std::make_shared<ON_Mesh>(equalDistanceRelief(f, o));
        std::printf("  relief: %d faces\n", r->FaceCount());
        lap("relief");
        displayOfMeshObject(*r);
        lap("shown");
        dn::Document d2;
        const auto id = d2.add(*r);
        lap("added");
        cachedOutline(d2.find(id)->geometry);
        lap("outline");
    }
}

namespace {

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    // A bare surface as the one-face polysurface the model keeps it as.
    dn::ObjectId add(const std::shared_ptr<const ON_Geometry>& g)
    {
        if (const ON_Surface* srf = ON_Surface::Cast(g.get())) {
            const std::unique_ptr<ON_Brep> b(srf->BrepForm());
            return doc.add(*b);
        }
        return doc.add(*g);
    }
    void on(dn::ObjectId id, const std::vector<std::string>& words, const std::string& args = {})
    {
        doc.clearSelection();
        if (id) doc.select(id);
        if (args.empty()) run.typed("EqualDistance");
        else run.start("EqualDistance", args);
        for (const auto& w : words) run.typed(w);
    }
    std::vector<dn::ObjectId> made(const char* prefix) const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects())
            if (o.name.rfind(prefix, 0) == 0) out.push_back(o.id);
        return out;
    }
};

}  // namespace

// Made, opened again with its settings kept, undone; made again after the lot was moved; saved and read.
TEST(equal_distance_4_command_and_editing_again)
{
    Run r;
    const auto plateId = r.add(plate(200, 100));
    r.on(plateId, {"Output=Strips", "Colors=3", "BandWidth=100", "Thickness=0", "Smooth=0", "Edges=No", "KeepObject=No", "50,50,0", "Spacing=10", ""});
    CHECK(!r.run.active());
    const auto strips = r.made("Strip");
    CHECK(strips.size() >= 15 && strips.size() <= 30);
    if (strips.size() < 3) return;
    CHECK(r.doc.find(plateId)->hidden);
    CHECK(r.doc.find(strips[0])->groups.size() == 1);
    CHECK(r.doc.find(strips[0])->color == equalDistanceColor(0, 3));

    // A double click starts it with the object's id: the starts and the settings are there.
    r.on(0, {}, std::to_string(strips[2]));
    CHECK(r.run.active());
    const auto option = [&](const char* n) {
        for (const auto& o : r.run.prompt().options)
            if (o.name == n) return o.value;
        return std::string("-");
    };
    CHECK(option("Spacing") == "10" && option("Colors") == "3");
    CHECK(r.run.prompt().panel != nullptr);
    CHECK(!r.run.preview(ON_3dPoint::UnsetPoint).markers.empty());
    r.run.typed("Spacing=20");
    r.run.typed("150,50,0");
    r.run.typed("");
    const auto fewer = r.made("Strip");
    CHECK(!fewer.empty() && fewer.size() < strips.size());
    CHECK(r.doc.find(strips[0]) == nullptr);
    r.doc.undo();
    CHECK(r.made("Strip").size() == strips.size());

    // Cancelled: as it was.
    r.on(0, {"Spacing=30"}, std::to_string(strips[0]));
    r.run.input(dn::Input::escape());
    CHECK(r.made("Strip").size() == strips.size());
    for (auto id : r.made("Strip")) CHECK(!r.doc.find(id)->hidden);

    // The lot moved: edited where it is now.
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 70);
    r.doc.beginUndo("Move");
    for (auto id : strips) {
        std::unique_ptr<ON_Geometry> g(r.doc.find(id)->geometry->Duplicate());
        g->Transform(up);
        r.doc.replace(id, *g, &up);
    }
    r.doc.endUndo();
    r.on(strips[0], {"Output=Lines", ""});
    const auto lines = r.made("Line");
    CHECK(!lines.empty() && r.made("Strip").empty());
    for (auto id : lines) CHECK(std::abs(r.doc.find(id)->geometry->BoundingBox().m_min.z - 70) < 1e-6);
    r.on(lines[0], {"Spacing=25", ""});  // and again
    CHECK(!r.made("Line").empty());
    for (auto id : r.made("Line")) CHECK(std::abs(r.doc.find(id)->geometry->BoundingBox().m_min.z - 70) < 1e-6);

    const std::string file = (std::filesystem::temp_directory_path() / ("eqd_" + std::to_string(::getpid()) + ".3dm")).string();
    CHECK(dn::write3dm(r.doc, file));
    Run q;
    CHECK(dn::read3dm(q.doc, file));
    std::filesystem::remove(file);
    const auto back = q.made("Line");
    CHECK(!back.empty());
    q.on(0, {}, std::to_string(back[0]));
    CHECK(q.run.active());
    q.run.typed("Output=Relief");
    q.run.typed("");
    CHECK(q.made("Relief").size() == 1 && q.made("Line").empty());
}

// Clicks on the object under the cursor, a start clicked again, a drag of the arrow, curves and edges as starts.
TEST(equal_distance_5_clicks_and_drags)
{
    Run r;
    const auto id = r.add(ball(50));
    r.on(id, {"Output=Lines", "Smooth=0", "Edges=No"});
    auto clickFrom = [&](ON_3dPoint eye) {
        r.run.setCursorRay(ON_Line(eye, ON_3dPoint::Origin), [](const ON_3dPoint&) { return 0.1; });
        r.run.input(dn::Input::picked(eye * 0.0 + ON_3dVector(0, 0, 0)));  // the construction plane's point, far from the surface's
    };
    clickFrom(ON_3dPoint(0, 0, 300));
    auto pv = r.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.markers.size() == 1 && pv.markers[0].DistanceTo(ON_3dPoint(0, 0, 50)) < 0.1);
    CHECK(pv.handle.has_value());
    clickFrom(ON_3dPoint(300, 0, 0));
    CHECK(r.run.preview(ON_3dPoint::UnsetPoint).markers.size() == 2);
    clickFrom(ON_3dPoint(300, 0, 0));  // the same place: taken out
    CHECK(r.run.preview(ON_3dPoint::UnsetPoint).markers.size() == 1);
    // The arrow dragged to twice its length: about twice the spacing.
    const auto h = *r.run.prompt().dragHandle;
    auto drag = [&](int part, const ON_3dPoint& at) {
        const ON_3dVector side = ON_CrossProduct(h.dir, ON_3dVector(0.3, 0.5, 0.8));
        r.run.setCursorRay(ON_Line(at + 100 * side, at), [](const ON_3dPoint&) { return 0.1; });
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        r.run.input(in);
    };
    const double was = h.base.DistanceTo(h.tip);
    drag(0, h.tip);
    drag(1, h.base + 1.5 * was * h.dir);
    drag(2, h.base + 2.0 * was * h.dir);
    const auto h2 = *r.run.prompt().dragHandle;
    CHECK(h2.base.DistanceTo(h2.tip) > 1.8 * was && h2.base.DistanceTo(h2.tip) < 2.1 * was);
    r.run.typed("");
    CHECK(!r.made("Line").empty());
    CHECK(!r.doc.find(id)->hidden);  // lines: the object stays

    // Open edges, and a curve picked with the object.
    Run q;
    const auto p = q.add(plate(200, 100));
    const auto c = q.doc.add(ON_LineCurve(ON_3dPoint(20, 50, 0), ON_3dPoint(180, 50, 0)));
    q.doc.select(c);
    q.doc.select(p);
    q.run.typed("EqualDistance");
    for (const char* w : {"Output=Lines", "Count=5", ""}) q.run.typed(w);
    CHECK(q.made("Line").size() >= 4);
    Run e;
    e.on(e.add(plate(200, 100)), {"Output=Lines", "Edges=Yes", "Spacing=10", ""});
    CHECK(e.made("Line").size() == 4);  // rectangles 10, 20, 30, 40 in from the sides
    // Nothing to start from, and a closed object with Edges: it says so and waits.
    Run n;
    n.on(n.add(ball(10)), {"Edges=Yes", ""});
    CHECK(n.run.active());
}

// What each output makes is a valid object on a body with sharp edges and on a curved one.
TEST(equal_distance_6_valid_results)
{
    for (const auto& g : {box(100), ball(50)})
        for (auto out : {EqualDistanceOutput::Strips, EqualDistanceOutput::Relief})
            for (auto profile : {EqualDistanceProfile::Square, EqualDistanceProfile::Round})
                for (double height : {2.0, -2.0}) {
                    const auto b = equalDistanceBase(g, 10);
                    EqualDistanceStarts s;
                    s.starts = {{ON_3dPoint(0, 0, 50)}, {ON_3dPoint(50, 0, 0)}};
                    const auto f = equalDistanceField(b, s, 0);
                    EqualDistanceOptions o;
                    o.spacing = 10, o.output = out, o.profile = profile, o.height = height, o.thickness = out == EqualDistanceOutput::Strips ? 1 : 0;
                    if (out == EqualDistanceOutput::Relief) CHECK(equalDistanceRelief(f, o).IsValid());
                    else
                        for (const auto& x : equalDistanceStrips(f, o)) CHECK(x.mesh.IsValid());
                }
}

// Lines that cross a flat triangle (P, Q, R on one line) cut two of its sides at the same place: every strip is still
// valid and none of the surface is missing.
TEST(equal_distance_7_lines_through_a_flat_triangle)
{
    EqualDistanceField f;
    f.mesh.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(1, -1, 0), ON_3dPoint(1, 1, 0)};
    f.mesh.t = {{0, 1, 2}, {0, 3, 2}, {0, 1, 4}, {1, 2, 4}};
    std::swap(f.mesh.t[0][1], f.mesh.t[0][2]);
    for (const auto& p : f.mesh.v) f.distance.push_back(p.x), f.normal.push_back(ON_3dVector::ZAxis);
    f.farthest = 2;
    for (double thickness : {0.0, 0.1}) {
        EqualDistanceOptions o;
        o.spacing = 0.8, o.thickness = thickness;
        const auto strips = equalDistanceStrips(f, o);
        CHECK(strips.size() == 3);
        double area = 0;
        for (const auto& x : strips) {
            CHECK(x.mesh.IsValid());
            area += areaOf(x.mesh);
            bool oriented = false, open = true;
            if (thickness > 0) CHECK(x.mesh.IsManifold(true, &oriented, &open) && oriented && !open);
        }
        if (thickness == 0) CHECK(std::abs(area - 2) < 1e-9);
    }
    for (auto profile : {EqualDistanceProfile::Square, EqualDistanceProfile::Round}) {
        EqualDistanceOptions o;
        o.spacing = 0.8, o.output = EqualDistanceOutput::Relief, o.profile = profile, o.height = 0.1;
        CHECK(equalDistanceRelief(f, o).IsValid());
    }
}
