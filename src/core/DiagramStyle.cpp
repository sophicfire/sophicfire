// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): diagram styles, read from JSON (data/diagram_styles/*.json, built in).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>

#include "core/Diagram.h"
#include "core/nodes/Json.h"

namespace dn {

namespace {

struct BuiltInStyleText {
    const char* name;
    const char* text;
};
const BuiltInStyleText kStyleTexts[] = {
#include "core/DiagramStylesData.inc"
};

}  // namespace

std::string DiagramColor::hex() const
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", r, g, b);
    return buf;
}

DiagramColor DiagramColor::parse(const std::string& hex) { return parse(hex, DiagramColor{}); }

DiagramColor DiagramColor::parse(const std::string& hex, const DiagramColor& fallback)
{
    if (hex.size() != 7 || hex[0] != '#') return fallback;
    unsigned v = 0;
    for (size_t i = 1; i < 7; ++i) {
        const char c = hex[i];
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0) return fallback;
        v = v * 16 + unsigned(d);
    }
    return DiagramColor{(unsigned char)((v >> 16) & 255), (unsigned char)((v >> 8) & 255), (unsigned char)(v & 255)};
}

DiagramColor DiagramStyle::color(const std::string& nameOrHex) const
{
    if (!nameOrHex.empty() && nameOrHex[0] == '#') return DiagramColor::parse(nameOrHex);
    auto it = colors.find(nameOrHex);
    if (it != colors.end()) return it->second;
    auto ink = colors.find("ink");
    return ink != colors.end() ? ink->second : DiagramColor{};
}

DiagramLine DiagramStyle::line(const std::string& name) const
{
    auto it = lines.find(name);
    if (it != lines.end()) return it->second;
    DiagramLine l;
    l.color = color("ink");
    return l;
}

// ---------------------------------------------------------------- card 42B: checking a style file

namespace {

// What a key may hold.
struct Spec {
    enum class K { Num, Bool, Str, Enum, Colour, ColourRef, Object, Map, NumArray, Dash, StrArray };
    K k = K::Num;
    double lo = -1e300, hi = 1e300;          // Num
    std::vector<std::string> choices;        // Enum
    std::map<std::string, Spec> fields;      // Object
    std::shared_ptr<Spec> each;              // Map: every value
    size_t n = 0;                            // NumArray: its length
};
Spec num(double lo = -1e300, double hi = 1e300)
{
    Spec s;
    s.k = Spec::K::Num, s.lo = lo, s.hi = hi;
    return s;
}
Spec kind(Spec::K k)
{
    Spec s;
    s.k = k;
    return s;
}
Spec flag() { return kind(Spec::K::Bool); }
Spec str() { return kind(Spec::K::Str); }
Spec colour() { return kind(Spec::K::Colour); }
Spec colourRef() { return kind(Spec::K::ColourRef); }
Spec dash() { return kind(Spec::K::Dash); }
Spec words() { return kind(Spec::K::StrArray); }  // card 65D: a list of words
Spec oneOf(std::vector<std::string> c)
{
    Spec s = kind(Spec::K::Enum);
    s.choices = std::move(c);
    return s;
}
Spec obj(std::map<std::string, Spec> f)
{
    Spec s = kind(Spec::K::Object);
    s.fields = std::move(f);
    return s;
}
Spec mapOf(Spec each)
{
    Spec s = kind(Spec::K::Map);
    s.each = std::make_shared<Spec>(std::move(each));
    return s;
}
Spec nums(size_t n)
{
    Spec s = kind(Spec::K::NumArray);
    s.n = n;
    return s;
}

const Spec& styleSpec()
{
    static const Spec spec = [] {
        const Spec opacity = num(0, 1), length = num(0);
        const Spec tint = obj({{"color", colourRef()}, {"side", opacity}, {"top", opacity}, {"label", str()}, {"label_zh", str()},
                               {"line", str()}, {"hidden_line", str()}});
        const Spec line = obj({{"color", colourRef()}, {"width", length}, {"dash", dash()}, {"opacity", opacity}, {"round", flag()}});
        const Spec text = obj({{"x", num()}, {"y_from_bottom", num()}, {"size", num(1, 200)}, {"weight", num(100, 1000)},
                               {"letter_spacing", num(-1, 2)}, {"color", colourRef()}});
        return obj({
            {"id", str()},
            {"based_on", str()},
            {"name", str()},
            {"name_zh", str()},
            {"colors", mapOf(colour())},
            {"shading", obj({{"top_min_z", num(0, 1)}})},
            {"roles", mapOf(tint)},
            {"programs", mapOf(tint)},
            {"lines", mapOf(line)},
            {"context", obj({{"fill", colourRef()}, {"opacity", opacity}, {"behind_subject", flag()}})},
            {"arrow", obj({{"width", length},
                           {"head_length", length},
                           {"head_width", length},
                           {"main", obj({{"color", colourRef()}, {"opacity", opacity}})},
                           {"distributed", obj({{"color", colourRef()}, {"opacity", opacity}, {"width", length}})}})},
            {"sun", obj({{"radius", length}, {"ray_inner", length}, {"ray_outer", length}, {"rays", num(0, 64)}, {"ray_width", length},
                         {"light", colourRef()}, {"light_opacity", opacity}})},
            {"figures", obj({{"person_height_m", num(0.01, 100)},
                             {"tree_height_m", num(0.01, 200)},
                             {"scale", num(0.01, 100)},
                             {"min_px", length},
                             {"tree_fill", colourRef()},
                             {"tree_fill_opacity", opacity},
                             {"exaggerate", obj({{"person", num(0.01, 100)}, {"tree", num(0.01, 100)}})},
                             {"hidden", oneOf({"on_top", "leave_out"})}})},
            {"hidden_edges", obj({{"draw", oneOf({"back", "all", "none"})}})},
            {"steps", obj({{"tint_new_faces", flag()}, {"press_arrow", flag()}, {"entrance_open", flag()}})},
            {"site", obj({{"lot_fill", opacity}, {"dimension", flag()}, {"north", flag()}, {"ground_plate", opacity}, {"ground_plate_margin", num(0, 5)}})},
            {"label", obj({{"halo", length}})},
            {"tile", obj({{"width", num(40, 5000)},
                          {"height", num(40, 5000)},
                          {"band", length},
                          {"columns", num(1, 20)},
                          {"margin_side", length},
                          {"margin_top", length},
                          {"margin_bottom", length},
                          {"drawing_scale", num(0.05, 20)},
                          {"number", text},
                          {"title", text},
                          {"caption", text},
                          {"legend", obj({{"swatch", length}, {"size", num(1, 200)}, {"gap", length}, {"right", length}, {"y_from_bottom", num()}})}})},
            {"fonts", obj({{"latin", str()}, {"cjk", str()}, {"fallback", str()}})},
            {"view", obj({{"kind", oneOf({"axon", "plan", "section"})}, {"from", nums(3)}})},
            {"rules", obj({{"red_only_operated", flag()},
                           {"text_gap", length},
                           {"figures_on_ground_m", length},
                           {"dashed_hidden_and_previous", flag()},
                           {"ghost_when_changed", flag()},
                           {"hidden_edges_shown", flag()}})},
            {"exploded", obj({{"gap", num(0, 20)}, {"label_size", num(1, 100)}})},
            {"program_stack", obj({{"gap", num(0, 20)}, {"table_width", num(80, 2000)}, {"floor_height_m", num(0.5, 50)}, {"bars", flag()}})},
            {"section_perspective", obj({{"cut_fill", colourRef()},
                                         {"fade", opacity},
                                         {"near_width", length},
                                         {"far_width", length},
                                         {"bands", num(1, 20)},
                                         {"distance", num(0.2, 20)},
                                         {"eye_height", num(0, 3)},
                                         {"tile_width", num(0.5, 6)},
                                         {"tile_height", num(0.5, 6)},
                                         {"figure_exaggerate", num(0.1, 10)},
                                         {"roof_shell_m", num(0, 5)}})},
            // Card 65D: materials drawn on the faces.
            {"materials", obj({{"line", line},
                               {"min_gap", num(0.2, 100)},
                               {"cover", num(0, 1)},
                               {"far_fade", opacity},
                               {"min_face", num(0)},
                               {"patterns", mapOf(obj({{"draw", oneOf({"brick", "stone", "battens", "boards", "concrete", "tile", "seam", "glass", "finish"})},
                                                       {"match", words()},
                                                       {"variants", mapOf(words())},
                                                       {"sizes", mapOf(num(0.001, 100))},
                                                       {"skip", num(1, 64)},
                                                       {"opacity", num(0, 4)}}))}})},
        });
    }();
    return spec;
}

size_t editDistance(const std::string& a, const std::string& b)
{
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t prev = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t keep = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, prev + (a[i - 1] == b[j - 1] ? 0 : 1)});
            prev = keep;
        }
    }
    return row[b.size()];
}

std::string shortValue(const json::Value& v)
{
    if (v.isString()) return "\"" + v.s + "\"";
    if (v.isNumber()) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v.n);
        return b;
    }
    if (v.isBool()) return v.b ? "true" : "false";
    if (v.isArray()) return "a list";
    if (v.isObject()) return "a group";
    return "null";
}

bool isHex(const std::string& s)
{
    if (s.size() != 7 || s[0] != '#') return false;
    return std::all_of(s.begin() + 1, s.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

void checkValue(const json::Value& v, const Spec& spec, const std::string& path, const std::set<std::string>& colourNames,
                std::vector<std::string>& out)
{
    auto bad = [&](const std::string& what) { out.push_back((path.empty() ? std::string("the style") : path) + ": " + what); };
    switch (spec.k) {
    case Spec::K::Num:
        if (!v.isNumber()) return bad(shortValue(v) + " is not a number");
        if (v.n < spec.lo || v.n > spec.hi) {
            char b[96];
            if (spec.hi > 1e299) std::snprintf(b, sizeof b, "%g is out of range (at least %g)", v.n, spec.lo);
            else std::snprintf(b, sizeof b, "%g is out of range (%g to %g)", v.n, spec.lo, spec.hi);
            bad(b);
        }
        return;
    case Spec::K::Bool:
        if (!v.isBool()) bad(shortValue(v) + " is not true or false");
        return;
    case Spec::K::Str:
        if (!v.isString()) bad(shortValue(v) + " is not text");
        return;
    case Spec::K::Enum: {
        if (v.isString() && std::find(spec.choices.begin(), spec.choices.end(), v.s) != spec.choices.end()) return;
        std::string all;
        for (const auto& c : spec.choices) all += (all.empty() ? "" : ", ") + c;
        return bad(shortValue(v) + " is not one of " + all);
    }
    case Spec::K::Colour:
        if (!v.isString() || !isHex(v.s)) bad(shortValue(v) + " is not a colour (#rrggbb)");
        return;
    case Spec::K::ColourRef:
        if (!v.isString() || !(isHex(v.s) || colourNames.count(v.s))) bad(shortValue(v) + " is not a colour (#rrggbb, or a name under colors)");
        return;
    case Spec::K::NumArray:
        if (!v.isArray() || v.items.size() != spec.n ||
            !std::all_of(v.items.begin(), v.items.end(), [](const json::Value& x) { return x.isNumber(); }))
            bad(shortValue(v) + " is not a list of " + std::to_string(spec.n) + " numbers");
        return;
    case Spec::K::StrArray:
        if (!v.isArray() || !std::all_of(v.items.begin(), v.items.end(), [](const json::Value& x) { return x.isString(); }))
            bad(shortValue(v) + " is not a list of words ([\"brick\", ...])");
        return;
    case Spec::K::Dash:
        if (!v.isArray() || v.items.size() % 2 ||
            !std::all_of(v.items.begin(), v.items.end(), [](const json::Value& x) { return x.isNumber() && x.n > 0; }))
            bad(shortValue(v) + " is not a dash pattern (an even list of lengths above 0: [on, off ...])");
        return;
    case Spec::K::Map:
        if (!v.isObject()) return bad(shortValue(v) + " is not a group ({...})");
        for (const auto& [k, x] : v.fields)
            if (k.empty() || k[0] != '_') checkValue(x, *spec.each, path + "." + k, colourNames, out);
        return;
    case Spec::K::Object:
        if (!v.isObject()) return bad(shortValue(v) + " is not a group ({...})");
        for (const auto& [k, x] : v.fields) {
            if (!k.empty() && k[0] == '_') continue;  // notes
            const auto f = spec.fields.find(k);
            if (f == spec.fields.end()) {
                std::string best;
                size_t bestD = 3;
                for (const auto& [name, unused] : spec.fields) {
                    const size_t d = editDistance(k, name);
                    if (d < bestD) bestD = d, best = name;
                }
                out.push_back((path.empty() ? k : path + "." + k) + ": no such key" + (best.empty() ? std::string() : " (did you mean " + best + "?)"));
                continue;
            }
            checkValue(x, f->second, path.empty() ? k : path + "." + k, colourNames, out);
        }
        return;
    }
}

}  // namespace

std::vector<std::string> validateDiagramStyle(const std::string& text)
{
    std::vector<std::string> out;
    std::string err;
    const auto parsed = json::parse(text, &err);
    if (!parsed || !parsed->isObject()) {
        out.push_back(err.empty() ? std::string("not a JSON object ({...})") : "not JSON: " + err);
        return out;
    }
    if (parsed->str("id").empty()) out.push_back("id: a style needs an id (\"id\": \"mine\")");
    std::set<std::string> colourNames;
    if (const auto* c = parsed->get("colors"); c && c->isObject())
        for (const auto& [k, unused] : c->fields) colourNames.insert(k);
    checkValue(*parsed, styleSpec(), "", colourNames, out);
    return out;
}

std::optional<DiagramStyle> parseDiagramStyle(const std::string& text, std::string* why)
{
    std::string err;
    const auto parsed = json::parse(text, &err);
    if (!parsed || !parsed->isObject()) {
        if (why) *why = err.empty() ? "not a JSON object" : err;
        return std::nullopt;
    }
    // Card 42B: a wrong key or value is named, not passed over.
    if (const auto problems = validateDiagramStyle(text); !problems.empty()) {
        if (why) {
            *why = problems.front();
            if (problems.size() > 1) *why += " (and " + std::to_string(problems.size() - 1) + " more)";
        }
        return std::nullopt;
    }
    const json::Value& v = *parsed;
    DiagramStyle s;
    s.sourceText = text;
    s.id = v.str("id");
    if (s.id.empty()) {
        if (why) *why = "a style needs an id";
        return std::nullopt;
    }
    s.name = v.str("name", s.id);
    s.nameZh = v.str("name_zh", s.name);
    if (const auto* c = v.get("colors"); c && c->isObject())
        for (const auto& [k, val] : c->fields)
            if (val.isString()) s.colors[k] = DiagramColor::parse(val.s);
    if (!s.colors.count("ink")) s.colors["ink"] = DiagramColor{23, 25, 28};
    if (!s.colors.count("paper")) s.colors["paper"] = DiagramColor{255, 255, 255};
    if (const auto* sh = v.get("shading")) s.topMinZ = sh->num("top_min_z", s.topMinZ);
    auto tint = [&](const json::Value& t) {
        DiagramTint out;
        out.color = s.color(t.str("color", "ink"));
        out.side = t.num("side", 1);
        out.top = t.num("top", out.side);
        out.label = t.str("label");
        out.labelZh = t.str("label_zh", out.label);
        out.line = t.str("line");
        out.hiddenLine = t.str("hidden_line");
        return out;
    };
    if (const auto* r = v.get("roles"); r && r->isObject())
        for (const auto& [k, val] : r->fields) s.roles[k] = tint(val);
    if (const auto* p = v.get("programs"); p && p->isObject())
        for (const auto& [k, val] : p->fields) s.programs[k] = tint(val);
    if (const auto* l = v.get("lines"); l && l->isObject())
        for (const auto& [k, val] : l->fields) {
            DiagramLine line;
            line.color = s.color(val.str("color", "ink"));
            line.width = val.num("width", 1);
            line.opacity = val.num("opacity", 1);
            line.round = val.flag("round", false);
            if (const auto* d = val.get("dash"); d && d->isArray())
                for (const auto& x : d->items)
                    if (x.isNumber() && x.n > 0) line.dash.push_back(x.n);
            if (line.dash.size() % 2) line.dash.clear();
            s.lines[k] = line;
        }
    if (const auto* c = v.get("context")) {
        s.contextFill = c->str("fill", s.contextFill);
        s.contextOpacity = c->num("opacity", s.contextOpacity);
        s.contextBehind = c->flag("behind_subject", s.contextBehind);
    }
    s.arrowColor = s.color("ink");
    s.arrowRedColor = s.color("op");
    if (const auto* a = v.get("arrow")) {
        s.arrowWidth = a->num("width", s.arrowWidth);
        s.arrowHeadLength = a->num("head_length", s.arrowHeadLength);
        s.arrowHeadWidth = a->num("head_width", s.arrowHeadWidth);
        if (const auto* m = a->get("main")) s.arrowColor = s.color(m->str("color", "ink")), s.arrowOpacity = m->num("opacity", 1);
        if (const auto* d = a->get("distributed"))
            s.arrowRedColor = s.color(d->str("color", "op")), s.arrowRedOpacity = d->num("opacity", 0.7),
            s.arrowRedWidth = d->num("width", s.arrowWidth);
    }
    if (const auto* u = v.get("sun")) {
        s.sunRadius = u->num("radius", s.sunRadius);
        s.sunRayInner = u->num("ray_inner", s.sunRayInner);
        s.sunRayOuter = u->num("ray_outer", s.sunRayOuter);
        s.sunRays = int(u->num("rays", s.sunRays));
        s.sunRayWidth = u->num("ray_width", s.sunRayWidth);
        s.sunLightOpacity = u->num("light_opacity", s.sunLightOpacity);
    }
    if (const auto* f = v.get("figures")) {
        s.personHeight = f->num("person_height_m", s.personHeight);
        s.treeHeight = f->num("tree_height_m", s.treeHeight);
        s.figureScale = f->num("scale", s.figureScale);
        s.figureMinPx = f->num("min_px", s.figureMinPx);
        s.treeFill = f->str("tree_fill", s.treeFill);
        s.treeFillOpacity = f->num("tree_fill_opacity", s.treeFillOpacity);
        if (const auto* e = f->get("exaggerate")) {
            s.personExaggerate = e->num("person", s.personExaggerate);
            s.treeExaggerate = e->num("tree", s.treeExaggerate);
        }
        s.hiddenFiguresOnTop = f->str("hidden", s.hiddenFiguresOnTop ? "on_top" : "leave_out") == "on_top";
    }
    if (const auto* h = v.get("hidden_edges")) s.hiddenEdges = h->isObject() ? h->str("draw", s.hiddenEdges) : s.hiddenEdges;
    if (const auto* l = v.get("label")) s.labelHalo = l->num("halo", s.labelHalo);
    if (const auto* st = v.get("steps")) s.tintNewFaces = st->flag("tint_new_faces", s.tintNewFaces);
    if (const auto* st = v.get("steps")) s.pressArrow = st->flag("press_arrow", s.pressArrow);  // card 44G
    if (const auto* st = v.get("steps")) s.entranceOpen = st->flag("entrance_open", s.entranceOpen);  // card 46C
    if (const auto* si = v.get("site")) {  // card 44G
        s.siteLotFill = si->num("lot_fill", s.siteLotFill);
        s.siteDimension = si->flag("dimension", s.siteDimension);
        s.siteNorth = si->flag("north", s.siteNorth);
        s.groundPlate = si->num("ground_plate", s.groundPlate);  // card 46C
        s.groundPlateMargin = si->num("ground_plate_margin", s.groundPlateMargin);
    }
    auto textOf = [&](const json::Value* t, DiagramText d) {
        if (!t) return d;
        d.x = t->num("x", d.x);
        d.yFromBottom = t->num("y_from_bottom", d.yFromBottom);
        d.size = t->num("size", d.size);
        d.weight = t->num("weight", d.weight);
        d.letterSpacing = t->num("letter_spacing", d.letterSpacing);
        d.color = s.color(t->str("color", "ink"));
        return d;
    };
    s.number = DiagramText{18, 44, 10, 500, 0, s.color("op")};
    s.title = DiagramText{44, 44, 12, 700, 0.1, s.color("ink")};
    s.caption = DiagramText{18, 25, 10, 400, 0, s.color("ink2")};
    if (const auto* t = v.get("tile")) {
        s.tileWidth = t->num("width", s.tileWidth);
        s.tileHeight = t->num("height", s.tileHeight);
        s.band = t->num("band", s.band);
        s.columns = std::max(1, int(t->num("columns", s.columns)));
        s.marginSide = t->num("margin_side", s.marginSide);
        s.marginTop = t->num("margin_top", s.marginTop);
        s.marginBottom = t->num("margin_bottom", s.marginBottom);
        s.drawScale = t->num("drawing_scale", s.drawScale);
        s.number = textOf(t->get("number"), s.number);
        s.title = textOf(t->get("title"), s.title);
        s.caption = textOf(t->get("caption"), s.caption);
        if (const auto* l = t->get("legend")) {
            s.legendSwatch = l->num("swatch", s.legendSwatch);
            s.legendSize = l->num("size", s.legendSize);
            s.legendGap = l->num("gap", s.legendGap);
            s.legendRight = l->num("right", s.legendRight);
            s.legendYFromBottom = l->num("y_from_bottom", s.legendYFromBottom);
        }
    }
    if (const auto* f = v.get("fonts")) {
        s.fontLatin = f->str("latin", s.fontLatin);
        s.fontCjk = f->str("cjk", s.fontCjk);
        s.fontFallback = f->str("fallback", s.fontFallback);
    }
    if (const auto* w = v.get("view"))
        if (const auto* from = w->get("from"); from && from->isArray() && from->items.size() == 3)
            s.viewFrom = ON_3dVector(from->items[0].n, from->items[1].n, from->items[2].n);
    // Card 42B: the other kinds.
    if (const auto* e = v.get("exploded")) {
        s.explodedGap = e->num("gap", s.explodedGap);
        s.explodedLabelSize = e->num("label_size", s.explodedLabelSize);
    }
    if (const auto* p = v.get("program_stack")) {
        s.stackGap = p->num("gap", s.stackGap);
        s.stackTableWidth = p->num("table_width", s.stackTableWidth);
        s.stackFloorHeight = p->num("floor_height_m", s.stackFloorHeight);
        s.stackBars = p->flag("bars", s.stackBars);
    }
    if (const auto* p = v.get("section_perspective")) {
        s.sectionCutFill = p->str("cut_fill", s.sectionCutFill);
        s.sectionFade = p->num("fade", s.sectionFade);
        s.sectionNearWidth = p->num("near_width", s.sectionNearWidth);
        s.sectionFarWidth = p->num("far_width", s.sectionFarWidth);
        s.sectionBands = std::max(1, int(p->num("bands", s.sectionBands)));
        s.sectionDistance = p->num("distance", s.sectionDistance);
        s.sectionEyeHeight = p->num("eye_height", s.sectionEyeHeight);
        s.sectionTileWidth = p->num("tile_width", s.sectionTileWidth);
        s.sectionTileHeight = p->num("tile_height", s.sectionTileHeight);
        s.sectionFigureExaggerate = p->num("figure_exaggerate", s.sectionFigureExaggerate);
        s.sectionRoofShell = p->num("roof_shell_m", s.sectionRoofShell);  // card 46C
    }
    // Card 65D: the materials' patterns, in file order (the first whose word is in a material's name wins).
    if (const auto* m = v.get("materials"); m && m->isObject()) {
        DiagramMaterials& mt = s.materials;
        mt.line.color = s.color("ink2");
        mt.line.width = 0.35, mt.line.opacity = 0.55, mt.line.round = true;
        if (const auto* l = m->get("line"); l && l->isObject()) {
            mt.line.color = s.color(l->str("color", "ink2"));
            mt.line.width = l->num("width", mt.line.width);
            mt.line.opacity = l->num("opacity", mt.line.opacity);
            mt.line.round = l->flag("round", mt.line.round);
        }
        mt.minGap = m->num("min_gap", mt.minGap);
        mt.cover = m->num("cover", mt.cover);
        mt.farFade = m->num("far_fade", mt.farFade);
        mt.minFace = m->num("min_face", mt.minFace);
        auto wordsOf = [](const json::Value* a) {
            std::vector<std::string> out;
            if (a && a->isArray())
                for (const auto& x : a->items)
                    if (x.isString() && !x.s.empty()) out.push_back(x.s);
            return out;
        };
        if (const auto* ps = m->get("patterns"); ps && ps->isObject())
            for (const auto& [id, pv] : ps->fields) {
                if (id.empty() || id[0] == '_' || !pv.isObject()) continue;
                DiagramPattern pt;
                pt.id = id;
                pt.draw = pv.str("draw", id);
                pt.match = wordsOf(pv.get("match"));
                if (const auto* vs = pv.get("variants"); vs && vs->isObject())
                    for (const auto& [vk, vw] : vs->fields)
                        if (!vk.empty() && vk[0] != '_') pt.variants.push_back({vk, wordsOf(&vw)});
                if (const auto* sz = pv.get("sizes"); sz && sz->isObject())
                    for (const auto& [sk, sv] : sz->fields)
                        if (sv.isNumber()) pt.sizes[sk] = sv.n;
                pt.skip = std::max(1, int(pv.num("skip", pt.skip)));
                pt.opacity = pv.num("opacity", pt.opacity);
                mt.patterns.push_back(std::move(pt));
            }
    }
    if (const auto* r = v.get("rules")) {
        s.ruleRedOnlyOperated = r->flag("red_only_operated", s.ruleRedOnlyOperated);
        s.ruleTextGap = r->num("text_gap", s.ruleTextGap);
        s.ruleFiguresOnGround = r->num("figures_on_ground_m", s.ruleFiguresOnGround);
        s.ruleGhosts = r->flag("ghost_when_changed", s.ruleGhosts);
        s.ruleHiddenEdges = r->flag("hidden_edges_shown", s.ruleHiddenEdges);
    }
    return s;
}

const std::vector<DiagramStyle>& builtInDiagramStyles()
{
    static std::vector<DiagramStyle> styles;
    static std::once_flag once;
    std::call_once(once, [] {
        for (const auto& t : kStyleTexts)
            if (auto s = parseDiagramStyle(t.text)) styles.push_back(std::move(*s));
        // The default first.
        std::stable_partition(styles.begin(), styles.end(), [](const DiagramStyle& s) { return s.id == "lineage"; });
        if (styles.empty()) {
            DiagramStyle s;
            s.id = "lineage", s.name = "Lineage", s.nameZh = "谱系";
            s.colors["ink"] = DiagramColor{23, 25, 28};
            s.colors["paper"] = DiagramColor{255, 255, 255};
            styles.push_back(s);
        }
    });
    return styles;
}

// ---------------------------------------------------------------- card 42B: the user's styles

namespace {

std::mutex& userMutex()
{
    static std::mutex m;
    return m;
}
// Every user style ever read stays here (a sheet keeps a pointer to its style); userCurrent() is the last load.
std::deque<std::unique_ptr<DiagramStyle>>& userKept()
{
    static std::deque<std::unique_ptr<DiagramStyle>> k;
    return k;
}
DiagramUserStyles& userCurrent()
{
    static DiagramUserStyles u;
    return u;
}

bool sameName(const DiagramStyle& s, const std::string& idOrName) { return s.id == idOrName || s.name == idOrName || s.nameZh == idOrName; }

// `over` laid onto `base`: groups merged key by key, anything else replaced.
void mergeInto(json::Value& base, const json::Value& over)
{
    if (!base.isObject() || !over.isObject()) {
        base = over;
        return;
    }
    for (const auto& [k, v] : over.fields) {
        json::Value* mine = nullptr;
        for (auto& [bk, bv] : base.fields)
            if (bk == k) mine = &bv;
        if (mine && mine->isObject() && v.isObject()) mergeInto(*mine, v);
        else base.set(k, v);
    }
}

// A user's style file: only what it changes (card 42B). It is checked as written (so a wrong key is named), then laid
// onto the style it is based on ("based_on", default the built-in lineage) and read whole.
std::optional<DiagramStyle> parseUserStyle(const std::string& text, std::string* why)
{
    if (const auto problems = validateDiagramStyle(text); !problems.empty()) {
        if (why) {
            *why = problems.front();
            if (problems.size() > 1) *why += " (and " + std::to_string(problems.size() - 1) + " more)";
        }
        return std::nullopt;
    }
    auto own = json::parse(text);
    const std::string basedOn = own->str("based_on", "lineage");
    const DiagramStyle* base = nullptr;
    for (const auto& b : builtInDiagramStyles())
        if (sameName(b, basedOn)) base = &b;
    if (!base) {
        if (why) *why = "based_on: no built-in style " + basedOn;
        return std::nullopt;
    }
    auto merged = json::parse(base->sourceText);
    if (!merged) return parseDiagramStyle(text, why);
    mergeInto(*merged, *own);
    // Its own names (not the base's): a name alone stands for both languages.
    const std::string name = own->str("name", own->str("id"));
    merged->set("name", json::Value::string(name));
    merged->set("name_zh", json::Value::string(own->str("name_zh", name)));
    auto s = parseDiagramStyle(json::write(*merged, 2), why);
    if (s) s->sourceText = text;  // its own text (Duplicate style copies what the user wrote)
    return s;
}

}  // namespace

DiagramUserStyles loadUserDiagramStyles(const std::string& folder)
{
    namespace fs = std::filesystem;
    DiagramUserStyles out;
    out.folder = folder;
    std::error_code ec;
    std::vector<fs::path> files;
    if (!folder.empty() && fs::is_directory(fs::u8path(folder), ec))
        for (const auto& e : fs::directory_iterator(fs::u8path(folder), ec))
            if (e.is_regular_file(ec) && e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::lock_guard<std::mutex> lock(userMutex());
    std::set<std::string> ids;
    for (const auto& b : builtInDiagramStyles()) ids.insert(b.id);
    for (const auto& f : files) {
        std::ifstream in(f, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        std::string why;
        auto s = parseUserStyle(ss.str(), &why);
        if (!s) {
            out.problems.emplace_back(f.filename().string(), why);
            continue;
        }
        if (ids.count(s->id)) s->id += "-user";
        if (ids.count(s->id)) {
            out.problems.emplace_back(f.filename().string(), "id: another style is called " + s->id);
            continue;
        }
        ids.insert(s->id);
        s->file = f.string();
        // The same style as read before: the one in memory (its place stays the same).
        const DiagramStyle* same = nullptr;
        for (const auto& k : userKept())
            if (k->file == s->file && k->sourceText == s->sourceText && k->id == s->id) same = k.get();
        if (!same) {
            userKept().push_back(std::make_unique<DiagramStyle>(std::move(*s)));
            same = userKept().back().get();
        }
        out.styles.push_back(same);
    }
    userCurrent() = out;
    return out;
}

const DiagramUserStyles& userDiagramStyles()
{
    std::lock_guard<std::mutex> lock(userMutex());
    return userCurrent();
}

std::vector<const DiagramStyle*> allDiagramStyles()
{
    std::vector<const DiagramStyle*> out;
    for (const auto& s : builtInDiagramStyles()) out.push_back(&s);
    std::lock_guard<std::mutex> lock(userMutex());
    for (const DiagramStyle* s : userCurrent().styles) out.push_back(s);
    return out;
}

const DiagramStyle* findDiagramStyle(const std::string& idOrName)
{
    for (const DiagramStyle* s : allDiagramStyles())
        if (sameName(*s, idOrName)) return s;
    return nullptr;
}

const DiagramStyle& diagramStyle(const std::string& idOrName)
{
    if (!idOrName.empty())
        if (const DiagramStyle* s = findDiagramStyle(idOrName)) return *s;
    return builtInDiagramStyles().front();
}

std::string duplicateDiagramStyle(const DiagramStyle& from, const std::string& folder, const std::string& name, std::string* why)
{
    namespace fs = std::filesystem;
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return std::string();
    };
    if (folder.empty()) return fail("no folder for the user's styles");
    std::string base;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 128 && std::isalnum(u)) base += char(std::tolower(u));
        else if ((c == ' ' || c == '-' || c == '_') && !base.empty() && base.back() != '_') base += '_';
    }
    while (!base.empty() && base.back() == '_') base.pop_back();
    if (base.empty()) base = from.id + "_copy";
    std::string id = base;
    for (int k = 2; findDiagramStyle(id) || fs::exists(fs::u8path(folder) / fs::u8path(id + ".json")); ++k) id = base + "_" + std::to_string(k);
    std::string err;
    auto parsed = json::parse(from.sourceText, &err);
    if (!parsed || !parsed->isObject()) return fail("the style's own text could not be read: " + err);
    // The same text with a new id and names: its notes, order and every value kept.
    const std::string shown = name.empty() ? id : name;
    for (auto& [k, v] : parsed->fields) {
        if (k == "id") v = json::Value::string(id);
        else if (k == "name" || k == "name_zh") v = json::Value::string(shown);
    }
    std::error_code ec;
    fs::create_directories(fs::u8path(folder), ec);
    const fs::path file = fs::u8path(folder) / fs::u8path(id + ".json");
    std::ofstream o(file, std::ios::binary);
    if (!o) return fail("cannot write " + file.string());
    o << json::write(*parsed, 2) << "\n";
    if (!o) return fail("cannot write " + file.string());
    return file.string();
}

}  // namespace dn
