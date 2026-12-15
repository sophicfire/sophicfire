// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49A: architectural styles as data (ArchStyle.h). The library is data/arch_styles/*.json built in as text
// (generated/core/ArchStylesData.inc, CMakeLists.txt); the format is data/arch_styles/schema.json. Card 61A: loading,
// inheriting, checking, mixing and finding are the shared style library's (core/FormStyle.h); what is architecture
// (the components named in describe, Building Rules from a style, material colours) stays here.
#include "core/arch/ArchStyle.h"

#include "core/Document.h"

#include "core/arch/ArchFit.h"
#include "core/arch/ArchStyleLookup.h"  // card 74I
#include "core/arch/BelowGrade.h"  // card 74C8
#include "core/arch/ArchTypology.h"

#include "core/arch/ComponentBuild.h"
#include "core/arch/DesignMoves.h"  // card 74B
#include "core/arch/MassForm.h"
#include "core/arch/MassFlow.h"
#include "core/arch/RepeatUnit.h"  // card 74C3
#include "core/arch/Roof.h"        // card 74C6
#include "core/arch/RoofLight.h"   // card 74C5
#include "core/arch/Bridge.h"      // card 74C9
#include "core/arch/StyleMoves.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace dn::arch::style {

namespace json = dn::json;

namespace {

struct StyleText {
    const char* name;
    const char* text;
};
const StyleText kTexts[] = {
#include "core/ArchStylesData.inc"
};

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

using dn::style::isColour;
using dn::style::layerOf;

dn::style::Library& lib()
{
    static dn::style::Library L([] {
        dn::style::LibrarySpec s;
        s.kind = "arch";
        s.thing = "style";
        s.things = "styles";
        s.layers = {{"about", "说明"},     {"proportion", "比例和模数"}, {"massing", "体量操作"}, {"plan", "平面类型"},  {"composition", "立面构图"},
                    {"elements", "构件"}, {"roof", "屋顶"},            {"materials", "材料和颜色"}, {"site", "场地"},
                    {"recognition", "判据"},   // card 65A: what makes it read as itself, measured by check style_fit
                    {"typology", "类型和尺度"},  // card 65C: its storeys, plan type, courts and size (ArchTypology.h)
                    {"moves", "手法"},         // card 65B: its signature moves, run on the building (StyleMoves.h)
                    {"repeat", "单元重复"},    // card 74C3: one unit repeated by a rule (RepeatUnit.h)
                    {"column", "柱"}};         // card 74C7: the columns' kind, a column forest (ColumnKinds.h)
        for (const StyleText& t : kTexts) s.texts.push_back({t.name, t.text});
        s.peopleFields = {"architects"};
        s.schemaHint = "describe_style name=schema";
        s.userFolder = "arch_styles";
        s.layerNotSet = " not set (45C's defaults by function)";
        s.queryTerms = dn::arch::lookup::queryTerms;  // card 74I: find_styles reads words, not letters
        dn::arch::fit::registerMeasures();  // card 65A: the recognition criteria's measures
        dn::arch::typology::registerMeasures();  // card 65C: the type's measures
        dn::arch::repeat::registerMeasures();    // card 74C3: unit_count, step_drop ...
        dn::arch::roof::registerMeasures();      // card 74C6: roof_tilt, roof_wave_count ...
        dn::arch::rooflight::registerMeasures(); // card 74C5: lantern_count, lantern_share, clerestory_length
        dn::arch::belowgrade::registerMeasures(); // card 74C8: below_grade_depth, stair_hole_count, ground_open_share
        dn::arch::bridge::registerMeasures();    // card 74C9: span, deck_rise, parapet_height, support_count
        return s;
    }());
    return L;
}

}  // namespace

const dn::style::Library& library() { return lib(); }

namespace {
// Card 61A: a lookup of both kinds (dn::style::libraryOf("arch")) finds it; read when first asked.
[[maybe_unused]] const bool kRegistered = (dn::style::registerLibrary("arch", &library), true);
}  // namespace

const std::vector<std::pair<std::string, std::string>>& layers() { return lib().layers(); }
const Json& schema() { return lib().schema(); }
std::vector<std::string> libraryIds() { return lib().libraryIds(); }
std::string libraryText(const std::string& id) { return lib().libraryText(id); }
std::vector<std::string> setOwnStyles(Origin origin, const std::vector<std::string>& texts) { return lib().setOwnStyles(origin, texts); }
std::vector<std::string> ownStyleIds(Origin origin) { return lib().ownStyleIds(origin); }
std::string ownStyleText(const std::string& id) { return lib().ownStyleText(id); }
Origin originOf(const std::string& nameOrId) { return lib().originOf(nameOrId); }
std::vector<std::string> allIds() { return lib().allIds(); }
// Card 74B: a move in the moves layer may name a design move ({"move": "resident-awnings", ...}): checked here, made into
// its steps when the style is resolved (core/arch/DesignMoves.h).
std::vector<std::string> validate(const Json& style)
{
    std::vector<std::string> out = lib().validate(style);
    if (dn::arch::design_moves::hasRefs(style))
        for (std::string& p : dn::arch::design_moves::refProblems(style)) out.push_back(std::move(p));
    return out;
}
bool resolve(const std::string& nameOrJson, Json& out, std::string& why)
{
    if (!lib().resolve(nameOrJson, out, why)) return false;
    return dn::arch::design_moves::expandRefs(out, why);
}
bool readMix(const std::string& text, Mix& out, std::string& why) { return lib().readMix(text, out, why); }
bool mix(const Json& base, const Mix& m, Json& out, std::string& why) { return lib().mix(base, m, out, why); }
std::string text(const Json& style, const std::string& layer, const std::string& field, const std::string& fallback)
{
    return dn::style::text(style, layer, field, fallback);
}
double number(const Json& style, const std::string& layer, const std::string& field, double fallback) { return dn::style::number(style, layer, field, fallback); }
std::string oneLine(const Json& style) { return lib().oneLine(style); }

std::string describe(const Json& style)
{
    const std::string body = lib().describe(style, [](const std::string& layer, const Json* l, std::ostream& o) {
        // Card 49B: what the element names are in the component library.
        if (layer != "elements" || !l) return;
        if (const Json* list = l->get("list"); list && list->isArray()) {
            std::string found, rules;
            for (const Json& x : list->items) {
                if (!x.isString()) continue;
                const std::string id = dn::component::typeIdFor(nullptr, x.s);
                const auto t = id.empty() ? nullptr : dn::component::library(id);
                if (t && dn::component::isStyleType(*t)) found += (found.empty() ? "" : ", ") + x.s + " = " + id + " (" + t->nameZh + ")";
                else rules += (rules.empty() ? "" : ", ") + x.s;
            }
            if (!found.empty()) o << "  components (49B; describe_component name=<id>): " << found << "\n";
            if (!rules.empty()) o << "  not components (45C / 49A rules or unknown): " << rules << "\n";
        }
    });
    std::ostringstream o;
    o << body;
    // Card 73D / 74C1: the mass roles the style treats apart (heavy, light, existing, new), the relation and its joint.
    if (const Json* r = style.get("roles"); r && r->isObject() && !r->fields.empty()) {
        o << "roles (masses tagged with a role take these; describe_style name=roles for old and new):\n";
        for (const auto& [k, v] : r->fields) {
            if (!k.empty() && k[0] == '_') continue;
            o << "  " << k << ": " << (v.isString() ? v.s : json::write(v)) << "\n";
        }
    }
    o << "\nLengths in metres (converted to the model's units). Use it: wire Architectural Style (arch.style, Style=" << style.str("id", "...")
      << ") into Building Rules, Roof or Tiles (their Style input; values set on the node still win), or run ArchStyle Style=" << style.str("id", "...")
      << " on selected masses.";
    return o.str();
}

std::vector<Found> find(const std::string& words, const std::string& period, const std::string& region, const std::string& architect, int limit)
{
    return lib().find(words, period, region, architect, limit);
}

std::vector<std::string> stylesWithWork(const std::string& work) { return lib().stylesWithWork(work); }

bool applyWork(Json& style, const std::string& work, std::string& names) { return dn::style::applyWork(style, work, names); }

bool materialColour(const Json& style, const std::string& key, unsigned char rgb[3], double* transparency)
{
    const Json* l = layerOf(style, "materials");
    const Json* m = l ? l->get(key) : nullptr;
    const Json* c = m && m->isObject() ? m->get("colour") : nullptr;
    if (!c || !c->isString() || !isColour(c->s)) return false;
    for (int i = 0; i < 3; ++i) rgb[i] = (unsigned char)std::stoi(c->s.substr(size_t(1 + 2 * i), 2), nullptr, 16);
    if (transparency) *transparency = m->num("transparency", -1);
    return true;
}

namespace {
void deepMerge(Json& base, const Json& over)
{
    if (!base.isObject() || !over.isObject()) {
        base = over;
        return;
    }
    for (const auto& [k, v] : over.fields) {
        Json* mine = nullptr;
        for (auto& [bk, bv] : base.fields)
            if (bk == k) mine = &bv;
        if (mine && mine->isObject() && v.isObject()) deepMerge(*mine, v);
        else base.set(k, v);
    }
}
}  // namespace

bool withRole(const Json& style, const std::string& role, Json& out)
{
    const Json* roles = style.get("roles");
    const Json* r = roles && roles->isObject() && !role.empty() ? roles->get(lower(role)) : nullptr;
    if (!r || !r->isObject()) return false;
    out = style;
    deepMerge(out, *r);
    return true;
}

bool sideMaterial(const Json& style, const std::string& side, unsigned char rgb[3], double* transparency, std::string* name)
{
    const Json* l = layerOf(style, "materials");
    const Json* by = l ? l->get("wall_by_side") : nullptr;
    const Json* m = by && by->isObject() ? by->get(side) : nullptr;
    const Json* c = m && m->isObject() ? m->get("colour") : nullptr;
    if (!c || !c->isString() || !isColour(c->s)) return false;
    for (int i = 0; i < 3; ++i) rgb[i] = (unsigned char)std::stoi(c->s.substr(size_t(1 + 2 * i), 2), nullptr, 16);
    if (transparency) *transparency = m->num("transparency", -1);
    if (name) *name = m->str("name");
    return true;
}

std::string materialName(const Json& style, const std::string& key)
{
    const Json* l = layerOf(style, "materials");
    const Json* m = l ? l->get(key) : nullptr;
    return m && m->isObject() ? m->str("name") : std::string();
}

std::string materialsPrompt(const Json& style)
{
    const Json* l = layerOf(style, "materials");
    const Json* p = l ? l->get("prompt") : nullptr;
    return p && p->isString() ? p->s : std::string();
}

std::vector<StylePrompt> materialsPromptsIn(const dn::Document& doc, size_t limit)
{
    std::vector<StylePrompt> out;
    std::vector<std::pair<std::string, size_t>> seen;  // in the order first met
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == "Arch.Style" && !v.empty()) {
                auto it = std::find_if(seen.begin(), seen.end(), [&](const auto& e) { return e.first == v; });
                if (it == seen.end()) seen.push_back({v, 1});
                else ++it->second;
            }
    std::stable_sort(seen.begin(), seen.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    for (const auto& [id, n] : seen) {
        if (out.size() >= limit) break;
        Json style;
        std::string why;
        if (!resolve(id, style, why)) continue;
        StylePrompt sp;
        sp.id = id, sp.pieces = n;
        sp.name = text(style, "about", "name", id);
        sp.prompt = materialsPrompt(style);
        if (!sp.prompt.empty()) out.push_back(std::move(sp));
    }
    return out;
}

void toRules(const Json& style, building::Rules& r, const std::function<bool(const std::string&)>& handSet)
{
    auto field = [&](const char* layer, const char* f) -> const Json* {
        const Json* l = layerOf(style, layer);
        return l ? l->get(f) : nullptr;
    };
    auto setNum = [&](const char* input, const char* layer, const char* f, double& dst) {
        const Json* v = field(layer, f);
        if (v && v->isNumber() && !(input && handSet(input))) dst = v->n;
    };
    auto setText = [&](const char* input, const char* layer, const char* f, std::string& dst) {
        const Json* v = field(layer, f);
        if (v && v->isString() && !(input && handSet(input))) dst = v->s;
    };
    auto setFlag = [&](const char* layer, const char* f, bool& dst) {
        const Json* v = field(layer, f);
        if (v && v->isBool()) dst = v->b;
    };
    auto setInt = [&](const char* input, const char* layer, const char* f, int& dst) {
        const Json* v = field(layer, f);
        if (v && v->isNumber() && !(input && handSet(input))) dst = int(std::lround(v->n));
    };
    // Proportion.
    setNum("Ground Height", "proportion", "ground_height", r.groundHeight);
    setNum("Typical Height", "proportion", "typical_height", r.typicalHeight);
    setNum("Top Height", "proportion", "top_height", r.topHeight);
    setNum("Slab", "proportion", "slab", r.slab);
    setNum("Wall", "proportion", "wall", r.wall);
    setNum("Bay Width", "proportion", "bay", r.bayWidth);
    setNum(nullptr, "proportion", "window_shape", r.comp.windowShape);
    setText(nullptr, "composition", "window_arch", r.comp.windowArch);  // card 74G
    if (text(style, "proportion", "bay_rule") == "odd") r.comp.symmetry = true;
    // Composition.
    setText("Window", "composition", "window", r.window);
    setNum("Window Ratio", "composition", "window_ratio", r.windowRatio);
    setNum("Sill", "composition", "sill", r.sill);
    // Card 59F: the facade (a curtain skin, or windows) and the curtain wall's module, system and fins.
    setText("Facade", "composition", "facade", r.facade);
    setNum("Curtain Module", "composition", "curtain_module", r.curtain.module);
    setText("Curtain System", "composition", "curtain_system", r.curtain.system);
    setNum("Fins", "composition", "curtain_fins", r.curtain.fins);
    {
        building::Rules::Composition& c = r.comp;
        bool tri = false;
        setFlag("composition", "tripartite", tri);
        setInt(nullptr, "composition", "base_storeys", c.baseStoreys);
        setNum(nullptr, "composition", "base_height", c.baseHeight);
        if (tri && c.baseStoreys == 0 && c.baseHeight == 0) c.baseStoreys = 1;
        setText(nullptr, "composition", "base_window", c.baseWindow);
        setNum(nullptr, "composition", "base_projection", c.baseProjection);
        setFlag("composition", "string_course", c.stringCourse);
        setNum(nullptr, "composition", "cornice", c.cornice);
        setNum(nullptr, "composition", "cornice_height", c.corniceHeight);
        setInt(nullptr, "composition", "attic_storeys", c.atticStoreys);
        setText(nullptr, "composition", "attic_window", c.atticWindow);
        setFlag("composition", "symmetry", c.symmetry);
        if (text(style, "composition", "entrance") == "middle") c.symmetry = true;
        setText(nullptr, "composition", "ends", c.ends);
        setFlag("composition", "vertical_align", c.verticalAlign);
        setText(nullptr, "composition", "corners", c.corners);
    }
    // Elements.
    setText("Balconies", "elements", "balconies", r.balconies);
    setNum("Balcony Depth", "elements", "balcony_depth", r.balconyDepth);
    setNum("Canopy Depth", "elements", "canopy", r.canopyDepth);
    setText(nullptr, "elements", "colonnade", r.colonnade);
    setNum(nullptr, "elements", "colonnade_depth", r.colonnadeDepth);
    setNum(nullptr, "elements", "column", r.columnSize);
    setInt(nullptr, "elements", "colonnade_storeys", r.colonnadeStoreys);
    setFlag("elements", "colonnade_under", r.colonnadeUnder);
    // Card 49B: the component names (StylePlace resolves them).
    if (const Json* l = field("elements", "list"); l && l->isArray()) {
        r.elements.clear();
        for (const Json& x : l->items)
            if (x.isString()) r.elements.push_back(x.s);
    }
    // Roof.
    {
        const std::string before = r.roof;
        setText("Roof", "roof", "type", r.roof);
        if (r.roof != before) r.roofByStyle = true;  // card 74G
    }
    setNum("Pitch", "roof", "pitch", r.pitch);
    setNum("Parapet", "roof", "parapet", r.parapet);
    setNum(nullptr, "roof", "overhang", r.overhang);
    setNum(nullptr, "roof", "fascia", r.fascia);
    // Plan.
    setText("Access", "plan", "access", r.access);
    // Site.
    setText(nullptr, "site", "grounding", r.grounding);
    setNum(nullptr, "site", "plinth_height", r.plinthHeight);
    setNum(nullptr, "site", "plinth_margin", r.plinthMargin);
    // Card 73C: short posts and their deck; the roof's cover and ridge; the rails.
    setNum(nullptr, "site", "post_height", r.postHeight);
    if (const Json* d = field("site", "deck")) r.deck = d->isNumber() ? std::to_string(d->n) : d->isString() ? d->s : r.deck;
    setText(nullptr, "roof", "cover", r.roofCover);
    setNum(nullptr, "roof", "ridge_offset", r.ridgeOffset);
    setNum(nullptr, "roof", "curve", r.roofCurve);  // card 74G
    setText(nullptr, "elements", "balcony_rail", r.balconyRail);
    setNum(nullptr, "elements", "balcony_rail_cell", r.railCell);
    // Card 73D: floor lines on the walls.
    setText(nullptr, "composition", "slab_edge", r.slabEdge);
    // Card 73B: facades with walls of their own material.
    r.wallSides.clear();
    if (const Json* ws = field("materials", "wall_by_side"); ws && ws->isObject())
        for (const auto& [k, v] : ws->fields)
            if (v.isObject() && (k == "N" || k == "E" || k == "S" || k == "W")) r.wallSides.insert(k);
    // Massing: the setback is the node's own; the rest go to the mass operations.
    r.massing.clear();
    if (const Json* ops = field("massing", "ops"); ops && ops->isArray())
        for (const Json& o : ops->items) {
            const std::string op = lower(o.str("op"));
            if (op == "setback") {
                if (!handSet("Setback Above")) r.setbackAbove = int(std::lround(o.num("from", -1)));
                if (!handSet("Setback Depth") && o.get("depth")) r.setbackDepth = o.num("depth", 3);
                if (!handSet("Setback Sides") && o.get("sides")) r.setbackSides = o.str("sides", "all");
                continue;
            }
            building::Rules::MassOp m;
            m.op = op;
            m.fromStyle = true;  // card 75C
            m.storeys = int(std::lround(o.num("storeys", 1)));
            m.depth = o.num("depth", 0), m.width = o.num("width", 0), m.shift = o.num("shift", 0);
            m.sides = o.str("sides", "all"), m.corner = o.str("corner", "SE");
            m.from = int(std::lround(o.num("from", 0))), m.to = int(std::lround(o.num("to", -1))), m.every = int(std::lround(o.num("every", 2)));
            dn::arch::mass::readFormFields(o, m);  // card 59A: twist, lean, taper ... (MassForm.h)
            r.massing.push_back(m);
        }
    // Card 59D: the form made over the ops (MassFlow.h).
    r.form = building::Rules::FormSpec{};
    if (const Json* f = field("massing", "form"); f && f->isObject()) dn::arch::mass::readFlowForm(*f, r.form);
    const std::string pt = text(style, "plan", "type");
    if ((pt == "courtyard" || pt == "siheyuan") &&
        std::none_of(r.massing.begin(), r.massing.end(), [](const building::Rules::MassOp& m) { return m.op == "courtyard"; })) {
        building::Rules::MassOp m;
        m.op = "courtyard";
        m.depth = number(style, "plan", "courtyard_depth", 12);
        r.massing.push_back(m);
    }
    // Card 65B: the style's signature moves, run round Building Rules (StyleMoves.h).
    r.moves = dn::arch::moves::hookFor(style);
    toShapeRules(style, r);  // card 65F
}

// Card 65F: the building's own moves from the style (BuildingShape.h): composition.entry*, massing.ground*, top*,
// section*, roof.edge*, plan.group*. A move the style does not write stays off.
void toShapeRules(const Json& style, building::Rules& r)
{
    auto t = [&](const char* layer, const char* f, std::string& dst) {
        const Json* l = layerOf(style, layer);
        const Json* v = l ? l->get(f) : nullptr;
        if (v && v->isString()) dst = v->s;
    };
    auto num = [&](const char* layer, const char* f, double& dst) {
        const Json* l = layerOf(style, layer);
        const Json* v = l ? l->get(f) : nullptr;
        if (v && v->isNumber()) dst = v->n;
    };
    t("composition", "entry", r.entry.kind);
    num("composition", "entry_width", r.entry.width);
    num("composition", "entry_depth", r.entry.depth);
    num("composition", "entry_reach", r.entry.reach);
    t("massing", "ground", r.ends.ground);
    num("massing", "ground_depth", r.ends.groundDepth);
    t("massing", "top", r.ends.top);
    num("massing", "top_depth", r.ends.topDepth);
    double topStoreys = r.ends.topStoreys;
    num("massing", "top_storeys", topStoreys);
    r.ends.topStoreys = int(std::lround(topStoreys));
    t("massing", "section", r.section.kind);
    double sectionStoreys = r.section.storeys;
    num("massing", "section_storeys", sectionStoreys);
    r.section.storeys = int(std::lround(sectionStoreys));
    num("massing", "section_share", r.section.share);
    t("roof", "edge", r.edge.kind);
    num("roof", "edge_depth", r.edge.depth);
    t("plan", "group", r.group.by);
    num("plan", "group_secondary", r.group.secondary);
    t("plan", "group_links", r.group.links);
    t("plan", "group_enclosure", r.group.enclosure);
    num("plan", "group_wall", r.group.wall);
    num("plan", "group_screen", r.group.screen);  // card 73D
    num("plan", "group_screen_cell", r.group.screenCell);
}

}  // namespace dn::arch::style
