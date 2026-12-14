// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37E (docs/commands/batch37_plan.md): the scoring round's remaining sticking points, surfaces and SubD part:
// a loose loft not split along G1 seams; check fairness per section and in all; thicken keeping the wall at creased
// corners; subd_from_blocks inside its blocks and fitting them; where= the outer loop of a face.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/DivideCreases.h"
#include "core/Document.h"
#include "core/Loft.h"
#include "core/ModelCheck.h"
#include "core/SubDNet.h"
#include "core/SubD.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    const dn::Object& last() const { return doc.objects().back(); }
};

// The wall of a SubD thickened inward by t (the whole of it, as intent thicken does): thinnest and mean by rays.
dn::WallResult thickenedWall(const ON_SubD& s, double t)
{
    dn::OffsetMeasure m;
    std::string why;
    auto made = dn::subdOffsetTrue(s, -t, true, &m, &why);
    CHECK(made != nullptr);
    if (!made) return {};
    std::shared_ptr<const ON_Geometry> g(made.release());
    const dn::WallResult w = dn::thinnestWall(g, 0);
    std::fprintf(stderr, "    thickened %g: thinnest %g, thickest %g, mean %g\n", t, w.thinnest, w.thickest, w.mean);
    return w;
}

}  // namespace

// A loose loft of four rotated ellipses (a twisting tower): one face, not split along G1 seams.
TEST(batch37e_loose_loft_one_face)
{
    std::vector<std::unique_ptr<ON_NurbsCurve>> keep;
    std::vector<const ON_Curve*> cs;
    for (int k = 0; k < 4; ++k) {
        ON_Plane pl(ON_3dPoint(0, 0, k * 12000.0), ON_3dVector::ZAxis);
        pl.Rotate(k * 20.0 * ON_PI / 180, ON_3dVector::ZAxis);
        ON_Ellipse e(pl, 15000, 9000);
        auto n = std::make_unique<ON_NurbsCurve>();
        e.GetNurbForm(*n);
        cs.push_back(n.get());
        keep.push_back(std::move(n));
    }
    for (dn::LoftStyle st : {dn::LoftStyle::Normal, dn::LoftStyle::Loose, dn::LoftStyle::Tight}) {
        dn::LoftResult r = dn::loftCurves(cs, st, false, 0.01);
        CHECK(r.brep != nullptr);
        if (!r.brep) continue;
        const dn::CreaseResult d = dn::divideAlongCreases(*r.brep, false, ON_PI / 180.0, 0.01);
        const int faces = d.brep ? d.brep->m_F.Count() : r.brep->m_F.Count();
        std::fprintf(stderr, "    style %d: %d face(s)\n", int(st), faces);
        CHECK(faces == 1);
    }
}

// A creased box (every rim a 90 degree crease) and a SubDCylinder (its cap rims creased by default) thickened inward
// 300: the wall keeps (nearly) its thickness at the creased rims (it was about 45 % there).
TEST(batch37e_thicken_creased_rims)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 6000,6000,0 4000"));
    const auto* box = ON_SubD::Cast(s.last().geometry.get());
    CHECK(box != nullptr);
    if (!box) return;
    dn::SubDNet net = dn::subdNet(*box);
    for (const auto& [e, n] : net.edges()) {
        const auto fs = net.facesOf(e.first, e.second);
        if (fs.size() == 2 && net.normal(fs[0].first) * net.normal(fs[1].first) < 0.5) net.creases.insert(e);
    }
    CHECK(net.creases.size() == 24);
    auto creased = dn::subdOfNet(net, box);
    CHECK(creased != nullptr);
    if (creased) {
        const dn::WallResult w = thickenedWall(*creased, 300);
        CHECK(w.measured && w.thinnest >= 300 * 0.85 && std::abs(w.mean - 300) < 30);
    }
    CHECK(s.line("SubDCylinder 0,0,0 3000 5000"));
    const auto* cyl = ON_SubD::Cast(s.last().geometry.get());
    CHECK(cyl != nullptr);
    if (cyl) {
        CHECK(!dn::subdNet(*cyl).creases.empty());  // the cap rims are creased by default
        const dn::WallResult w = thickenedWall(*cyl, 300);
        CHECK(w.measured && w.thinnest >= 300 * 0.85 && std::abs(w.mean - 300) < 30);
    }
}

namespace {

dn::Block boxBlock(double x0, double y0, double z0, double x1, double y1, double z1)
{
    dn::Block b;
    b.box.Set(ON_3dPoint(x0, y0, z0), false);
    b.box.Set(ON_3dPoint(x1, y1, z1), true);
    return b;
}

ON_BoundingBox smoothBox(const dn::SubDNet& net)
{
    auto s = dn::subdOfNet(net);
    ON_BoundingBox b;
    if (s) {
        const ON_Mesh m = dn::subdSurfaceMesh(*s, 2);
        for (int i = 0; i < m.VertexCount(); ++i) b.Set(ON_3dPoint(m.m_V[i]), b.IsValid());
    }
    return b;
}

}  // namespace

// subd_from_blocks: an L of two boxes bulged past them at the concave corner; fitted it stays inside. fill: one box's
// smooth surface reaches its faces (it was about 84 % of it each way).
TEST(batch37e_blocks_inside_and_fill)
{
    const std::vector<dn::Block> L = {boxBlock(0, 0, 0, 6000, 2000, 3000), boxBlock(0, 0, 0, 2000, 6000, 3000)};
    std::string why;
    {
        // a_org_14's L (16 x 6 and 6 x 8 m, 5 m high): kept inside, its box stays as it was (the fit moves only the
        // concave corner).
        const std::vector<dn::Block> L14 = {boxBlock(0, 0, 0, 16000, 6000, 5000), boxBlock(0, 6000, 0, 6000, 14000, 5000)};
        dn::SubDNet n14 = dn::blocksNet(L14, 2, &why);
        const ON_BoundingBox a = smoothBox(n14);
        const dn::BlocksFit f14 = dn::fitNetToBlocks(n14, L14, false, &why);
        const ON_BoundingBox b = smoothBox(n14);
        std::fprintf(stderr, "    a_org_14 L: %g x %g x %g -> %g x %g x %g (outside %g -> %g)\n", a.Diagonal().x, a.Diagonal().y, a.Diagonal().z,
                     b.Diagonal().x, b.Diagonal().y, b.Diagonal().z, f14.outsideBefore, f14.outsideAfter);
        CHECK(std::abs(a.Diagonal().z - b.Diagonal().z) < 0.01 * a.Diagonal().z && std::abs(a.Diagonal().x - b.Diagonal().x) < 0.01 * a.Diagonal().x);
    }
    dn::SubDNet net = dn::blocksNet(L, 2, &why);
    CHECK(!net.faces.empty());
    const dn::BlocksFit f = dn::fitNetToBlocks(net, L, false, &why);
    std::fprintf(stderr, "    L: outside %g -> %g in %d rounds\n", f.outsideBefore, f.outsideAfter, f.rounds);
    CHECK(f.outsideBefore > 50 && f.outsideAfter < 0.01 * f.outsideBefore + 1);
    const std::vector<dn::Block> one = {boxBlock(0, 0, 0, 4000, 4000, 4000)};
    dn::SubDNet n1 = dn::blocksNet(one, 2, &why);
    const ON_BoundingBox b0 = smoothBox(n1);
    const dn::BlocksFit f1 = dn::fitNetToBlocks(n1, one, true, &why);
    const std::vector<dn::Block> one1 = {boxBlock(0, 0, 0, 12000, 8000, 5000)};
    dn::SubDNet n2 = dn::blocksNet(one1, 1, &why);
    const ON_BoundingBox c0 = smoothBox(n2);
    dn::fitNetToBlocks(n2, one1, true, &why);
    const ON_BoundingBox c1 = smoothBox(n2);
    std::fprintf(stderr, "    segments 1: %g x %g x %g -> %g x %g x %g\n", c0.Diagonal().x, c0.Diagonal().y, c0.Diagonal().z, c1.Diagonal().x, c1.Diagonal().y, c1.Diagonal().z);
    CHECK(c0.Diagonal().x < 0.9 * 12000 && std::abs(c1.Diagonal().x - 12000) < 12 && std::abs(c1.Diagonal().z - 5000) < 5 && std::abs(c1.m_min.z) < 5);
    const ON_BoundingBox b1 = smoothBox(n1);
    std::fprintf(stderr, "    one box: %g -> %g of 4000 (outside after %g)\n", b0.Diagonal().x, b1.Diagonal().x, f1.outsideAfter);
    CHECK(std::abs(b1.Diagonal().x - 4000) < 4 && f1.outsideAfter < 40 && b0.IsValid());
}

// check fairness: max_inflections is per section (most_in_one_section), max_inflections_total over all of them.
TEST(batch37e_fairness_per_section)
{
    ON_NurbsSurface srf(3, false, 4, 4, 4, 4);
    srf.MakeClampedUniformKnotVector(0, 1.0);
    srf.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) srf.SetCV(i, j, ON_3dPoint(i * 10.0, j * 10.0, i == 1 ? 6.0 : i == 2 ? -6.0 : 0.0));
    dn::Document doc;
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* raw = new ON_NurbsSurface(srf);
    b->Create(raw);
    const auto id = doc.add(*b);
    dn::CheckRequest q;
    q.ids = {id};
    q.checks = {"fairness"};
    q.maxInflections = 1;
    const dn::Info r1 = dn::runChecks(doc, q);
    const dn::Info* res = r1.get("results") && !r1.get("results")->list.empty() ? &r1.get("results")->list[0] : nullptr;
    const double total = res && res->get("inflections") ? res->get("inflections")->number : -1;
    const double most = res && res->get("most_in_one_section") ? res->get("most_in_one_section")->number : -1;
    std::fprintf(stderr, "    S-surface: %g inflections, at most %g in one section\n", total, most);
    CHECK(total > 1 && most == 1);
    CHECK(r1.get("pass") && r1.get("pass")->flag);  // one in each section: within max_inflections 1
    q.maxInflectionsTotal = 1;
    const dn::Info r2 = dn::runChecks(doc, q);
    CHECK(r2.get("pass") && !r2.get("pass")->flag);  // but more than 1 in all
}

// where outline=true with a plane: a SubD box's footprint rim (8 edges), not the cross inside its bottom (12 at z 0).
TEST(batch37e_where_outline)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 4000,4000,0 3000"));
    const auto t = dn::partTopo(s.last());
    CHECK(t.has_value());
    if (!t) return;
    std::string why;
    auto all = dn::partsWhere(*t, dn::PartKind::Edge, *dn::json::parse(R"({"z": 0})"), &why);
    auto rim = dn::partsWhere(*t, dn::PartKind::Edge, *dn::json::parse(R"({"z": 0, "outline": true})"), &why);
    auto rimPts = dn::partsWhere(*t, dn::PartKind::Vertex, *dn::json::parse(R"({"z": 0, "outline": true})"), &why);
    CHECK(all && rim && rimPts);
    if (all && rim && rimPts) {
        std::fprintf(stderr, "    z 0: %zu edges, outline %zu edges, %zu points\n", all->size(), rim->size(), rimPts->size());
        CHECK(all->size() == 12 && rim->size() == 8 && rimPts->size() == 8);
    }
    CHECK(!dn::partsWhere(*t, dn::PartKind::Edge, *dn::json::parse(R"({"outline": true})"), &why) && why.find("plane") != std::string::npos);
}

// The same with ellipses drawn by the Ellipse command (as a_fluid_10 did): envelope style=loose split the side in two.
TEST(batch37e_loose_loft_ellipse_command)
{
    Session s;
    std::vector<const ON_Curve*> cs;
    for (int k = 0; k < 4; ++k) {
        const double a = k * 20.0 * ON_PI / 180, z = k * 12000.0;
        char line[256];
        std::snprintf(line, sizeof line, "Ellipse 0,0,%g %g,%g,%g %g,%g,%g", z, 15000 * std::cos(a), 15000 * std::sin(a), z, -9000 * std::sin(a),
                      9000 * std::cos(a), z);
        CHECK(s.line(line));
        cs.push_back(ON_Curve::Cast(s.last().geometry.get()));
    }
    if (const ON_NurbsCurve* n = ON_NurbsCurve::Cast(cs[0]))
        std::fprintf(stderr, "    Ellipse: degree %d, %d points, rational %d\n", n->Degree(), n->CVCount(), int(n->IsRational()));
    for (dn::LoftStyle st : {dn::LoftStyle::Normal, dn::LoftStyle::Loose}) {
        dn::LoftResult r = dn::loftCurves(cs, st, false, s.doc.absoluteTolerance());
        CHECK(r.brep != nullptr);
        if (!r.brep) continue;
        const dn::CreaseResult d = dn::divideAlongCreases(*r.brep, false, ON_PI / 180.0, s.doc.absoluteTolerance());
        const int faces = d.brep ? d.brep->m_F.Count() : r.brep->m_F.Count();
        std::fprintf(stderr, "    Ellipse command, style %d: %d face(s)\n", int(st), faces);
        CHECK(faces == 1);
    }
}
