// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E (docs/commands/batch66_jewelry_language.md "66E"): check jewelry_ready and MakeReady. Deliberately faulty
// pieces (a thin band, a prong ending below the girdle, a stone poking out through a plate, a knife edge inside a ring,
// a shelf hanging over) each caught with by how much and where; the 26 66B types and the 66A entries checked; the
// processes table; the check over a document (MCP's check) and the hook on JewelryPiece; MakeReady at four scales.
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Export.h"
#include "core/MakeReady.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryPave.h"
#include "core/JewelryPiece.h"
#include "core/JewelryReady.h"
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"
#include "core/ModelCheck.h"
#include "core/ProductionMesh.h"
#include "testing.h"

namespace jp = dn::jewelry::piece;
namespace jw = dn::jewelry;
namespace jr = dn::jewelry::ready;

namespace {

bool survey() { return std::getenv("DNURBS_66E_SURVEY") != nullptr; }

jr::Report checked(const jw::Piece& p, const std::string& process = {})
{
    jr::Options o;
    o.process = process;
    jr::Report r;
    std::string why;
    const bool ok = jr::check(p, o, r, why);
    if (!ok) std::printf("  not checked: %s\n", why.c_str());
    CHECK(ok);
    return r;
}

void print(const std::string& what, const jr::Report& r, bool all = false)
{
    std::printf("  %s: %s [%.2f s]\n", what.c_str(), r.summary().c_str(), r.seconds);
    for (const auto& it : r.items)
        if (all || it.level == "fail" || it.level == "warn") std::printf("    [%s] %s: %s\n", it.level.c_str(), it.check.c_str(), it.text.c_str());
}

const jr::Item* find(const jr::Report& r, const std::string& check, const std::string& level)
{
    for (const auto& it : r.items)
        if (it.check == check && it.level == level) return &it;
    return nullptr;
}
int countLevel(const jr::Report& r, const std::string& check, const std::string& level)
{
    int n = 0;
    for (const auto& it : r.items) n += it.check == check && it.level == level;
    return n;
}

std::shared_ptr<const ON_Geometry> share(std::unique_ptr<ON_Brep> b) { return std::shared_ptr<const ON_Geometry>(b.release()); }

jw::Part part(std::unique_ptr<ON_Brep> b, const std::string& role)
{
    jw::Part p;
    p.geometry = share(std::move(b));
    p.role = role;
    return p;
}

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// A ring of a section round the US 7 inner circle (finger along x, top up +z).
jw::Piece ringOf(const dn::ShankSpec& spec, const ON_Curve* custom = nullptr)
{
    jw::Piece p;
    p.piece = "ring";
    const double r = 17.35 / 2;
    ON_Circle inner(ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis), r);
    std::string why;
    ON_Plane xy = ON_xy_plane;
    auto band = dn::ringShank(inner, spec, 1, custom, custom ? &xy : nullptr, why);
    if (!band) std::printf("  no band: %s\n", why.c_str());
    CHECK(band != nullptr);
    if (band) p.parts.push_back(part(std::move(band), "shank"));
    p.hasBand = true;
    p.axis = ON_Line(ON_3dPoint(-2, 0, 0), ON_3dPoint(2, 0, 0));
    p.innerRadius = r;
    jw::Unit u;
    u.face = ON_Plane(ON_3dPoint(0, 0, r + 2), ON_3dVector::XAxis, ON_3dVector::YAxis);
    p.units.push_back(u);
    return p;
}

}  // namespace

// ---------------------------------------------------------------- the table

TEST(jewel66e_processes_table)
{
    const auto& all = jr::standards();
    CHECK(all.size() == 4);  // card 66G: and "hand" (sheet and wire at the bench)
    const jr::Standard* cast = jr::standard("casting");
    const jr::Standard* resin = jr::standard("resin_print");
    const jr::Standard* metal = jr::standard("metal_print");
    CHECK(cast && resin && metal);
    if (!cast || !resin || !metal) return;
    CHECK(jr::defaultStandard().id == "casting");
    // Casting walls 0.6 to 0.8 (the card); printing in metal thicker; resin prints carry supports.
    CHECK(std::abs(cast->minWall - 0.6) < 1e-9 && std::abs(cast->goodWall - 0.8) < 1e-9);
    CHECK(metal->minWall > cast->minWall && metal->minProng > cast->minProng && metal->minWire > cast->minWire);
    CHECK(resin->overhangDeg > 0 && resin->supports && cast->overhangDeg == 0);
    CHECK(cast->casts() && resin->casts() && !metal->casts());
    // The bezel's own limit: 66A's default 0.5 mm bezel is not a thin wall.
    CHECK(cast->minBezelWall <= 0.5 && cast->minBezelWall < cast->minWall);
    CHECK(jr::standard("CAST") == cast && jr::standard("resin") == resin && jr::standard("metal") == metal && jr::standard("失蜡铸造") == cast);
    CHECK(jr::standard("pewter") == nullptr);
    jw::Piece p = ringOf({});
    jr::Report r;
    std::string why;
    jr::Options o;
    o.process = "pewter";
    CHECK(!jr::check(p, o, r, why) && why.find("casting") != std::string::npos);
    // A workshop's own copy wins.
    const std::string dir = std::string(DNURBS_SOURCE_DIR) + "/build/test_66e_tables";
    std::filesystem::create_directories(dir);
    if (FILE* f = std::fopen((dir + "/production.json").c_str(), "w")) {
        std::fputs("{\"default_process\": \"shop\", \"processes\": [{\"id\": \"shop\", \"name\": \"Our shop\", \"min_wall\": 0.9}]}", f);
        std::fclose(f);
    }
    dn::setJewelryTableFolder(dir);
    jr::reloadStandards();
    CHECK(jr::standards().size() == 1 && jr::defaultStandard().id == "shop" && std::abs(jr::defaultStandard().minWall - 0.9) < 1e-9);
    dn::setJewelryTableFolder({});
    jr::reloadStandards();
    CHECK(jr::standards().size() == 4);
}

// ---------------------------------------------------------------- faulty pieces

TEST(jewel66e_thin_band_caught)
{
    dn::ShankSpec thin;
    thin.profile = dn::ShankProfile::Flat, thin.width = 2.5, thin.thickness = 0.42;
    jw::Piece p = ringOf(thin);
    const jr::Report r = checked(p);
    if (survey()) print("thin band", r, true);
    const jr::Item* w = find(r, "wall", "fail");
    CHECK(w != nullptr);
    if (w) {
        CHECK(w->value <= 0.425 && w->value > 0.2);  // the band's 0.42, less at its rounded edges
        CHECK(std::abs(w->by - (0.6 - w->value)) < 1e-9 && w->by > 0.13);
        CHECK(w->hasAt && w->part == "shank 1");
        // Where: on the band (between the inner and outer circle).
        const double rr = std::hypot(w->at.y, w->at.z);
        CHECK(rr > 17.35 / 2 - 0.02 && rr < 17.35 / 2 + 0.45);
        CHECK(w->text.find("0.6 mm casting") != std::string::npos);
    }
    CHECK(!r.ready());
    // Printing in metal is stricter still; the same band at 1.8 mm is fine.
    const jr::Report m = checked(p, "metal_print");
    const jr::Item* wm = find(m, "wall", "fail");
    CHECK(wm && wm->by > w->by);
    dn::ShankSpec ok;
    ok.width = 2.5, ok.thickness = 1.8;
    const jr::Report good = checked(ringOf(ok));
    CHECK(!find(good, "wall", "fail") && find(good, "wall", "pass"));
}

TEST(jewel66e_prong_below_girdle_caught)
{
    jp::Params pp;
    pp.type = "solitaire";
    jp::Built b;
    std::string why;
    CHECK(jp::build(pp, b, why));
    // The piece as made: every prong grips.
    if (std::getenv("DNURBS_66E_PARTS"))
        for (size_t i = 0; i < b.piece.parts.size(); ++i) {
            const ON_BoundingBox bb = b.piece.parts[i].geometry->BoundingBox();
            std::printf("  part %zu %s/%s: %.3f %.3f %.3f .. %.3f %.3f %.3f\n", i, b.piece.parts[i].role.c_str(), b.partOf[i].c_str(), bb.m_min.x, bb.m_min.y, bb.m_min.z,
                        bb.m_max.x, bb.m_max.y, bb.m_max.z);
        }
    const jr::Report before = checked(b.piece);
    if (survey()) print("solitaire as made", before, true);
    CHECK(!find(before, "grip", "fail"));
    CHECK(find(before, "symmetry", "pass") != nullptr);
    // One prong cut off 0.3 mm below the centre stone's girdle top.
    std::optional<dn::GemInfo> centre;
    for (const auto& q : b.piece.parts)
        if (auto g = dn::gemOf(*q.geometry); g && (!centre || g->spec.width > centre->spec.width)) centre = g;
    CHECK(centre.has_value());
    if (!centre) return;
    const double gt = dn::gemGirdleTop(centre->spec);
    const ON_3dPoint cut = centre->frame.origin + centre->frame.zaxis * ((gt - 0.3) * centre->scale);
    jw::Piece p = b.piece;
    int cutIndex = -1;
    for (size_t i = 0; i < p.parts.size(); ++i) {
        if (p.parts[i].role != "prong") continue;
        const auto* br = ON_Brep::Cast(p.parts[i].geometry.get());
        if (!br) continue;
        ON_BoundingBox bb = br->BoundingBox();
        auto below = box(bb.m_min.x - 1, bb.m_min.y - 1, bb.m_min.z - 1, bb.m_max.x + 1, bb.m_max.y + 1, cut.z);
        auto res = dn::booleanSolids(*br, *below, dn::BooleanOp::Intersection, 1e-4);
        CHECK(!res.breps.empty());
        if (res.breps.empty()) return;
        p.parts[i].geometry = share(std::move(res.breps.front()));
        cutIndex = int(i);
        break;
    }
    CHECK(cutIndex >= 0);
    const jr::Report r = checked(p);
    if (survey()) print("prong cut below the girdle", r, true);
    const jr::Item* g = find(r, "grip", "fail");
    CHECK(g != nullptr);
    if (g) {
        CHECK(g->partIndex == cutIndex);
        CHECK(std::abs(g->value - (-0.3)) < 0.06);  // its top 0.3 below the girdle's top
        CHECK(std::abs(g->by - (0.3 + 0.15)) < 0.06);
        CHECK(g->hasAt && std::abs(g->at.z - cut.z) < 0.06);
        CHECK(g->text.find("below the girdle") != std::string::npos);
    }
    CHECK(countLevel(r, "grip", "fail") == 1);
    // The heights now differ: a warning names the cut prong.
    const jr::Item* s = find(r, "symmetry", "warn");
    CHECK(s && s->partIndex == cutIndex);
}

TEST(jewel66e_stone_through_metal_caught)
{
    // A 6 mm round stone over a 1.2 mm plate with no seat cut: its pavilion runs through and out of the back.
    jw::Piece p;
    p.piece = "pendant";
    p.parts.push_back(part(box(-6, -6, 0, 6, 6, 1.2), "plate"));
    const dn::GemSpec spec = dn::standardGem(dn::GemCut::Round, 6);
    const double girdleZ = 1.5;
    ON_Plane frame(ON_3dPoint(0, 0, girdleZ), ON_3dVector::XAxis, ON_3dVector::YAxis);
    auto gem = dn::gemBrep(spec, frame, 1);
    CHECK(gem != nullptr);
    p.parts.push_back(part(std::move(gem), "gem"));
    jw::Unit u;
    u.face = ON_Plane(ON_3dPoint(0, 0, 1.2), ON_3dVector::XAxis, ON_3dVector::YAxis);
    p.units.push_back(u);
    const jr::Report r = checked(p);
    if (survey()) print("stone through a plate", r, true);
    const jr::Item* t = find(r, "stone_through", "fail");
    CHECK(t != nullptr);
    if (t) {
        const double culetZ = girdleZ + dn::gemCuletBottom(spec);
        CHECK(std::abs(t->by - (0 - culetZ)) < 0.02);  // the culet is this far below the plate's back (z 0)
        CHECK(t->hasAt && std::abs(t->at.z - culetZ) < 1e-6 && std::abs(t->at.x) < 1e-6);
        CHECK(t->part == "stone 1");
    }
    // Its seat is not cut either (a warning, GemCutter's job).
    CHECK(find(r, "stone_seat", "warn") != nullptr);
    // The same stone sitting in a cut seat (GemCutter): nothing pokes through.
    jw::Piece q = p;
    auto gi = dn::gemOf(*q.parts[1].geometry);
    CHECK(gi.has_value());
    if (!gi) return;
    auto cutter = dn::gemCutter(*gi, dn::CutterSpec{});
    auto plate = ON_Brep::Cast(q.parts[0].geometry.get());
    auto res = dn::booleanSolids(*plate, *cutter, dn::BooleanOp::Difference, 1e-4);
    CHECK(!res.breps.empty());
    if (res.breps.empty()) return;
    q.parts[0].geometry = share(std::move(res.breps.front()));
    const jr::Report r2 = checked(q);
    if (survey()) print("stone in a cut seat", r2, true);
    CHECK(!find(r2, "stone_through", "fail") && !find(r2, "stone_seat", "warn"));
}

TEST(jewel66e_sharp_inside_band_caught)
{
    // A band narrower outside than inside: its inside edges are knife edges.
    ON_Polyline pl;
    pl.Append(ON_3dPoint(-1.5, 0, 0)), pl.Append(ON_3dPoint(1.5, 0, 0)), pl.Append(ON_3dPoint(0.8, 1.8, 0)), pl.Append(ON_3dPoint(-0.8, 1.8, 0));
    pl.Append(ON_3dPoint(-1.5, 0, 0));
    ON_PolylineCurve custom(pl);
    dn::ShankSpec spec;
    spec.profile = dn::ShankProfile::Curve, spec.width = 3, spec.thickness = 1.8;
    const jr::Report r = checked(ringOf(spec, &custom));
    if (survey()) print("knife inside edge", r, true);
    const jr::Item* e = find(r, "inside_edge", "fail");
    CHECK(e != nullptr);
    if (e) {
        const double want = std::atan2(1.8, 0.7) * 180 / ON_PI;  // 68.7 degrees
        CHECK(std::abs(e->value - want) < 3);
        CHECK(std::abs(e->by - (80 - e->value)) < 1e-9);
        CHECK(e->unit == "deg" && e->hasAt);
        // At the inside, at the bottom of the ring, on an edge.
        CHECK(e->at.z < -8 && std::abs(std::hypot(e->at.y, e->at.z) - 17.35 / 2) < 0.05 && std::abs(std::abs(e->at.x) - 1.5) < 0.1);
    }
    // A plain D band: a standard fit, not sharp; a round band: a comfort fit.
    dn::ShankSpec d;
    const jr::Report rd = checked(ringOf(d));
    if (survey()) print("D band", rd, true);
    CHECK(find(rd, "inside_edge", "pass") && find(rd, "comfort", "info"));
    dn::ShankSpec round;
    round.profile = dn::ShankProfile::Round;
    const jr::Report rr = checked(ringOf(round));
    CHECK(find(rr, "inside_edge", "pass") && find(rr, "comfort", "pass"));
}

TEST(jewel66e_overhang_caught)
{
    // A standing plate with a shelf sticking out of it: the shelf's underside hangs flat in the air.
    jw::Piece p;
    p.piece = "pendant";
    p.parts.push_back(part(box(0, 0, 0, 10, 1.2, 10), "plate"));
    p.parts.push_back(part(box(0, 1.2, 5, 10, 5.2, 6), "plate"));
    const jr::Report cast = checked(p);
    const jr::Report r = checked(p, "resin_print");
    if (survey()) print("shelf (resin print)", r, true);
    const jr::Item* o = find(r, "overhang", "warn");
    CHECK(o != nullptr);
    if (o) {
        CHECK(std::abs(o->value - 40) < 1.0);  // 10 x 4 mm under the shelf
        CHECK(o->hasAt && std::abs(o->at.z - 5) < 1e-6 && std::abs(o->at.x - 5) < 0.2 && std::abs(o->at.y - 3.2) < 0.2);
        CHECK(o->text.find("supports") != std::string::npos);
    }
    // Casting does not mind; it says so.
    CHECK(find(cast, "overhang", "info") && !find(cast, "overhang", "warn"));
    CHECK(find(r, "connected", "pass") != nullptr);
}

TEST(jewel66e_floating_part_and_stone_gap)
{
    jw::Piece p;
    p.piece = "pendant";
    p.parts.push_back(part(box(-6, -6, 0, 6, 6, 1.2), "plate"));
    p.parts.push_back(part(box(8, -1, 0, 10, 1, 1.2), "plate"));  // 2 mm off the edge
    // Two 3 mm stones 0.04 mm apart.
    const dn::GemSpec spec = dn::standardGem(dn::GemCut::Round, 3);
    p.parts.push_back(part(dn::gemBrep(spec, ON_Plane(ON_3dPoint(-1.52, 0, 3), ON_3dVector::XAxis, ON_3dVector::YAxis), 1), "gem"));
    p.parts.push_back(part(dn::gemBrep(spec, ON_Plane(ON_3dPoint(1.52, 0, 3), ON_3dVector::XAxis, ON_3dVector::YAxis), 1), "gem"));
    const jr::Report r = checked(p);
    if (survey()) print("floating part, crowded stones", r, true);
    const jr::Item* f = find(r, "connected", "fail");
    CHECK(f && std::abs(f->value - 2) < 0.05 && f->partIndex == 1);
    const jr::Item* g = find(r, "stone_gap", "fail");
    CHECK(g && std::abs(g->value - 0.04) < 0.02 && std::abs(g->at.x) < 0.05);
    CHECK(std::abs(r.carats - 2 * dn::gemCarats(spec)) < 1e-9 && r.gems == 2);
    // The plates weigh what their volume says (in 18K yellow, overlaps once).
    CHECK(std::abs(r.metalMm3 - (12 * 12 * 1.2 + 2 * 2 * 1.2)) < 2.0);
}

// ---------------------------------------------------------------- the pieces we make

TEST(jewel66e_every_type_checked)
{
    std::map<std::string, int> fails, warns;
    double slowest = 0;
    for (const auto& id : jp::typeIds()) {
        if (const char* only = std::getenv("DNURBS_66E_ONLY"); only && id != only) continue;
        jp::Params pp;
        pp.type = id;
        jp::Built b;
        std::string why;
        if (!jp::build(pp, b, why)) {
            std::printf("  %s not made: %s\n", id.c_str(), why.c_str());
            CHECK(false);
            continue;
        }
        const jr::Report r = checked(b.piece);
        slowest = std::max(slowest, r.seconds);
        if (survey()) print(id, r);
        for (const auto& it : r.items) {
            if (it.level == "fail") ++fails[id + " " + it.check];
            if (it.level == "warn") ++warns[id + " " + it.check];
        }
        CHECK(r.grams > 0);
        CHECK(find(r, "weight", "info") != nullptr);
        CHECK(!r.sprues.empty());
    }
    if (survey()) {
        for (const auto& [k, n] : fails) std::printf("  fail: %s x%d\n", k.c_str(), n);
        for (const auto& [k, n] : warns) std::printf("  warn: %s x%d\n", k.c_str(), n);
        std::printf("  slowest check %.2f s\n", slowest);
    }
    if (std::getenv("DNURBS_66E_ONLY")) return;
    // Made to be made: these pass outright.
    for (const char* ready : {"plain-band", "signet", "bangle", "hoop", "split-shank"}) {
        bool clean = true;
        for (const auto& [k, n] : fails) clean = clean && k.rfind(std::string(ready) + " ", 0) != 0;
        if (!clean) std::printf("  %s is not ready any more\n", ready);
        CHECK(clean);
    }
    // Card 66E-2: the solitaire's one finding (card 66E's report: its setting did not touch the band) is gone, and so is
    // every setting standing free of its band or bail.
    for (const char* id : {"solitaire", "halo", "three-stone", "solitaire-pendant", "halo-pendant", "stud", "tag", "brooch", "crossover"})
        CHECK(!fails.count(std::string(id) + " connected"));
    CHECK(slowest < 20);
}

TEST(jewel66e_every_style_entry_checked)
{
    if (!survey()) return;
    // Card 66E-2: the whole library (card 66A's 20 entries and card 66D's 25), each on its pieces.
    for (const auto& id : jw::styleIds()) {
            if (const char* only = std::getenv("DNURBS_66E_ONLY"); only && id != only) continue;
            jw::Json st;
            std::string why;
            if (!jw::styleLibrary().resolve(id, st, why)) continue;
            for (const auto& piece : jw::piecesOf(st)) {
                jw::Piece p;
                if (!jw::buildId(id, piece, p, why)) {
                    std::printf("  %s on %s not made: %s\n", id.c_str(), piece.c_str(), why.c_str());
                    continue;
                }
                print(id + " on " + piece, checked(p));
            }
        }
}

// ---------------------------------------------------------------- over MCP's check, and on every JewelryPiece

TEST(jewel66e_check_over_a_document)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("JewelryPiece", "Type=solitaire RingSize=US:7");
    CHECK(doc.objects().size() > 4);
    dn::CheckRequest q;
    q.checks = {"jewelry_ready"};
    const dn::Info a = dn::runChecks(doc, q);
    CHECK(!a.get("error"));
    const dn::Info* results = a.get("results");
    CHECK(results && !results->list.empty());
    bool piece = false, ids = false, walls = false;
    if (results)
        for (const auto& r : results->list) {
            const dn::Info* item = r.get("item");
            if (item && item->text == "piece") {
                piece = true;
                const dn::Info* g = r.get("grams");
                CHECK(g && g->number > 2 && g->number < 8);
                const dn::Info* sp = r.get("sprues");
                CHECK(sp && !sp->list.empty());
            }
            if (item && item->text == "wall") walls = true;
            if (r.get("id")) ids = true;
        }
    CHECK(piece && walls && ids);
    // A process given alone asks for the check (MCP's check process=resin_print, its checks list left out).
    dn::CheckRequest byProcess;
    byProcess.process = "resin_print";
    const dn::Info b2 = dn::runChecks(doc, byProcess);
    bool ran = false;
    if (const dn::Info* rs = b2.get("results"))
        for (const auto& r : rs->list)
            if (const dn::Info* p = r.get("process")) ran = ran || p->text == "resin_print";
    CHECK(ran);
    // Another process by name; an unknown one refused with the names.
    q.process = "metal_print";
    CHECK(!dn::runChecks(doc, q).get("error"));
    q.process = "pewter";
    const dn::Info bad = dn::runChecks(doc, q);
    CHECK(bad.get("error") && bad.get("error")->text.find("resin_print") != std::string::npos);
    CHECK(std::find(dn::checkNames().begin(), dn::checkNames().end(), "jewelry_ready") != dn::checkNames().end());
}

TEST(jewel66e_piece_hook_and_size_set)
{
    jr::installPieceHook();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("JewelryPiece", "Type=solitaire Sizes=US:5,US:9");
    if (survey()) std::printf("%s", said.c_str());
    // Each piece of the set says what the check found (or "no problem"), not "not in yet".
    CHECK(said.find("not in yet") == std::string::npos);
    CHECK(said.find("check:") != std::string::npos);
    // A thin band through the hook: its problem comes back on the piece.
    jp::Params pp;
    pp.type = "plain-band";
    pp.values["band_thickness"] = "0.4";
    jp::Built b;
    std::string why;
    CHECK(jp::build(pp, b, why));
    bool noted = false;
    for (const auto& n : b.piece.notes) noted = noted || (n.find("check:") != std::string::npos && n.find("wall") != std::string::npos);
    CHECK(noted);
    jp::setCheckHook({});
}

// ---------------------------------------------------------------- MakeReady's parts

TEST(jewel66e_nest_plate_tree_functions)
{
    namespace pr = dn::production;
    // Nesting: ten 100 x 60 rectangles and five L shapes on 600 x 400 sheets, none overlapping, inside the margin.
    std::vector<pr::NestPart> parts;
    pr::NestPart rect;
    rect.outline = {ON_2dPoint(0, 0), ON_2dPoint(100, 0), ON_2dPoint(100, 60), ON_2dPoint(0, 60)};
    rect.copies = 10;
    pr::NestPart ell;
    ell.outline = {ON_2dPoint(0, 0), ON_2dPoint(120, 0), ON_2dPoint(120, 30), ON_2dPoint(30, 30), ON_2dPoint(30, 90), ON_2dPoint(0, 90)};
    ell.copies = 5;
    parts.push_back(rect), parts.push_back(ell);
    pr::NestSettings ns;
    ns.sheetX = 600, ns.sheetY = 400, ns.gap = 2, ns.kerf = 0.2, ns.margin = 5;
    const pr::SheetNest nest = pr::nestSheets(parts, ns);
    CHECK(nest.unplaced == 0 && nest.places.size() == 15 && nest.sheets == 1);
    std::vector<std::vector<ON_2dPoint>> placed;
    for (const auto& p : nest.places) {
        std::vector<ON_2dPoint> poly;
        for (const auto& q : parts[size_t(p.part)].outline) {
            ON_3dPoint w(q.x, q.y, 0);
            w.Transform(p.xform());
            poly.push_back(ON_2dPoint(w.x, w.y));
            CHECK(w.x >= ns.margin - 1e-6 && w.y >= ns.margin - 1e-6 && w.x <= ns.sheetX - ns.margin + 1e-6 && w.y <= ns.sheetY - ns.margin + 1e-6);
        }
        placed.push_back(poly);
    }
    // No two overlapping: points along each outline's edges never inside another.
    int overlaps = 0;
    for (size_t i = 0; i < placed.size(); ++i)
        for (size_t j = 0; j < placed.size(); ++j) {
            if (i == j) continue;
            for (size_t k = 0; k < placed[j].size(); ++k) {
                const ON_2dPoint a = placed[j][k], b = placed[j][(k + 1) % placed[j].size()];
                for (int t = 1; t < 10; ++t)
                    if (dn::production::insidePolygon(placed[i], a + (b - a) * (t / 10.0))) ++overlaps;
            }
        }
    CHECK(overlaps == 0);
    CHECK(!nest.use.empty() && std::abs(nest.use[0] - (10 * 6000.0 + 5 * (120 * 30 + 30 * 60)) / (600.0 * 400)) < 1e-6);
    pr::NestPart huge;
    huge.outline = {ON_2dPoint(0, 0), ON_2dPoint(700, 0), ON_2dPoint(700, 10), ON_2dPoint(0, 10)};
    CHECK(pr::nestSheets({huge}, ns).unplaced == 1);

    // Beds: 30 footprints of 30 x 18 on 130 x 80 beds: more than one bed, none past the edge.
    pr::PlateSettings ps;
    const pr::PlateLayout lay = pr::plateLayout({{30, 18, 30}}, ps);
    CHECK(lay.plates >= 2 && lay.unplaced == 0 && lay.places.size() == 30);
    for (const auto& p : lay.places) {
        const double w = p.turned ? 18 : 30, h = p.turned ? 30 : 18;
        CHECK(p.x >= ps.margin - 1e-9 && p.y >= ps.margin - 1e-9 && p.x + w <= ps.bedX - ps.margin + 1e-9 && p.y + h <= ps.bedY - ps.margin + 1e-9);
    }
    const pr::PlateLayout tall = pr::plateLayout({{10, 60, 1}}, ps);
    CHECK(tall.places.size() == 1 && tall.places[0].turned);

    // The tree: 8 rings on a trunk, each on its sprue's far end, above the button.
    dn::ShankSpec spec;
    jw::Piece ring = ringOf(spec);
    pr::TreePiece tp;
    tp.mesh = dn::exportMesh(*ring.parts[0].geometry, 1);
    tp.sprueAt = ON_3dPoint(0, 0, -17.35 / 2 - 1.8);
    tp.sprueOut = -ON_3dVector::ZAxis;
    tp.sprueDiameter = 2;
    tp.copies = 8;
    pr::TreeSettings ts;
    const pr::CastingTree tree = pr::castingTree({tp}, ts);
    CHECK(tree.pieces.size() == 8 && tree.sprues.size() == 8 && tree.tiers >= 1);
    CHECK(tree.height > ts.buttonHeight && tree.treeVolume > 0);
    for (size_t i = 0; i < tree.pieces.size(); ++i) {
        ON_3dPoint s = tp.sprueAt;
        s.Transform(tree.placed[i]);
        ON_BoundingBox sb;
        tree.sprues[i].GetBoundingBox(sb);
        CHECK(sb.MinimumDistanceTo(s) < 0.6);
        CHECK(s.z > ts.buttonHeight);
        // The ring hangs away from the trunk.
        ON_BoundingBox pb;
        tree.pieces[i].GetBoundingBox(pb);
        CHECK(std::hypot(pb.Center().x, pb.Center().y) > ts.trunk / 2 + 2);
    }
}

TEST(jewel66e_make_ready_four_scales)
{
    // Jewelry: a solitaire, 4 copies: a resin bed with supports and a wax tree, after the jewelry check.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        std::string said;
        run.onMessage([&](const std::string& s) { said += s + "\n"; });
        run.start("JewelryPiece", "Type=solitaire");
        std::vector<dn::ObjectId> all;
        for (const auto& o : doc.objects()) all.push_back(o.id);
        const size_t before = all.size();
        doc.setSelection(all);
        said.clear();
        run.start("MakeReady", "Scale=Auto Copies=4");
        CHECK(!run.active());
        if (survey()) std::printf("%s", said.c_str());
        CHECK(said.find("Scale=Jewelry") != std::string::npos && said.find("check jewelry_ready") != std::string::npos);
        CHECK(said.find("Casting tree: 4 pieces") != std::string::npos && said.find("supports") != std::string::npos);
        CHECK(doc.objects().size() > before + 8);
    }
    namespace pr = dn::production;
    auto boxGeo = [](double x0, double y0, double z0, double x1, double y1, double z1) {
        return std::shared_ptr<const ON_Geometry>(box(x0, y0, z0, x1, y1, z1).release());
    };
    // Product: an L bracket with an arm hanging over: supports under the arm.
    {
        pr::ReadyRequest rq;
        rq.scale = "Product";
        const auto r = pr::makeReady({{boxGeo(0, 0, 0, 20, 40, 60), "upright", {}, 1}, {boxGeo(20, 0, 50, 80, 40, 60), "arm", {}, 2}}, rq);
        if (survey()) std::printf("%s\n", r.text().c_str());
        CHECK(r.scale == "Product" && r.plates == 1);
        CHECK(r.text().find("filament") != std::string::npos);
        // Turned to lie on its side, nothing hangs over.
        CHECK(r.supports == 0 && r.text().find("turned to need the least support") != std::string::npos);
        // A ball needs supports however it lies.
        std::shared_ptr<const ON_Geometry> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 30), 30)));
        const auto rb = pr::makeReady({{ball, "ball", {}, 1}}, rq);
        CHECK(rb.plates == 1 && rb.supports > 10);
    }
    // Sculpture: a column 1.5 m tall and 400 across: three parts, hollowed, each gated.
    {
        ON_Cylinder cyl(ON_Circle(ON_xy_plane, 200), 1500);
        std::shared_ptr<const ON_Geometry> col(ON_BrepCylinder(cyl, true, true));
        pr::ReadyRequest rq;
        rq.scale = "Sculpture";
        const auto r = pr::makeReady({{col, "column", {}, 1}}, rq);
        if (survey()) std::printf("%s\n", r.text().c_str());
        CHECK(r.castParts == 3 && r.hollowed == 3 && r.gates >= 3 && r.vents >= 1);
        CHECK(r.text().find("Hollow: 3 of 3") != std::string::npos);
    }
    // Architecture: a block with a cantilever, in metres: a 1:200 model with supports under the cantilever, and its
    // flat faces nested on boards.
    {
        pr::ReadyRequest rq;
        rq.scale = "Architecture";
        rq.units = ON::LengthUnitSystem::Meters;
        const auto r = pr::makeReady({{boxGeo(0, 0, 0, 20, 14, 18), "block", {}, 1}, {boxGeo(20, 0, 12, 32, 14, 18), "cantilever", {}, 2}}, rq);
        if (survey()) std::printf("%s\n", r.text().c_str());
        CHECK(r.plates == 1 && r.supports > 0);
        CHECK(r.nested == 12 && r.sheets >= 1);
        CHECK(r.text().find("1:200") != std::string::npos);
        // The model on the bed is at 1:200: the 32 m building is 160 mm long.
        ON_BoundingBox onBed;
        for (const auto& m : r.made)
            if (m.mesh && m.name.rfind("print / ", 0) == 0) onBed.Union(m.geometry->BoundingBox());
        CHECK(std::abs(onBed.Diagonal().x - 0.16) < 1e-3);
    }
    // The same cube at each scale: each scale's own steps.
    {
        pr::ReadyRequest rq;
        std::map<std::string, std::string> steps;
        for (const std::string s : {"Jewelry", "Product", "Sculpture", "Architecture"}) {
            rq.scale = s;
            const auto r = pr::makeReady({{boxGeo(0, 0, 0, 20, 20, 20), "cube", {}, 1}}, rq);
            std::string all;
            for (const auto& x : r.steps) all += x + " ";
            steps[s] = all;
        }
        CHECK(steps["Jewelry"] == "print tree " && steps["Product"] == "print " && steps["Sculpture"] == "split hollow gating " && steps["Architecture"] == "print cut ");
    }
}

TEST(jewel66e_make_ready_node)
{
    using dn::nodes::Value;
    dn::Document doc;
    dn::nodes::Graph g;
    const auto n = g.add("make.ready");
    std::shared_ptr<const ON_Geometry> b(box(0, 0, 0, 30, 20, 10).release());
    g.setValue(n, "Geometry", {Value::geometry(b)});
    g.setValue(n, "Scale", {Value::text("Product")});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    const auto* s = g.state(n);
    CHECK(s && s->error.empty());
    if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    if (s && s->outputs.size() == 3) {
        CHECK(s->outputs[0].size() == 2);  // the bed's outline and the part
        CHECK(s->outputs[2].size() == 1);
        if (!s->outputs[2].empty()) CHECK(s->outputs[2][0].asText() && s->outputs[2][0].asText()->find("Print (filament)") != std::string::npos);
    }
}


// Survey only: the sculpture scene of the pictures, timed (DNURBS_66E_DEBUG prints each step).
TEST(jewel66e_survey_sculpture_scene)
{
    if (!survey()) return;
    namespace pr = dn::production;
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 180), 400);
    std::unique_ptr<ON_Brep> a(ON_BrepCylinder(cyl, true, true));
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 650), 300)));
    std::unique_ptr<ON_Brep> h(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 1150), 220)));
    auto u0 = dn::booleanSolids(*a, *b, dn::BooleanOp::Union, 0.01);
    CHECK(!u0.breps.empty());
    if (u0.breps.empty()) return;
    auto u = dn::booleanSolids(*u0.breps.front(), *h, dn::BooleanOp::Union, 0.01);
    CHECK(!u.breps.empty());
    if (u.breps.empty()) return;
    pr::ReadyRequest rq;
    rq.scale = "Sculpture";
    const auto r = pr::makeReady({{std::shared_ptr<const ON_Geometry>(u.breps.front().release()), "figure", {}, 1}}, rq);
    std::printf("%s\n", r.text().c_str());
}
