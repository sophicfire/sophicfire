// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65E-1 (docs/commands/batch65_arch_style_quality.md "65E-1"): the architects made thicker, first half (Chinese
// contemporary; Japan; South Asia, Latin America, Africa and Australia; material and light). Each of the 46 has its own
// moves, criteria, the difference from its nearest relatives in both languages, real material names, and every work with
// overrides says which moves it uses; the regional styles whose identity is their type (yaodong, stilt houses, qilou ...)
// have a typology, and the new row plan type lays out narrow houses side by side; the pairs the blind test confused are
// apart by method on the slab (Zhang Ke steps, Zhang Lei never does; Siza's wall reaches out, Scarpa's openings are round).
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "core/arch/ArchFit.h"
#include "core/arch/ArchPreviews.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchTypology.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace af = dn::arch::fit;
namespace pv = dn::arch::previews;
namespace st = dn::arch::style;
namespace ty = dn::arch::typology;
using Json = dn::json::Value;

namespace {

using Geo = std::shared_ptr<const ON_Geometry>;

Geo box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return Geo(ON_BrepBox(c));
}

Json styleOf(const std::string& id)
{
    Json s;
    std::string why;
    CHECK(st::resolve(id, s, why));
    return s;
}

double measureOf(const af::Building& b, const std::string& name)
{
    for (const auto& [n, v] : af::measureAll(b))
        if (n == name) return v;
    return -1;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const std::vector<std::string>& architects()
{
    static const std::vector<std::string> v = {
        // Chinese contemporary
        "wang-shu", "li-xiaodong", "dong-gong", "zhang-ke", "zhang-lei", "yung-ho-chang", "ma-qingyun", "urbanus", "atelier-deshaus",
        "open-architecture", "neri-hu", "liu-jiakun", "hua-li", "tong-ming", "zhu-pei", "cui-kai", "feng-jizhong", "ma-yansong",
        // Japan
        "tadao-ando", "kengo-kuma", "toyo-ito", "sanaa", "shigeru-ban", "sou-fujimoto", "junya-ishigami", "arata-isozaki", "kenzo-tange",
        "kisho-kurokawa", "kiyonori-kikutake", "kunio-maekawa", "bruno-taut",
        // South Asia, Latin America, Africa and Australia
        "balkrishna-doshi", "charles-correa", "laurie-baker", "luis-barragan", "oscar-niemeyer", "alejandro-aravena", "francis-kere",
        "glenn-murcutt",
        // Material and light
        "peter-zumthor", "herzog-de-meuron", "alvaro-siza", "carlo-scarpa", "sigurd-lewerentz", "rafael-moneo", "jorn-utzon"};
    return v;
}

const std::vector<std::string>& regionalTypes()
{
    static const std::vector<std::string> v = {"yaodong", "diaojiaolou", "southeast-asian-stilt", "qilou", "dutch-canal-house", "yikeyin",
                                               "aiwang", "maghreb-courtyard", "hanok", "minnan-red-brick", "pueblo"};
    return v;
}

bool typeMeasure(const std::string& m)
{
    static const std::set<std::string> t = {"storeys", "court_share", "court_count", "ring_plan", "court_gallery", "eave_height", "court_depth",
                                            "terraces", "pilotis"};
    return t.count(m) > 0;
}

// A material's name says what it is made of (65D draws by these words; render, plaster and membranes are drawn plain).
bool realMaterial(const std::string& name)
{
    static const char* words[] = {"brick", "stone", "concrete", "render", "plaster", "timber", "wood", "cedar", "fir", "teak", "pine", "spruce",
                                  "bamboo", "stick", "slat", "batten", "board", "tile", "slate", "steel", "aluminium", "copper", "zinc", "bronze",
                                  "brass", "iron", "metal", "glass", "earth", "loess", "adobe", "granite", "marble", "sandstone", "limestone",
                                  "laterite", "gneiss", "membrane", "paper", "thatch", "felt", "grass", "planting", "water", "pool", "gravel",
                                  "paving", "block", "jali", "poplar", "screed", "bitumen", "louvre", "capsule", "trees", "plants", "eucalypt",
                                  "lattice", "ptfe", "shell", "panels", "garden", "planted", "masonry", "rubber"};
    const std::string n = lower(name);
    for (const char* w : words)
        if (n.find(w) != std::string::npos) return true;
    return false;
}

}  // namespace

// Every architect: its own moves (3-5), criteria (3-5, both languages), how it differs from its relatives, real material
// names, and the moves each work with overrides uses; the file passes the format.
TEST(arch65e1_architects_have_their_own_layers)
{
    CHECK(architects().size() == 46);
    for (const std::string& id : architects()) {
        const auto own = dn::json::parse(st::libraryText(id));
        CHECK(own.has_value());
        if (!own) continue;
        const auto problems = st::validate(*own);
        if (!problems.empty()) std::printf("    %s: %s\n", id.c_str(), problems.front().c_str());
        CHECK(problems.empty());
        const Json* about = own->get("about");
        CHECK(about && about->str("differs").size() > 60 && about->str("differs_zh").size() > 60);
        const Json* moves = own->get("moves") ? own->get("moves")->get("ops") : nullptr;
        const size_t nm = moves ? moves->items.size() : 0;
        if (nm < 3 || nm > 5) std::printf("    %s: %zu moves\n", id.c_str(), nm);
        CHECK(nm >= 3 && nm <= 5);
        const Json* crit = own->get("recognition") ? own->get("recognition")->get("criteria") : nullptr;
        const size_t nc = crit ? crit->items.size() : 0;
        if (nc < 3 || nc > 5) std::printf("    %s: %zu criteria\n", id.c_str(), nc);
        CHECK(nc >= 3 && nc <= 5);
        if (crit)
            for (const Json& c : crit->items) CHECK(!c.str("what").empty() && !c.str("what_zh").empty());
        // Every work that changes the style says which moves it uses.
        if (const Json* works = about ? about->get("works") : nullptr)
            for (const Json& w : works->items)
                if (const Json* o = w.get("overrides")) {
                    const Json* ops = o->get("moves") ? o->get("moves")->get("ops") : nullptr;
                    if (!ops || ops->items.empty()) std::printf("    %s / %s: no moves\n", id.c_str(), w.str("name").c_str());
                    CHECK(ops && !ops->items.empty());
                    Json s = styleOf(id);
                    std::string names;
                    CHECK(st::applyWork(s, w.str("name"), names));
                    CHECK(st::validate(s).empty());
                }
        // Its materials are named as materials, not only as colours (the resolved style: what Building Rules uses).
        const Json s = styleOf(id);
        if (const Json* mats = s.get("materials"))
            for (const auto& [k, v] : mats->fields)
                if (v.isObject() && !v.str("name").empty() && !realMaterial(v.str("name"))) {
                    std::printf("    %s: materials.%s \"%s\"\n", id.c_str(), k.c_str(), v.str("name").c_str());
                    CHECK(false);
                }
        // A typology when written reads back.
        if (own->get("typology")) {
            const ty::Spec t = ty::read(s);
            CHECK(t.has && !t.note.empty() && !t.noteZh.empty() && t.storeys >= 1);
        }
    }
}

// The regional styles whose identity is their type: a typology and criteria (at least one on the type) of their own; on the
// 40 x 40 m plot regrouped by style, the type criteria pass.
TEST(arch65e1_regional_types)
{
    for (const std::string& id : regionalTypes()) {
        const auto own = dn::json::parse(st::libraryText(id));
        CHECK(own.has_value());
        if (!own) continue;
        CHECK(st::validate(*own).empty());
        CHECK(own->get("typology") != nullptr);
        const Json* list = own->get("recognition") ? own->get("recognition")->get("criteria") : nullptr;
        CHECK(list && list->items.size() >= 3 && list->items.size() <= 5);
        bool onType = false;
        if (list)
            for (const Json& c : list->items) onType = onType || typeMeasure(c.str("measure"));
        CHECK(onType);
        const pv::Tile t = pv::makeTile(id, "plot", "simple", false, nullptr, "regroup");
        if (!t.ok) std::printf("    %s: %s\n", id.c_str(), t.why.c_str());
        CHECK(t.ok);
        if (!t.ok) continue;
        std::string misses;
        for (const auto& r : t.fit.rows)
            if (typeMeasure(r.measure) && !r.pass) misses += " " + r.measure + "=" + std::to_string(r.value);
        if (!misses.empty()) std::printf("    %s on the plot, type criteria missed:%s\n", id.c_str(), misses.c_str());
        CHECK(misses.empty());
    }
}

// The row plan type: narrow houses side by side along the long side, frontages inside the type's range, heights that vary
// inside its storeys, a second row on a deep plot; Keep does not warn about a long mass for a row.
TEST(arch65e1_row_plan_type)
{
    const auto& plans = ty::planTypes();
    CHECK(std::find(plans.begin(), plans.end(), "row") != plans.end());
    CHECK(ty::planTypeZh("row") == "联排");
    const Json qilou = styleOf("qilou");
    const ty::Spec t = ty::read(qilou);
    CHECK(t.has && t.plan == "row");
    {
        const auto R = ty::regroup(qilou, *box(0, 0, 0, 40, 12, 12), 1.0, 0.001);
        CHECK(R.ok);
        CHECK(R.masses.size() >= 5);  // 40 m of frontage at 6.5-8 m a house
        std::set<long> heights;
        for (const auto& b : R.masses) {
            ON_BoundingBox bb = b->BoundingBox();
            const double w = std::min(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y);
            CHECK(w >= t.sizeMin - 0.01 && w <= t.sizeMax + 0.01);
            heights.insert(std::lround(10 * (bb.m_max.z - bb.m_min.z)));
        }
        CHECK(heights.size() >= 2);  // the houses read one by one
        CHECK(R.courts == 0);
    }
    {
        const auto R = ty::regroup(qilou, *box(0, 0, 0, 40, 40, 12), 1.0, 0.001);
        CHECK(R.ok);
        double ymin = 1e9, ymax = -1e9;
        for (const auto& b : R.masses) ymin = std::min(ymin, b->BoundingBox().m_min.y), ymax = std::max(ymax, b->BoundingBox().m_max.y);
        CHECK(ymax - ymin > 35);  // a row on each street edge
    }
    ty::MassShape m;
    m.ok = true, m.width = 60, m.depth = 12, m.height = 11;
    CHECK(!ty::judge(qilou, m).poor);
    m.height = 40;
    CHECK(ty::judge(qilou, m).poor);  // but the storeys still count
}

// The pairs the blind test confused, apart by method on the slab.
TEST(arch65e1_close_relatives_apart_by_method)
{
    auto on = [](const std::string& id) { return pv::makeTile(id, "slab", "simple").building; };
    {
        const af::Building ke = on("zhang-ke"), lei = on("zhang-lei");
        CHECK(measureOf(ke, "terraces") >= 2);
        CHECK(measureOf(ke, "terraces") >= measureOf(lei, "terraces") + 2);  // one steps with the ground, the other is one box
        CHECK(measureOf(ke, "wall_beyond_mass") >= 1);                       // Zhang Ke's low walls run out
        CHECK(measureOf(lei, "wall_beyond_mass") == 0);
        CHECK(measureOf(lei, "opening_density") > measureOf(ke, "opening_density"));
    }
    {
        const af::Building siza = on("alvaro-siza"), scarpa = on("carlo-scarpa");
        CHECK(measureOf(siza, "wall_beyond_mass") >= 2);
        CHECK(measureOf(scarpa, "round_openings") >= 1);
        CHECK(measureOf(scarpa, "terraces") >= 2);
        CHECK(measureOf(scarpa, "terraces") > measureOf(siza, "terraces"));
        CHECK(measureOf(siza, "round_openings") == 0);
    }
    {
        const af::Building pz = on("peter-zumthor"), mini = on("minimalism");
        CHECK(measureOf(pz, "wall_thickness") >= 0.8);
        CHECK(measureOf(pz, "wall_thickness") > measureOf(mini, "wall_thickness") + 0.3);
    }
}
