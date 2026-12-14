// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FlatPanels (docs/commands/flat_panels.md): the grid on each kind of object, the few shapes, the gaps; then the command.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <set>

#include <unistd.h>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/FlatPanelFrame.h"
#include "core/FlatPanels.h"
#include "core/GenRecord.h"
#include "core/SubD.h"
#include "testing.h"

namespace {

using namespace dn;

std::shared_ptr<const ON_Geometry> plate(double a, double b)
{
    auto p = std::make_shared<ON_PlaneSurface>(ON_Plane::World_xy);
    p->SetExtents(0, ON_Interval(0, a), true);
    p->SetExtents(1, ON_Interval(0, b), true);
    return p;
}
// A rolling bicubic surface about 200 x 140.
std::shared_ptr<const ON_Geometry> rolling(double k = 1)
{
    const double z[4][4] = {{0, 45, 10, 50}, {35, -10, 50, 5}, {20, 30, 60, 10}, {5, 50, 0, 40}};
    auto s = std::make_shared<ON_NurbsSurface>(3, false, 4, 4, 4, 4);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) s->SetCV(i, j, ON_3dPoint(k * (i * 66.0 - 100), k * (j * 46.0 - 70), k * z[j][i]));
    s->MakeClampedUniformKnotVector(0);
    s->MakeClampedUniformKnotVector(1);
    return s;
}
std::shared_ptr<const ON_Geometry> box(double a, double b, double c)
{
    ON_3dPoint p[8];
    for (int i = 0; i < 8; ++i) p[i] = ON_3dPoint(((i + 1) / 2) % 2 ? a : 0, (i / 2) % 2 ? b : 0, i > 3 ? c : 0);
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(p));
}
double msSince(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

// What must hold whatever the object: every panel exactly its type's piece, flat, facing out; the numbers add up.
FlatPanelResult made(const char* name, const std::shared_ptr<const ON_Geometry>& g, const FlatPanelOptions& o)
{
    auto t = std::chrono::steady_clock::now();
    std::string why;
    const FlatPanelBase b = flatPanelBase(g, 0.001, &why);
    const double t0 = msSince(t);
    CHECK(!b.empty());
    t = std::chrono::steady_clock::now();
    const FlatPanelResult r = flatPanels(b, o);
    std::printf("  %-10s %zu patches, %zu panels of %zu types, %zu edge pieces; side %.2f gap %.3f: %.3f / %.3f / %.3f, %d of %d tight, step %.3f, off %.3f, left out %d (%.0f + %.0f ms) %s\n",
                name, b.patches.size(), r.panels.size(), r.types.size(), r.pieces.size(), r.size, r.gap, r.gapLeast, r.gapMiddle, r.gapMost, r.tight, r.joints,
                r.stepMost, r.offMost, r.leftOut, t0, msSince(t), r.error.c_str());
    CHECK(r.error.empty());
    CHECK(int(r.types.size()) <= o.types);
    size_t all = 0;
    for (const auto& x : r.types) all += size_t(x.count);
    CHECK(all == r.panels.size());
    double worst = 0;
    for (const FlatPanel& p : r.panels) {
        const auto& q = r.types[size_t(p.type)].outline;
        for (size_t i = 0; i < 4; ++i)
            for (size_t j = i + 1; j < 4; ++j) worst = std::max(worst, std::abs(p.corner[i].DistanceTo(p.corner[j]) - q[i].DistanceTo(q[j])));
        const ON_3dVector n = ON_CrossProduct(p.corner[2] - p.corner[0], p.corner[3] - p.corner[1]);
        if (!(n * p.normal > 0)) worst = 1e9;
    }
    CHECK(worst < 1e-9 * b.diagonal);
    return r;
}

}  // namespace

// A flat plate is one shape, its gaps all the same.
TEST(flat_panels_1_plate)
{
    FlatPanelOptions o;
    o.size = 10, o.gap = 0.5, o.types = 8;
    const auto r = made("plate", plate(200, 100), o);
    CHECK(r.u == 20 && r.v == 10 && r.panels.size() == 200 && r.types.size() == 1);
    CHECK(r.joints == 20 * 9 + 19 * 10 && r.tight == 0);
    CHECK(std::abs(r.gapLeast - 0.68) < 1e-6 && std::abs(r.gapMost - 0.68) < 1e-6);
    CHECK(r.stepMost < 1e-9);
    o.u = 7, o.v = 3;
    const auto s = made("7 x 3", plate(200, 100), o);
    CHECK(s.u == 7 && s.v == 3 && s.panels.size() == 21 && s.types.size() == 1);
    const auto b = flatPanelBrep(s.panels[0], 2);
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && std::abs(b->BoundingBox().m_max.z) < 1e-9 && std::abs(b->BoundingBox().m_min.z + 2) < 1e-9);
}

// More shapes fit a rolling surface better; the sizes may be in metres.
TEST(flat_panels_2_rolling)
{
    for (double k : {1.0, 0.001}) {
        FlatPanelOptions o;
        double last = 1e9;
        for (int n : {1, 4, 16, 64}) {
            o.types = n;
            const auto r = made("rolling", rolling(k), o);
            CHECK(int(r.types.size()) == n && r.panels.size() > 200);
            CHECK(r.gapMost < last * 1.1);
            last = r.gapMost;
            if (n >= 4) CHECK(r.tight == 0);
        }
    }
}

// SubDs (a box, its faces larger and smaller than a panel), a ball, a tube, a box.
TEST(flat_panels_3_objects)
{
    FlatPanelOptions o;
    const std::unique_ptr<ON_Brep> b(ON_Brep::New(static_cast<const ON_Brep&>(*box(100, 80, 60))));
    auto r = made("box", box(100, 80, 60), [&] { o.size = 10; return o; }());
    CHECK(r.panels.size() == 2 * (80 + 60 + 48) && r.types.size() == 1 && r.pieces.empty());
    CHECK(r.joints == 2 * int(r.panels.size()) && r.tight == 0);  // the edges' joints too
    ON_Mesh net;
    ON_3dPoint c[8];
    for (int i = 0; i < 8; ++i) c[i] = ON_3dPoint(((i + 1) / 2) % 2 ? 100 : 0, (i / 2) % 2 ? 80 : 0, i > 3 ? 60 : 0);
    const int f[6][4] = {{3, 2, 1, 0}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (int i = 0; i < 8; ++i) net.SetVertex(i, c[i]);
    for (int i = 0; i < 6; ++i) net.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    std::shared_ptr<ON_SubD> s(subdFromMesh(net, false).release());
    CHECK(s);
    o.size = 8;
    r = made("SubD box", s, o);
    CHECK(r.joints == 2 * int(r.panels.size()) && r.pieces.empty());
    for (const auto& p : r.panels) CHECK(p.normal * (0.25 * (p.corner[0] + p.corner[1] + p.corner[2] + p.corner[3]) - ON_3dPoint(50, 40, 30)) > 0);
    // The same net cut finer: its quads (about 3) are gathered, so panels of 8 still come out.
    s->GlobalSubdivide(4);
    ON_SubD fine(*s);
    const FlatPanelBase bf = flatPanelBase(std::make_shared<ON_SubD>(fine), 0.001);
    CHECK(bf.patches.size() == 6);
    const std::shared_ptr<const ON_Geometry> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 50)));
    o.size = 8;
    r = made("ball", ball, o);
    CHECK(!r.pieces.empty());  // three-sided at the poles
    for (const auto& p : r.panels) CHECK(p.normal * ON_3dVector(p.corner[0]) > 0);
    for (const auto& p : r.pieces) CHECK(p.loops[0].size() == 3 && p.plane.zaxis * ON_3dVector(p.plane.origin) > 0);
    const std::shared_ptr<const ON_Geometry> tube(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_3dPoint::Origin, 40), 100), false, false));
    r = made("tube", tube, o);
    CHECK(r.types.size() == 1 && r.pieces.empty() && r.gapMost - r.gapLeast < 0.05);
}

// Trimmed faces: whole panels inside, flat pieces of their own along the edge and round a hole.
TEST(flat_panels_4_trimmed)
{
    FlatPanelOptions o;
    o.size = 10, o.gap = 0.4;
    ON_Circle c(ON_3dPoint::Origin, 50);
    ON_ArcCurve arc(c);
    std::shared_ptr<ON_Brep> disc(ON_BrepTrimmedPlane(ON_Plane::World_xy, arc));
    auto r = made("disc", disc, o);
    double area = 0;
    for (const auto& p : r.pieces) {
        area += p.area;
        const auto b = flatPanelBrep(p, 1, 0.001);
        CHECK(b && b->IsValid() && b->IsSolid());
    }
    for (const auto& t : r.types) area += t.count * t.area;
    CHECK(r.types.size() == 1 && r.pieces.size() > 10);
    CHECK(area < ON_PI * 2500 && area > 0.85 * ON_PI * 2500);
    for (const auto& p : r.panels)
        for (const auto& q : p.corner) CHECK(q.DistanceTo(ON_3dPoint::Origin) < 50);
    // A plate with a round hole.
    std::shared_ptr<ON_Brep> holed(ON_Surface::Cast(plate(100, 100).get())->BrepForm());
    ON_SimpleArray<ON_Curve*> loop;
    auto* h = new ON_ArcCurve(ON_Circle(ON_3dPoint(50, 50, 0), 18));
    h->Reverse();
    loop.Append(h);
    holed->NewPlanarFaceLoop(0, ON_BrepLoop::inner, loop, false);
    r = made("holed", holed, o);
    for (const auto& p : r.panels)
        for (const auto& q : p.corner) CHECK(q.DistanceTo(ON_3dPoint(50, 50, 0)) > 18);
    CHECK(r.panels.size() > 70 && r.panels.size() < 92 && r.pieces.size() >= 12);
}

namespace {

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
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
        if (args.empty()) run.typed("FlatPanels");
        else run.start("FlatPanels", args);
        for (const auto& w : words) run.typed(w);
    }
    std::vector<dn::ObjectId> made(const char* prefix) const
    {
        std::vector<dn::ObjectId> out;
        for (const auto& o : doc.objects())
            if (o.name.rfind(prefix, 0) == 0) out.push_back(o.id);
        return out;
    }
    std::string option(const char* n) const
    {
        for (const auto& o : run.prompt().options)
            if (o.name == n) return o.value;
        return "-";
    }
};
const std::vector<std::string> kPlain = {"Types=8", "ColorBy=Type", "List=Yes", "KeepObject=No"};
std::vector<std::string> with(std::vector<std::string> more)
{
    more.insert(more.begin(), kPlain.begin(), kPlain.end());
    return more;
}

}  // namespace

// Made, opened again, undone, cancelled, moved and made again, saved and read.
TEST(flat_panels_5_command_and_editing_again)
{
    Run r;
    const auto id = r.add(rolling());
    r.on(id, with({"UCount=20", "VCount=12", "Gap=0.5", "Thickness=0.4"}));
    CHECK(r.run.active() && r.run.prompt().panel != nullptr);
    CHECK(r.option("UCount") == "20" && r.option("VCount") == "12" && r.option("Gap") == "0.5");
    CHECK(r.run.preview(ON_3dPoint::UnsetPoint).meshes.size() == 8);
    CHECK(r.doc.find(id)->hidden);
    r.run.typed("");
    CHECK(!r.run.active() && r.doc.find(id)->hidden);
    const auto panels = r.made("T0");
    CHECK(panels.size() == 240 && r.made("List T").size() == 24 && r.made("Panel list").size() == 1);
    if (panels.empty()) return;
    std::set<unsigned> colors;
    for (auto p : panels) {
        const auto* o = r.doc.find(p);
        colors.insert(unsigned(o->color));
        CHECK(o->groups.size() == 1 && o->userStrings.size() == 4 && o->userStrings[0].second == o->name.substr(0, 3));
        const auto* b = ON_Brep::Cast(o->geometry.get());
        CHECK(b && b->IsSolid());
    }
    CHECK(colors.size() == 8);

    r.on(0, {}, std::to_string(panels[3]));
    CHECK(r.run.active() && r.option("UCount") == "20" && r.option("Types") == "8" && r.option("Thickness") == "0.4");
    for (const char* w : {"Types=3", "Thickness=0", "List=No", "ColorBy=Gap", ""}) r.run.typed(w);
    CHECK(r.made("T0").size() == 240 && r.made("List").empty() && r.made("T04").empty() && !r.made("T03").empty());
    CHECK(r.doc.find(panels[0]) == nullptr);
    r.doc.undo();
    CHECK(r.made("T08").size() > 0 && r.made("List T").size() == 24);

    r.on(0, {"Types=2"}, std::to_string(panels[0]));
    r.run.input(dn::Input::escape());
    for (auto p : r.made("T0")) CHECK(!r.doc.find(p)->hidden);
    CHECK(r.made("T0").size() == 240 && r.doc.find(id)->hidden);

    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 300);
    r.doc.beginUndo("Move");
    for (auto p : panels) {
        std::unique_ptr<ON_Geometry> g(r.doc.find(p)->geometry->Duplicate());
        g->Transform(up);
        r.doc.replace(p, *g, &up);
    }
    r.doc.endUndo();
    r.on(panels[0], {"Size=20", "List=No", ""});
    const auto larger = r.made("T0");
    CHECK(!larger.empty() && larger.size() < 100);
    for (auto p : larger) CHECK(r.doc.find(p)->geometry->BoundingBox().m_min.z > 250);

    const std::string file = (std::filesystem::temp_directory_path() / ("flatp_" + std::to_string(::getpid()) + ".3dm")).string();
    CHECK(dn::write3dm(r.doc, file));
    Run q;
    CHECK(dn::read3dm(q.doc, file));
    std::filesystem::remove(file);
    const auto back = q.made("T0");
    CHECK(back.size() == larger.size());
    if (back.empty()) return;
    q.on(0, {}, std::to_string(back[0]));
    CHECK(q.run.active() && q.option("Size") == "20");
    q.run.input(dn::Input::escape());

    // Nothing chosen; counts on an object of several faces; a gap too wide: it says so and waits.
    Run n;
    n.on(n.add(box(100, 80, 60)), with({"Size=10"}));
    CHECK(n.option("UCount") == "-");
    n.run.typed("Gap=30");
    n.run.typed("");
    CHECK(n.run.active());
    n.run.typed("Gap=0.5");
    n.run.typed("");
    CHECK(n.made("T01").size() == 376);
}

namespace {
double volumeOf(const ON_Mesh& m)
{
    double v = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dVector a = m.Vertex(f.vi[0]) - ON_3dPoint::Origin;
        for (int k = 1; k < (f.IsQuad() ? 3 : 2); ++k) v += a * ON_CrossProduct(m.Vertex(f.vi[k]) - ON_3dPoint::Origin, m.Vertex(f.vi[k + 1]) - ON_3dPoint::Origin) / 6;
    }
    return v;
}
}  // namespace

// The frame, the cover strips and the fixings: closed, as wide as they say all along, reaching every panel.
TEST(flat_panels_6_frame)
{
    struct Case {
        const char* name;
        std::shared_ptr<const ON_Geometry> g;
        double size, gap;
    };
    auto holed = [] {  // a plate with a round opening
        std::shared_ptr<const ON_Geometry> g = plate(100, 80);
        auto b = std::make_shared<ON_Brep>();
        auto srf = std::make_unique<ON_PlaneSurface>(*ON_PlaneSurface::Cast(g.get()));
        ON_Surface* raw = srf.release();
        b->Create(raw);
        ON_SimpleArray<ON_Curve*> loop;
        loop.Append(new ON_ArcCurve(ON_Circle(ON_Plane::World_xy, ON_3dPoint(50, 40, 0), 17)));
        loop[0]->Reverse();
        b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, loop, false);
        b->SetTrimIsoFlags();
        return std::shared_ptr<const ON_Geometry>(b);
    };
    for (const Case& c : {Case{"plate", plate(100, 80), 10, 0.5}, Case{"rolling", rolling(), 12, 0.5}, Case{"box", box(100, 80, 60), 20, 0.8}, Case{"holed", holed(), 10, 0.5}, Case{"metres", rolling(0.01), 0.12, 0.005}}) {
        FlatPanelOptions o;
        o.size = c.size, o.gap = c.gap, o.types = 12, o.thickness = (std::string(c.name) == "box" ? 0.02 : 0.04) * c.size;  // square-edged panels thicker than that meet at the box's folds
        const FlatPanelBase b = flatPanelBase(c.g, 1e-5 * c.size);
        const FlatPanelResult r = flatPanels(b, o);
        FlatFrameOptions f;
        f.frame = f.covers = f.fixings = true;
        const auto t = std::chrono::steady_clock::now();
        const FlatFrameResult x = flatFrame(r, o, f);
        std::printf("  %-8s %zu panels, %zu pieces: frame %.4g (needs %.4g, least %.4g) strips %.4g (%.4g, %.4g); %d bare, %d left out, %d pads, %d clips, %d missing (%.1f ms)\n", c.name, r.panels.size(),
                    r.pieces.size(), x.frameWidth, x.frameNeeds, x.frameLeast, x.coverWidth, x.coverNeeds, x.coverLeast, x.bare, x.leftOut, x.pads, x.clips, x.missing, msSince(t));
        CHECK(x.frame && x.covers && x.fixings);
        if (!x.frame || !x.covers || !x.fixings) continue;
        for (const auto& m : {x.frame, x.covers, x.fixings}) {
            CHECK(m->IsValid() && m->IsClosed() && volumeOf(*m) > 0);
            int bad = 0;  // edges not between two faces running opposite ways
            const ON_MeshTopology& top = m->Topology();
            for (int i = 0; i < top.TopEdgeCount(); ++i) bad += top.m_tope[i].m_topf_count % 2;
            CHECK(bad == 0);
        }
        CHECK(x.bare == 0 && x.leftOut == 0);
        std::printf("           strips %.4g to %.4g, frame %.4g to %.4g\n", x.coverThin, x.coverWide, x.frameThin, x.frameWide);
        CHECK(x.coverThin > 0.98 * x.coverWidth && x.coverWide < 1.02 * x.coverWidth);
        CHECK(x.frameThin > 0.98 * x.frameWidth && x.frameWide < 1.02 * x.frameWidth);
        CHECK(x.pads >= int(r.panels.size()) * 4 && x.clips > 0 && x.missing == 0);
        CHECK(x.frameWidth >= x.frameLeast - 1e-9 && x.coverWidth >= x.coverLeast - 1e-9);
        // Nothing through a panel: the fixings' corners stay off the panels' insides.
        int through = 0;
        for (int i = 0; i < x.fixings->VertexCount(); ++i) {
            const ON_3dPoint q = x.fixings->Vertex(i);
            for (const FlatPanel& p : r.panels) {
                const double h = (q - p.corner[0]) * p.normal;
                if (h > -1e-6 * c.size || h < -o.thickness + 1e-6 * c.size) continue;
                bool in = true;
                for (size_t k = 0; k < 4 && in; ++k) in = ON_CrossProduct(p.normal, p.corner[(k + 1) % 4] - p.corner[k]) * (q - p.corner[k]) > 1e-6 * c.size * c.size;
                through += in;
            }
        }
        CHECK(through == 0);
        // Nor the panels through the strips or the frame: a strip's corner over a panel is above its face, the frame's below its back.
        int pierced = 0;
        for (const auto& [m, side] : {std::pair(x.covers, 1), std::pair(x.frame, -1)})
            for (int i = 0; i < m->VertexCount(); ++i) {
                const ON_3dPoint q = m->Vertex(i);
                for (const FlatPanel& p : r.panels) {
                    const double h = (q - p.corner[0]) * p.normal;
                    if (std::fabs(h) > 0.2 * c.size) continue;
                    bool in = true;
                    for (size_t k = 0; k < 4 && in; ++k) in = ON_CrossProduct(p.normal, p.corner[(k + 1) % 4] - p.corner[k]) * (q - p.corner[k]) > 1e-6 * c.size * c.size;
                    if (in && (side > 0 ? h < -1e-6 * c.size && h > -o.thickness : h > -o.thickness + 1e-6 * c.size && h < 0)) ++pierced;
                }
            }
        CHECK(pierced == 0);
        // A plain plate: the frame's volume is worked out by hand: its bars' area (less the crossings twice) by its depth.
        if (std::string(c.name) == "plate") {
            const double w = x.frameWidth;
            const double across = 8 * (10 - w) + 2 * (10 - 1.5 * w), up = 6 * (10 - w) + 2 * (10 - 1.5 * w);  // the border as wide as the rest
            const double open = across * up, want = (100 * 80 - open) * x.frameDepth;
            CHECK(std::fabs(volumeOf(*x.frame) - want) < 1e-6 * want);
        }
        // The lining: from every opening's side straight down to the panel's face, and no farther; without it the strips stay off.
        FlatFrameOptions open = f;
        open.lining = false;
        const FlatFrameResult bareStrips = flatFrame(r, o, open);
        auto onFace = [&](const ON_Mesh& m) {
            int touching = 0;
            for (const FlatPanel& p : r.panels) {
                bool any = false;
                for (int i = 0; i < m.VertexCount() && !any; ++i) any = std::fabs((m.Vertex(i) - p.corner[0]) * p.normal) < 1e-5 * c.size && m.Vertex(i).DistanceTo(p.corner[0]) < c.size;
                touching += any;
            }
            return touching;
        };
        CHECK(onFace(*x.covers) == int(r.panels.size()));
        if (std::string(c.name) == "plate") CHECK(onFace(*bareStrips.covers) == 0 && volumeOf(*bareStrips.covers) < volumeOf(*x.covers));
        CHECK(bareStrips.covers->IsClosed() && std::fabs(bareStrips.coverWidth - x.coverWidth) < 1e-12);
        // The border: closed all round where nothing lies beyond; a closed box has none.
        FlatFrameOptions noEdge = f;
        noEdge.edge = false;
        const FlatFrameResult openEdge = flatFrame(r, o, noEdge);
        const double wall = volumeOf(*x.covers) - volumeOf(*openEdge.covers);
        CHECK(openEdge.covers->IsClosed());
        if (std::string(c.name) == "box") CHECK(std::fabs(wall) < 1e-9);
        else CHECK(wall > 0);
        if (std::string(c.name) == "plate") {
            const double e = x.edgeThick, high = 2 * x.standoff + o.thickness + 0.3 * x.coverDepth;
            CHECK(x.edgeOut == 0);
            CHECK(std::fabs(wall - (100 * 80 - (100 - 2 * e) * (80 - 2 * e)) * high) < 1e-6 * wall);
        }
        if (std::string(c.name) == "holed") {  // the cut edge too, without a break
            const double high = 2 * x.standoff + o.thickness + 0.3 * x.coverDepth, round = 2 * 3.14159265358979 * 17;
            CHECK(std::fabs(wall / (x.edgeThick * high) - (360 + round)) < 0.02 * round);
        }
        if (std::string(c.name) == "rolling") {
            std::printf("           edge %.4g thick, %.4g out\n", x.edgeThick, x.edgeOut);
            CHECK(x.edgeOut < 0.1 * c.size);
            FlatPanelOptions one = o;  // one shape on a twisted border: its panels stand out past the edge, and the wall goes round them
            one.types = 1, one.gap = 0.1;
            const FlatFrameResult y = flatFrame(flatPanels(b, one), one, f);
            std::printf("           one type: edge %.4g thick, %.4g out\n", y.edgeThick, y.edgeOut);
            CHECK(y.edgeOut > 0 && y.edgeOut < 0.15 * c.size && y.covers->IsClosed());
        }
        FlatFrameOptions set = f;
        set.coverWidth = 0.3 * c.gap;
        const FlatFrameResult less = flatFrame(r, o, set);
        CHECK(less.bare > 0 && less.coverBare.size() == size_t(less.bare) && less.frameBare.empty());
        CHECK(x.coverBare.empty() && x.frameBare.empty());
    }
}

TEST(flat_panels_7_recommended)
{
    const FlatPanelBase b = flatPanelBase(rolling(), 0.001);
    FlatPanelOptions o;
    o.u = 20, o.v = 12;
    int tried = 0;
    const auto t = std::chrono::steady_clock::now();
    const auto plans = flatPanelPlans(b, o, 0.5, {}, &tried);
    std::printf("  %d tried in %.0f ms\n", tried, msSince(t));
    for (const auto& x : plans)
        std::printf("  %-16s %d types, %d panels of %.2f, %d tight, frame %.2f, strips %.2f, cost %.3f%s\n", x.name.c_str(), x.types, x.panels, x.size, x.tight, x.frameWidth, x.coverWidth, x.cost, x.passes ? "" : " (fails)");
    CHECK(tried > 8 && plans.size() == 3);
    if (plans.size() != 3) return;
    for (const auto& x : plans) {
        CHECK(x.passes && x.tight == 0);
        CHECK(plans[0].cost <= x.cost && plans[1].types <= x.types && plans[2].frameWidth + plans[2].coverWidth <= x.frameWidth + x.coverWidth);
    }
    // A flat plate needs one type, whatever is tried.
    const auto flat = flatPanelPlans(flatPanelBase(plate(100, 80), 0.001), o, 0.5, {});
    CHECK(!flat.empty() && flat[0].types == 1 && flat[0].passes);
}

TEST(flat_panels_8_frame_command)
{
    Run r;
    const auto id = r.add(rolling());
    r.on(id, with({"UCount=16", "VCount=10", "Gap=0.5", "Thickness=0.4", "List=No", "Frame=Yes", "CoverStrips=Yes", "Fixings=Yes"}));
    CHECK(r.option("Frame") == "Yes" && r.option("FrameWidth") != "-" && r.option("StripWidth") != "Auto" && r.option("Plan") == "-");
    const auto says = [&](const char* w) { return r.run.prompt().panel && r.run.prompt().panel->hint.find(w) != std::string::npos; };
    CHECK(says("automatic") && r.option("AutoWidths") == "-");
    r.run.typed("StripWidth=0.4");
    CHECK(says("NOT enough") && says("At least") && r.option("AutoWidths") != "-");
    r.run.typed("AutoWidths");
    CHECK(!says("NOT enough") && r.option("AutoWidths") == "-");
    const auto faces = [&] {
        size_t n = 0;
        for (const auto& m : r.run.preview(ON_3dPoint::UnsetPoint).meshes) n += m.mesh->faces.size();
        return n;
    };
    CHECK(r.option("Lining") == "Yes" && r.option("EdgeBand") == "Yes");
    const size_t edged = faces();
    r.run.typed("EdgeBand=No");
    CHECK(faces() < edged);
    r.run.typed("EdgeBand=Yes");
    const size_t lined = faces();
    r.run.typed("Lining=No");
    CHECK(r.option("Lining") == "No" && faces() < lined);
    r.run.typed("FrameWidth=3");
    r.run.typed("");
    CHECK(!r.run.active());
    for (const char* n : {"Frame", "Cover strips", "Fixings"}) {
        const auto m = r.made(n);
        CHECK(m.size() == 1);
        if (m.size() == 1) CHECK(ON_Mesh::Cast(r.doc.find(m[0])->geometry.get()) && r.doc.find(m[0])->groups == r.doc.find(r.made("T0")[0])->groups);
    }
    // Opened again from the frame: everything is there; the recommended plans; without a frame.
    r.on(0, {}, std::to_string(r.made("Frame")[0]));
    CHECK(r.run.active() && r.option("FrameWidth") == "3" && r.option("Fixings") == "Yes" && r.option("Types") == "8" && r.option("Lining") == "No");
    r.run.typed("Lining=Yes");
    r.run.typed("Recommend");
    CHECK(r.option("Plan") == "Best");
    r.run.typed("Plan=FewestTypes");
    const std::string few = r.option("Types");
    CHECK(r.option("Plan") == "FewestTypes" && r.option("Gap") == "0.5");
    r.run.typed("Types=20");
    CHECK(r.option("Plan") == "Own" && r.option("Types") == "20" && few != "20");
    r.run.typed("Frame=No");
    CHECK(r.option("FrameWidth") == "-" && r.option("Fixings") == "-");
    r.run.typed("");
    CHECK(r.made("Frame").empty() && r.made("Fixings").empty() && r.made("Cover strips").size() == 1);
    // The next object starts from the same switches; the rest of the tests without them.
    Run q;
    q.on(q.add(plate(100, 80)), with({"Size=10", "CoverStrips=No", "Frame=No", "Fixings=No"}));
    q.run.typed("");
    CHECK(q.made("Frame").empty() && q.made("Cover").empty());
}
