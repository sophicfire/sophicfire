// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77N (docs/commands/batch77_plan.md, batch58_plan.md): the model's tolerance set and said (Units Tolerance=), fine
// work refused early when the tolerance is too coarse for it, areas and volumes of heavy solids measured in time.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/ObjectInfo.h"
#include "core/ToolsFiles.h"
#include "core/Units.h"
#include "core/JewelryFit.h"
#include "core/JewelryPiece.h"
#include "core/JewelryStyleLibrary.h"
#include "core/FormStyle.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace {

double secondsSince(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

// A model worked by typed lines, as a command file or run_command does; what each line said.
struct Typed {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Typed()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.onMessage([this](const std::string& t) { said += t + "\n"; });
    }
    std::string line(const std::string& text)
    {
        said.clear();
        player.playTyped(text);
        return said;
    }
};

}  // namespace

TEST(fixes_77n_units_tolerance)
{
    Typed t;
    t.doc.setUnits(ON::LengthUnitSystem::Meters);
    t.doc.setAbsoluteTolerance(0.001);
    t.line("Box 0,0,0 1,1,0 1");
    // The real tolerance kept, and said.
    CHECK(t.line("Units Millimeters").find("The tolerance is 1 mm") != std::string::npos);
    CHECK(t.doc.units() == ON::LengthUnitSystem::Millimeters && std::abs(t.doc.absoluteTolerance() - 1) < 1e-9);
    // Alone: the units and the objects stay, one undo step.
    const ON_BoundingBox box = t.doc.objects().front().geometry->BoundingBox();
    t.line("Units Tolerance=0.001");
    CHECK(!t.run.active() && std::abs(t.doc.absoluteTolerance() - 0.001) < 1e-12);
    CHECK(t.doc.units() == ON::LengthUnitSystem::Millimeters && t.doc.objects().front().geometry->BoundingBox().m_max.DistanceTo(box.m_max) < 1e-9);
    CHECK(t.doc.undo() && std::abs(t.doc.absoluteTolerance() - 1) < 1e-9 && t.doc.units() == ON::LengthUnitSystem::Millimeters);
    CHECK(t.doc.redo() && std::abs(t.doc.absoluteTolerance() - 0.001) < 1e-12);
    // With a unit, before or after it: in the new units; undone together.
    for (const char* line : {"Units Tolerance=0.002 Meters", "Units Meters Tolerance=0.002", "Units Scale=No Tolerance=0.002 m"}) {
        const std::string said = t.line(line);
        if (t.run.active() || std::abs(t.doc.absoluteTolerance() - 0.002) > 1e-12) std::printf("  %s: %s\n", line, said.c_str());
        CHECK(!t.run.active() && t.doc.units() == ON::LengthUnitSystem::Meters && std::abs(t.doc.absoluteTolerance() - 0.002) < 1e-12);
        CHECK(t.doc.undo() && t.doc.units() == ON::LengthUnitSystem::Millimeters && std::abs(t.doc.absoluteTolerance() - 0.001) < 1e-12);
    }
    // A value that is not one: refused, nothing changed.
    for (const char* line : {"Units Tolerance=abc", "Units Tolerance=0", "Units Tolerance=-1 Meters", "Units Tolerance=1000"}) {
        CHECK(t.line(line).find("Tolerance is a length") != std::string::npos);
        t.run.escapeKey();
        CHECK(t.doc.units() == ON::LengthUnitSystem::Millimeters && std::abs(t.doc.absoluteTolerance() - 0.001) < 1e-12);
    }
    // Saved with the model.
    const std::string path = "/tmp/dnurbs_77n_tol.3dm";
    std::string why;
    CHECK(dn::write3dm(t.doc, path, &why));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &why) && std::abs(back.absoluteTolerance() - 0.001) < 1e-12);
    std::remove(path.c_str());
}

TEST(fixes_77n_fine_work_refused_early)
{
    // A metre model turned to millimetres (tolerance 1 mm): said at once (it took over a minute), and done after Units
    // Tolerance= as the message says.
    Typed t;
    t.doc.setUnits(ON::LengthUnitSystem::Meters);
    t.doc.setAbsoluteTolerance(0.001);
    t.line("Units Millimeters");
    t.line("Rectangle 0,0,0 30,20");
    t.line("SelAll");
    const auto t0 = std::chrono::steady_clock::now();
    std::string said = t.line("Lattice Scale=Jewelry Pattern=Hex");
    CHECK(secondsSince(t0) < 2);
    CHECK(said.find("Units Tolerance=0.001") != std::string::npos && said.find("tolerance (1)") != std::string::npos);
    CHECK(t.doc.objects().size() == 1);
    t.run.escapeKey();
    t.line("Units Tolerance=0.001");
    t.line("SelAll");
    said = t.line("Lattice Scale=Jewelry Pattern=Hex");
    CHECK(t.doc.objects().size() > 1 || said.find("Lattice") != std::string::npos);
    const ON_Brep* b = t.doc.objects().empty() ? nullptr : ON_Brep::Cast(t.doc.objects().back().geometry.get());
    CHECK(b && b->IsSolid());
    if (!b) std::printf("  %s\n", said.c_str());
}

TEST(fixes_77n_export_typed_path)
{
    // "Export <path>" and "ExportWithOrigin <point> <path>" typed in one line write the file (they opened a file window).
    for (const char* line : {"Export /tmp/dnurbs_77n_a.obj", "Export /tmp/dnurbs_77n_a.glb", "ExportWithOrigin 5,5,0 /tmp/dnurbs_77n_a.3dm"}) {
        Typed t;
        t.line("Box 0,0,0 10,10,0 10");
        t.line("SelAll");
        const std::string path = std::string(line).substr(std::string(line).rfind(' ') + 1);
        std::remove(path.c_str());
        const std::string said = t.line(line);
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) std::printf("  %s: %s\n", line, said.c_str());
        CHECK(f && !t.run.active());
        if (f) std::fclose(f);
        if (path.find(".3dm") != std::string::npos) {
            dn::Document d;
            CHECK(dn::read3dm(d, path) && d.objects().size() == 1 && std::abs(d.objects().front().geometry->BoundingBox().m_min.x + 5) < 1e-6);
        }
        std::remove(path.c_str());
    }
}

TEST(fixes_77n_heavy_solids_measured_in_time)
{
    // The 259-link chain: get_object measured its area and volume in 21 to 68 s. The sizes against a fine mesh.
    Typed t;
    t.line("Chain Scale=Jewelry Type=Cable Width=2 Length=450 Clasp=Lobster Enter");
    CHECK(!t.doc.objects().empty());
    if (t.doc.objects().empty()) return;
    const ON_Geometry& g = *t.doc.objects().front().geometry;
    const auto t0 = std::chrono::steady_clock::now();
    const ON_Brep* b = ON_Brep::Cast(&g);
    CHECK(b != nullptr);
    if (!b) return;
    const dn::Measured area = dn::brepArea(*b);
    const double secs = secondsSince(t0);
    std::printf("  chain of %d faces measured in %.2f s, area %.4f (within %.1e)\n", b->m_F.Count(), secs, area.value, area.error);
    CHECK(area.value > 0 && area.error < 1e-5 * area.value);
    CHECK(std::abs(area.value - dn::brepAreaQuick(*b)) < 1e-4 * area.value);
    const auto t1 = std::chrono::steady_clock::now();
    const dn::Measured volume = dn::brepVolume(*b);
    const double more = secondsSince(t1);
    std::printf("  its volume %.5f (within %.1e) in %.2f s\n", volume.value, volume.error, more);
    CHECK(volume.value > 0 && volume.error < 1e-5 * volume.value);
    CHECK(secs + more < 20);
    const auto t2 = std::chrono::steady_clock::now();
    const dn::MassProperties mass = dn::brepVolumeProperties(*b);
    std::printf("  its moments in %.2f s\n", secondsSince(t2));
    CHECK(std::abs(mass.size - volume.value) < 1e-6 * volume.value);
}

TEST(fixes_77n_type_counts_its_own_stones)
{
    // An Art Deco three-stone ring: the style's lines of small stones do not make it 27 stones instead of 3.
    Typed t;
    const std::string said = t.line("JewelryPiece Type=three-stone Style=art-deco Centre=6.31 Cut=Round Metal=Pt950 RingSize=US:7");
    CHECK(said.find("style_fit three-stone: 4 of 4 pass") != std::string::npos);
    CHECK(said.find("the style's 24 small stones left out") != std::string::npos);
    if (said.find("24 small stones left out") == std::string::npos) std::printf("%s\n", said.c_str());
    // Read from the model (check style_fit) the same.
    std::vector<const dn::Object*> objs;
    for (const auto& o : t.doc.objects()) objs.push_back(&o);
    dn::json::Value type;
    std::string why;
    CHECK(dn::jewelry::styleLibrary().resolve("three-stone", type, why));
    const auto r = dn::jewelry::fit::fit(dn::jewelry::fit::fromDocument(t.doc, objs), type);
    if (r.passed != r.total()) std::printf("%s\n", r.text().c_str());
    CHECK(r.total() == 4 && r.passed == 4);
}

TEST(fixes_77n_retrim_across_seam_and_pole)
{
    // A 4 x 4 plane pulled onto a sphere of radius 5: the patch under it, wherever the sphere's seam and poles are (a patch
    // over the pole or the seam came out as the rest of the sphere, or uncut). Its area by solid angle. Through the middle the
    // edges fall on the equator: a half (it took 14 to 45 s and cut nothing). Through the middle the
    // edges fall on the equator: a half (it took 14 to 45 s and cut nothing).
    auto corner = [](double x, double y, double z) { return std::atan2(x * y, z * std::sqrt(x * x + y * y + z * z)); };
    struct Case { double x, y, z; bool cuts; };
    for (const Case& c : {Case{0, 0, 8, true}, Case{1, 1, 8, true}, Case{6, 0.5, 8, true}, Case{-5, -5, 8, true}, Case{0, 0, 0, false}}) {
        char origin[64];
        std::snprintf(origin, sizeof origin, "%g,%g,%g", c.x, c.y, c.z);
        const std::string build = std::string("{\"nodes\": [{\"name\": \"p\", \"kind\": \"vec.plane.xy\", \"set\": {\"Origin\": \"") + origin +
                                  "\"}}, {\"name\": \"a\", \"kind\": \"srf.plane\", \"set\": {\"Width\": \"4\", \"Height\": \"4\"}}, "
                                  "{\"name\": \"t\", \"kind\": \"sf.sphere\", \"set\": {\"Radius\": \"5\"}}, {\"name\": \"r\", \"kind\": \"sf.retrim\"}], "
                                  "\"links\": [\"p.Plane -> a.Plane\", \"a.Surface -> r.Source\", \"t.Sphere -> r.Target\"]}";
        dn::Document doc;
        dn::nodes::Graph g;
        const auto req = dn::json::parse(build);
        CHECK(req.has_value());
        const auto built = dn::nodes::buildGraph(g, *req);
        CHECK(built.ok);
        if (!built.ok) continue;
        dn::nodes::Evaluator ev(g);
        dn::nodes::EvalContext ctx;
        ctx.model = &doc;
        const auto t0 = std::chrono::steady_clock::now();
        ev.runAll(ctx);
        const double secs = secondsSince(t0);
        const auto* s = g.state(dn::nodes::findNamedNode(g, "r"));
        CHECK(s && s->outputs.size() == 1 && s->outputs[0].size() == 1);
        if (!s || s->outputs.empty() || s->outputs[0].size() != 1) continue;
        const auto* geo = s->outputs[0][0].asGeometry();
        const ON_Brep* b = geo ? ON_Brep::Cast(geo->get()) : nullptr;
        CHECK(b && b->IsValid());
        if (!b) continue;
        const double x0 = c.x - 2, x1 = c.x + 2, y0 = c.y - 2, y1 = c.y + 2;
        const double want = c.cuts ? 25 * (corner(x1, y1, c.z) - corner(x0, y1, c.z) - corner(x1, y0, c.z) + corner(x0, y0, c.z)) : 50 * ON_PI;
        const double got = dn::brepArea(*b).value;
        std::printf("  plane at %s: %d face(s), area %.4f (%.4f by solid angle), %.2f s\n", origin, b->m_F.Count(), got, want, secs);
        CHECK(std::abs(got - want) < 2e-3 * want);
        CHECK(secs < 10);
    }
}

TEST(fixes_77n_explode_names_parts_in_time)
{
    // A chain is one solid of its links; taken apart, each link's lost names were measured again for every other link
    // (minutes). The names that did not go on still say how large their faces were.
    Typed t;
    t.line("Chain Scale=Jewelry Type=Cable Width=2 Length=200 Clasp=None Enter");
    std::vector<dn::ObjectId> before;
    size_t faces = 0;
    for (const auto& o : t.doc.objects())
        if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get()); b && size_t(b->m_F.Count()) > faces) faces = size_t(b->m_F.Count());
    CHECK(faces > 100);
    t.line("SelAll");
    const auto t0 = std::chrono::steady_clock::now();
    t.line("Explode");
    const double s = secondsSince(t0);
    std::printf("  explode of %d links: %.1f s\n", int(faces), s);
    CHECK(s < 20);
    CHECK(t.doc.objects().size() >= faces);
    int gone = 0, sized = 0;
    for (const auto& o : t.doc.objects())
        if (o.partNames)
            for (const auto& g : o.partNames->gone) ++gone, sized += g.area > 0;
    CHECK(gone > 0 && sized == gone);
}
