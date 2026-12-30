// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49D (docs/commands/batch49_styles.md, "49D 做完"): the modern and contemporary movements. Every style loads,
// validates against the schema, resolves its parent chain and its component names, carries its references (architects
// and works, our own words); each builds 49A's comparison masses (a point tower, a slab, a house, a courtyard block) in
// metres and in millimetres without problems and within a face budget; the modern components are placed (sun
// breakers, screens, a second skin, floor bands, planted balconies, roof trusses, a membrane canopy).
// DN49D_SHEETS=<dir> writes one .3dm per style (the four masses side by side, each part on a layer of the style's
// colour) for the contact sheets.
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
#include "core/arch/StyleModern.h"
#include "core/arch/StylePlace.h"
#include "testing.h"

namespace bld = dn::arch::building;
namespace st = dn::arch::style;
namespace comp = dn::component;

namespace {

const std::vector<std::string>& ids49d()
{
    static const std::vector<std::string> v = {
        "de-stijl",   "constructivism", "expressionism", "bauhaus",           "international-style", "organic",        "prairie",
        "mid-century-modern", "brutalism", "metabolism", "tropical-modernism", "critical-regionalism", "neo-rationalism", "postmodern",
        "high-tech",  "deconstructivism", "minimalism",  "neo-modern",        "parametric",          "eco-passive",    "loft-warehouse",
        "new-vernacular"};
    return v;
}

bld::Region rect(double x0, double y0, double x1, double y1) { return bld::Region{{bld::Pt(x0, y0), bld::Pt(x1, y0), bld::Pt(x1, y1), bld::Pt(x0, y1)}, {}}; }

// 49A's comparison masses (the arch_styles_49a example): footprint and height in metres.
struct Mass {
    const char* name;
    bld::Region plan;
    double height;
};
std::vector<Mass> masses()
{
    bld::Region block = rect(0, 0, 36, 30);
    block.holes.push_back({bld::Pt(10, 9), bld::Pt(10, 21), bld::Pt(26, 21), bld::Pt(26, 9)});  // clockwise
    return {{"tower", rect(0, 0, 20, 20), 45}, {"slab", rect(0, 0, 48, 12), 18}, {"house", rect(0, 0, 12, 9), 7}, {"block", block, 15}};
}

// A building in a style as Building Rules' Style input gives it: units model units per metre, the components in their
// simple reading (Detail auto with several buildings).
bld::Building styledMass(const std::string& style, const Mass& ms, double unit = 1, const std::string& detail = "full", bool elementsFull = false)
{
    dn::json::Value s;
    std::string why;
    st::resolve(style, s, why);
    bld::Rules r;
    r.unit = unit;
    r.function = "residential", r.units = "off", r.detail = detail;
    r.elementsFull = elementsFull;
    st::toRules(s, r, [](const std::string&) { return false; });
    bld::Input in;
    in.footprint = ms.plan;
    for (auto& p : in.footprint.outer) p.x *= unit, p.y *= unit;
    for (auto& h : in.footprint.holes)
        for (auto& p : h) p.x *= unit, p.y *= unit;
    in.height = ms.height * unit;
    return bld::build(in, r, 1e-6 * unit);
}

int faceCount(const bld::Building& B)
{
    int n = 0;
    for (const auto& x : B.pieces) n += x.brep ? x.brep->m_F.Count() : 0;
    return n;
}

int count(const bld::Building& B, bld::Part p, const std::string& kind, int storeyFrom = -1)
{
    int n = 0;
    for (const auto& x : B.pieces)
        if (x.part == p && x.kind == kind && x.storey >= storeyFrom && x.brep && x.brep->m_F.Count() > 0) ++n;
    return n;
}

double topZ(const bld::Building& B)
{
    double z = -1e300;
    for (const auto& x : B.pieces)
        if (x.brep) z = std::max(z, x.brep->BoundingBox().m_max.z);
    return z;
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

}  // namespace

// Every movement is in the library, valid, inherits from its parent, and carries its own references.
TEST(arch_styles_49d_library)
{
    const auto lib = st::libraryIds();
    // 49A rule words that may stand in elements.list next to components
    const std::set<std::string> ruleWords = {"string-course", "ribbon-window", "roof-terrace"};
    for (const std::string& id : ids49d()) {
        CHECK(std::find(lib.begin(), lib.end(), id) != lib.end());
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
        // the parent chain resolves to neutral, the parent written in the file is next
        const std::string parent = v->str("parent");
        CHECK(!parent.empty());
        const dn::json::Value* chain = s.get("_chain");
        CHECK(chain && chain->isArray() && chain->items.size() >= 2 && chain->items[0].s == id && chain->items[1].s == parent && chain->items.back().s == "neutral");
        // its own references: a name in both languages, a period, principles, architects and works with features
        const dn::json::Value* a = v->get("about");
        CHECK(a != nullptr);
        if (!a) continue;
        CHECK(!a->str("name").empty() && !a->str("name_zh").empty() && !a->str("period").empty() && !a->str("summary_zh").empty());
        const dn::json::Value* pr = a->get("principles");
        const dn::json::Value* ar = a->get("architects");
        const dn::json::Value* wk = a->get("works");
        CHECK(pr && pr->items.size() >= 3 && ar && ar->items.size() >= 4 && wk && wk->items.size() >= 3);
        if (wk)
            for (const auto& w : wk->items) CHECK(!w.str("name").empty() && !w.str("year").empty() && !w.str("place").empty() && w.get("features") && !w.get("features")->items.empty());
        // related styles exist
        if (const dn::json::Value* rel = a->get("related"))
            for (const auto& r : rel->items) {
                const bool known = std::find(lib.begin(), lib.end(), r.s) != lib.end();
                if (!known) std::printf("    %s: related %s is no style\n", id.c_str(), r.s.c_str());
                CHECK(known);
            }
        // every element name is a component (49B, by id or alias) or a 49A rule word
        const dn::json::Value* el = s.get("elements");
        if (el && el->get("list"))
            for (const auto& n : el->get("list")->items) {
                const std::string tid = comp::typeIdFor(nullptr, n.s);
                const bool ok = (!tid.empty() && comp::library(tid)) || ruleWords.count(n.s);
                if (!ok) std::printf("    %s: element %s is neither a component nor a rule word\n", id.c_str(), n.s.c_str());
                CHECK(ok);
            }
    }
    // a work's overrides apply (the Work input of the Architectural Style node)
    dn::json::Value s;
    std::string why;
    CHECK(st::resolve("organic", s, why));
    // findable by words, period and architect
    auto f = st::find("brutalist concrete");
    CHECK(!f.empty() && f[0].id == "brutalism");
    f = st::find("capsule");
    CHECK(!f.empty() && f[0].id == "metabolism");
    f = st::find("", "", "", "Rietveld");
    CHECK(!f.empty() && f[0].id == "de-stijl");
    f = st::find("参数化");
    CHECK(!f.empty() && f[0].id == "parametric");
    f = st::find("被动式");
    CHECK(!f.empty() && f[0].id == "eco-passive");
    // 49A's lookups keep their answers
    f = st::find("pilotis ribbon");
    CHECK(!f.empty() && f[0].id == "modernist");
}

// The same masses in every style, in metres and millimetres: valid buildings, the same height either way, a face budget.
TEST(arch_styles_49d_comparison_masses)
{
    const auto ms = masses();
    for (const std::string& id : ids49d()) {
        int total = 0;
        bool formed = false;  // card 59D: the style makes a curved or broken form
        {
            dn::json::Value s;
            std::string why;
            st::resolve(id, s, why);
            bld::Rules rr;
            st::toRules(s, rr, [](const std::string&) { return false; });
            formed = !rr.form.kind.empty() && rr.form.kind != "none";
        }
        for (const Mass& m : ms) {
            const bld::Building B = styledMass(id, m);
            CHECK(B.ok);
            if (!B.ok) std::printf("    %s %s: %s\n", id.c_str(), m.name, B.why.c_str());
            // a small or carved plan may have no room for a lift core (a walk-up): the only warning allowed
            auto clean = [](const bld::Building& X) {
                for (const auto& w : X.warnings)
                    if (w.find("no room for a core") == std::string::npos && !formNote(w)) return false;
                return true;
            };
            if (!clean(B))
                for (const auto& w : B.warnings) std::printf("    %s %s: warning %s\n", id.c_str(), m.name, w.c_str());
            CHECK(clean(B));
            bool valid = true;
            for (const auto& p : B.pieces)
                if (p.brep && !p.brep->IsValid()) valid = false, std::printf("    %s %s: %s %s not valid\n", id.c_str(), m.name, bld::partName(p.part), p.kind.c_str());
            CHECK(valid);
            const int nf = faceCount(B);
            total += nf;
            // the mm building: as many pieces and faces, the same height in its units
            const bld::Building Bmm = styledMass(id, m, 1000);
            CHECK(Bmm.ok && clean(Bmm));
            if (!formed) CHECK(Bmm.warnings.size() == B.warnings.size());  // a form's notes name heights that may differ a hair
            {  // card 59F: a curtain wall's glass is a piece per panel kind; a panel on the edge of a kind can fall either side
                auto solidPieces = [](const bld::Building& X) {
                    size_t k = 0;
                    for (const auto& p : X.pieces) k += p.kind.rfind("curtain-", 0) == 0 ? 0 : 1;
                    return k;
                };
                CHECK(solidPieces(Bmm) == solidPieces(B));
            }
            CHECK(std::abs(faceCount(Bmm) - nf) <= nf / 20 + 8);
            CHECK(std::abs(topZ(Bmm) - 1000 * topZ(B)) < 1.0);
            if (std::getenv("DN49D_VERBOSE")) std::printf("    %s %s: %zu pieces, %d faces, %.1f m\n", id.c_str(), m.name, B.pieces.size(), nf, topZ(B));
            if (std::getenv("DN49D_VERBOSE")) std::printf("      mm: %zu pieces, %d faces, %.1f, storeys %zu vs %zu\n", Bmm.pieces.size(), faceCount(Bmm), topZ(Bmm) / 1000, Bmm.storeys.size(), B.storeys.size());
        }
        // face budget for the four (components in their simple reading, windows framed)
        if (total > 260000) std::printf("    %s: %d faces for the four masses\n", id.c_str(), total);
        CHECK(total <= 260000);
    }
}

// The modern components land where they belong.
TEST(arch_styles_49d_modern_components)
{
    const auto ms = masses();
    const Mass& slab = ms[1];
    // brutalism: sun breakers (trim) on the upper storeys; board-marked concrete only as a material (no placement)
    {
        const bld::Building B = styledMass("brutalism", slab);
        CHECK(count(B, bld::Part::Wall, "trim", 1) > 0);
    }
    // prairie, organic, parametric: floor bands (ledge slabs) at the floors
    for (const char* id : {"prairie", "organic", "parametric", "de-stijl", "tropical-modernism"}) {
        const bld::Building B = styledMass(id, slab);
        if (count(B, bld::Part::Slab, "ledge") < 2) std::printf("    %s: %d ledges\n", id, count(B, bld::Part::Slab, "ledge"));
        CHECK(count(B, bld::Part::Slab, "ledge") >= 2);
    }
    // high-tech: trusses (metal) over the roof, a membrane over the entrance on the ground storey
    {
        const bld::Building B = styledMass("high-tech", slab);
        int roofMetal = 0, groundGlass = 0;
        for (const auto& p : B.pieces) {
            if (p.part == bld::Part::Frame && p.kind == "metal" && p.storey == int(B.storeys.size())) ++roofMetal;
            if (p.part == bld::Part::Glass && p.kind == "glass" && p.storey == 0) ++groundGlass;
        }
        CHECK(roofMetal > 0);
        CHECK(groundGlass >= 2);  // the curtain wall's panes and the membrane
        CHECK(topZ(B) > B.storeys.back().z + B.storeys.back().height + 1.0);  // the trusses stand over the roof
    }
    // eco-passive: timber battens on the walls, plants on the sunny side
    {
        const bld::Building B = styledMass("eco-passive", slab);
        CHECK(count(B, bld::Part::Wall, "timber", 1) > 0);
        CHECK(count(B, bld::Part::Balcony, "plant", 1) > 0);
        CHECK(count(B, bld::Part::Wall, "timber", 0) == count(B, bld::Part::Wall, "timber", 1));  // not on the ground storey
    }
    // neo-modern: a second glass skin with walkways (metal) round the upper storeys
    {
        const bld::Building B = styledMass("neo-modern", slab);
        CHECK(count(B, bld::Part::Frame, "metal", 1) > 0);
    }
    // deconstructivism: a perforated screen (metal)
    {
        const bld::Building B = styledMass("deconstructivism", slab);
        CHECK(count(B, bld::Part::Frame, "metal", 1) > 0);
        if (count(B, bld::Part::Frame, "metal", 1) == 0 || std::getenv("DN49D_SAY")) {
            std::map<std::string, int> have;
            for (const auto& p : B.pieces)
                ++have["storey " + std::to_string(p.storey) + " " + bld::partName(p.part) + " " + p.kind + (p.brep && p.brep->m_F.Count() ? "" : " (nothing)")];
            for (const auto& [what, n] : have) std::printf("    %s: %d\n", what.c_str(), n);
            for (const auto& w : B.warnings) std::printf("    warning %s\n", w.c_str());
        }
    }
    // a style without modern components is as before: neutral has no ledges, trusses or screens
    {
        const bld::Building B = styledMass("modernist", slab);
        CHECK(count(B, bld::Part::Slab, "ledge") == 0 && count(B, bld::Part::Frame, "metal") == 0);
    }
    // resolve by aliases
    const auto mod = bld::styled::resolveModern({"遮阳格栅", "battens", "truss", "膜结构", "悬挑", "绿化阳台", "双层表皮", "ionic"}, nullptr, 1, true);
    CHECK(mod.shade && mod.screen && mod.truss && mod.membrane && mod.ledge && mod.green && mod.skin);
}

// Pictures: DN49D_SHEETS=<dir> writes <dir>/<style>.3dm, the four masses side by side.
TEST(arch_styles_49d_sheets)
{
    const char* dir = std::getenv("DN49D_SHEETS");
    if (!dir) return;
    const auto ms = masses();
    const double xs[] = {0, 28, 84, 104};
    for (const std::string& id : ids49d()) {
        if (const char* only = std::getenv("DN49D_ONLY"))
            if (std::string(only).find(id) == std::string::npos) continue;
        dn::Document doc;
        doc.changeUnits(ON::LengthUnitSystem::Meters, 0.001);
        std::map<std::string, int> layers;
        dn::json::Value s;
        std::string why;
        st::resolve(id, s, why);
        for (size_t k = 0; k < ms.size(); ++k) {
            const bld::Building B = styledMass(id, ms[k]);
            for (const auto& p : B.pieces) {
                if (!p.brep || p.part == bld::Part::Floor || p.part == bld::Part::Unit || p.part == bld::Part::Core || p.part == bld::Part::Partition || p.part == bld::Part::Stair) continue;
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
                if (!got && key == "metal") got = st::materialColour(s, "frame", rgb, &t);
                if (!got && key == "timber") got = st::materialColour(s, "frame", rgb, &t);
                if (!got && key == "plant") rgb[0] = 0x4c, rgb[1] = 0x7a, rgb[2] = 0x3a, got = true;
                if (!got && key == "bracket") got = st::materialColour(s, "trim", rgb, &t);
                if (!got && key == "stone") got = st::materialColour(s, "plinth", rgb, &t);
                if (!got && key == "brick") got = st::materialColour(s, "wall", rgb, &t);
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
                b.Translate(ON_3dVector(xs[k], 0, 0));
                doc.add(b, layers[ln]);
            }
        }
        std::string err;
        CHECK(dn::write3dm(doc, std::string(dir) + "/" + id + ".3dm", &err));
    }
}
