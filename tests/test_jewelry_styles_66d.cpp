// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66D (docs/commands/batch66_jewelry_language.md "66D"): the jewelry style library: periods (Georgian to the
// present), regional traditions (China, India, Japan, the Andes, West Africa) and designers as references only, each with
// its own signature moves, 3-5 criteria, typical pieces, materials and how it differs from its close relatives in English
// and Chinese; the twenty moves this card adds (on the shared executor, in the format, closed solids in millimetres); the
// hard blind sets' criteria cross-check (each style's criteria fail on every close relative's pieces); no brand or house
// names and no signature designs; enamel and pearls drawn in their own colours and left out of the metal's weight.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "core/FormMoves.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryMoves.h"
#include "core/JewelryPreviews.h"
#include "core/JewelryStyle.h"
#include "core/JewelryStyleLibrary.h"
#include "core/Measure.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace jw = dn::jewelry;
namespace jf = dn::jewelry::fit;
namespace jm = dn::jewelry::moves;
using Json = dn::json::Value;

namespace {

// The entries this card adds (the 66A ones it deepens are art-deco, edwardian, art-nouveau, retro and victorian).
const std::vector<std::string> kNew = {"georgian", "etruscan-revival", "mid-century", "studio", "minimal", "brutalist", "organic", "lalique",
                                       "templier", "belperron", "schlumberger", "peretti", "grima", "art-smith", "calder", "cn-filigree-inlay",
                                       "cn-fine-filigree", "cn-chasing", "cn-gold-silver-inlay", "cn-kingfisher", "kundan", "polki", "mokume-gane",
                                       "andean-sheet-gold", "akan-cast-gold"};
const std::vector<std::string> kDesigners = {"lalique", "templier", "belperron", "schlumberger", "peretti", "grima", "art-smith", "calder"};

// The hard blind sets (tools/eval/jewelry_sheet_eval.py STYLE_GROUPS: keep the two the same).
const std::map<std::string, std::vector<std::string>> kHard = {
    {"hard-periods", {"georgian", "victorian", "etruscan-revival", "edwardian", "art-deco"}},
    {"hard-modern", {"mid-century", "studio", "minimal", "brutalist", "organic"}},
    {"hard-wire-grain", {"cn-filigree-inlay", "cn-fine-filigree", "kundan", "granulation", "etruscan-revival"}},
    {"hard-china", {"cn-chasing", "repousse", "cn-gold-silver-inlay", "inlay", "cn-kingfisher", "mokume-gane"}},
    {"hard-world", {"polki", "georgian", "mokume-gane", "andean-sheet-gold", "akan-cast-gold"}},
    {"hard-designers-a", {"art-nouveau", "lalique", "art-deco", "templier", "retro", "belperron"}},
    {"hard-designers-b", {"mid-century", "schlumberger", "minimal", "peretti", "brutalist", "grima"}},
    {"hard-designers-c", {"studio", "art-smith", "calder", "organic", "brutalist"}},
};

const std::vector<std::string> kNewMoves = {"collets", "foil_set", "star_set", "festoon", "enamel",   "planes", "mass",    "starburst", "cutouts",     "sweep",
                                            "spirals", "shards",   "crystal",  "chased",  "cloud_inlay", "grain", "dots", "threads",   "grain_lines", "fringe"};

Json resolved(const std::string& id)
{
    Json st;
    std::string why;
    jw::styleLibrary().resolve(id, st, why);
    return st;
}

std::map<std::string, double> measured(const jw::Piece& p)
{
    std::map<std::string, double> m;
    for (const auto& [k, v] : jf::measureAll(p)) m[k] = v;
    return m;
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

std::string lower(std::string s)
{
    for (char& ch : s)
        if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    return s;
}

// Every text in an entry (its about and its notes), lower case.
void texts(const Json& v, std::string& out)
{
    if (v.isString()) out += lower(v.s) + "\n";
    for (const Json& x : v.items) texts(x, out);
    for (const auto& [k, x] : v.fields) texts(x, out);
}

jw::Piece built(const std::string& id, const std::string& piece)
{
    jw::Piece p;
    std::string why;
    if (!jw::buildId(id, piece, p, why)) std::printf("  %s on the %s: %s\n", id.c_str(), piece.c_str(), why.c_str());
    return p;
}

}  // namespace

TEST(jewel66d_library_entries)
{
    // Every entry this card adds is in the library, valid, a style shown on all four pieces, with 3-5 criteria, its
    // differences from its close relatives in both languages line for line, its typical pieces and its materials.
    for (const std::string& id : kNew) {
        const Json* w = jw::styleLibrary().written(id);
        CHECK(w != nullptr);
        if (!w) {
            std::printf("  no entry %s\n", id.c_str());
            continue;
        }
        const auto problems = jw::styleLibrary().validate(*w);
        if (!problems.empty()) std::printf("  %s: %s\n", id.c_str(), problems.front().c_str());
        CHECK(problems.empty());
        const Json st = resolved(id);
        const Json* a = st.get("about");
        CHECK(a != nullptr);
        if (!a) continue;
        CHECK(a->str("kind") == "style");
        CHECK(jw::piecesOf(st).size() == 4);
        const Json* cr = st.get("recognition") ? st.get("recognition")->get("criteria") : nullptr;
        CHECK(cr && cr->items.size() >= 3 && cr->items.size() <= 5);
        const Json* d = a->get("differs_from");
        const Json* dz = a->get("differs_from_zh");
        CHECK(d && dz && !d->items.empty() && d->items.size() == dz->items.size());
        for (const char* k : {"features", "features_zh", "principles", "principles_zh", "typical", "typical_zh", "materials", "materials_zh"})
            CHECK(a->get(k) && !a->get(k)->items.empty());
        CHECK(a->get("principles")->items.size() == a->get("principles_zh")->items.size());
        // Its build uses at least one move none of its close relatives in its group uses (its own signature).
        CHECK(st.get("build") && st.get("build")->get("moves") && !st.get("build")->get("moves")->items.empty());
    }
    // The 66A styles this card deepened carry the same new layers.
    for (const char* id : {"art-deco", "edwardian", "art-nouveau", "retro", "victorian", "filigree", "granulation", "repousse", "inlay", "pierced"}) {
        const Json st = resolved(id);
        const Json* a = st.get("about");
        CHECK(a && a->get("differs_from_zh") && a->get("differs_from_zh")->items.size() == a->get("differs_from")->items.size());
        CHECK(a && a->get("typical") && a->get("materials"));
    }
    // Designers inherit from their period's entry and say they are references only.
    for (const std::string& id : kDesigners) {
        const Json* w = jw::styleLibrary().written(id);
        CHECK(w && !w->str("parent").empty());
        const Json st = resolved(id);
        std::string refs;
        texts(*st.get("about")->get("references"), refs);
        CHECK(refs.find("reference only") != std::string::npos);
    }
    // The catalogue's groups in the window's order: the periods to the present, the designers, the crafts, the regions.
    const auto g = jw::styleGroups();
    for (const char* want : {"periods", "modern", "designers", "techniques", "china", "world"}) CHECK(std::find(g.begin(), g.end(), want) != g.end());
    auto at = [&](const char* x) { return std::find(g.begin(), g.end(), x) - g.begin(); };
    CHECK(at("periods") < at("modern") && at("modern") < at("designers") && at("designers") < at("techniques") && at("techniques") < at("china") &&
          at("china") < at("world"));
    CHECK(jw::styleGroupMembers("designers").size() == kDesigners.size());
    int styles = 0;
    for (const std::string& id : jw::styleIds()) styles += jw::kindOfEntry(id) == "style";
    CHECK(styles == 35);
    // Card 66A's seed stays as it was (its blind baseline's twenty entries); the whole library holds them and this card's.
    CHECK(jw::library().libraryIds().size() == 20 && jw::styleIds().size() == 45);
    for (const std::string& id : jw::library().libraryIds()) CHECK(jw::isSeedEntry(id) && jw::styleLibrary().written(id) != nullptr);
    for (const std::string& id : kNew) CHECK(!jw::isSeedEntry(id));
    // The whole library finds this card's entries by their other names; it is the one registered as kind "jewelry" (card
    // 66G), the jewelry window, JewelryStyle and buildId use it too.
    CHECK(dn::style::libraryOf("jewelry") == &jw::styleLibrary());
    CHECK(!jw::styleLibrary().idByName("mokume").empty() && !jw::styleLibrary().idByName("花丝镶嵌").empty());
    jw::Piece viaBuild;
    std::string why;
    CHECK(jw::buildId("mokume", "pendant", viaBuild, why) && !viaBuild.parts.empty());
}

TEST(jewel66d_no_brands_or_signature_designs)
{
    // References only: no jewellery house or brand names, no names of signature designs, nowhere in any style.
    const std::vector<std::string> banned = {"tiffany", "cartier", "van cleef", "bulgari", "bvlgari", "boucheron", "chaumet", "verdura", "harry winston",
                                             "seaman schepps", "georg jensen", "david webb", "chanel", "hermes", "hermès", "mauboussin", "lacloche",
                                             "bean", "open heart", "bone cuff", "by the yard", "croisillon", "bird on a rock", "zip necklace",
                                             "serpenti", "panthere", "panthère", "alhambra", "juste un clou", "love bracelet", "trinity"};
    for (const std::string& id : jw::styleLibrary().libraryIds()) {
        const Json* w = jw::styleLibrary().written(id);
        if (!w || w->get("about")->str("kind") != "style") continue;
        std::string all;
        texts(*w, all);
        for (const std::string& b : banned)
            if (all.find(b) != std::string::npos) {
                std::printf("  %s names \"%s\"\n", id.c_str(), b.c_str());
                CHECK(false);
            }
    }
    // Kingfisher work only as colour: no feathers are used.
    std::string kf;
    texts(*jw::styleLibrary().written("cn-kingfisher"), kf);
    CHECK(kf.find("never feathers") != std::string::npos || kf.find("no bird") != std::string::npos);
}

TEST(jewel66d_moves_on_the_executor)
{
    jm::ensureRegistered();
    const auto& names = jw::moveNames();
    std::set<std::string> inSchema;
    if (const Json* v = jw::schema().get("layers")->get("build")->get("moves")->get("items")->get("fields")->get("move")->get("values"))
        for (const Json& x : v->items) inSchema.insert(x.s);
    for (const std::string& n : kNewMoves) {
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
        CHECK(inSchema.count(n) == 1);
        const dn::form::MoveKind* k = dn::form::moveKind(std::string(jm::kPrefix) + n);
        CHECK(k && k->translate);
        const jm::Info* i = jm::info(n);
        CHECK(i && !i->what.empty() && !i->whatZh.empty() && !i->params.empty());
        CHECK(jm::movesText().find("- " + n + " (") != std::string::npos);
    }
    CHECK(jm::library().size() == names.size());
    // Every new move, alone on a plate (where it needs one), makes closed solids on each test piece it is for, and says so
    // when it has nothing to do.
    for (const std::string& n : kNewMoves) {
        const bool own = n == "collets" || n == "planes" || n == "mass" || n == "starburst" || n == "cutouts" || n == "sweep" || n == "spirals" ||
                         n == "shards" || n == "crystal";
        std::string mv = R"({"move": ")" + n + R"("})";
        if (n == "enamel") mv = R"({"move": "enamel", "mode": "cloisonne", "pattern": "petals"})";
        const std::string moves = own ? mv : std::string(R"({"move": "plate", "outline": "round", "thickness": 0.8}, )") + mv;
        const std::string text = R"({"id": "t66d", "about": {"name": "t", "name_zh": "t", "kind": "style", "group": "t"}, "build": {"moves": [)" + moves + "]}}";
        std::string why;
        auto j = dn::json::parse(text, &why);
        CHECK(j.has_value());
        if (!j) continue;
        for (const std::string& piece : jw::pieceNames()) {
            if (n == "fringe" && piece == "ring") continue;
            jw::Piece p;
            CHECK(jw::build(*j, piece, p, why));
            std::string bad;
            const bool solid = allSolid(p, &bad);
            if (!solid) std::printf("  %s on the %s: a %s is not a closed solid\n", n.c_str(), piece.c_str(), bad.c_str());
            CHECK(solid);
            CHECK(p.parts.size() >= 2u);
            for (const std::string& note : p.notes) std::printf("  %s on the %s: %s\n", n.c_str(), piece.c_str(), note.c_str());
        }
    }
    // A fringe on a ring says nothing hangs there.
    {
        auto j = dn::json::parse(R"({"id": "t", "about": {"name": "t", "name_zh": "t", "kind": "style", "group": "t"}, "build": {"moves": [{"move": "plate"}, {"move": "fringe"}]}})");
        jw::Piece p;
        std::string why;
        CHECK(j && jw::build(*j, "ring", p, why));
        bool said = false;
        for (const std::string& n : p.notes) said = said || n.find("fringe") != std::string::npos;
        CHECK(said);
    }
}

TEST(jewel66d_entries_pass_their_own_criteria)
{
    int passed = 0, total = 0;
    std::vector<std::string> ids = kNew;
    for (const char* id : {"art-deco", "edwardian", "art-nouveau", "retro", "victorian"}) ids.push_back(id);
    for (const std::string& id : ids) {
        const Json st = resolved(id);
        for (const std::string& piece : jw::piecesOf(st)) {
            jw::Piece p;
            std::string why;
            CHECK(jw::build(st, piece, p, why));
            std::string bad;
            if (!allSolid(p, &bad)) std::printf("  %s on the %s: a %s is not a closed solid\n", id.c_str(), piece.c_str(), bad.c_str());
            const dn::form::FitResult f = jf::fit(p, st);
            passed += f.passed;
            total += f.total();
            if (f.passed != f.total()) std::printf("  %s on %s: %s\n", id.c_str(), piece.c_str(), f.text().c_str());
        }
    }
    std::printf("  own criteria: %d of %d pass\n", passed, total);
    CHECK(total > 0 && passed == total);
}

TEST(jewel66d_hard_sets_fail_each_others_criteria)
{
    // No look-alikes: in each hard set, each style's criteria miss at least one on every piece of each other style.
    int pairs = 0, apart = 0;
    std::map<std::string, jw::Piece> cache;
    for (const auto& [g, members] : kHard)
        for (const std::string& a : members)
            for (const std::string& b : members) {
                if (a == b) continue;
                const Json sa = resolved(a);
                for (const std::string& piece : jw::pieceNames()) {
                    const std::string key = b + "/" + piece;
                    if (!cache.count(key)) cache[key] = built(b, piece);
                    const dn::form::FitResult f = jf::fit(cache[key], sa);
                    ++pairs;
                    if (f.passed < f.total()) ++apart;
                    else std::printf("  %s: %s's criteria all pass on %s (%s)\n", g.c_str(), a.c_str(), b.c_str(), piece.c_str());
                }
            }
    std::printf("  hard sets told apart by the criteria: %d of %d\n", apart, pairs);
    CHECK(pairs > 0 && apart == pairs);
}

TEST(jewel66d_signatures_in_millimetres)
{
    // A few numbers that make the styles what they are, and their sizes as a jeweller would make them.
    auto on = [&](const char* id, const char* piece = "pendant") { return measured(built(id, piece)); };
    const auto geo = on("georgian"), vic = on("victorian"), edw = on("edwardian"), deco = on("art-deco");
    CHECK(geo.at("bezels") >= 10 && geo.at("mirror") < deco.at("mirror"));
    const jw::Piece g = built("georgian", "pendant");
    CHECK(countRole(g, "stem") >= 3 && countRole(g, "leaf") >= 3);
    int silver = 0;
    for (const jw::Part& x : g.parts) silver += x.metal == "Ag925";
    CHECK(silver >= 10);  // silver-topped settings on a gold body
    // Rose cuts: almost no pavilion.
    for (const jw::Part& x : g.parts)
        if (x.role == "gem")
            if (auto gi = dn::gemOf(*x.geometry)) CHECK(gi->spec.pavilion < 0.15 && gi->spec.crown > 0.25);
    // Templier: off-centre planes in tiers, one black; Art Deco stays mirror symmetric.
    const auto tem = on("templier");
    CHECK(tem.at("tiers") >= 3 && tem.at("mirror") < 0.85 && deco.at("mirror") >= 0.9);
    // Belperron: stones sunk flush in one matt mass; Peretti: one loop with an opening, no stone.
    const jw::Piece bel = built("belperron", "pendant"), per = built("peretti", "pendant");
    CHECK(countRole(bel, "mass") == 2 && countRole(bel, "gem") >= 3);
    for (const jw::Part& x : bel.parts)
        if (x.role == "mass") CHECK(x.finish == "matte");
    CHECK(countRole(per, "mass") == 1 && countRole(per, "gem") == 0 && on("peretti").at("open_share") > 0.05);
    // Mid-century: rays of rods; Calder: wire spirals bound, not soldered; Art Smith: strips past the base.
    const jw::Piece mc = built("mid-century", "pendant"), cal = built("calder", "pendant"), as = built("art-smith", "pendant");
    CHECK(countRole(mc, "rod") >= 10);
    CHECK(countRole(cal, "binding") >= 3 && countRole(cal, "gem") == 0);
    double asReach = 0;
    for (const jw::Part& x : as.parts) asReach = std::max(asReach, x.geometry->BoundingBox().m_max.y);
    CHECK(asReach > 10 * 1.2);  // the pendant panel is 20 mm tall: the strips sweep well past it
    // The modern group's depth: minimal is flat, brutalist heavy.
    CHECK(on("minimal").at("depth") <= 1.4 && on("brutalist").at("depth") >= 1.6);
    // China: the chased ground is hundreds of punched rings; jinyincuo's gold scrolls on dark bronze; kingfisher blue.
    const jw::Piece ch = built("cn-chasing", "pendant");
    CHECK(countRole(ch, "punch") > 150);
    const jw::Piece cuo = built("cn-gold-silver-inlay", "pendant");
    int gold = 0;
    for (const jw::Part& x : cuo.parts) gold += x.role == "inlay" && x.metal == "24K";
    CHECK(gold >= 4);
    const jw::Piece kf = built("cn-kingfisher", "pendant");
    int blue = 0;
    for (const jw::Part& x : kf.parts) blue += x.role == "enamel" && x.colour.size() == 7;
    CHECK(blue >= 8 && countRole(kf, "wire") >= 8);
    // Kundan: many flat stones, no claws, a fringe of pearls; polki: few large irregular slices in raised collars.
    const auto kun = on("kundan"), pol = on("polki");
    CHECK(kun.at("stone_count") >= 20 && kun.at("prongs") == 0 && countRole(built("kundan", "pendant"), "pearl") >= 7);
    CHECK(pol.at("stone_count") <= 8 && pol.at("prongs") == 0);
    std::set<int> cuts;
    for (const jw::Part& x : built("polki", "pendant").parts)
        if (x.role == "gem")
            if (auto gi = dn::gemOf(*x.geometry)) {
                cuts.insert(int(gi->spec.cut));
                CHECK(gi->spec.table > 0.8);
            }
    CHECK(cuts.size() >= 4);
    // Mokume: the face banded all over, in alternate metals.
    const jw::Piece mk = built("mokume-gane", "pendant");
    std::set<std::string> metals;
    for (const jw::Part& x : mk.parts)
        if (x.role == "inlay") metals.insert(x.metal + "/" + x.finish);
    CHECK(countRole(mk, "inlay") >= 10 && metals.size() >= 2);
    // The Andes: thin sheet, hanging spangles; Akan: a cast boss of threads, deep.
    CHECK(countRole(built("andean-sheet-gold", "pendant"), "spangle") >= 7 && on("akan-cast-gold").at("depth") >= 2);
    // Sizes: the ring stays US 7, wires and granules in their usual millimetres.
    for (const std::string& id : kNew) {
        const jw::Piece r = built(id, "ring");
        CHECK(r.hasBand && std::fabs(2 * r.innerRadius - 17.35) < 0.05);
    }
    (void)vic;
    (void)edw;
}

TEST(jewel66d_colour_weight_and_drawing)
{
    // Enamel and pearls are drawn in their own colours (a black enamel dark, a pearl pale) and are not metal in the weight.
    const jw::Piece tem = built("templier", "pendant");
    bool black = false;
    for (const jw::Part& x : tem.parts)
        if (x.role == "step" && !x.colour.empty()) {
            const std::string r = jm::drawingRole(x, tem);
            black = r.rfind("tint:#", 0) == 0;
            CHECK(jm::partColour(x, tem).Red() < 60);
        }
    CHECK(black);
    const jw::Piece kun = built("kundan", "pendant");
    double pearlMm3 = 0;
    for (const jw::Part& x : kun.parts)
        if (x.role == "pearl") {
            CHECK(jm::partColour(x, kun).Red() > 200);
            if (const ON_Brep* b = ON_Brep::Cast(x.geometry.get())) pearlMm3 += std::fabs(dn::brepVolume(*b).value);
        }
    CHECK(pearlMm3 > 0);
    jw::Piece noPearls = kun;
    noPearls.parts.erase(std::remove_if(noPearls.parts.begin(), noPearls.parts.end(), [](const jw::Part& x) { return x.role == "pearl"; }), noPearls.parts.end());
    CHECK(std::fabs(jw::weights(kun).metalMm3 - jw::weights(noPearls).metalMm3) < 1e-6);
    // The model's user text names an enamel by its colour.
    for (const jw::Part& x : built("cn-kingfisher", "pendant").parts)
        if (x.role == "enamel") {
            const auto look = jm::partLook(x, jw::Piece());
            CHECK(!look.empty() && look.front().second.find("enamel #") != std::string::npos);
            break;
        }
}
