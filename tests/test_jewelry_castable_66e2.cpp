// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E-2 (docs/commands/batch66_jewelry_language.md "66E-2"): the builders' pieces made castable, as card 66E's
// check jewelry_ready found them. Settings joined to their bands and bails, claws thick enough and bent over the crown,
// stones kept out of the finger and seated, and the 66N-2 make nodes on card 66E's functions.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "core/Jewelry.h"
#include "core/JewelNodes.h"
#include "core/JewelryPave.h"
#include "core/JewelryPiece.h"
#include "core/JewelryReady.h"
#include "core/JewelryStyle.h"
#include "core/MakeReady.h"
#include "core/MakeTools66n.h"
#include "core/ProductionMesh.h"
#include "core/nodes/Json.h"
#include "core/ScaleTools.h"
#include "testing.h"
#include "timing.h"

namespace jp = dn::jewelry::piece;
namespace jw = dn::jewelry;
namespace jr = dn::jewelry::ready;
namespace mk = dn::maketools;
namespace pr = dn::production;

namespace {

jr::Report checkType(const std::string& id, jp::Built* keep = nullptr)
{
    jp::Params pp;
    pp.type = id;
    jp::Built b;
    std::string why;
    jr::Report r;
    if (!jp::build(pp, b, why)) {
        std::printf("  %s not made: %s\n", id.c_str(), why.c_str());
        CHECK(false);
        return r;
    }
    jr::Options o;
    CHECK(jr::check(b.piece, o, r, why));
    if (keep) *keep = b;
    return r;
}

int fails(const jr::Report& r, const std::string& check)
{
    int n = 0;
    for (const auto& it : r.items) n += it.level == "fail" && (check.empty() || it.check == check);
    return n;
}

void printFails(const std::string& what, const jr::Report& r)
{
    for (const auto& it : r.items)
        if (it.level == "fail") std::printf("  %s [fail] %s: %s\n", what.c_str(), it.check.c_str(), it.text.c_str());
}

}  // namespace

TEST(jewel66e2_settings_joined_to_band_and_bail)
{
    // Card 66E's worst finding: the setting stood beside the band, the bail in front of the head.
    for (const char* id : {"solitaire", "halo", "three-stone", "solitaire-pendant", "halo-pendant", "stud", "tag", "drop", "crossover", "brooch"}) {
        const jr::Report r = checkType(id);
        if (fails(r, "connected")) printFails(id, r);
        CHECK(fails(r, "connected") == 0);
    }
}

TEST(jewel66e2_claws_castable_and_stones_held)
{
    // Every claw at the casting minimum (66E: 0.45 under 2.5 mm stones, 0.6 over), the tension stone out of the finger.
    for (const char* id : {"three-stone", "crossover", "tennis", "tension", "eternity", "ear-cuff"}) {
        const jr::Report r = checkType(id);
        if (fails(r, "")) printFails(id, r);
        CHECK(fails(r, "wall") == 0);
        CHECK(fails(r, "finger") == 0);
        CHECK(fails(r, "grip") == 0);
    }
    // The tension stone's culet clear of the inside.
    jp::Built t;
    checkType("tension", &t);
    for (const auto& p : t.piece.parts)
        if (p.role == "gem")
            if (auto gi = dn::gemOf(*p.geometry)) {
                const ON_3dPoint culet = gi->frame.origin + gi->frame.zaxis * dn::gemCuletBottom(gi->spec);
                CHECK(std::hypot(culet.y, culet.z) >= t.piece.innerRadius + 0.05);
            }
}

TEST(jewel66e2_seats_cut_on_pave)
{
    // The eternity's stones sit in seats cut in the band: none of its pavilions in metal (no stone_seat warnings).
    jp::Built b;
    const jr::Report r = checkType("eternity", &b);
    int seat = 0;
    for (const auto& it : r.items) seat += it.check == "stone_seat" && it.level == "warn";
    CHECK(seat == 0);
    // The band is one solid still.
    int bands = 0;
    for (const auto& p : b.piece.parts) bands += p.role == "shank";
    CHECK(bands == 1);
}

TEST(jewel66e2_node_claws_bend_over_crown)
{
    // hold.prongs on a 6.5 mm round: claws bend in over the crown, their tips' inner sides past the girdle, their feet
    // at the culet (not a diameter below it).
    const dn::GemSpec g = dn::standardGem(dn::GemCut::Round, 6.5);
    auto gem = dn::gemBrep(g, ON_xy_plane, 1);
    CHECK(gem != nullptr);
    if (!gem) return;
    const auto shape = dn::scaletools::shapeOfGem(*dn::gemOf(*gem));
    dn::jewelnodes::ProngSet ps;
    ps.diameter = 0.7;
    const auto claws = dn::jewelnodes::prongs({shape}, {}, ps);
    CHECK(claws.size() >= 4);
    const double girdleR = 0.5 * g.width, culet = dn::gemCuletBottom(g);
    int tips = 0;
    for (const auto& c : claws) {
        ON_BoundingBox b;
        c->GetTightBoundingBox(b);
        CHECK(b.m_min.z > culet - 0.5 * ps.diameter - 0.05);  // not a diameter below the culet
        if (b.m_max.z > dn::gemGirdleTop(g)) {
            // the claw's innermost reach near its top: inside the girdle
            double inner = 1e9;
            const pr::SolidMesh m = pr::SolidMesh::of(*c, 2);
            for (const ON_3dPoint& q : m.points())
                if (q.z > dn::gemGirdleTop(g)) inner = std::min(inner, std::hypot(q.x, q.y));
            if (inner < girdleR - 0.15) ++tips;
        }
    }
    CHECK(tips >= 4);
}

TEST(jewel66e2_make_nodes_share_66e)
{
    // make.tree's function is card 66E's tree: the same tiers for the same parts, the solids on its lines.
    std::vector<ON_BoundingBox> parts;
    for (int i = 0; i < 9; ++i) parts.push_back(ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(20 + i, 18, 3)));
    mk::TreeSettings ts;
    const auto t = mk::castingTree(parts, ON_3dPoint::Origin, ts);
    CHECK(t.why.empty() && t.levels == 2 && t.tree.size() == parts.size() + 2);
    std::vector<pr::TreePiece> pieces;
    for (const auto& b : parts) {
        pr::TreePiece tp;
        tp.mesh = pr::boxMesh(b);
        tp.sprueAt = ON_3dPoint(b.Center().x, b.Center().y, b.m_min.z);
        tp.sprueOut = -ON_3dVector::ZAxis;
        tp.sprueDiameter = ts.sprue;
        pieces.push_back(tp);
    }
    pr::TreeSettings ps;
    ps.trunk = ts.trunk, ps.button = 3.2 * ts.trunk, ps.buttonHeight = 1.2 * ts.trunk, ps.sprueLength = std::max(ts.gap, ts.trunk) * 1.2;
    ps.angleDeg = ts.angle, ps.gap = ts.gap, ps.perTier = ts.around;
    const auto ref = pr::castingTree(pieces, ps);
    CHECK(ref.tiers == t.levels && std::abs(ref.height - t.height) < 1e-9);
    for (size_t i = 0; i < parts.size() && i < ref.placed.size(); ++i) {
        ON_3dPoint a(1, 2, 3), b(1, 2, 3);
        a.Transform(t.moves[i]), b.Transform(ref.placed[i]);
        CHECK(a.DistanceTo(b) < 1e-9);
    }
    // make.layout's: card 66E's rows on the one plate.
    std::vector<ON_BoundingBox> tiles(11, ON_BoundingBox(ON_3dPoint(0, 0, 5), ON_3dPoint(30, 20, 9)));
    const auto lay = mk::plateLayout(tiles, 120, 68, 2, true, ON_3dPoint::Origin);
    pr::PlateSettings pls;
    pls.bedX = 120, pls.bedY = 68, pls.gap = 2, pls.margin = 2;
    const auto rows = pr::plateLayout(std::vector<pr::PlateItem>(11, pr::PlateItem{30, 20, 1}), pls);
    int onFirst = 0;
    for (const auto& p : rows.places) onFirst += p.plate == 0;
    CHECK(lay.count == onFirst && onFirst == 9);
    // filigree's twisted wire is 66N-1's rope: two strands.
    ON_ArcCurve ring(ON_Circle(ON_xy_plane, 8));
    const auto fl = mk::filigree({&ring}, "Twisted", 0.4, 0.001);
    dn::jewelnodes::RopeSet rs;
    rs.size = 0.4, rs.strands = 2, rs.lay = 1.2;
    const ON_3dVector up = ON_3dVector::ZAxis;
    const auto rope = dn::jewelnodes::rope(ring, rs, &up);
    CHECK(fl.breps.size() == rope.parts.size() && rope.parts.size() == 2);
}

TEST(jewel66e2_twisted_wire_round_centre_quick)
{
    // twisted_wire where=centre took over a minute and gigabytes: now as quick as round the edge.
    const char* entry = R"({"id": "own", "about": {"kind": "style", "name": "t"}, "build": {"moves": [
        {"move": "plate", "outline": "oval", "thickness": 0.9}, {"move": "centre", "share": 0.4, "setting": "bezel"},
        {"move": "twisted_wire", "where": "centre"}]}})";
    auto j = dn::json::parse(entry);
    CHECK(j.has_value());
    if (!j) return;
    for (const char* piece : {"ring", "pendant", "earrings", "bangle"}) {
        const auto t0 = std::chrono::steady_clock::now();
        jw::Piece p;
        std::string why;
        const bool ok = jw::build(*j, piece, p, why);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (!ok) std::printf("  not made: %s\n", why.c_str());
        std::printf("  twisted_wire round the centre on the %s: %.2f s, %zu parts\n", piece, s, p.parts.size());
        CHECK(ok && s < testing::loadScaled(10));
    }
}
