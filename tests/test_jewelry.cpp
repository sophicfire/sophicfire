// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Jewelry tools (docs/commands/jewelry.md, section 5): one test per acceptance row, and a few more.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/History.h"
#include "core/Jewelry.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::vector<dn::ObjectId> gemsIn(const dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    for (const auto& o : doc.objects())
        if (o.geometry && dn::gemOf(*o.geometry)) ids.push_back(o.id);
    return ids;
}

bool circleOf(const ON_Geometry* g, ON_Circle& out)
{
    const auto* c = ON_Curve::Cast(g);
    ON_Arc arc;
    if (!c || !c->IsArc(nullptr, &arc, 1e-9) || !arc.IsCircle()) return false;
    out = ON_Circle(arc.Plane(), arc.Radius());
    return true;
}
double degreesBetween(ON_3dVector a, ON_3dVector b)
{
    a.Unitize();
    b.Unitize();
    return std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI;
}

const ON_Brep* brepOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
}

bool allFacesPlanar(const ON_Brep& b)
{
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const ON_Surface* s = b.m_F[i].SurfaceOf();
        ON_Plane pl;
        if (!s || !s->IsPlanar(&pl, 1e-9)) return false;
    }
    return true;
}

// Per angle round the ring (degrees, 0..359): the shank's extent along the finger and out from the inner circle,
// from points sampled densely on its faces.
struct Extent {
    double alongMin = 1e9, alongMax = -1e9, outMin = 1e9, outMax = -1e9;
};
std::vector<Extent> shankExtents(const ON_Brep& b, const ON_Circle& inner)
{
    std::vector<Extent> e(360);
    const ON_Plane& pl = inner.Plane();
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_Surface* s = b.m_F[f].SurfaceOf();
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        for (int i = 0; i <= 400; ++i)
            for (int j = 0; j <= 400; ++j) {
                const ON_3dPoint p = s->PointAt(du.ParameterAt(i / 400.0), dv.ParameterAt(j / 400.0));
                const ON_3dVector d = p - pl.origin;
                const double x = d * pl.xaxis, y = d * pl.yaxis, z = d * pl.zaxis;
                double a = std::atan2(y, x) * 180 / ON_PI;
                if (a < 0) a += 360;
                Extent& x0 = e[size_t(std::min(359, int(a)))];
                const double out = std::hypot(x, y) - inner.Radius();
                x0.alongMin = std::min(x0.alongMin, z), x0.alongMax = std::max(x0.alongMax, z);
                x0.outMin = std::min(x0.outMin, out), x0.outMax = std::max(x0.outMax, out);
            }
    }
    return e;
}

// A US 7 ring circle in the XZ plane (finger along Y, top along Z) and a D shank round it.
struct Ring {
    dn::ObjectId circle = 0, shank = 0;
    ON_Circle inner;
};
Ring makeRing(dn::Document& doc, dn::CommandRunner& run)
{
    Ring r;
    run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)));  // Front
    run.typed("RingSize");
    run.typed("Standard=US");
    run.typed("Size=7");
    run.input(dn::Input::picked(P(0, 0, 0)));
    r.circle = doc.objects().back().id;
    doc.setSelection({r.circle});
    run.typed("RingShank");
    run.typed("Profile=D");
    run.typed("Width=3");
    run.typed("Thickness=1.8");
    run.typed("TopWidth=Same");
    run.typed("TopThickness=Same");
    run.input(dn::Input::enter());
    r.shank = doc.objects().back().id;
    const ON_Geometry* c = doc.find(r.circle)->geometry.get();
    circleOf(c, r.inner);
    if (const auto* a = ON_ArcCurve::Cast(c)) r.inner = ON_Circle(a->m_arc.Plane(), a->m_arc.Radius());
    return r;
}

double girdleGap(const dn::GemInfo& a, const dn::GemInfo& b)
{
    // The nearest two points of the girdles' outlines (mid girdle), in 3D.
    auto outline = [](const dn::GemInfo& g) {
        std::vector<ON_3dPoint> pts;
        const auto o = dn::gemOutline(g.spec);
        for (size_t i = 0; i < o.size(); ++i)
            for (int k = 0; k < 8; ++k) {
                const ON_2dPoint q = o[i] + (o[(i + 1) % o.size()] - o[i]) * (k / 8.0);
                pts.push_back(g.frame.PointAt(q.x * g.scale, q.y * g.scale));
            }
        return pts;
    };
    const auto pa = outline(a), pb = outline(b);
    double best = 1e9;
    for (const auto& p : pa)
        for (const auto& q : pb) best = std::min(best, p.DistanceTo(q));
    return best;
}

}  // namespace

// Row 1: RingSize US 7 -> a circle 17.35 mm or so across (as the table says), named "US 7".
TEST(jewelry_1_ring_size_us7)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("RingSize");
    run.typed("Standard=US");
    run.typed("Size=7");
    run.input(dn::Input::picked(P(5, 5)));
    CHECK(!run.active());
    CHECK(doc.objects().size() == 1);
    const dn::Object& o = doc.objects()[0];
    ON_Circle c;
    CHECK(circleOf(o.geometry.get(), c));
    const auto entry = dn::ringSize("US", "7");
    CHECK(entry && std::abs(entry->diameter - 17.32) < 0.01);
    CHECK(std::abs(2 * c.Radius() - entry->diameter) < 1e-9);
    CHECK(std::abs(2 * c.Radius() - 17.35) < 0.1);
    CHECK(c.Center().DistanceTo(P(5, 5)) < 1e-9);
    CHECK(o.name == "US 7");
    CHECK(said.find("US 7: inside diameter 17.32 mm") != std::string::npos);
    // The other tables, and a size typed bare.
    CHECK(dn::ringSize("EU", "54") && std::abs(dn::ringSize("EU", "54")->diameter - 54 / ON_PI) < 0.01);
    CHECK(dn::ringSize("UK", "N") && std::abs(dn::ringSize("UK", "n")->circumference - 54.05) < 0.01);
    CHECK(dn::ringSize("UK", "N 1/2") && dn::ringSize("UK", "N 1/2")->size == "N1/2");
    CHECK(dn::ringSize("JP", "14") && std::abs(dn::ringSize("JP", "14")->diameter - 17.33) < 0.01);
    CHECK(dn::ringSize("HK", "14") && dn::ringSize("CN", "14"));
    CHECK(dn::ringSize("US", "7 1/2") && dn::ringSize("US", "7 1/2")->size == "7.5");
    CHECK(!dn::ringSize("US", "40"));
    for (const char* id : {"US", "EU", "UK", "JP", "HK", "CN"}) CHECK(dn::ringSizeStandard(id) && !dn::ringSizeStandard(id)->sizes.empty());
    run.typed("RingSize");
    run.typed("Standard=EU");
    run.typed("56");
    run.input(dn::Input::picked(P(40, 0)));
    CHECK(doc.objects().size() == 2 && doc.objects()[1].name == "EU 56");
    // Diameter typed instead of a size.
    run.typed("RingSize");
    run.typed("Diameter=18.5");
    run.input(dn::Input::picked(P(80, 0)));
    CHECK(doc.objects().size() == 3 && doc.objects()[2].name.find("18.5 mm") != std::string::npos);
    // A selected ring circle resized in place (same id).
    const dn::ObjectId first = doc.objects()[0].id;
    doc.setSelection({first});
    run.typed("RingSize");
    run.typed("Standard=US");
    run.typed("8");
    CHECK(!run.active());
    ON_Circle c8;
    CHECK(circleOf(doc.find(first)->geometry.get(), c8));
    CHECK(std::abs(2 * c8.Radius() - dn::ringSize("US", "8")->diameter) < 1e-9 && doc.find(first)->name == "US 8");
}

// Row 2: RingShank D, Width=3 Thickness=1.8 -> a closed polysurface measuring 3 wide and 1.8 thick at every section.
TEST(jewelry_2_ring_shank_d)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const Ring r = makeRing(doc, run);
    CHECK(!run.active());
    const ON_Brep* b = brepOf(doc, r.shank);
    CHECK(b && b->IsValid() && b->IsSolid());
    if (!b) return;
    const auto ext = shankExtents(*b, r.inner);
    double worstW = 0, worstT = 0, worstIn = 0;
    for (const Extent& e : ext) {
        worstW = std::max(worstW, std::abs((e.alongMax - e.alongMin) - 3.0));
        worstT = std::max(worstT, std::abs((e.outMax - e.outMin) - 1.8));
        worstIn = std::max(worstIn, std::abs(e.outMin));
    }
    CHECK(worstW < 0.01);
    CHECK(worstT < 0.01);
    CHECK(worstIn < 1e-6);  // flat inside, on the inner circle
    CHECK(dn::brepVolume(*b).value > 0);
    // Every profile, and a top wider and thicker than the bottom.
    for (const char* prof : {"Flat", "Round", "Knife", "Square"}) {
        doc.setSelection({r.circle});
        run.typed("RingShank");
        run.typed(std::string("Profile=") + prof);
        run.input(dn::Input::enter());
        const ON_Brep* s = brepOf(doc, doc.objects().back().id);
        CHECK(s && s->IsSolid());
    }
    doc.setSelection({r.circle});
    run.typed("RingShank");
    run.typed("Profile=D");
    run.typed("Width=2.5");
    run.typed("Thickness=1.6");
    run.typed("TopWidth=5");
    run.typed("TopThickness=2.4");
    run.input(dn::Input::enter());
    const ON_Brep* v = brepOf(doc, doc.objects().back().id);
    CHECK(v && v->IsValid() && v->IsSolid());
    if (v) {
        const auto e2 = shankExtents(*v, r.inner);
        const Extent& top = e2[90], &bottom = e2[270];
        CHECK(std::abs((top.alongMax - top.alongMin) - 5) < 0.05);
        CHECK(std::abs((top.outMax - top.outMin) - 2.4) < 0.05);
        CHECK(std::abs((bottom.alongMax - bottom.alongMin) - 2.5) < 0.05);
        CHECK(std::abs((bottom.outMax - bottom.outMin) - 1.6) < 0.05);
    }
    run.typed("TopWidth=Same");
    run.typed("TopThickness=Same");
}

// RingShank's History: the ring resized with RingSize, the shank follows.
TEST(jewelry_shank_history_follows_size)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::historySettings().record = true;
    const Ring r = makeRing(doc, run);
    CHECK(dn::hasHistory(*doc.find(r.shank)));
    doc.setSelection({r.circle});
    run.typed("RingSize");
    run.typed("Standard=US");
    run.typed("9");
    CHECK(!run.active());
    const ON_Brep* b = brepOf(doc, r.shank);
    CHECK(b && b->IsSolid());
    if (b) {
        ON_BoundingBox box = b->BoundingBox();
        const double d9 = dn::ringSize("US", "9")->diameter;
        CHECK(std::abs((box.m_max.x - box.m_min.x) - (d9 + 3.6)) < 0.01);
    }
    dn::historySettings().record = false;
}

// Row 3: Gem Round 5 mm -> a closed polysurface, girdle 5 mm across, every facet planar.
TEST(jewelry_3_gem_round)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("Gem");
    run.typed("Cut=Round");
    run.typed("Size=5");
    run.input(dn::Input::picked(P(0, 0)));
    CHECK(!run.active());
    CHECK(doc.objects().size() == 1);
    const ON_Brep* b = brepOf(doc, doc.objects()[0].id);
    CHECK(b && b->IsValid() && b->IsSolid());
    if (!b) return;
    CHECK(allFacesPlanar(*b));
    CHECK(b->m_F.Count() > 60);
    const ON_BoundingBox box = b->BoundingBox();
    CHECK(std::abs((box.m_max.x - box.m_min.x) - 5) < 1e-9);
    const auto info = dn::gemOf(*b);
    CHECK(info && info->spec.cut == dn::GemCut::Round && info->spec.width == 5 && info->spec.length == 5);
    CHECK(info && std::abs(box.m_max.z - dn::gemTableTop(info->spec)) < 1e-9 && std::abs(box.m_min.z - dn::gemCuletBottom(info->spec)) < 1e-9);
    // Volume from the facets as integrated.
    CHECK(info && std::abs(dn::gemVolume(info->spec) - dn::brepVolume(*b).value) < 1e-6 * dn::gemVolume(info->spec));
    // A 5 mm round brilliant is about half a carat.
    CHECK(info && dn::gemCarats(info->spec) > 0.4 && dn::gemCarats(info->spec) < 0.55);
    CHECK(said.find(" ct.") != std::string::npos);
    // Every cut: closed, planar facets, the size asked for.
    for (dn::GemCut c : dn::allGemCuts()) {
        const dn::GemSpec s = dn::standardGem(c, 4);
        auto g = dn::gemBrep(s, ON_xy_plane);
        CHECK(g && g->IsValid() && g->IsSolid() && allFacesPlanar(*g));
        if (!g) {
            std::printf("  cut %s failed\n", dn::gemCutName(c));
            continue;
        }
        ON_BoundingBox gb;
        for (int v = 0; v < g->m_V.Count(); ++v) gb.Set(g->m_V[v].point, gb.IsValid());
        CHECK(std::abs((gb.m_max.x - gb.m_min.x) - 4) < 0.02);
        CHECK(std::abs((gb.m_max.y - gb.m_min.y) - s.length) < 0.02);
        if (std::abs((gb.m_max.x - gb.m_min.x) - 4) >= 0.02 || std::abs((gb.m_max.y - gb.m_min.y) - s.length) >= 0.02)
            std::printf("  cut %s: %g x %g, want 4 x %g\n", dn::gemCutName(c), gb.m_max.x - gb.m_min.x, gb.m_max.y - gb.m_min.y, s.length);
        CHECK(dn::gemVolume(s) > 0);
    }
}

// The gem's data: Properties' words read back, the gem made again in place; its frame moves with it.
TEST(jewelry_gem_properties_and_frame)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.typed("Gem");
    run.typed("Cut=Oval");
    run.typed("Size=6");
    run.input(dn::Input::picked(P(0, 0)));
    const dn::ObjectId id = doc.objects()[0].id;
    auto info = dn::gemOf(*doc.find(id)->geometry);
    CHECK(info && info->spec.cut == dn::GemCut::Oval && std::abs(info->spec.length - 8.4) < 1e-9);
    const std::string words = dn::gemSpecText(info->spec);
    CHECK(words.find("Oval 6 x 8.4 mm") == 0);
    const auto back = dn::parseGemSpec(words, dn::GemSpec{});
    CHECK(back && *back == info->spec);
    const auto bigger = dn::parseGemSpec("Width=7 Length=9 Table=60%", info->spec);
    CHECK(bigger && bigger->width == 7 && bigger->length == 9 && std::abs(bigger->table - 0.6) < 1e-12);
    std::string why;
    CHECK(!dn::parseGemSpec("Width=-1", info->spec, &why) && !why.empty());
    // Moved: the frame goes with it; changed: made again where it is now.
    ON_Xform move = ON_Xform::TranslationTransformation(10, 0, 0);
    auto moved = std::unique_ptr<ON_Geometry>(doc.find(id)->geometry->Duplicate());
    moved->Transform(move);
    doc.replace(id, *moved, &move);
    info = dn::gemOf(*doc.find(id)->geometry);
    CHECK(info && info->frame.origin.DistanceTo(P(10, 0)) < 1e-9);
    doc.beginUndo("Properties");
    CHECK(dn::changeGem(doc, id, *bigger, &why));
    doc.endUndo();
    const ON_Brep* b = brepOf(doc, id);
    CHECK(b && b->IsSolid());
    const ON_BoundingBox box = b->BoundingBox();
    CHECK(std::abs(box.Center().x - 10) < 1e-6 && std::abs((box.m_max.x - box.m_min.x) - 7) < 0.01);
    CHECK(doc.undo());
    CHECK(dn::gemOf(*doc.find(id)->geometry)->spec.width == 6);
    // Written to a file and read back: the gem keeps its data.
    ON_wString name;
    const auto path = std::filesystem::temp_directory_path() / "dnurbs_jewelry_gem.3dm";
    {
        ONX_Model model;
        ON_3dmObjectAttributes attrs;
        model.AddModelGeometryComponent(doc.find(id)->geometry->Duplicate(), &attrs);
        CHECK(model.Write(path.c_str(), 7));
        ONX_Model read;
        CHECK(read.Read(path.c_str()));
        ONX_ModelComponentIterator it(read, ON_ModelComponent::Type::ModelGeometry);
        const ON_ModelGeometryComponent* mg = ON_ModelGeometryComponent::Cast(it.FirstComponent());
        const ON_Geometry* g = mg ? mg->Geometry(nullptr) : nullptr;
        const auto readInfo = g ? dn::gemOf(*g) : std::nullopt;
        CHECK(readInfo && readInfo->spec.cut == dn::GemCut::Oval && readInfo->spec.width == 6);
    }
    std::filesystem::remove(path);
}

// Row 4: GemOnSurface at the top of the shank -> the gem's axis within 0.1 degree of the normal there; one undo step a gem.
TEST(jewelry_4_gem_on_surface)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const Ring r = makeRing(doc, run);
    const double R = r.inner.Radius();
    doc.clearSelection();
    run.typed("GemOnSurface");
    run.typed("Cut=Round");
    run.typed("Size=2");
    run.typed("Depth=0");
    const ON_3dPoint top(0, 0, R + 1.8);
    run.input(dn::Input::pickedFace(r.shank, 0, top));
    CHECK(run.active());
    // A second gem a little round the ring, by a point on the surface.
    const double a = 0.2;
    const ON_3dPoint side(std::sin(a) * (R + 1.8), 0, std::cos(a) * (R + 1.8));
    run.input(dn::Input::picked(side));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto gems = gemsIn(doc);
    CHECK(gems.size() == 2);
    if (gems.size() != 2) return;
    const auto g0 = dn::gemOf(*doc.find(gems[0])->geometry);
    const auto g1 = dn::gemOf(*doc.find(gems[1])->geometry);
    const double angle0 = degreesBetween(g0->frame.zaxis, ON_3dVector(0, 0, 1));
    CHECK(angle0 < 0.1);
    CHECK(g0->frame.origin.DistanceTo(top) < 1e-6);
    const ON_3dVector n1(std::sin(a), 0, std::cos(a));
    CHECK(degreesBetween(g1->frame.zaxis, n1) < 0.1);
    // Each gem an undo step of its own.
    CHECK(doc.undo());
    CHECK(gemsIn(doc).size() == 1);
    CHECK(doc.undo());
    CHECK(gemsIn(doc).empty());
    CHECK(doc.find(r.shank));
}

// Row 5: GemsOnCurve along a 30 mm curve on the shank, 2 mm gems, Gap=0.2 -> 13 gems, none overlapping, 0.2 apart.
TEST(jewelry_5_gems_on_curve)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const Ring r = makeRing(doc, run);
    const double Ro = r.inner.Radius() + 1.8;
    // An arc 30 mm long over the top of the shank, in its middle.
    const double half = 15 / Ro;
    // Arc from angle (90 - half) to (90 + half) degrees in the XZ plane.
    ON_Arc a2;
    a2.Create(ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), Ro), ON_Interval(ON_PI / 2 - half, ON_PI / 2 + half));
    const ON_ArcCurve curve(a2);
    const double len = curve.m_arc.Length();
    CHECK(std::abs(len - 30) < 1e-9);
    const dn::ObjectId cid = doc.add(curve);
    doc.setSelection({cid});
    run.typed("GemsOnCurve");
    run.typed("Cut=Round");
    run.typed("Size=2");
    run.typed("SizeTo=Same");
    run.typed("Gap=0.2");
    run.typed("Count=Auto");
    run.typed("Depth=0");
    CHECK(run.active());
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto gems = gemsIn(doc);
    CHECK(gems.size() == 13);
    std::vector<dn::GemInfo> infos;
    for (auto id : gems) infos.push_back(*dn::gemOf(*doc.find(id)->geometry));
    // In order along the arc (by angle).
    std::sort(infos.begin(), infos.end(), [](const dn::GemInfo& a, const dn::GemInfo& b) { return a.frame.origin.x < b.frame.origin.x; });
    double minGap = 1e9, maxGap = 0;
    for (size_t i = 0; i + 1 < infos.size(); ++i) {
        const double g = girdleGap(infos[i], infos[i + 1]);
        minGap = std::min(minGap, g), maxGap = std::max(maxGap, g);
    }
    CHECK(minGap >= 0.2 - 0.01);
    CHECK(maxGap <= 0.2 + 0.02);
    // None overlap anywhere.
    for (size_t i = 0; i < infos.size(); ++i)
        for (size_t j = i + 1; j < infos.size(); ++j) CHECK(girdleGap(infos[i], infos[j]) > 0.19);
    // Each stands on the shank's normal.
    for (const auto& g : infos) {
        ON_3dVector n = g.frame.origin - ON_3dPoint::Origin;
        n.y = 0;
        n.Unitize();
        CHECK(degreesBetween(g.frame.zaxis, n) < 0.1);
    }
    // Graduated sizes and a set count.
    doc.setSelection({cid});
    run.typed("GemsOnCurve");
    run.typed("Size=1.5");
    run.typed("SizeTo=2.5");
    run.typed("Count=7");
    run.input(dn::Input::enter());
    CHECK(gemsIn(doc).size() == 20);
    run.typed("GemsOnCurve");
    run.typed("SizeTo=Same");
    run.typed("Count=Auto");
    run.typed("Size=2");
    run.input(dn::Input::escape());
    const auto lay = dn::layoutOnCurve(30, false, 2, 2, 0.2, 0, 1);
    CHECK(lay.at.size() == 13 && std::abs(lay.at[1] - lay.at[0] - 2.2) < 1e-12);
}

// Row 6: GemCutter, then BooleanDifference from the shank -> a stepped hole in the shank, the result closed.
TEST(jewelry_6_cutter_boolean)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const Ring r = makeRing(doc, run);
    const double Ro = r.inner.Radius() + 1.8;
    doc.clearSelection();
    run.typed("GemOnSurface");
    run.typed("Cut=Round");
    run.typed("Size=2");
    run.typed("Depth=0");
    run.input(dn::Input::pickedFace(r.shank, 0, P(0, 0, Ro)));
    run.input(dn::Input::enter());
    const auto gems = gemsIn(doc);
    CHECK(gems.size() == 1);
    if (gems.empty()) return;
    doc.setSelection({gems[0]});
    run.typed("GemCutter");
    run.typed("Clearance=0.05");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const ON_Brep* cutter = brepOf(doc, doc.objects().back().id);
    CHECK(cutter && cutter->IsSolid() && !dn::gemOf(*cutter));
    const ON_Brep* shank = brepOf(doc, r.shank);
    if (!cutter || !shank) return;
    dn::BooleanResult res = dn::booleanSolids(*shank, *cutter, dn::BooleanOp::Difference, doc.absoluteTolerance());
    CHECK(res.breps.size() == 1);
    if (res.breps.size() != 1) {
        std::printf("  boolean: %s\n", res.error.c_str());
        return;
    }
    const ON_Brep& cut = *res.breps[0];
    CHECK(cut.IsValid() && cut.IsSolid());
    CHECK(dn::brepVolume(cut).value < dn::brepVolume(*shank).value - 1);
    // The step: just under the girdle, inside the girdle's radius is open, just outside it is metal; deeper, the through
    // hole is narrower than the seat.
    const double rg = 1.0 + 0.05;
    CHECK(!dn::insideSolid(cut, P(0, 0, Ro - 0.1)));
    CHECK(!dn::insideSolid(cut, P(rg - 0.1, 0, Ro - 0.1)));
    CHECK(dn::insideSolid(cut, P(rg + 0.1, 0, Ro - 0.1)));
    CHECK(!dn::insideSolid(cut, P(0, 0, r.inner.Radius() + 0.1)));  // the through hole
    CHECK(dn::insideSolid(cut, P(0.7, 0, r.inner.Radius() + 0.1)));  // outside it, near the finger: metal
    // The command does it too.
    doc.setSelection({r.shank});
    run.typed("BooleanDifference");
    run.input(dn::Input::enter());
    doc.setSelection({doc.objects().back().id});
    run.input(dn::Input::enter());
    // Non-round cutters: planar faces, closed.
    for (dn::GemCut c : {dn::GemCut::Princess, dn::GemCut::Oval, dn::GemCut::Heart}) {
        dn::GemInfo g{dn::standardGem(c, 3), ON_xy_plane, 1};
        auto cb = dn::gemCutter(g, {});
        CHECK(cb && cb->IsSolid());
    }
}

// Row 7: MetalWeight of a 1000 mm3 solid in 18K yellow gold -> about 15.5 g (the table's density).
TEST(jewelry_7_metal_weight)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    ON_3dPoint corners[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::ObjectId id = doc.add(*box);
    run.typed("MetalWeight");
    CHECK(run.active());
    run.typed("Metal=18KY");
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(said.find("Volume 1000 mm3 of Gold 18K yellow (15.5 g/cm3): 15.5 g.") != std::string::npos);
    const dn::Density* d = dn::findDensity(dn::metalDensities(), "18KY");
    CHECK(d && d->density == 15.5);
    CHECK(dn::findDensity(dn::metalDensities(), "Platinum") && dn::findDensity(dn::metalDensities(), "Pt950")->density > 20);
    // In an inch file: the volume is taken in mm3 all the same, with a warning.
    dn::Document inch;
    inch.setUnits(ON::LengthUnitSystem::Inches);
    dn::CommandRunner run2(inch);
    std::string said2;
    run2.onMessage([&](const std::string& s) { said2 += s + "\n"; });
    ON_3dPoint c2[8];
    for (int i = 0; i < 8; ++i) c2[i] = corners[i] / 25.4;  // 10 mm, in inches
    std::unique_ptr<ON_Brep> box2(ON_BrepBox(c2));
    const dn::ObjectId id2 = inch.add(*box2);
    run2.typed("MetalWeight");
    run2.typed("Metal=18KY");
    inch.setSelection({id2});
    run2.input(dn::Input::enter());
    CHECK(said2.find("not millimetres") != std::string::npos);
    CHECK(said2.find(": 15.5 g.") != std::string::npos);
}

// Row 8: GemReport of 13 round 2 mm gems -> one line, Round 2 mm x 13, carats as worked out from the volume.
TEST(jewelry_8_gem_report)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const dn::GemSpec s = dn::standardGem(dn::GemCut::Round, 2);
    for (int i = 0; i < 13; ++i) {
        ON_Plane f = ON_xy_plane;
        f.origin = P(3 * i, 0);
        auto b = dn::gemBrep(s, f);
        doc.add(*b, -1, &f);
    }
    run.typed("GemReport");
    const auto path = std::filesystem::temp_directory_path() / "dnurbs_gem_report.csv";
    run.typed("CSV=" + path.string());
    run.typed("Density=ByStone");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    const auto rows = dn::gemReport(std::vector<dn::GemSpec>(13, s));
    CHECK(rows.size() == 1 && rows[0].count == 13 && rows[0].cut == dn::GemCut::Round && rows[0].width == 2);
    const double vol = dn::brepVolume(*brepOf(doc, doc.objects()[0].id)).value;
    const double expected = 13 * vol / 1000 * 3.52 * 5;
    CHECK(std::abs(rows[0].caratsTotal - expected) < 1e-6 * expected);
    CHECK(said.find("Round     2 x 2 mm  x 13  Diamond") != std::string::npos);
    char total[64];
    std::snprintf(total, sizeof total, "%.3f ct", expected);
    CHECK(said.find(std::string("Total: 13 gems, ") + total) != std::string::npos);
    std::ifstream in(path);
    std::stringstream csv;
    csv << in.rdbuf();
    in.close();  // (Windows removes no file that is open)
    CHECK(csv.str().find("Cut,Width (mm)") == 0);
    CHECK(csv.str().find("\nRound,2,2,Diamond,13,") != std::string::npos);
    std::filesystem::remove(path);
    // Another density for every stone.
    const auto ruby = dn::gemReport(std::vector<dn::GemSpec>(2, s), 4.0);
    CHECK(std::abs(ruby[0].caratsEach - vol / 1000 * 4.0 * 5) < 1e-9);
}

// Units: a file in inches is warned about and made to scale (a US 7 ring is still 17.32 mm across).
TEST(jewelry_units_warning)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Inches);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed("RingSize");
    CHECK(said.find("not millimetres") != std::string::npos);
    run.typed("Standard=US");
    run.typed("Size=7");
    run.input(dn::Input::picked(P(0, 0)));
    ON_Circle c;
    CHECK(circleOf(doc.objects()[0].geometry.get(), c));
    CHECK(std::abs(2 * c.Radius() * 25.4 - 17.32) < 1e-6);
    dn::Document mm;
    CHECK(dn::jewelryUnitWarning(mm).empty());
}

// The tables: a copy in the settings folder is read instead of the built-in one.
TEST(jewelry_tables_override)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_jewelry_tables";
    std::filesystem::create_directories(dir);
    {
        std::ofstream(dir / "metals.json") << R"({"metals": [{"id": "Test", "name": "Test metal", "density": 2.5}]})";
    }
    dn::setJewelryTableFolder(dir.string());
    CHECK(dn::metalDensities().size() == 1 && dn::metalDensities()[0].density == 2.5);
    CHECK(dn::ringSizeStandard("US"));  // no copy of that one: the built-in table
    dn::setJewelryTableFolder("");
    CHECK(dn::findDensity(dn::metalDensities(), "18KY"));
    std::filesystem::remove_all(dir);
    // The built-in tables are the files in data/jewelry.
    std::ifstream in(std::string(DNURBS_SOURCE_DIR) + "/data/jewelry/ring_sizes.json");
    std::stringstream s;
    s << in.rdbuf();
    dn::setJewelryTableFolder((std::filesystem::temp_directory_path() / "dnurbs_no_such_folder").string());
    CHECK(dn::jewelryTableText("ring_sizes") == s.str());
    dn::setJewelryTableFolder("");
}

// The shank's shading after a gem cutter is taken away (the user, 2026-11-18: a saw-tooth along the D profile's inner
// corners). The D profile has creases where its flat inner side meets the round outer one; the cut face is trimmed, and
// its display mesh must keep those creases sharp: no triangle corner's normal far from its own facet.
TEST(jewelry_cut_shank_shades_cleanly)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const Ring r = makeRing(doc, run);
    const double Ro = r.inner.Radius() + 1.8;
    // How many triangle corners have a normal more than 30 degrees from their own facet, and the worst angle.
    auto offCorners = [](const ON_Brep& b, double& worst) {
        auto g = std::make_shared<const ON_Brep>(b);
        const auto m = dn::cachedMesh(g);
        size_t bad = 0;
        worst = 0;
        if (!m) return size_t(1);
        for (const auto& fc : m->faces) {
            const ON_3dPoint& A = m->vertices[size_t(fc[0])];
            ON_3dVector n = ON_CrossProduct(m->vertices[size_t(fc[1])] - A, m->vertices[size_t(fc[2])] - A);
            if (!n.Unitize()) continue;
            for (int k = 0; k < 3; ++k) {
                const double a = std::acos(std::clamp(n * m->normals[size_t(fc[k])], -1.0, 1.0)) * 180 / ON_PI;
                bad += a > 30;
                worst = std::max(worst, a);
            }
        }
        return bad;
    };
    double worst = 0;
    CHECK(offCorners(*brepOf(doc, r.shank), worst) == 0);
    doc.clearSelection();
    run.typed("GemOnSurface");
    run.typed("Cut=Round");
    run.typed("Size=5");
    run.typed("Depth=0");
    run.input(dn::Input::pickedFace(r.shank, 0, P(0, 0, Ro)));
    run.input(dn::Input::enter());
    const auto gems = gemsIn(doc);
    CHECK(gems.size() == 1);
    if (gems.empty()) return;
    doc.setSelection({gems[0]});
    run.typed("GemCutter");
    run.input(dn::Input::enter());
    const ON_Brep* cutter = brepOf(doc, doc.objects().back().id);
    CHECK(cutter != nullptr);
    if (!cutter) return;
    const dn::BooleanResult res = dn::booleanSolids(*brepOf(doc, r.shank), *cutter, dn::BooleanOp::Difference, doc.absoluteTolerance());
    CHECK(res.breps.size() == 1);
    if (res.breps.size() != 1) return;
    const size_t bad = offCorners(*res.breps[0], worst);
    std::printf("  cut shank: %zu corners more than 30 degrees off their facet, worst %.1f\n", bad, worst);
    CHECK(bad == 0);  // was 377, the worst 94 degrees
    CHECK(worst < 20);
}
