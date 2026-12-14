// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49C (docs/commands/batch49_styles.md): the historical and regional style library. Every 49C style loads,
// validates against the schema, inherits from a parent, says what it is (names, period, region, principles, works,
// sources), names only components the library has (or 49A rule words) and builds the comparison masses (a small house
// and a courtyard-sized block, the same for every style) in metres and millimetres as valid closed solids within a
// face budget; the components 49C places (buttresses, pinnacles, gable walls, rose windows, domes, iwans, fins, spires)
// are there. DN49C_SHEETS=<dir> writes the comparison masses of every style, a few styles to a file, for the pictures.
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
#include "core/arch/StylePlace.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace st = dn::arch::style;
namespace comp = dn::component;

namespace {

// The 49C styles, in the card's order.
const std::vector<std::string>& ids49c()
{
    static const std::vector<std::string> v{
        // ancient and medieval
        "ancient-egyptian", "ancient-greek", "ancient-roman", "byzantine", "romanesque", "gothic", "gothic-early", "gothic-high", "gothic-flamboyant",
        "gothic-perpendicular",
        // Renaissance onward
        "renaissance", "mannerist", "baroque", "rococo", "palladian", "georgian", "neoclassical", "greek-revival", "gothic-revival", "victorian",
        "queen-anne", "second-empire",
        // transition
        "arts-and-crafts", "art-nouveau", "vienna-secession", "chicago-school", "art-deco", "streamline-moderne",
        // China
        "song-official", "qing-official", "beijing-siheyuan", "huizhou", "jiangnan", "lingnan", "minnan-red-brick", "hakka-tulou", "weiwu",
        "diaojiaolou", "tibetan", "yaodong", "jinzhong-compound", "yikeyin", "aiwang",
        // East and South-East Asia
        "japanese-temple", "shoin", "sukiya", "machiya", "minka", "hanok", "southeast-asian-stilt", "qilou",
        // Islamic and South Asia
        "persian", "moorish", "ottoman", "mughal", "hindu-temple", "stepwell",
        // European and American vernacular
        "mediterranean", "tuscan-vernacular", "spanish-colonial", "pueblo", "tudor", "cotswold", "alpine-chalet", "scandinavian",
        "dutch-canal-house", "american-colonial", "cape-cod", "craftsman", "farmhouse",
        // other regions
        "african-earth", "maghreb-courtyard", "latin-american-colonial"};
    return v;
}

// 49A rule words a list may hold besides components.
bool ruleWord(const std::string& w) { return w == "string-course" || w == "ribbon-window" || w == "roof-terrace"; }

bld::Region rect(double x0, double y0, double x1, double y1) { return bld::Region{{bld::Pt(x0, y0), bld::Pt(x1, y0), bld::Pt(x1, y1), bld::Pt(x0, y1)}, {}}; }

// The comparison masses: a small house and a block big enough for a courtyard (the same for every style).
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

bld::Building styled(const std::string& style, const Mass& ms, const std::string& detail = "full", double unit = 1)
{
    dn::json::Value s;
    std::string why;
    st::resolve(style, s, why);
    bld::Rules r;
    r.unit = unit;
    r.function = "residential", r.units = "off", r.detail = detail;
    st::toRules(s, r, [](const std::string&) { return false; });
    bld::Input in;
    in.footprint = ms.plan;
    for (auto& p : in.footprint.outer) p.x *= unit, p.y *= unit;
    in.storeys = ms.storeys;
    return bld::build(in, r, 1e-6 * unit);
}

bool closedValid(const bld::Building& B, const std::string& what)
{
    for (const auto& p : B.pieces) {
        if (!p.brep || !p.brep->IsValid()) {
            std::printf("    %s: not valid: %s %s storey %d\n", what.c_str(), bld::partName(p.part), p.kind.c_str(), p.storey);
            return false;
        }
        if (p.part == bld::Part::Glass && p.kind == "glass") continue;
        for (int i = 0; i < p.brep->m_E.Count(); ++i)
            if (p.brep->m_E[i].m_ti.Count() != 2) {
                std::printf("    %s: not closed: %s %s storey %d\n", what.c_str(), bld::partName(p.part), p.kind.c_str(), p.storey);
                return false;
            }
    }
    return true;
}

int faces(const bld::Building& B)
{
    int n = 0;
    for (const auto& x : B.pieces) n += x.brep ? x.brep->m_F.Count() : 0;
    return n;
}

int count(const bld::Building& B, bld::Part part, const char* kind, int storey = -1)
{
    int n = 0;
    for (const auto& x : B.pieces)
        if (x.part == part && x.kind == kind && (storey < 0 || x.storey == storey)) ++n;
    return n;
}

}  // namespace

// Every 49C style is in the library, validates, has a parent, and says what it is.
TEST(arch_styles_49c_library)
{
    const auto lib = st::libraryIds();
    CHECK(ids49c().size() >= 70);
    std::set<std::string> seen;
    for (const std::string& id : ids49c()) {
        CHECK(seen.insert(id).second);
        if (std::find(lib.begin(), lib.end(), id) == lib.end()) {
            std::printf("    not in the library: %s\n", id.c_str());
            CHECK(false);
            continue;
        }
        const auto v = dn::json::parse(st::libraryText(id));
        CHECK(v.has_value());
        if (!v) continue;
        const auto p = st::validate(*v);
        if (!p.empty()) std::printf("    %s: %s\n", id.c_str(), p.front().c_str());
        CHECK(p.empty());
        CHECK(v->str("id") == id);
        CHECK(!v->str("parent").empty());
        dn::json::Value s;
        std::string why;
        const bool ok = st::resolve(id, s, why);
        if (!ok) std::printf("    %s: %s\n", id.c_str(), why.c_str());
        CHECK(ok);
        const auto* chain = s.get("_chain");
        CHECK(chain && chain->items.size() >= 2 && chain->items.back().s == "neutral");
        // about: names in both languages, when and where, a summary in both, principles, keywords, works, sources
        const auto* a = v->get("about");
        CHECK(a != nullptr);
        if (!a) continue;
        for (const char* k : {"name", "name_zh", "period", "region", "summary", "summary_zh"}) {
            if (a->str(k).empty()) std::printf("    %s: about.%s is empty\n", id.c_str(), k);
            CHECK(!a->str(k).empty());
        }
        const auto* pr = a->get("principles");
        CHECK(pr && pr->items.size() >= 3);
        const auto* kw = a->get("keywords");
        CHECK(kw && kw->items.size() >= 4);
        const auto* src = a->get("sources");
        CHECK(src && !src->items.empty());
        const auto* works = a->get("works");
        const bool enough = works && works->items.size() >= 2;
        if (!enough) std::printf("    %s: fewer than two works\n", id.c_str());
        CHECK(enough);
        if (works)
            for (const auto& w : works->items) {
                CHECK(!w.str("name").empty() && !w.str("year").empty() && !w.str("place").empty());
                const auto* f = w.get("features");
                CHECK(f && !f->items.empty());
            }
        // related styles exist
        if (const auto* rel = a->get("related"))
            for (const auto& r : rel->items) {
                const bool there = std::find(lib.begin(), lib.end(), r.s) != lib.end();
                if (!there) std::printf("    %s: related \"%s\" is no style\n", id.c_str(), r.s.c_str());
                CHECK(there);
            }
    }
}

// Every name in a 49C style's elements list is a component of the library (or a 49A rule word); every work's
// overrides are a valid style on top of the style.
TEST(arch_styles_49c_components_and_works)
{
    for (const std::string& id : ids49c()) {
        dn::json::Value s;
        std::string why;
        if (!st::resolve(id, s, why)) continue;
        const auto* el = s.get("elements");
        const auto* list = el ? el->get("list") : nullptr;
        if (list)
            for (const auto& n : list->items) {
                const bool found = !comp::typeIdFor(nullptr, n.s).empty() || ruleWord(n.s);
                if (!found) std::printf("    %s: \"%s\" is no component\n", id.c_str(), n.s.c_str());
                CHECK(found);
            }
        const auto v = dn::json::parse(st::libraryText(id));
        const auto* works = v ? v->get("about") ? v->get("about")->get("works") : nullptr : nullptr;
        if (!works) continue;
        for (const auto& w : works->items) {
            const auto* o = w.get("overrides");
            if (!o) continue;
            dn::json::Value mine = *o;
            mine.set("id", dn::json::Value::string(id + "-work"));
            mine.set("parent", dn::json::Value::string(id));
            const auto p = st::validate(mine);
            if (!p.empty()) std::printf("    %s / %s: %s\n", id.c_str(), w.str("name").c_str(), p.front().c_str());
            CHECK(p.empty());
            if (const auto* oe = o->get("elements"))
                if (const auto* ol = oe->get("list"))
                    for (const auto& n : ol->items) CHECK(!comp::typeIdFor(nullptr, n.s).empty() || ruleWord(n.s));
        }
    }
}

// The comparison masses in every 49C style: built, valid and closed, in metres and millimetres, within a face budget.
TEST(arch_styles_49c_comparison_masses)
{
    int worst = 0;
    std::string worstId;
    for (const std::string& id : ids49c()) {
        for (const Mass& ms : masses()) {
            const std::string what = id + " " + ms.name;
            const bld::Building B = styled(id, ms);
            if (!B.ok) std::printf("    %s: %s\n", what.c_str(), B.why.c_str());
            CHECK(B.ok);
            if (!B.ok) continue;
            for (const auto& w : B.warnings) std::printf("    %s warns: %s\n", what.c_str(), w.c_str());
            CHECK(B.warnings.empty());
            CHECK(closedValid(B, what));
            CHECK(B.height > 3);
            // nothing stray: every face within 10 m of the footprint (the 49B bracket ring once floated off)
            {
                ON_BoundingBox fp;
                for (const auto& q : ms.plan.outer) fp.Set(ON_3dPoint(q.x, q.y, 0), true);
                int stray = 0;
                for (const auto& p : B.pieces)
                    for (int i = 0; p.brep && i < p.brep->m_F.Count(); ++i) {
                        const ON_3dPoint c = p.brep->m_F[i].BoundingBox().Center();
                        if (c.x < fp.m_min.x - 10 || c.x > fp.m_max.x + 10 || c.y < fp.m_min.y - 10 || c.y > fp.m_max.y + 10) ++stray;
                    }
                if (stray) std::printf("    %s: %d faces far outside the footprint\n", what.c_str(), stray);
                CHECK(stray == 0);
            }
            const int f = faces(B);
            if (f > worst) worst = f, worstId = what;
            // the budget: a full-detail block under 160 000 faces, a house under 80 000
            const int budget = ms.storeys > 2 ? 160000 : 80000;
            if (f > budget) std::printf("    %s: %d faces (budget %d)\n", what.c_str(), f, budget);
            CHECK(f <= budget);
        }
    }
    std::printf("    heaviest: %s, %d faces\n", worstId.c_str(), worst);
    // Millimetres: the same building a thousand times larger (a sample of every kind of placement).
    for (const char* id : {"gothic-high", "huizhou", "persian", "art-deco", "hakka-tulou", "qing-official", "shoin", "tudor", "ancient-greek"}) {
        for (const Mass& ms : masses()) {
            const bld::Building M = styled(id, ms), MM = styled(id, ms, "full", 1000);
            CHECK(MM.ok && MM.warnings.empty() && closedValid(MM, std::string(id) + " mm"));
            CHECK(std::fabs(MM.height - 1000 * M.height) < 1e-3 * MM.height);
            const int fm = faces(M), fmm = faces(MM);
            if (std::abs(fm - fmm) > fm / 50) std::printf("    %s %s: %d faces in m, %d in mm\n", id, ms.name, fm, fmm);
            CHECK(std::abs(fm - fmm) <= fm / 50);
        }
    }
}

// The components 49C places: buttresses on Gothic facades, gable walls on Huizhou gables, a rose window in a Gothic
// gable, a dome and an iwan on a Persian building, fins and a spire on Art Deco, pinnacles on a flat Gothic roof; simple
// detail stays lighter.
TEST(arch_styles_49c_extras_placed)
{
    const Mass& house = masses()[0];
    const Mass& block = masses()[1];
    auto with = [](const char* id, std::vector<std::string> list) {
        return std::string(R"({"id": "t49c", "parent": ")") + id + R"(", "elements": {"list": [)" + [&] {
            std::string t;
            for (const auto& x : list) t += (t.empty() ? "\"" : ", \"") + x + "\"";
            return t;
        }() + "]}}";
    };
    {
        const bld::Building G = styled("gothic", block), plain = styled(with("gothic", {}), block);
        CHECK(G.ok && plain.ok);
        CHECK(count(G, bld::Part::Wall, "stone") > count(plain, bld::Part::Wall, "stone"));
        CHECK(faces(G) > faces(plain));
        // the rose windows stand in the gables: glass above the eaves
        bool high = false;
        for (const auto& p : G.pieces)
            if (p.part == bld::Part::Glass && p.storey == int(G.storeys.size())) high = true;
        CHECK(high);
    }
    {
        const bld::Building H = styled("huizhou", house), plain = styled(with("huizhou", {"tile-rolls"}), house);
        CHECK(H.ok && plain.ok);
        CHECK(count(H, bld::Part::Wall, "wall", int(H.storeys.size())) > count(plain, bld::Part::Wall, "wall", int(plain.storeys.size())));
    }
    {
        const bld::Building P = styled("persian", block), plain = styled(with("persian", {}), block);
        CHECK(P.ok && plain.ok);
        CHECK(count(P, bld::Part::Roof, "dome") >= 1 && count(plain, bld::Part::Roof, "dome") == 0);  // the dome (card 74G: its own kind)
        CHECK(count(P, bld::Part::Wall, "stone") >= 1);                                                     // the iwan
        const bld::Building D = styled("art-deco", block), dplain = styled(with("art-deco", {}), block);
        CHECK(D.ok && dplain.ok && faces(D) > faces(dplain));
    }
    {
        // pinnacles on a flat roof's corners when there are no buttresses to carry them
        const bld::Building F = styled(with("gothic-perpendicular", {"pinnacle"}), house), plain = styled(with("gothic-perpendicular", {}), house);
        CHECK(F.ok && plain.ok && faces(F) > faces(plain));
    }
    {
        const bld::Building full = styled("gothic-high", block), simple = styled("gothic-high", block, "simple");
        CHECK(full.ok && simple.ok && faces(simple) < faces(full));
    }
}

// find_styles finds the new styles by their words, and the 49A seeds still come first for theirs.
TEST(arch_styles_49c_find)
{
    auto top = [](const std::string& words, const std::string& id, size_t within = 1) {
        const auto f = st::find(words);
        for (size_t i = 0; i < f.size() && i < within; ++i)
            if (f[i].id == id) return true;
        std::printf("    find \"%s\": %s first, not %s\n", words.c_str(), f.empty() ? "nothing" : f[0].id.c_str(), id.c_str());
        return false;
    };
    CHECK(top("马头墙 徽州", "huizhou"));
    CHECK(top("tulou", "hakka-tulou"));
    CHECK(top("flamboyant", "gothic-flamboyant"));
    CHECK(top("perpendicular fan vault", "gothic-perpendicular"));
    CHECK(top("营造法式", "song-official"));
    CHECK(top("故宫", "qing-official"));
    CHECK(top("riad", "maghreb-courtyard"));
    CHECK(top("chhatri", "mughal"));
    CHECK(top("骑楼", "qilou"));
    CHECK(top("Taj Mahal", "mughal"));
    CHECK(top("pilotis ribbon", "modernist"));
    CHECK(top("mansard", "beaux-arts"));
    CHECK(top("中式 合院", "chinese-courtyard"));
    CHECK(top("中式 歇山", "chinese-courtyard"));
    CHECK(!st::find("", "", "", "Sinan").empty() && st::find("", "", "", "Sinan")[0].id == "ottoman");
}

// Pictures: DN49C_SHEETS=<dir> writes sheet_<k>.3dm, a few styles to a file in a row (the house and the block of each,
// 80 m apart), each part on a layer of its style's colour, and sheet_<k>.txt naming the styles in order.
TEST(arch_styles_49c_sheets)
{
    const char* dir = std::getenv("DN49C_SHEETS");
    if (!dir) return;
    const int per = std::getenv("DN49C_PER") ? std::max(1, std::atoi(std::getenv("DN49C_PER"))) : 4;
    const char* only = std::getenv("DN49C_ONLY");
    std::vector<std::string> list;
    for (const auto& id : ids49c())
        if (!only || std::string(",") + only + "," == std::string(",") + id + "," || std::string(only).find(id) != std::string::npos) list.push_back(id);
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
                const bld::Building B = styled(id, ms);
                for (const auto& p : B.pieces) {
                    if (!p.brep || p.part == bld::Part::Floor || p.part == bld::Part::Unit || p.part == bld::Part::Core) continue;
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
                    if (!got && key == "bracket") got = st::materialColour(s, "trim", rgb, &t);
                    if (!got && key == "stone") got = st::materialColour(s, "plinth", rgb, &t) || st::materialColour(s, "base", rgb, &t);
                    if (!got && (key == "timber" || key == "metal")) got = st::materialColour(s, "frame", rgb, &t);
                    if (!got && key == "brick") got = st::materialColour(s, "wall", rgb, &t);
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
        const std::string base = std::string(dir) + "/sheet_" + std::to_string(sheet);
        std::string why;
        CHECK(dn::write3dm(doc, base + ".3dm", &why));
        if (FILE* f = std::fopen((base + ".txt").c_str(), "w")) {
            std::fputs(names.c_str(), f);
            std::fclose(f);
        }
    }
}

// DN49C_PIECES=<style>: every piece of the comparison masses with its box, and faces lying more than 6 m outside the
// footprint (how the 49B bracket ring drawn in the wrong frame was found).
TEST(arch_styles_49c_pieces)
{
    const char* id = std::getenv("DN49C_PIECES");
    if (!id) return;
    for (const Mass& ms : masses()) {
        const bld::Building B = styled(id, ms);
        for (const auto& p : B.pieces) {
            if (!p.brep) continue;
            ON_BoundingBox b = p.brep->BoundingBox();
            std::printf("  %s %s %s st%d  x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f\n", ms.name, bld::partName(p.part), p.kind.c_str(), p.storey, b.m_min.x, b.m_max.x,
                        b.m_min.y, b.m_max.y, b.m_min.z, b.m_max.z);
            ON_BoundingBox fp;
            for (const auto& q : ms.plan.outer) fp.Set(ON_3dPoint(q.x, q.y, 0), true);
            int far = 0;
            for (int i = 0; i < p.brep->m_F.Count(); ++i) {
                const ON_3dPoint c = p.brep->m_F[i].BoundingBox().Center();
                if (c.x < fp.m_min.x - 6 || c.x > fp.m_max.x + 6 || c.y < fp.m_min.y - 6 || c.y > fp.m_max.y + 6) {
                    if (far++ < 3) {
                        const ON_BoundingBox fb = p.brep->m_F[i].BoundingBox();
                        std::printf("      far face %d: %.1f,%.1f,%.1f .. %.1f,%.1f,%.1f\n", i, fb.m_min.x, fb.m_min.y, fb.m_min.z, fb.m_max.x, fb.m_max.y, fb.m_max.z);
                    }
                }
            }
            if (far) std::printf("      %d far faces\n", far);
        }
    }
}
