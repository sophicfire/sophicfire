// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66C (docs/commands/batch66_jewelry_language.md "66C"): the jewelry moves library on the shared move executor
// (each "jewelry:<name>"), with a range and a line each and the MCP list; the band, setting, surface, finish and form
// moves on the four test pieces (closed solids, sizes in millimetres, a move with nothing to work on says so); the metal
// and stone colours and the finishes (the viewport's texture code, the line drawing's light texture, the model's user
// text and colour), two-tone weights.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>

#include "core/CommandRunner.h"
#include "core/Diagram.h"
#include "core/DiagramMaterials.h"
#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/Jewelry.h"
#include "core/JewelryMoves.h"
#include "core/JewelryPreviews.h"
#include "core/JewelryStyle.h"
#include "core/nodes/Json.h"
#include "testing.h"
#include "timing.h"

namespace jw = dn::jewelry;
namespace jm = dn::jewelry::moves;
namespace pv = dn::jewelry::previews;
using Json = dn::json::Value;

namespace {

const char* kHead =
    R"({"move": "plate", "outline": "oval", "size": 0.62, "thickness": 0.8, "on": ["pendant", "earrings", "bangle"]},)"
    R"({"move": "centre", "size": 6.5, "setting": "prongs", "prongs": 4, "rise": 0.55, "head": "none", "on": ["ring"]},)"
    R"({"move": "centre", "share": 0.62, "setting": "prongs", "prongs": 4, "rise": 0.55, "head": "none", "on": ["pendant", "earrings", "bangle"]})";
const char* kPlate = R"({"move": "plate", "outline": "cushion", "thickness": 0.9, "size": 0.95})";

Json entry(const std::string& moves, const std::string& metal = "18KY")
{
    const std::string text = R"({"id": "t66c", "about": {"name": "t66c", "name_zh": "t66c", "kind": "style", "group": "moves"}, "piece": {"metal": ")" +
                             metal + R"("}, "build": {"moves": [)" + moves + "]}}";
    std::string why;
    auto j = dn::json::parse(text, &why);
    return j ? *j : Json::object();
}

bool made(const std::string& moves, const std::string& piece, jw::Piece& p, const std::string& metal = "18KY")
{
    std::string why;
    const bool ok = jw::build(entry(moves, metal), piece, p, why);
    if (!ok) std::printf("  build failed on the %s: %s\n", piece.c_str(), why.c_str());
    return ok;
}

int countRole(const jw::Piece& p, const std::string& role)
{
    return int(std::count_if(p.parts.begin(), p.parts.end(), [&](const jw::Part& x) { return x.role == role; }));
}

bool allSolid(const jw::Piece& p, std::string* which = nullptr)
{
    for (const jw::Part& x : p.parts) {
        const ON_Brep* b = ON_Brep::Cast(x.geometry.get());
        if (!b || !b->IsSolid()) {
            if (which) *which = x.role;
            return false;
        }
    }
    return true;
}

bool noted(const jw::Piece& p, const std::string& words)
{
    for (const std::string& n : p.notes)
        if (n.find(words) != std::string::npos) return true;
    return false;
}

double volumeOf(const jw::Part& part)
{
    const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
    double v = 0;
    if (b) dn::solidVolumeMm3(dn::Document(), *b, v);
    return v;
}

}  // namespace

TEST(jewel66c_moves_on_the_shared_executor)
{
    jm::ensureRegistered();
    const auto& names = jw::moveNames();
    CHECK(names.size() >= 40);
    int craft = 0;
    std::set<std::string> groups;
    for (const std::string& n : names) {
        const dn::form::MoveKind* k = dn::form::moveKind(std::string(jm::kPrefix) + n);
        CHECK(k != nullptr && k->made && k->translate);
        const jm::Info* i = jm::info(n);
        CHECK(i != nullptr);
        if (!i) continue;
        CHECK(!i->what.empty() && !i->whatZh.empty() && !i->params.empty());
        craft += i->craft;
        groups.insert(i->group);
        CHECK(jm::movesText().find("- " + n + " (") != std::string::npos);
    }
    // About thirty general craft moves (the 66A piece and stone moves aside), every one the brief names.
    int general = 0;
    for (const jm::Info& i : jm::library()) general += i.group != "piece" && i.group != "stones" && i.aliasOf.empty();
    CHECK(general >= 28);
    CHECK(craft >= 22);
    for (const char* n : {"cathedral", "split", "twisted", "knife_edge", "tapered", "halo", "basket", "pierced_gallery", "hidden_gallery", "milgrain",
                          "filigree", "granulation", "repousse", "engraving", "hammered", "brushed", "sandblast", "oxidised", "two_tone",
                          "organic_cast", "geometric_stepped", "overlapping", "woven", "twisted_wire"})
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
    CHECK(groups.size() == 7);
    // The library is the table: every library entry is a move and the other way round.
    CHECK(jm::library().size() == names.size());
    // The form languages' list leaves the jewelry moves out.
    CHECK(dn::form::movesText().find("jewelry:") == std::string::npos);
    // A jewelry move run with no piece is a gap that says why; run on a piece it is done.
    Json ops = Json::array();
    Json o = Json::object();
    o.set("op", Json::string("jewelry:milgrain"));
    ops.push(o);
    ON_Sphere sp(ON_3dPoint::Origin, 2);
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(sp));
    const dn::form::MovesRun r = dn::form::runMoves(*ball, ops, Json::object(), dn::form::RunOptions{});
    CHECK(r.steps.size() == 1 && r.steps[0].status == "gap" && r.steps[0].why.find("piece") != std::string::npos);
    // A move the build does not know is said, not lost.
    jw::Piece p;
    CHECK(made(std::string(kPlate) + R"(, {"move": "no_such_move"})", "pendant", p));
    CHECK(noted(p, "no move \"no_such_move\""));
}

TEST(jewel66c_card_66a_entries_build_as_before)
{
    // The 66A entries still build on the executor, their criteria still pass on every piece (66A's own tests check the
    // rest); the three moves made better keep their roles: ribbons are scrolls, the key band inlay, the dome relief.
    for (const char* id : {"retro", "inlay", "victorian", "solitaire", "filigree"}) {
        Json st;
        std::string why;
        CHECK(jw::library().resolve(id, st, why));
        for (const std::string& piece : jw::piecesOf(st)) {
            jw::Piece p;
            CHECK(jw::build(st, piece, p, why));
            std::string bad;
            CHECK(allSolid(p, &bad));
            if (!bad.empty()) std::printf("  %s on the %s: a %s is not a closed solid\n", id, piece.c_str(), bad.c_str());
        }
    }
    jw::Piece retro, inlay, vic;
    std::string why;
    CHECK(jw::buildId("retro", "pendant", retro, why));
    CHECK(countRole(retro, "scroll") >= 2 + 2 + 5);  // two loops, two tails, five pleats (and the knot)
    CHECK(jw::buildId("inlay", "pendant", inlay, why));
    CHECK(countRole(inlay, "inlay") >= 20);  // the border, the band's two rings, a hook a cell, the clouds
    CHECK(jw::buildId("victorian", "pendant", vic, why));
    CHECK(countRole(vic, "relief") >= 3);  // the dome and its two chased lines (card 66E-2: the centre's seat may part a line)
}

TEST(jewel66c_band_moves)
{
    // On the ring: each band move keeps the ring closed solids, the inside at US 7, and the head on top.
    jw::Piece base, split, twisted, knife, taper, cath;
    CHECK(made(kHead, "ring", base));
    CHECK(made(std::string(R"({"move": "split", "gap": 2.0, "span": 55}, )") + kHead, "ring", split));
    CHECK(made(std::string(R"({"move": "twisted", "wires": 2, "pitch": 5}, )") + kHead, "ring", twisted));
    CHECK(made(std::string(R"({"move": "knife_edge", "height": 1.3}, )") + kHead, "ring", knife));
    CHECK(made(std::string(R"({"move": "tapered", "to": 0.55}, )") + kHead, "ring", taper));
    CHECK(made(std::string(kHead) + R"(, {"move": "cathedral", "angle": 40, "rise": 0.8, "wire": 0.9})", "ring", cath));
    for (const jw::Piece* p : {&split, &twisted, &knife, &taper, &cath}) {
        CHECK(allSolid(*p));
        CHECK(std::fabs(2 * p->innerRadius - 17.35) < 0.05);
    }
    // Split: the band in three pieces (the lower band and two arms), the arms apart at the top by the gap.
    CHECK(countRole(split, "shank") == 4);  // the lower band in two halves and two arms
    {
        // The arms (the parts over the top only): each reaches out along the finger past the 2.4 mm band by about half the
        // 2 mm gap (its middle 0.6 + 1 mm out, its half width 0.6 mm).
        int arms = 0;
        for (const jw::Part& x : split.parts) {
            if (x.role != "shank") continue;
            const ON_BoundingBox bb = x.geometry->BoundingBox();
            if (bb.m_min.z <= 0) continue;
            ++arms;
            const double out = std::max(std::fabs(bb.m_min.x), std::fabs(bb.m_max.x));
            CHECK(out > 1.9 && out < 2.5);
        }
        CHECK(arms == 2);
    }
    // Twisted: two wire rings, together as thick as the band, the whole ring as wide as two wires.
    CHECK(countRole(twisted, "shank") == 8);  // two wires, each in four quarters
    {
        ON_BoundingBox bb;
        for (const jw::Part& x : twisted.parts)
            if (x.role == "shank") bb.Union(x.geometry->BoundingBox());
        CHECK(std::fabs(bb.m_max.z - (8.675 + 1.7)) < 0.25);
        CHECK(bb.Diagonal().x > 1.4 && bb.Diagonal().x < 2.6);
    }
    // Knife edge: a ridge higher than the D band; tapered: less metal at the top (narrower), the same inside.
    CHECK(volumeOf(knife.parts[0]) > 0 && volumeOf(taper.parts[0]) < volumeOf(base.parts[0]));
    CHECK(knife.parts[0].geometry->BoundingBox().m_max.z > base.parts[0].geometry->BoundingBox().m_max.z + 0.3);
    // Cathedral: two arches a side, rising from the band to under the girdle, about 0.9 mm wire.
    CHECK(countRole(cath, "shoulder") == 4);
    for (const jw::Part& x : cath.parts)
        if (x.role == "shoulder") {
            const ON_BoundingBox bb = x.geometry->BoundingBox();
            CHECK(bb.m_min.z < 8.675 && bb.m_max.z > 8.675 + 1.5);
            CHECK(bb.Diagonal().x > 0.7 && bb.Diagonal().x < 1.6);
        }
    // On a pendant a band move says it has nothing to work on.
    jw::Piece pend;
    CHECK(made(std::string(R"({"move": "twisted"}, )") + kHead, "pendant", pend));
    CHECK(noted(pend, "only on a ring or bangle"));
    // The bangle takes them too.
    jw::Piece bangle;
    CHECK(made(std::string(R"({"move": "split", "gap": 3}, )") + kHead, "bangle", bangle));
    CHECK(countRole(bangle, "band") == 4 && allSolid(bangle));
}

TEST(jewel66c_setting_moves)
{
    jw::Piece base, basket, gallery, hidden;
    CHECK(made(kHead, "ring", base));
    CHECK(made(std::string(kHead) + R"(, {"move": "basket", "rails": 2})", "ring", basket));
    CHECK(made(std::string(kHead) + R"(, {"move": "pierced_gallery", "foils": 3})", "ring", gallery));
    CHECK(made(std::string(kHead) + R"(, {"move": "hidden_gallery", "size": 1.1})", "ring", hidden));
    CHECK(countRole(basket, "head") == countRole(base, "head") + 2);
    CHECK(allSolid(basket) && allSolid(gallery) && allSolid(hidden));
    // The gallery: a ring of tracery cells (each its foils and its round frame) and two rails, inside the girdle.
    const int cells = countRole(gallery, "head") - countRole(base, "head");
    CHECK(cells >= 6 * 4 + 2);
    for (const jw::Part& x : gallery.parts)
        if (x.role == "head") CHECK(std::max(x.geometry->BoundingBox().Diagonal().x, x.geometry->BoundingBox().Diagonal().y) < 6.5);
    // Hidden gallery: at least 8 small stones of 1.1 mm under the girdle.
    int small = 0;
    double girdle = 0;
    for (const jw::Part& x : hidden.parts)
        if (auto g = dn::gemOf(*x.geometry)) {
            if (g->spec.width > 6) girdle = g->frame.origin.z;
        }
    for (const jw::Part& x : hidden.parts)
        if (auto g = dn::gemOf(*x.geometry))
            if (std::fabs(g->spec.width - 1.1) < 1e-9) {
                ++small;
                CHECK(g->frame.origin.z < girdle - 0.5);
            }
    CHECK(small >= 8);
    // Without a centre stone they say so.
    jw::Piece none;
    CHECK(made(std::string(kPlate) + R"(, {"move": "basket"}, {"move": "pierced_gallery"}, {"move": "hidden_gallery"})", "pendant", none));
    CHECK(noted(none, "basket: no centre") && noted(none, "pierced_gallery: no centre") && noted(none, "hidden_gallery: no centre"));
}

TEST(jewel66c_surface_and_form_moves)
{
    jw::Piece plate, eng, lines, cast, steps, over, woven, rope, fil, ws;
    CHECK(made(kPlate, "pendant", plate));
    CHECK(made(std::string(kPlate) + R"(, {"move": "engraving", "pattern": "scroll", "width": 0.3, "depth": 0.12})", "pendant", eng));
    CHECK(made(std::string(kPlate) + R"(, {"move": "engraving", "pattern": "lines"})", "ring", lines));
    // Engraving cuts grooves into the plate: a little metal gone (well under a tenth), nothing added.
    const double v0 = volumeOf(plate.parts[0]), v1 = volumeOf(eng.parts[0]);
    CHECK(eng.parts.size() == plate.parts.size());
    CHECK(v1 < v0 - 0.3 && v1 > 0.9 * v0);
    CHECK(!noted(eng, "no groove could be cut"));
    CHECK(made(std::string(kPlate) + R"(, {"move": "organic_cast", "count": 8})", "pendant", cast));
    CHECK(countRole(cast, "cast") >= 8);
    CHECK(made(std::string(kPlate) + R"(, {"move": "geometric_stepped", "count": 3, "sides": 4})", "pendant", steps));
    CHECK(countRole(steps, "step") == 3);
    CHECK(made(std::string(kPlate) + R"(, {"move": "overlapping", "shape": "leaf"})", "pendant", over));
    CHECK(countRole(over, "leaf") >= 6);
    CHECK(made(std::string(kPlate) + R"(, {"move": "woven", "pitch": 1.6, "wire": 0.55})", "pendant", woven));
    CHECK(countRole(woven, "wire") >= 12);
    CHECK(made(std::string(kPlate) + R"(, {"move": "twisted_wire", "wire": 0.45})", "earrings", rope));
    CHECK(countRole(rope, "wire") == 4);  // two strands on each earring (card 66E-2: each one closed rope strand, not four quarters)
    for (const jw::Piece* p : {&eng, &lines, &cast, &steps, &over, &woven, &rope}) CHECK(allSolid(*p));
    // The second names make the same pieces as the first.
    CHECK(made(std::string(kPlate) + R"(, {"move": "filigree", "wire": 0.34})", "pendant", fil));
    CHECK(made(std::string(kPlate) + R"(, {"move": "wire_scrolls", "wire": 0.34})", "pendant", ws));
    CHECK(fil.parts.size() == ws.parts.size());
    // Woven: warp and weft really pass over and under (each wire rises and dips by about its own radius).
    double lo = 1e9, hi = -1e9;
    for (const jw::Part& x : woven.parts)
        if (x.role == "wire") lo = std::min(lo, x.geometry->BoundingBox().m_min.z), hi = std::max(hi, x.geometry->BoundingBox().m_max.z);
    CHECK(hi - lo > 1.5 * 0.55 && hi - lo < 4 * 0.55 + 0.3);
}

TEST(jewel66c_finishes_metals_and_stones)
{
    CHECK(jm::finishes().size() == 6);
    for (const char* f : {"polished", "matte", "hammered", "brushed", "sandblast", "oxidised"}) CHECK(jm::finish(f) != nullptr);
    CHECK(jm::finish("satin") == jm::finish("brushed") && jm::finish("oxidized") == jm::finish("oxidised"));
    // Metal colours: yellow gold warm, white gold and platinum neutral, rose gold pink; stones in their colours.
    const ON_Color y = jm::metalColour("18KY"), w = jm::metalColour("18KW"), r = jm::metalColour("18KR"), pt = jm::metalColour("Pt950");
    CHECK(y.Red() > y.Blue() + 60 && std::abs(w.Red() - w.Blue()) < 15 && std::abs(pt.Red() - pt.Blue()) < 15 && r.Red() > r.Green() + 30);
    CHECK(jm::metalColour("Gold 18K yellow") == y);
    const ON_Color ruby = jm::gemColour("Ruby"), sapphire = jm::gemColour("Sapphire");
    CHECK(ruby.Red() > 2 * ruby.Blue() && sapphire.Blue() > 2 * sapphire.Red());
    // Finishes on the parts: hammered on all metal, oxidised only on the body, two-tone heads.
    jw::Piece h, ox, two, plain;
    const std::string stone = R"(, {"move": "centre", "share": 0.4, "setting": "prongs", "rise": 0.4})";
    CHECK(made(std::string(kPlate) + stone + R"(, {"move": "hammered"})", "pendant", h));
    CHECK(made(std::string(kPlate) + stone + R"(, {"move": "oxidised", "parts": "body"})", "pendant", ox, "Ag925"));
    CHECK(made(std::string(kPlate) + stone + R"(, {"move": "two_tone", "metal": "Pt950", "parts": "settings"})", "pendant", two));
    CHECK(made(std::string(kPlate) + stone, "pendant", plain));
    for (const jw::Part& x : h.parts)
        if (x.role != "bail") CHECK((x.role == "gem") == x.finish.empty());  // the bail is added after the moves
    for (const jw::Part& x : ox.parts) CHECK((x.role == "plate") == (x.finish == "oxidised"));
    int pts = 0;
    for (const jw::Part& x : two.parts) pts += x.metal == "Pt950";
    CHECK(pts == countRole(two, "prong") + countRole(two, "head"));
    // Platinum prongs weigh more than gold ones.
    CHECK(jw::weights(two).grams > jw::weights(plain).grams);
    // In the model: the look as user text (the viewport's texture code 9 with the finish as its variant), the colour.
    for (const jw::Part& x : h.parts) {
        if (x.role != "plate") continue;
        std::map<std::string, std::string> look;
        for (const auto& [k, v] : jm::partLook(x, h)) look[k] = v;
        CHECK(look["Material.Pattern"] == "jewelry_finish/hammered" && look["Jewelry.Metal"] == "18KY");
        int variant = -1;
        const int code = dn::diagram_detail::patternCode(dn::diagramMaterialOf(dn::diagramStyle(), "pattern:" + look["Material.Pattern"]), &variant);
        CHECK(code == 9 && variant == 2);
        // The material's name finds the same drawing.
        CHECK(dn::diagramMaterialOf(dn::diagramStyle(), look["Material"]).pattern != nullptr);
        CHECK(jm::partColour(x, h) == y);
    }
    // Oxidised silver reads dark.
    for (const jw::Part& x : ox.parts)
        if (x.role == "plate") CHECK(jm::partColour(x, ox).Red() < 120);
    // In a line drawing: stones a mid grey (well under the metal's white), a second metal its own tone.
    for (const jw::Part& x : two.parts) {
        const std::string role = jm::drawingRole(x, two);
        if (x.role == "gem") {
            CHECK(role.rfind("tint:#", 0) == 0);
            const dn::DiagramColor c = dn::DiagramColor::parse(role.substr(5));
            CHECK((0.299 * c.r + 0.587 * c.g + 0.114 * c.b) / 255 < 0.5);
        }
        if (x.metal == "Pt950") CHECK(role.rfind("tint:#", 0) == 0);
        if (x.role == "plate") CHECK(role.empty());
    }
}

TEST(jewel66c_line_drawing_shows_the_finish)
{
    // A hammered pendant's drawing has the finish's light texture on its faces; a plain one has none.
    auto materialItems = [](const std::string& moves) {
        jw::Piece p;
        std::string why;
        jw::build(entry(moves), "pendant", p, why);
        dn::DiagramSheet s = dn::buildDiagram(pv::requestFor(p));
        int n = 0;
        for (const dn::DiagramTile& t : s.tiles)
            for (const dn::DiagramItem& it : t.items) n += it.layer == "material";
        return n;
    };
    CHECK(materialItems(kPlate) == 0);
    for (const char* f : {"hammered", "brushed", "sandblast", "oxidised"}) {
        const int n = materialItems(std::string(kPlate) + R"(, {"move": ")" + f + R"("})");
        if (n == 0) std::printf("  %s: no texture drawn\n", f);
        CHECK(n > 0);
    }
}

TEST(jewel66c_command_gives_parts_their_look)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.start("JewelryStyle", "Style=repousse Piece=Pendant");
    CHECK(!run.active());
    int looked = 0, gems = 0;
    const ON_Color silver = jm::metalColour("Ag925");
    for (const dn::Object& o : doc.objects()) {
        std::map<std::string, std::string> us(o.userStrings.begin(), o.userStrings.end());
        if (dn::gemOf(*o.geometry)) {
            ++gems;
            continue;
        }
        if (us["Material.Pattern"] == "jewelry_finish/polished" && us["Jewelry.Metal"] == "Ag925" && o.color == silver) ++looked;
    }
    CHECK(looked == int(doc.objects().size()) - gems && looked > 0);
}

TEST(jewel66c_moves_are_quick)
{
    // Every move on every piece in a few seconds at most (the window builds in a thread; the previews tool runs them all).
    const std::vector<std::string> heavy = {R"({"move": "twisted"}, )" + std::string(kHead), std::string(kHead) + R"(, {"move": "pierced_gallery"})",
                                            std::string(kPlate) + R"(, {"move": "engraving", "pattern": "lines"})",
                                            std::string(kPlate) + R"(, {"move": "woven"})"};
    for (const std::string& m : heavy)
        for (const std::string& piece : {std::string("ring"), std::string("bangle")}) {
            const testing::Stopwatch clock;
            jw::Piece p;
            CHECK(made(m, piece, p));
            const double s = clock.work();
            if (s > 8) std::printf("  %.1f s on the %s: %s\n", s, piece.c_str(), m.substr(0, 40).c_str());
            // Card 75D: 20 s on an idle machine (the bangle's chasing takes about 16), stretched by the load.
            CHECK(clock.within(20, piece.c_str()));
        }
}
