// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49E (docs/commands/batch49_styles.md, "49E 做完"): the architects' styles. Every architect file (and every
// period of an architect) loads, validates against the schema, inherits from a movement or style of 49C / 49D (or from
// the architect's own file), says who and what it is in both languages, names only components the library has, and
// lists 2-5 works whose overrides are valid. Lookups: an architect by any of their names (describe_style, Style=),
// find_styles by name, Chinese name and architect, a work by its name (the most specific style that lists it) with the
// work's overrides laid on. Every file builds the comparison masses in metres and millimetres within a face budget.
// DN49E_SHEETS=<dir> writes the comparison masses a few styles to a file (DN49E_ONLY=ids, DN49E_PER=n) for the pictures.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/ComponentBuild.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace st = dn::arch::style;
namespace comp = dn::component;

namespace {

// The 49E files: the library styles whose note says they are this card's.
const std::vector<std::string>& ids49e()
{
    static const std::vector<std::string> v = [] {
        std::vector<std::string> out;
        for (const std::string& id : st::libraryIds()) {
            const auto j = dn::json::parse(st::libraryText(id));
            if (j && j->str("_note").find("Card 49E") != std::string::npos) out.push_back(id);
        }
        return out;
    }();
    return v;
}

bool ruleWord(const std::string& w) { return w == "string-course" || w == "ribbon-window" || w == "roof-terrace"; }

bld::Region rect(double x0, double y0, double x1, double y1) { return bld::Region{{bld::Pt(x0, y0), bld::Pt(x1, y0), bld::Pt(x1, y1), bld::Pt(x0, y1)}, {}}; }

// 49C's comparison masses: a small house and a block big enough for a courtyard.
struct Mass {
    const char* name;
    bld::Region plan;
    int storeys;
};
const std::vector<Mass>& masses()
{
    static const std::vector<Mass> v{{"house", rect(0, 0, 16, 11), 2}, {"block", rect(22, 0, 56, 28), 4}};
    return v;
}

bld::Building styledJson(const dn::json::Value& s, const Mass& ms, double unit = 1)
{
    bld::Rules r;
    r.unit = unit;
    r.function = "residential", r.units = "off", r.detail = "full";
    st::toRules(s, r, [](const std::string&) { return false; });
    bld::Input in;
    in.footprint = ms.plan;
    for (auto& p : in.footprint.outer) p.x *= unit, p.y *= unit;
    in.storeys = ms.storeys;
    return bld::build(in, r, 1e-6 * unit);
}

bld::Building styled(const std::string& style, const Mass& ms, double unit = 1)
{
    dn::json::Value s;
    std::string why;
    st::resolve(style, s, why);
    return styledJson(s, ms, unit);
}

int faces(const bld::Building& B)
{
    int n = 0;
    for (const auto& x : B.pieces) n += x.brep ? x.brep->m_F.Count() : 0;
    return n;
}

bool valid(const bld::Building& B, const std::string& what)
{
    for (const auto& p : B.pieces)
        if (!p.brep || !p.brep->IsValid()) {
            std::printf("    %s: not valid: %s %s storey %d\n", what.c_str(), bld::partName(p.part), p.kind.c_str(), p.storey);
            return false;
        }
    return true;
}

// Card 59D: a style with a curved or broken form (massing.form) is built by 59C on the form itself; what 59C says of
// how it built it is a note, not a fault: a part of the form ending inside a storey (its wall there upright), storeys
// with little plan in common (where the cores stand), upright storeys where the style also asks for 49A operations.
bool formNote(const std::string& w)
{
    for (const char* n : {"ends or splits within the storey", "the storeys have little plan in common", "the mass is built in upright storeys",
                          "the mass has its own top", "follow the surface (flat they would sit",
                          "a core stops under storey", "a core starts on storey", "a core fits in no storey"})  // the last three: card 59F  // the last: card 59C2
        if (w.find(n) != std::string::npos) return true;
    return false;
}

// Only "no room for a core" (a small or carved plan is a walk-up) may be said (and card 59D's form notes).
bool quiet(const bld::Building& B, const std::string& what)
{
    bool ok = true;
    for (const auto& w : B.warnings)
        if (w.find("no room for a core") == std::string::npos && !formNote(w)) std::printf("    %s warns: %s\n", what.c_str(), w.c_str()), ok = false;
    return ok;
}

}  // namespace

// Every architect file is in the library, valid, inherits, and carries its own references.
TEST(arch_styles_49e_library)
{
    const auto& ids = ids49e();
    std::printf("    %zu architect styles\n", ids.size());
    CHECK(ids.size() >= 100);
    const auto lib = st::libraryIds();
    std::map<std::string, std::string> aliasOwner;
    for (const std::string& id : ids) {
        const auto v = dn::json::parse(st::libraryText(id));
        CHECK(v.has_value());
        if (!v) continue;
        const auto p = st::validate(*v);
        if (!p.empty()) std::printf("    %s: %s\n", id.c_str(), p.front().c_str());
        CHECK(p.empty());
        dn::json::Value s;
        std::string why;
        CHECK(st::resolve(id, s, why));
        if (!why.empty()) std::printf("    %s: %s\n", id.c_str(), why.c_str());
        const std::string parent = v->str("parent");
        CHECK(!parent.empty());
        const dn::json::Value* chain = s.get("_chain");
        CHECK(chain && chain->items.size() >= 3 && chain->items[0].s == id && chain->items[1].s == parent && chain->items.back().s == "neutral");
        // its own about: every field written here (not the movement's)
        const dn::json::Value* a = v->get("about");
        CHECK(a != nullptr);
        if (!a) continue;
        for (const char* f : {"name", "name_zh", "period", "region", "summary", "summary_zh"}) {
            if (a->str(f).empty()) std::printf("    %s: about.%s empty\n", id.c_str(), f);
            CHECK(!a->str(f).empty());
        }
        for (const char* f : {"aliases", "principles", "architects", "keywords", "related", "works", "sources"}) {
            const auto* x = a->get(f);
            if (!x || !x->isArray() || x->items.empty()) std::printf("    %s: about.%s missing\n", id.c_str(), f);
            CHECK(x && x->isArray() && !x->items.empty());
        }
        CHECK(a->get("principles") && a->get("principles")->items.size() >= 3);
        const auto* wk = a->get("works");
        CHECK(wk && wk->items.size() >= 2 && wk->items.size() <= 5);
        if (wk)
            for (const auto& w : wk->items) {
                CHECK(!w.str("name").empty() && !w.str("year").empty() && !w.str("place").empty() && w.get("features") && !w.get("features")->items.empty());
                // a work's overrides are a valid style over this one
                if (const auto* o = w.get("overrides")) {
                    dn::json::Value mine = *o;
                    mine.set("id", dn::json::Value::string(id + "-work"));
                    mine.set("parent", dn::json::Value::string(id));
                    const auto q = st::validate(mine);
                    if (!q.empty()) std::printf("    %s / %s: %s\n", id.c_str(), w.str("name").c_str(), q.front().c_str());
                    CHECK(q.empty());
                }
            }
        if (const auto* rel = a->get("related"))
            for (const auto& r : rel->items) {
                const bool known = std::find(lib.begin(), lib.end(), r.s) != lib.end();
                if (!known) std::printf("    %s: related %s is no style\n", id.c_str(), r.s.c_str());
                CHECK(known);
            }
        // every name it is known by finds this file (and no other file claims it)
        if (const auto* al = a->get("aliases"))
            for (const auto& x : al->items) {
                dn::json::Value t;
                std::string w2;
                const bool ok = st::resolve(x.s, t, w2) && t.str("id") == id;
                if (!ok) std::printf("    %s: alias \"%s\" finds %s\n", id.c_str(), x.s.c_str(), t.str("id").c_str());
                CHECK(ok);
                CHECK(aliasOwner.emplace(x.s, id).second || aliasOwner[x.s] == id);
            }
        // element names: components (49B, id or alias) or 49A rule words
        if (const auto* el = s.get("elements"); el && el->get("list"))
            for (const auto& n : el->get("list")->items) {
                const bool ok = !comp::typeIdFor(nullptr, n.s).empty() || ruleWord(n.s);
                if (!ok) std::printf("    %s: element %s is no component\n", id.c_str(), n.s.c_str());
                CHECK(ok);
            }
    }
    // periods: every split architect has its main file and the periods named <main>-<period>
    for (const char* sub : {"le-corbusier-white", "le-corbusier-late", "mies-van-der-rohe-european", "mies-van-der-rohe-american", "frank-lloyd-wright-prairie",
                            "frank-lloyd-wright-usonian", "frank-lloyd-wright-late", "zaha-hadid-early", "zaha-hadid-late", "gunnar-asplund-classical",
                            "gunnar-asplund-functionalist"})
        CHECK(std::find(ids.begin(), ids.end(), sub) != ids.end());
}

// Lookups: by name in either language, by architect, by work.
TEST(arch_styles_49e_lookup)
{
    // describe_style / Style= by any name
    auto idOf = [](const std::string& n) {
        dn::json::Value s;
        std::string why;
        return st::resolve(n, s, why) ? s.str("id") : std::string("(none: ") + why.substr(0, 40) + ")";
    };
    CHECK(idOf("Le Corbusier") == "le-corbusier");
    CHECK(idOf("柯布西耶") == "le-corbusier");
    CHECK(idOf("勒·柯布西耶") == "le-corbusier");
    CHECK(idOf("Mies") == "mies-van-der-rohe");
    CHECK(idOf("密斯") == "mies-van-der-rohe");
    CHECK(idOf("安藤忠雄") == "tadao-ando");
    CHECK(idOf("标准营造") == "zhang-ke");
    CHECK(idOf("王澍") == "wang-shu");
    CHECK(idOf("赖特") == "frank-lloyd-wright");
    // find_styles: the architect's own file first
    auto first = [](const std::vector<st::Found>& f) { return f.empty() ? std::string("(none)") : f[0].id; };
    CHECK(first(st::find("Le Corbusier")) == "le-corbusier");
    CHECK(first(st::find("柯布西耶")) == "le-corbusier");
    CHECK(first(st::find("Zaha Hadid")) == "zaha-hadid");
    CHECK(first(st::find("扎哈")) == "zaha-hadid");
    CHECK(first(st::find("Palladio")) == "andrea-palladio");
    CHECK(first(st::find("", "", "", "Mies")) == "mies-van-der-rohe");
    CHECK(first(st::find("", "", "", "Le Corbusier")) == "le-corbusier");
    CHECK(first(st::find("", "", "", "Kahn")) == "louis-kahn");
    // the movements keep their own words (49C / 49D)
    CHECK(first(st::find("brutalist concrete")) == "brutalism");
    CHECK(first(st::find("pilotis ribbon")) == "modernist");
    CHECK(first(st::find("capsule")) == "metabolism");
    CHECK(first(st::find("参数化")) == "parametric");
    // a work by its name: the most specific style that lists it
    CHECK(first(st::find("Villa Savoye")) == "le-corbusier-white");
    CHECK(first(st::find("Fallingwater")) == "frank-lloyd-wright-late");
    CHECK(first(st::find("Barcelona Pavilion")) == "mies-van-der-rohe-european");
    auto w = st::stylesWithWork("Unité d'Habitation");
    CHECK(!w.empty() && w[0] == "le-corbusier-late");
    w = st::stylesWithWork("villa savoye");
    CHECK(!w.empty() && w[0] == "le-corbusier-white");
    // every work of every architect file is found, and by an architect file
    const auto& ids = ids49e();
    int works = 0;
    for (const std::string& id : ids) {
        const auto v = dn::json::parse(st::libraryText(id));
        const auto* wk = v && v->get("about") ? v->get("about")->get("works") : nullptr;
        if (!wk) continue;
        for (const auto& x : wk->items) {
            ++works;
            const auto got = st::stylesWithWork(x.str("name"));
            const bool ok = !got.empty() && std::find(ids.begin(), ids.end(), got[0]) != ids.end();
            if (!ok) std::printf("    work %s (%s): found %s\n", x.str("name").c_str(), id.c_str(), got.empty() ? "nothing" : got[0].c_str());
            CHECK(ok);
        }
    }
    std::printf("    %d works\n", works);
    // the work's overrides land on the style (Architectural Style's Work input)
    dn::json::Value s;
    std::string why, names;
    CHECK(st::resolve("le-corbusier-late", s, why));
    CHECK(st::applyWork(s, "sainte-marie de la tourette", names));
    CHECK(s.get("plan") && s.get("plan")->str("type") == "courtyard");
    CHECK(!st::applyWork(s, "Sydney Opera House", names) && names.find("Unité") != std::string::npos);
}

// The comparison masses in every architect style, in metres and millimetres; every work's overrides build too.
TEST(arch_styles_49e_comparison_masses)
{
    int worst = 0;
    std::string worstId;
    for (const std::string& id : ids49e()) {
        for (const Mass& ms : masses()) {
            const std::string what = id + " " + ms.name;
            const bld::Building B = styled(id, ms);
            if (!B.ok) std::printf("    %s: %s\n", what.c_str(), B.why.c_str());
            CHECK(B.ok);
            if (!B.ok) continue;
            CHECK(quiet(B, what));
            CHECK(valid(B, what));
            CHECK(B.height > 3);
            const int f = faces(B);
            if (f > worst) worst = f, worstId = what;
            const int budget = ms.storeys > 2 ? 160000 : 80000;
            if (f > budget) std::printf("    %s: %d faces (budget %d)\n", what.c_str(), f, budget);
            CHECK(f <= budget);
            const bld::Building MM = styled(id, ms, 1000);
            // card 59F: a curtain wall's glass is a piece per panel kind; a panel on the edge of a kind can fall either side
            // in metres and in millimetres
            auto solidPieces = [](const bld::Building& X) {
                size_t k = 0;
                for (const auto& p : X.pieces) k += p.kind.rfind("curtain-", 0) == 0 ? 0 : 1;
                return k;
            };
            if (solidPieces(MM) != solidPieces(B) || MM.warnings.size() != B.warnings.size()) {
                std::printf("    %s: %zu / %zu pieces, %zu / %zu notes in m / mm\n", what.c_str(), solidPieces(B), solidPieces(MM), B.warnings.size(), MM.warnings.size());
                for (const auto& w : B.warnings) std::printf("      m:  %s\n", w.c_str());
                for (const auto& w : MM.warnings) std::printf("      mm: %s\n", w.c_str());
            }
            CHECK(MM.ok && solidPieces(MM) == solidPieces(B) && MM.warnings.size() == B.warnings.size());
            CHECK(std::fabs(MM.height - 1000 * B.height) < 1e-3 * MM.height);
            const int fmm = faces(MM);
            if (std::abs(fmm - f) > f / 20 + 8) std::printf("    %s: %d faces in m, %d in mm\n", what.c_str(), f, fmm);
            CHECK(std::abs(fmm - f) <= f / 20 + 8);
        }
        // the works: the house with each work's overrides
        dn::json::Value base;
        std::string why;
        st::resolve(id, base, why);
        const auto* wk = base.get("about") ? base.get("about")->get("works") : nullptr;
        if (!wk) continue;
        for (const auto& w : wk->items) {
            if (!w.get("overrides")) continue;
            dn::json::Value s = base;
            std::string names;
            CHECK(st::applyWork(s, w.str("name"), names));
            const std::string what = id + " / " + w.str("name");
            const bld::Building B = styledJson(s, masses()[0]);
            if (!B.ok) std::printf("    %s: %s\n", what.c_str(), B.why.c_str());
            CHECK(B.ok && quiet(B, what) && valid(B, what));
        }
    }
    std::printf("    heaviest: %s, %d faces\n", worstId.c_str(), worst);
    // a flat roof with an overhang and no parapet carries its slab out as a plate (Usonian, Neutra); none without one
    auto eaves = [](const bld::Building& B) {
        int n = 0;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Roof && p.kind == "eave") ++n;
        return n;
    };
    for (const char* id : {"frank-lloyd-wright-usonian", "richard-neutra", "renzo-piano", "mies-van-der-rohe-european"}) {
        const bld::Building B = styled(id, masses()[0]);
        double xmax = -1e300;
        for (const auto& p : B.pieces)
            if (p.part == bld::Part::Roof && p.kind == "eave" && p.brep) xmax = std::max(xmax, p.brep->BoundingBox().m_max.x);
        if (eaves(B) != 1 || !(xmax > 16.5)) std::printf("    %s: %d eave plates reaching x %.2f\n", id, eaves(B), xmax);
        CHECK(eaves(B) == 1 && xmax > 16.5);
    }
    CHECK(eaves(styled("modernist", masses()[0])) == 0 && eaves(styled("le-corbusier", masses()[0])) == 0);
}

// Pictures: DN49E_SHEETS=<dir> writes sheet_<n>.3dm (and .txt with the ids), the two masses of a few styles side by side.
TEST(arch_styles_49e_sheets)
{
    const char* dir = std::getenv("DN49E_SHEETS");
    if (!dir) return;
    const int per = std::getenv("DN49E_PER") ? std::max(1, std::atoi(std::getenv("DN49E_PER"))) : 3;
    std::vector<std::string> list;
    if (const char* only = std::getenv("DN49E_ONLY")) {
        std::string cur;
        for (const char* c = only;; ++c) {
            if (*c == ',' || *c == 0) {
                if (!cur.empty()) list.push_back(cur);
                cur.clear();
                if (!*c) break;
            } else {
                cur += *c;
            }
        }
    } else {
        list = ids49e();
    }
    const std::string prefix = std::getenv("DN49E_NAME") ? std::getenv("DN49E_NAME") : "sheet";
    for (size_t k0 = 0, sheet = 0; k0 < list.size(); k0 += size_t(per), ++sheet) {
        dn::Document doc;
        doc.changeUnits(ON::LengthUnitSystem::Meters, 0.001);
        std::map<std::string, int> layers;
        std::string names;
        for (size_t k = k0; k < std::min(list.size(), k0 + size_t(per)); ++k) {
            const std::string& id = list[k];
            names += id + "\n";
            dn::json::Value s;
            std::string why;
            st::resolve(id, s, why);
            for (const Mass& ms : masses()) {
                const bld::Building B = styledJson(s, ms);
                for (const auto& p : B.pieces) {
                    if (!p.brep || p.part == bld::Part::Floor || p.part == bld::Part::Unit || p.part == bld::Part::Core || p.part == bld::Part::Partition ||
                        p.part == bld::Part::Stair)
                        continue;
                    std::string key;
                    switch (p.part) {
                    case bld::Part::Wall:
                        key = p.kind == "base" ? "base" : p.kind == "column" ? "column" : p.kind == "trim" || p.kind == "string" || p.kind == "beam" ? "trim"
                              : p.kind == "bracket" || p.kind == "stone" || p.kind == "timber" || p.kind == "brick" ? p.kind : "wall";
                        break;
                    case bld::Part::Glass: key = "glass"; break;
                    case bld::Part::Frame: key = p.kind == "metal" ? "metal" : "frame"; break;
                    case bld::Part::Roof: key = p.kind == "cornice" ? "trim" : p.kind == "parapet" ? "wall" : "roof"; break;
                    case bld::Part::Canopy: key = "canopy"; break;
                    case bld::Part::Balcony: key = p.kind == "plant" ? "plant" : "balcony"; break;
                    case bld::Part::Slab: key = p.kind == "plinth" || p.kind == "terrace" ? "plinth" : "slab"; break;
                    default: key = "wall";
                    }
                    unsigned char rgb[3] = {200, 200, 200};
                    double t = -1;
                    bool got = st::materialColour(s, key, rgb, &t);
                    if (!got && key == "plant") rgb[0] = 0x4c, rgb[1] = 0x7a, rgb[2] = 0x3a, got = true;
                    if (!got && key == "bracket") got = st::materialColour(s, "trim", rgb, &t);
                    if (!got && key == "stone") got = st::materialColour(s, "plinth", rgb, &t) || st::materialColour(s, "base", rgb, &t);
                    if (!got && (key == "timber" || key == "metal")) got = st::materialColour(s, "frame", rgb, &t);
                    if (!got && key == "plinth") got = st::materialColour(s, "base", rgb, &t);
                    if (!got && key == "trim") got = st::materialColour(s, "wall", rgb, &t);
                    if (!got) st::materialColour(s, "wall", rgb, &t);
                    const std::string ln = id + "::" + key;
                    if (!layers.count(ln)) {
                        dn::Layer l;
                        l.name = ln;
                        l.color = ON_Color(rgb[0], rgb[1], rgb[2]);
                        layers[ln] = doc.addLayer(l);
                    }
                    ON_Brep b(*p.brep);
                    b.Translate(ON_3dVector(80.0 * double(k - k0), 0, 0));
                    doc.add(b, layers[ln]);
                }
            }
        }
        // one style a file: named after the style
        const std::string base = std::string(dir) + "/" + (per == 1 ? list[k0] : prefix + "_" + std::to_string(sheet));
        std::string why;
        CHECK(dn::write3dm(doc, base + ".3dm", &why));
        if (FILE* f = std::fopen((base + ".txt").c_str(), "w")) {
            std::fputs(names.c_str(), f);
            std::fclose(f);
        }
    }
}
