// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65E-2 (docs/commands/batch65_arch_style_quality.md "65E-2"): the second half of the architects made thicker.
// Every architect file here has its own 3-5 signature moves and 3-5 recognition criteria, says how it differs from its
// nearest relatives (about.differs, both languages), and every work with overrides says which moves it uses; the thin
// sub-styles are filled out; children no longer take their parent's moves; close relatives read apart on the slab.
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace af = dn::arch::fit;
namespace mv = dn::arch::moves;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
using Json = dn::json::Value;

namespace {

const std::vector<std::string> kArchitects = {
    // modern masters
    "le-corbusier", "le-corbusier-white", "le-corbusier-late", "mies-van-der-rohe", "mies-van-der-rohe-american",
    "mies-van-der-rohe-european", "alvar-aalto", "louis-kahn", "frank-lloyd-wright", "frank-lloyd-wright-prairie",
    "frank-lloyd-wright-usonian", "frank-lloyd-wright-late", "walter-gropius", "marcel-breuer", "eero-saarinen", "arne-jacobsen",
    "gunnar-asplund", "gunnar-asplund-classical", "gunnar-asplund-functionalist", "richard-neutra", "rudolph-schindler",
    "erich-mendelsohn", "paul-rudolph",
    // deconstructivist and parametric
    "frank-gehry", "zaha-hadid", "zaha-hadid-early", "zaha-hadid-late", "daniel-libeskind", "rem-koolhaas", "big-bjarke-ingels",
    "bernard-tschumi", "peter-eisenman", "morphosis", "mvrdv", "jean-nouvel", "steven-holl",
    // high-tech
    "norman-foster", "richard-rogers", "renzo-piano", "santiago-calatrava", "buckminster-fuller", "frei-otto",
    // postmodern and rationalist
    "robert-venturi", "michael-graves", "charles-moore", "james-stirling", "aldo-rossi", "mario-botta", "i-m-pei",
    // Case Study House
    "case-study-house", "pierre-koenig", "craig-ellwood", "charles-and-ray-eames", "raphael-soriano", "edward-killingsworth",
    "a-quincy-jones",
    // historic
    "andrea-palladio", "filippo-brunelleschi", "leon-battista-alberti", "michelangelo", "gian-lorenzo-bernini",
    "francesco-borromini", "christopher-wren", "john-soane", "karl-friedrich-schinkel", "claude-nicolas-ledoux",
    "etienne-louis-boullee", "peter-behrens", "hendrik-petrus-berlage", "louis-sullivan", "antoni-gaudi",
    "charles-rennie-mackintosh", "josef-hoffmann", "otto-wagner", "adolf-loos"};

// The style's own file, parsed.
Json own(const std::string& id)
{
    const auto j = dn::json::parse(st::libraryText(id));
    return j && j->isObject() ? *j : Json::object();
}

std::vector<std::string> opsOf(const Json& movesLayer)
{
    std::vector<std::string> out;
    const Json* ops = movesLayer.isObject() ? movesLayer.get("ops") : nullptr;
    if (ops && ops->isArray())
        for (const Json& o : ops->items) out.push_back(o.str("op"));
    return out;
}

// Leaves written in the style's own file outside `about` (a thin style writes 1-4).
int ownValues(const Json& v, bool top = true)
{
    if (v.isObject()) {
        int n = 0;
        for (const auto& [k, x] : v.fields)
            if (!top || (k != "about" && k != "id" && k != "parent" && k != "_note")) n += ownValues(x, false);
        return n;
    }
    return 1;
}

double measureOf(const pv::Tile& t, const std::string& m)
{
    for (const auto& r : t.fit.rows)
        if (r.measure == m) return r.value;
    return -1.0;
}

}  // namespace

TEST(arch65e2_architects_have_their_own_layers)
{
    std::set<std::string> registered;
    for (const std::string& n : af::measureNames()) registered.insert(n);
    CHECK(kArchitects.size() == 75);
    for (const std::string& id : kArchitects) {
        const Json j = own(id);
        CHECK(j.str("id") == id);
        CHECK(st::validate(j).empty());
        Json full;
        std::string why;
        CHECK(st::resolve(id, full, why));
        // how it differs from its relatives, both languages
        const Json* about = j.get("about");
        CHECK(about && about->str("differs").size() > 60 && about->str("differs_zh").size() > 30);
        // 3-5 moves of its own, all in the library, mass and plan moves first
        const Json* moves = j.get("moves");
        const auto ops = moves ? opsOf(*moves) : std::vector<std::string>{};
        CHECK(ops.size() >= 3 && ops.size() <= 5);
        if (ops.size() < 3 || ops.size() > 5) std::printf("  %s: %zu moves of its own\n", id.c_str(), ops.size());
        bool building = false;
        for (const std::string& op : ops) {
            const mv::Info* i = mv::info(op);
            CHECK(i != nullptr);
            if (!i) continue;
            if (i->stage == "building") building = true;
            else CHECK(!building);
        }
        // 3-5 criteria of its own, each a registered measure with a bound and words in both languages
        const Json* rec = j.get("recognition");
        const Json* list = rec ? rec->get("criteria") : nullptr;
        CHECK(list && list->isArray() && list->items.size() >= 3 && list->items.size() <= 5);
        if (list && list->isArray())
            for (const Json& c : list->items) {
                CHECK(registered.count(c.str("measure")) == 1);
                CHECK((c.get("min") && c.get("min")->isNumber()) || (c.get("max") && c.get("max")->isNumber()));
                CHECK(c.str("what").size() > 8 && !c.str("what_zh").empty());
            }
        // real material names on the walls (65D reads the words), never a colour alone
        const std::string wall = st::materialName(full, "wall");
        CHECK(!wall.empty() && wall[0] != '#');
    }
}

TEST(arch65e2_works_say_their_moves)
{
    int works = 0;
    for (const std::string& id : kArchitects) {
        const Json j = own(id);
        const Json* about = j.get("about");
        const Json* list = about ? about->get("works") : nullptr;
        if (!list || !list->isArray()) continue;
        for (const Json& w : list->items) {
            const Json* o = w.get("overrides");
            if (!o) continue;
            ++works;
            const Json* m = o->get("moves");
            const auto ops = m ? opsOf(*m) : std::vector<std::string>{};
            CHECK(!ops.empty());
            if (ops.empty()) std::printf("  %s / %s: overrides without moves\n", id.c_str(), w.str("name").c_str());
            for (const std::string& op : ops) CHECK(mv::info(op) != nullptr);
            // the work laid over the style is still a valid style
            Json full;
            std::string why, names;
            CHECK(st::resolve(id, full, why));
            CHECK(st::applyWork(full, w.str("name"), names));
            CHECK(st::validate(full).empty());
        }
    }
    CHECK(works >= 150);
}

TEST(arch65e2_thin_styles_filled_and_children_own_moves)
{
    // 65's problem 5: these wrote 1-4 values of their own; now each is a style of its own.
    for (const char* id : {"le-corbusier-white", "mies-van-der-rohe-american", "andrea-palladio", "gunnar-asplund-classical",
                           "frank-lloyd-wright-prairie", "walter-gropius"}) {
        const int n = ownValues(own(id));
        CHECK(n >= 15);
        if (n < 15) std::printf("  %s: %d values of its own\n", id, n);
    }
    // a child's moves are not its parent's
    for (const std::string& id : kArchitects) {
        const Json j = own(id);
        const std::string parent = j.str("parent");
        if (parent.empty()) continue;
        Json p, ops;
        std::string why;
        if (!st::resolve(parent, p, why) || !mv::movesOf(p, ops, why)) continue;
        std::vector<std::string> theirs;
        for (const Json& o : ops.items) theirs.push_back(o.str("op"));
        const Json* moves = j.get("moves");
        const auto mine = moves ? opsOf(*moves) : std::vector<std::string>{};
        CHECK(mine != theirs);
        if (mine == theirs) std::printf("  %s: the same moves as %s\n", id.c_str(), parent.c_str());
    }
}

TEST(arch65e2_relatives_read_apart_on_the_slab)
{
    // Mies against the International Style: an upright mullion rhythm and a roof plate on clear columns, not spandrel bands.
    const pv::Tile mies = pv::makeTile("mies-van-der-rohe", "slab");
    const pv::Tile intl = pv::makeTile("international-style", "slab");
    CHECK(mies.ok && intl.ok);
    CHECK(measureOf(mies, "lattice_share") > measureOf(intl, "lattice_share") + 0.05);
    CHECK(measureOf(mies, "columns") >= 4 && measureOf(mies, "columns") > measureOf(intl, "columns"));
    // Le Corbusier's white villas are smooth; his late work is a deep grid of sun breakers.
    const pv::Tile white = pv::makeTile("le-corbusier-white", "slab");
    const pv::Tile late = pv::makeTile("le-corbusier-late", "slab");
    CHECK(white.ok && late.ok);
    CHECK(measureOf(white, "lattice_share") <= 0.05 && measureOf(late, "lattice_share") >= 0.3);
    // Wright: Prairie hip roofs with deep eaves, Usonian flat roofs.
    const pv::Tile prairie = pv::makeTile("frank-lloyd-wright-prairie", "slab");
    const pv::Tile usonian = pv::makeTile("frank-lloyd-wright-usonian", "slab");
    CHECK(prairie.ok && usonian.ok);
    CHECK(measureOf(prairie, "roof_pitch") >= 3 && measureOf(prairie, "eave_overhang") >= 2);
    CHECK(measureOf(usonian, "roof_pitch") <= 3);
    // Mies's European pavilions: walls sliding out past the glass.
    const pv::Tile euro = pv::makeTile("mies-van-der-rohe-european", "slab");
    CHECK(euro.ok && measureOf(euro, "wall_beyond_mass") >= 1);
    // Palladio: a central block over lower wings with a portico standing out, no longer the plain Palladian parent.
    const pv::Tile palladio = pv::makeTile("andrea-palladio", "slab");
    CHECK(palladio.ok && measureOf(palladio, "terraces") >= 1 && measureOf(palladio, "wall_beyond_mass") >= 2);
    for (const pv::Tile* t : {&mies, &intl, &white, &late, &prairie, &usonian, &euro, &palladio})
        if (t->ok) std::printf("  %s: %d / %d criteria\n", t->id.c_str(), t->fit.passed, t->fit.total());
}
