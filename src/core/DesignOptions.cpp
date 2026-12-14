// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51C (docs/commands/batch51_light_bim.md, "51C 设计选项"): design options (core/DesignOptions.h).
#include "core/DesignOptions.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "core/History.h"
#include "core/LayerNames.h"
#include "core/Measure.h"
#include "core/NamedItems.h"
#include "core/SubD.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"
#include "core/arch/MassBuilding.h"  // card OPT-AREA: an option's masses in its tile
#include "core/arch/Schedule.h"

namespace dn::options {

namespace {

constexpr const char* kColourKey = "DNURBS.OptionColour";        // "1": the colour was given while in the option
constexpr const char* kLowKey = "sophicfire.low_headroom_of";    // card 51A: a low-headroom part's slab (core/arch/Floors.cpp)

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
bool same(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

double metre(const Document& doc) { return ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters); }

// The layer with exactly this full name (any case), or -1.
int layerAt(const Document& doc, const std::string& path)
{
    if (path.empty()) return -1;
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (same(layerFullName(doc, i), path)) return i;
    return -1;
}

// A sublayer of `parent` (-1: a top-level layer) with this own name, or -1.
int childNamed(const Document& doc, int parent, const std::string& name)
{
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (doc.layers()[size_t(i)].parent == parent && same(doc.layers()[size_t(i)].name, name)) return i;
    return -1;
}

bool nameTaken(const Document& doc, const std::string& name)
{
    return std::any_of(doc.layers().begin(), doc.layers().end(), [&](const Layer& l) { return same(l.name, name); });
}

// A layer name no layer has yet, from `want` ("Tower mass A", "Tower mass A (2)").
std::string freeLayerName(const Document& doc, const std::string& want)
{
    if (!nameTaken(doc, want)) return want;
    for (int n = 2;; ++n) {
        const std::string t = want + " (" + std::to_string(n) + ")";
        if (!nameTaken(doc, t)) return t;
    }
}

// The palette options' layers are coloured with (their objects keep their own colours).
ON_Color optionColour(int i)
{
    static const ON_Color c[] = {ON_Color(70, 110, 160), ON_Color(196, 92, 64), ON_Color(86, 140, 92),
                                 ON_Color(140, 104, 168), ON_Color(184, 146, 58), ON_Color(72, 146, 156)};
    return c[size_t(i) % (sizeof c / sizeof c[0])];
}

int addChild(Document& doc, int parent, const std::string& name, const ON_Color& colour, bool visible = true)
{
    Layer l = doc.newLayer();
    l.name = name;
    l.parent = parent;
    l.color = colour;
    l.visible = visible;
    return doc.addLayer(l);
}

int rootLayer(Document& doc, bool make)
{
    int r = childNamed(doc, -1, kRootLayer);
    if (r < 0 && make) r = addChild(doc, -1, nameTaken(doc, kRootLayer) ? freeLayerName(doc, kRootLayer) : kRootLayer, ON_Color(120, 120, 120));
    return r;
}

int groupLayer(const Document& doc, const Group& g)
{
    const int r = childNamed(doc, -1, kRootLayer);
    return r < 0 ? -1 : childNamed(doc, r, g.layer);
}
int optionLayer(const Document& doc, const Group& g, const Option& o)
{
    const int gl = groupLayer(doc, g);
    return gl < 0 ? -1 : childNamed(doc, gl, o.layer);
}

// Makes the group's layer and the option's layer when missing; the option layer's index.
int ensureOptionLayer(Document& doc, Group& g, int oi)
{
    const int r = rootLayer(doc, true);
    int gl = childNamed(doc, r, g.layer);
    if (gl < 0) gl = addChild(doc, r, g.layer, ON_Color(150, 150, 150));
    Option& o = g.options[size_t(oi)];
    int ol = childNamed(doc, gl, o.layer);
    if (ol < 0) ol = addChild(doc, gl, o.layer, optionColour(oi), same(o.name, g.primary));
    return ol;
}

// The option each layer is in (with its sublayers), by layer index.
std::vector<Where> layerWhere(const Document& doc, const Set& s)
{
    const auto& layers = doc.layers();
    std::vector<Where> out(layers.size());
    if (s.groups.empty()) return out;
    const int r = childNamed(doc, -1, kRootLayer);
    if (r < 0) return out;
    std::vector<Where> direct(layers.size());
    for (int g = 0; g < int(s.groups.size()); ++g) {
        const int gl = childNamed(doc, r, s.groups[size_t(g)].layer);
        if (gl < 0) continue;
        for (int o = 0; o < int(s.groups[size_t(g)].options.size()); ++o) {
            const int ol = childNamed(doc, gl, s.groups[size_t(g)].options[size_t(o)].layer);
            if (ol >= 0) direct[size_t(ol)] = {g, o};
        }
    }
    for (int i = 0; i < int(layers.size()); ++i)
        for (int k = i, guard = 0; k >= 0 && k < int(layers.size()) && guard < 64; k = layers[size_t(k)].parent, ++guard)
            if (!direct[size_t(k)].shared()) {
                out[size_t(i)] = direct[size_t(k)];
                break;
            }
    return out;
}

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

void setUserString(Document& doc, const Object& o, const std::string& key, const std::string& value)
{
    auto strings = o.userStrings;
    strings.erase(std::remove_if(strings.begin(), strings.end(), [&](const auto& kv) { return kv.first == key; }), strings.end());
    if (!value.empty()) strings.emplace_back(key, value);
    if (strings != o.userStrings) doc.setObjectUserStrings(o.id, strings);
}

// Shows the primary option's layer and hides the group's others; the current layer moves to the primary's when it was
// another option layer of the group.
void showPrimary(Document& doc, const Group& g)
{
    auto layers = doc.layers();
    int current = doc.currentLayer();
    const int r = childNamed(doc, -1, kRootLayer);
    if (r >= 0) layers[size_t(r)].visible = true;
    const int gl = groupLayer(doc, g);
    if (gl >= 0) layers[size_t(gl)].visible = true;
    int primary = -1;
    std::vector<int> others;
    for (const Option& o : g.options) {
        const int ol = optionLayer(doc, g, o);
        if (ol < 0) continue;
        if (same(o.name, g.primary)) primary = ol;
        else others.push_back(ol);
    }
    if (primary >= 0) layers[size_t(primary)].visible = true;
    for (int ol : others) layers[size_t(ol)].visible = false;
    // The current layer inside a hidden option: the primary one's instead (or the root's parent's first shown layer).
    auto inside = [&](int layer, int top) {
        for (int k = layer, guard = 0; k >= 0 && guard < 64; k = layers[size_t(k)].parent, ++guard)
            if (k == top) return true;
        return false;
    };
    for (int ol : others)
        if (inside(current, ol)) current = primary >= 0 ? primary : 0;
    if (layers != doc.layers() || current != doc.currentLayer()) doc.changeLayerTable(std::move(layers), current);
}

json::Value toJson(const Set& s)
{
    json::Value root = json::Value::object();
    root.set("version", json::Value::number(1));
    json::Value gs = json::Value::array();
    for (const Group& g : s.groups) {
        json::Value gv = json::Value::object();
        gv.set("name", json::Value::string(g.name));
        gv.set("layer", json::Value::string(g.layer));
        gv.set("primary", json::Value::string(g.primary));
        json::Value os = json::Value::array();
        for (const Option& o : g.options) {
            json::Value ov = json::Value::object();
            ov.set("name", json::Value::string(o.name));
            ov.set("layer", json::Value::string(o.layer));
            if (!o.home.empty()) ov.set("home", json::Value::string(o.home));
            if (!o.note.empty()) ov.set("note", json::Value::string(o.note));
            os.push(std::move(ov));
        }
        gv.set("options", std::move(os));
        gs.push(std::move(gv));
    }
    root.set("groups", std::move(gs));
    return root;
}

std::string nextLetter(const Group& g)
{
    for (int i = 0; i < 26 * 27; ++i) {
        std::string n = i < 26 ? std::string(1, char('A' + i)) : std::string(1, char('A' + i / 26 - 1)) + char('A' + i % 26);
        if (g.find(n) < 0) return n;
    }
    return "Option " + std::to_string(g.options.size() + 1);
}

// Adds an option to a group (in `s`), its layer named and made.
int addOptionTo(Document& doc, Group& g, const std::string& name)
{
    Option o;
    o.name = name;
    o.layer = freeLayerName(doc, g.name + " " + name);
    g.options.push_back(o);
    if (g.primary.empty()) g.primary = name;
    const int oi = int(g.options.size()) - 1;
    ensureOptionLayer(doc, g, oi);
    return oi;
}

// Makes a group (in `s`) when missing; its index.
int groupFor(Document& doc, Set& s, const std::string& name)
{
    if (const int g = s.find(name); g >= 0) return g;
    Group g;
    g.name = name;
    const int r = rootLayer(doc, true);
    g.layer = childNamed(doc, r, name) >= 0 || !nameTaken(doc, name) ? name : freeLayerName(doc, name + " options");
    s.groups.push_back(g);
    return int(s.groups.size()) - 1;
}

bool underRoot(const std::string& path) { return lower(path).rfind(lower(std::string(kRootLayer)), 0) == 0; }

// A layer outside the design options: the current one when it is, else the first such layer (else the first).
std::string plainLayer(const Document& doc)
{
    const std::string cur = layerFullName(doc, doc.currentLayer());
    if (!underRoot(cur)) return cur;
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (const std::string p = layerFullName(doc, i); !underRoot(p)) return p;
    return layerFullName(doc, 0);
}

std::string homeFor(const Document& doc, const Set& s, const std::vector<Where>& lw, const Object& o)
{
    if (std::string h = userString(o, kHomeKey); !h.empty() && !underRoot(h)) return h;
    const Where w = o.layer >= 0 && o.layer < int(lw.size()) ? lw[size_t(o.layer)] : Where{};
    if (!w.shared()) {
        const std::string h = s.groups[size_t(w.group)].options[size_t(w.option)].home;
        if (!h.empty() && !underRoot(h)) return h;
        return plainLayer(doc);
    }
    return layerFullName(doc, o.layer);
}

// Puts one object on the layer at `path` (made when missing), its colour and home strings put back.
void sendHome(Document& doc, ObjectId id, const std::string& path)
{
    const Object* o = doc.find(id);
    if (!o) return;
    int layer = layerAt(doc, path);
    if (layer < 0 && !path.empty()) {
        // The layer it came from is gone: made again (its parents too).
        int parent = -1;
        size_t at = 0;
        while (true) {
            const size_t sep = path.find("::", at);
            const std::string part = path.substr(at, sep == std::string::npos ? std::string::npos : sep - at);
            int k = childNamed(doc, parent, part);
            if (k < 0) {
                Layer l = doc.newLayer();
                l.name = nameTaken(doc, part) ? freeLayerName(doc, part) : part;
                l.parent = parent;
                k = doc.addLayer(l);
            }
            parent = k;
            if (sep == std::string::npos) break;
            at = sep + 2;
        }
        layer = parent;
    }
    if (layer < 0) layer = doc.currentLayer();
    const bool colourGiven = userString(*o, kColourKey) == "1";
    if (colourGiven) doc.setObjectColor(id, ON_Color::UnsetColor);
    o = doc.find(id);
    auto strings = o->userStrings;
    strings.erase(std::remove_if(strings.begin(), strings.end(), [](const auto& kv) { return kv.first == kHomeKey || kv.first == kColourKey; }), strings.end());
    if (strings != o->userStrings) doc.setObjectUserStrings(id, strings);
    doc.setObjectLayer(id, layer);
}

void deleteLayersOf(Document& doc, const Group& g, const std::vector<Option>& options, bool groupToo)
{
    std::vector<std::string> paths;
    for (const Option& o : options) {
        const int ol = optionLayer(doc, g, o);
        if (ol < 0) continue;
        // Sublayers first (deepest names longest).
        std::vector<std::string> sub;
        const std::string top = layerFullName(doc, ol);
        for (int i = 0; i < int(doc.layers().size()); ++i) {
            const std::string p = layerFullName(doc, i);
            if (same(p, top) || lower(p).rfind(lower(top) + "::", 0) == 0) sub.push_back(p);
        }
        std::sort(sub.begin(), sub.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
        paths.insert(paths.end(), sub.begin(), sub.end());
    }
    if (groupToo) {
        const int gl = groupLayer(doc, g);
        if (gl >= 0) paths.push_back(layerFullName(doc, gl));
    }
    for (const std::string& p : paths) {
        const int i = layerAt(doc, p);
        if (i < 0) continue;
        if (i == doc.currentLayer()) {
            int to = 0;
            while (to < int(doc.layers().size()) && (to == i || lower(layerFullName(doc, to)).rfind(lower(std::string(kRootLayer)), 0) == 0)) ++to;
            if (to >= int(doc.layers().size())) to = i == 0 ? 1 : 0;
            doc.setCurrentLayer(to);
        }
        doc.deleteLayer(i);
    }
}

void dropRootWhenEmpty(Document& doc)
{
    const int r = childNamed(doc, -1, kRootLayer);
    if (r < 0) return;
    for (const Layer& l : doc.layers())
        if (l.parent == r) return;
    if (doc.objectsOnLayer(r)) return;
    if (r == doc.currentLayer()) doc.setCurrentLayer(r == 0 ? 1 : 0);
    doc.deleteLayer(r);
}

}  // namespace

// ---------------------------------------------------------------- the set

int Group::primaryIndex() const { return find(primary); }

int Group::find(const std::string& option) const
{
    for (int i = 0; i < int(options.size()); ++i)
        if (same(options[size_t(i)].name, option)) return i;
    return -1;
}

int Set::find(const std::string& group) const
{
    for (int i = 0; i < int(groups.size()); ++i)
        if (same(groups[size_t(i)].name, group)) return i;
    return -1;
}

Set read(const Document& doc)
{
    Set s;
    bool found = false;
    const std::string text = documentTextValue(doc, kTextKey, &found);
    if (!found || text.empty()) return s;
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return s;
    if (const json::Value* gs = v->get("groups"); gs && gs->isArray())
        for (const json::Value& gv : gs->items) {
            Group g;
            g.name = gv.str("name");
            g.layer = gv.str("layer", g.name);
            g.primary = gv.str("primary");
            if (const json::Value* os = gv.get("options"); os && os->isArray())
                for (const json::Value& ov : os->items) {
                    Option o;
                    o.name = ov.str("name");
                    o.layer = ov.str("layer", g.name + " " + o.name);
                    o.home = ov.str("home");
                    o.note = ov.str("note");
                    if (!o.name.empty()) g.options.push_back(o);
                }
            if (g.name.empty()) continue;
            if (g.find(g.primary) < 0) g.primary = g.options.empty() ? std::string() : g.options.front().name;
            s.groups.push_back(g);
        }
    return s;
}

std::string write(const Set& s) { return s.groups.empty() ? std::string() : json::write(toJson(s)); }

void store(Document& doc, const Set& s, const std::string& step) { doc.changeDocumentText(kTextKey, write(s), step); }

std::string groupLayerPath(const Group& g) { return std::string(kRootLayer) + "::" + g.layer; }
std::string optionLayerPath(const Group& g, const Option& o) { return groupLayerPath(g) + "::" + o.layer; }

std::string cleanName(const std::string& name)
{
    std::string n = name;
    for (size_t at; (at = n.find("::")) != std::string::npos;) n.replace(at, 2, " ");
    n.erase(0, n.find_first_not_of(" \t"));
    const size_t e = n.find_last_not_of(" \t");
    n.erase(e == std::string::npos ? 0 : e + 1);
    return n;
}

// ---------------------------------------------------------------- membership

Where whereIs(const Document& doc, const Set& s, const Object& o)
{
    if (s.groups.empty()) return {};
    const auto lw = layerWhere(doc, s);
    return o.layer >= 0 && o.layer < int(lw.size()) ? lw[size_t(o.layer)] : Where{};
}

std::set<int> optionLayers(const Document& doc, const std::string& group, const std::string& option)
{
    const Set s = read(doc);
    std::set<int> out;
    const int g = s.find(group);
    if (g < 0) return out;
    const int o = s.groups[size_t(g)].find(option);
    if (o < 0) return out;
    const auto lw = layerWhere(doc, s);
    for (int i = 0; i < int(lw.size()); ++i)
        if (lw[size_t(i)].group == g && lw[size_t(i)].option == o) out.insert(i);
    return out;
}

bool inModel(const Document& doc, const Set& s, const Object& o)
{
    const Where w = whereIs(doc, s, o);
    return w.shared() || w.option == s.groups[size_t(w.group)].primaryIndex();
}

bool inModel(const Document& doc, const Object& o)
{
    bool found = false;
    documentTextValue(doc, kTextKey, &found);
    if (!found) return true;  // no options in the document: everything counts (quick)
    return inModel(doc, read(doc), o);
}

std::function<bool(const Object&)> modelFilter(const Document& doc)
{
    bool found = false;
    documentTextValue(doc, kTextKey, &found);
    if (!found) return {};
    const Set s = read(doc);
    if (s.groups.empty()) return {};
    std::vector<bool> counts;
    for (const Where& w : layerWhere(doc, s)) counts.push_back(w.shared() || w.option == s.groups[size_t(w.group)].primaryIndex());
    return [counts](const Object& o) { return o.layer < 0 || o.layer >= int(counts.size()) || counts[size_t(o.layer)]; };
}

std::function<bool(const Object&)> optionFilter(const Document& doc, const std::string& group, const std::string& option)
{
    const Set s = read(doc);
    const int g = s.find(group);
    const int oi = g < 0 ? -1 : s.groups[size_t(g)].find(option);
    std::vector<bool> counts;
    for (const Where& w : layerWhere(doc, s))
        counts.push_back(w.shared() || (w.group == g ? w.option == oi : w.option == s.groups[size_t(w.group)].primaryIndex()));
    return [counts](const Object& o) { return o.layer < 0 || o.layer >= int(counts.size()) || counts[size_t(o.layer)]; };
}

std::function<Where(const Object&)> whereFn(const Document& doc)
{
    bool found = false;
    documentTextValue(doc, kTextKey, &found);
    if (!found) return {};
    const Set s = read(doc);
    if (s.groups.empty()) return {};
    std::vector<Where> lw = layerWhere(doc, s);
    return [lw = std::move(lw)](const Object& o) { return o.layer >= 0 && o.layer < int(lw.size()) ? lw[size_t(o.layer)] : Where{}; };
}

std::vector<ObjectId> members(const Document& doc, const std::string& group, const std::string& option)
{
    const Set s = read(doc);
    std::vector<ObjectId> out;
    const int g = s.find(group);
    if (g < 0) return out;
    const int oi = s.groups[size_t(g)].find(option);
    if (oi < 0) return out;
    const auto lw = layerWhere(doc, s);
    for (const Object& o : doc.objects())
        if (o.layer >= 0 && o.layer < int(lw.size()) && lw[size_t(o.layer)].group == g && lw[size_t(o.layer)].option == oi && o.space == ON_nil_uuid)
            out.push_back(o.id);
    return out;
}

// ---------------------------------------------------------------- edits

bool createGroup(Document& doc, const std::string& group, const std::vector<std::string>& options, std::string* why)
{
    const std::string name = cleanName(group);
    if (name.empty()) {
        if (why) *why = tr("An option group needs a name.");
        return false;
    }
    Set s = read(doc);
    const int g = groupFor(doc, s, name);
    Group& G = s.groups[size_t(g)];
    for (const std::string& raw : options) {
        const std::string on = cleanName(raw);
        if (on.empty() || G.find(on) >= 0) continue;
        addOptionTo(doc, G, on);
    }
    if (G.options.empty()) addOptionTo(doc, G, "A");
    for (int i = 0; i < int(G.options.size()); ++i) ensureOptionLayer(doc, G, i);
    store(doc, s);
    showPrimary(doc, G);
    return true;
}

std::string addOption(Document& doc, const std::string& group, const std::string& name, std::string* why)
{
    Set s = read(doc);
    const int g = s.find(group);
    if (g < 0) {
        if (why) *why = tr("There is no option group %1.", group);
        return {};
    }
    Group& G = s.groups[size_t(g)];
    std::string n = cleanName(name);
    if (n.empty()) n = nextLetter(G);
    if (G.find(n) >= 0) {
        if (why) *why = tr("%1 already has an option %2.", G.name, n);
        return {};
    }
    addOptionTo(doc, G, n);
    store(doc, s);
    showPrimary(doc, G);
    return n;
}

int put(Document& doc, const std::string& group, const std::string& option, const std::vector<ObjectId>& ids, std::string* why)
{
    const std::string gn = cleanName(group), on = cleanName(option);
    if (gn.empty() || on.empty()) {
        if (why) *why = tr("Name the option group and the option.");
        return 0;
    }
    Set s = read(doc);
    const int g = groupFor(doc, s, gn);
    Group& G = s.groups[size_t(g)];
    int oi = G.find(on);
    if (oi < 0) oi = addOptionTo(doc, G, on);
    for (int i = 0; i < int(G.options.size()); ++i) ensureOptionLayer(doc, G, i);
    const int target = optionLayer(doc, G, G.options[size_t(oi)]);
    const auto lw = layerWhere(doc, s);
    int moved = 0;
    for (ObjectId id : doc.withGroups(ids)) {
        const Object* o = doc.find(id);
        if (!o || o->space != ON_nil_uuid) continue;
        const Where w = o->layer >= 0 && o->layer < int(lw.size()) ? lw[size_t(o->layer)] : Where{};
        if (w.group == g && w.option == oi) continue;
        const std::string home = homeFor(doc, s, lw, *o);
        if (G.options[size_t(oi)].home.empty()) G.options[size_t(oi)].home = home;
        // Drawn by its layer's colour: keeps that colour on the option's layer.
        if (o->color == ON_Color::UnsetColor && w.shared()) {
            doc.setObjectColor(id, doc.displayColor(*o));
            o = doc.find(id);
            setUserString(doc, *o, kColourKey, "1");
            o = doc.find(id);
        }
        setUserString(doc, *o, kHomeKey, home);
        doc.setObjectLayer(id, target);
        ++moved;
    }
    store(doc, s);
    showPrimary(doc, G);
    return moved;
}

int takeOut(Document& doc, const std::vector<ObjectId>& ids)
{
    const Set s = read(doc);
    if (s.groups.empty()) return 0;
    const auto lw = layerWhere(doc, s);
    std::vector<std::pair<ObjectId, std::string>> todo;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && o->layer >= 0 && o->layer < int(lw.size()) && !lw[size_t(o->layer)].shared())
            todo.emplace_back(id, homeFor(doc, s, lw, *o));
    for (const auto& [id, home] : todo) sendHome(doc, id, home);
    return int(todo.size());
}

bool setPrimary(Document& doc, const std::string& group, const std::string& option, std::string* why)
{
    Set s = read(doc);
    const int g = s.find(group);
    if (g < 0) {
        if (why) *why = tr("There is no option group %1.", group);
        return false;
    }
    Group& G = s.groups[size_t(g)];
    const int oi = G.find(option);
    if (oi < 0) {
        if (why) *why = tr("%1 has no option %2.", G.name, option);
        return false;
    }
    G.primary = G.options[size_t(oi)].name;
    for (int i = 0; i < int(G.options.size()); ++i) ensureOptionLayer(doc, G, i);
    store(doc, s);
    showPrimary(doc, G);
    return true;
}

bool workIn(Document& doc, const std::string& group, const std::string& option, std::string* why)
{
    if (!setPrimary(doc, group, option, why)) return false;
    const Set s = read(doc);
    const Group& G = s.groups[size_t(s.find(group))];
    const int ol = optionLayer(doc, G, G.options[size_t(G.find(option))]);
    if (ol >= 0) doc.setCurrentLayer(ol);
    return true;
}

bool renameOption(Document& doc, const std::string& group, const std::string& option, const std::string& to, std::string* why)
{
    Set s = read(doc);
    const int g = s.find(group);
    const int oi = g < 0 ? -1 : s.groups[size_t(g)].find(option);
    const std::string n = cleanName(to);
    if (oi < 0 || n.empty()) {
        if (why) *why = oi < 0 ? tr("There is no option %1 in %2.", option, group) : tr("An option needs a name.");
        return false;
    }
    Group& G = s.groups[size_t(g)];
    if (const int other = G.find(n); other >= 0 && other != oi) {
        if (why) *why = tr("%1 already has an option %2.", G.name, n);
        return false;
    }
    Option& O = G.options[size_t(oi)];
    const int ol = optionLayer(doc, G, O);
    const bool wasPrimary = same(G.primary, O.name);
    O.name = n;
    if (wasPrimary) G.primary = n;
    if (ol >= 0) {
        Layer l = doc.layers()[size_t(ol)];
        const std::string want = G.name + " " + n;
        l.name = same(l.name, want) || !nameTaken(doc, want) ? want : freeLayerName(doc, want);
        if (doc.setLayer(ol, l)) O.layer = l.name;
    }
    store(doc, s);
    return true;
}

int AcceptPlan::dropCount() const
{
    int n = 0;
    for (const auto& d : drop) n += d.second;
    return n;
}

AcceptPlan planAccept(const Document& doc, const std::string& group, const std::string& option)
{
    AcceptPlan p;
    const Set s = read(doc);
    const int g = s.find(group);
    if (g < 0) {
        p.why = tr("There is no option group %1.", group);
        return p;
    }
    const Group& G = s.groups[size_t(g)];
    const int oi = G.find(option);
    if (oi < 0) {
        p.why = tr("%1 has no option %2.", G.name, option);
        return p;
    }
    p.group = G.name;
    p.option = G.options[size_t(oi)].name;
    p.keep = int(members(doc, G.name, p.option).size());
    for (int i = 0; i < int(G.options.size()); ++i)
        if (i != oi) p.drop.emplace_back(G.options[size_t(i)].name, int(members(doc, G.name, G.options[size_t(i)].name).size()));
    p.ok = true;
    return p;
}

namespace {
// Card OPT-AREA: deletes objects of options and the levels only they stood on. Levels are shared by every scheme (a
// level made in an option is taken out of it), so a scheme's own levels outlived it and, empty, became the next level
// over the kept scheme's floors. A level something else stands on, or nothing stood on, stays.
void removeWithLevels(Document& doc, const std::vector<ObjectId>& ids)
{
    const std::set<ObjectId> going(ids.begin(), ids.end());
    std::set<std::string> usedByGoing, usedByKept;
    std::map<std::string, std::string> keyOfName;
    for (const Object& o : doc.objects())
        if (arch::kindOf(o) == arch::Kind::Level && !o.name.empty()) keyOfName[o.name] = arch::key(o.uuid);
    for (const Object& o : doc.objects()) {
        if (arch::kindOf(o) == arch::Kind::None || arch::kindOf(o) == arch::Kind::Level) continue;
        const auto d = arch::dataOf(o);
        if (!d) continue;
        std::string lk = d->params.str("level");
        if (lk.empty()) continue;
        if (auto it = keyOfName.find(lk); it != keyOfName.end()) lk = it->second;
        (going.count(o.id) ? usedByGoing : usedByKept).insert(lk);
    }
    std::vector<ObjectId> levels;
    for (const Object& o : doc.objects())
        if (arch::kindOf(o) == arch::Kind::Level && !going.count(o.id)) {
            const std::string k = arch::key(o.uuid);
            if (usedByGoing.count(k) && !usedByKept.count(k)) levels.push_back(o.id);
        }
    for (ObjectId id : ids) doc.remove(id);
    for (ObjectId id : levels) doc.remove(id);
}
}  // namespace

AcceptPlan accept(Document& doc, const std::string& group, const std::string& option)
{
    AcceptPlan p = planAccept(doc, group, option);
    if (!p.ok) return p;
    Set s = read(doc);
    const int g = s.find(p.group);
    const Group G = s.groups[size_t(g)];
    // The others' objects deleted; the accepted one's sent home.
    std::vector<ObjectId> drop;
    for (const Option& o : G.options)
        if (!same(o.name, p.option))
            for (ObjectId id : members(doc, G.name, o.name)) drop.push_back(id);
    removeWithLevels(doc, drop);
    takeOut(doc, members(doc, G.name, p.option));
    s.groups.erase(s.groups.begin() + g);
    store(doc, s);
    deleteLayersOf(doc, G, G.options, true);
    dropRootWhenEmpty(doc);
    return p;
}

AcceptPlan planDeleteOption(const Document& doc, const std::string& group, const std::string& option)
{
    AcceptPlan p;
    const Set s = read(doc);
    const int g = s.find(group);
    const int oi = g < 0 ? -1 : s.groups[size_t(g)].find(option);
    if (oi < 0) {
        p.why = tr("There is no option %1 in %2.", option, group);
        return p;
    }
    p.group = s.groups[size_t(g)].name;
    p.option = s.groups[size_t(g)].options[size_t(oi)].name;
    p.drop.emplace_back(p.option, int(members(doc, p.group, p.option).size()));
    p.ok = true;
    return p;
}

bool deleteOption(Document& doc, const std::string& group, const std::string& option, std::string* why)
{
    const AcceptPlan p = planDeleteOption(doc, group, option);
    if (!p.ok) {
        if (why) *why = p.why;
        return false;
    }
    Set s = read(doc);
    const int g = s.find(p.group);
    Group& G = s.groups[size_t(g)];
    const int oi = G.find(p.option);
    removeWithLevels(doc, members(doc, G.name, p.option));
    const Option gone = G.options[size_t(oi)];
    // The current layer leaves the option first (its layer is deleted).
    G.options.erase(G.options.begin() + oi);
    if (same(G.primary, gone.name)) G.primary = G.options.empty() ? std::string() : G.options.front().name;
    const Group keep = G;
    Group withGone = G;
    withGone.options = {gone};
    if (keep.options.empty()) s.groups.erase(s.groups.begin() + g);
    store(doc, s);
    if (!keep.options.empty()) showPrimary(doc, keep);
    deleteLayersOf(doc, withGone, withGone.options, keep.options.empty());
    dropRootWhenEmpty(doc);
    return true;
}

std::vector<ObjectId> bake(Document& doc, const std::string& group, const std::string& option,
                           const std::vector<std::shared_ptr<const ON_Geometry>>& geometry, const std::string& note)
{
    std::vector<ObjectId> ids;
    const std::string home = plainLayer(doc);
    Set s = read(doc);
    const int g = groupFor(doc, s, cleanName(group));
    Group& G = s.groups[size_t(g)];
    int oi = G.find(cleanName(option));
    if (oi < 0) oi = addOptionTo(doc, G, cleanName(option));
    if (!note.empty()) G.options[size_t(oi)].note = note;
    if (G.options[size_t(oi)].home.empty()) G.options[size_t(oi)].home = home;
    const int layer = ensureOptionLayer(doc, G, oi);
    for (const auto& gp : geometry) {
        if (!gp) continue;
        const ObjectId id = doc.add(*gp, layer);
        if (!id) continue;
        if (const Object* o = doc.find(id)) setUserString(doc, *o, kHomeKey, home);
        ids.push_back(id);
    }
    store(doc, s);
    showPrimary(doc, G);
    return ids;
}

// ---------------------------------------------------------------- following

void follow(Document& doc)
{
    bool found = false;
    documentTextValue(doc, kTextKey, &found);
    if (!found) return;
    const Set s = read(doc);
    if (s.groups.empty()) return;
    const auto lw = layerWhere(doc, s);
    auto whereOf = [&](const Object& o) { return o.layer >= 0 && o.layer < int(lw.size()) ? lw[size_t(o.layer)] : Where{}; };
    std::map<std::string, const Object*> byKey;
    for (const Object& o : doc.objects()) byKey[arch::key(o.uuid)] = &o;
    struct Move {
        ObjectId id;
        Where to;
        std::string slabKey;
    };
    std::vector<Move> moves;
    // Levels are shared by every scheme (a level made while working in an option is taken out of it): the options'
    // floors hang on them, and accepting one option must not take another's levels away.
    std::vector<ObjectId> levels;
    for (const Object& o : doc.objects())
        if (!whereOf(o).shared() && arch::kindOf(o) == arch::Kind::Level) levels.push_back(o.id);
    if (!levels.empty()) {
        takeOut(doc, levels);
        stepMessage(tr("Design options: %1 levels made in an option are shared by every scheme.", std::to_string(levels.size())));
        follow(doc);  // the layers worked out again
        return;
    }
    for (const Object& o : doc.objects()) {
        const auto d = arch::dataOf(o);
        if (!d || !arch::floors::isMassSlab(*d) || !whereOf(o).shared()) continue;
        // Card OPT-AREA: its masses' one option, the shared masses among them (a podium cut with an option's tower) left
        // aside: a floor of a shared podium and option A's tower is option A's floor.
        std::optional<Where> to;
        bool one = true;
        if (const json::Value* ms = d->params.get("masses"); ms && ms->isArray())
            for (const json::Value& k : ms->items) {
                auto it = byKey.find(k.s);
                if (it == byKey.end()) continue;
                const Where w = whereOf(*it->second);
                if (w.shared()) continue;
                if (!to) to = w;
                else if (to->group != w.group || to->option != w.option) one = false;
            }
        if (to && one) moves.push_back({o.id, *to, arch::key(o.uuid)});
    }
    if (moves.empty()) return;
    int n = 0;
    for (const Move& m : moves) {
        const Group& G = s.groups[size_t(m.to.group)];
        std::vector<ObjectId> ids{m.id};
        for (const Object& o : doc.objects()) {
            ON_wString v;
            if (o.geometry && o.geometry->GetUserString(ON_wString(kLowKey), v) && ON_String(v) == ON_String(m.slabKey.c_str())) ids.push_back(o.id);
        }
        n += put(doc, G.name, G.options[size_t(m.to.option)].name, ids);
    }
    if (n) stepMessage(tr("Design options: %1 mass floors went into their masses' options.", std::to_string(n)));
}

namespace {
const bool kStepHook = addStepEndHook([](Document& doc) { follow(doc); }, StepPass::DesignOptions);
}

// ---------------------------------------------------------------- comparing

std::string numberText(double v, bool integer)
{
    char b[64];
    const double a = std::abs(v);
    if (a < 0.005) return "0";
    if (integer || a >= 100) std::snprintf(b, sizeof b, "%.0f", std::round(v));
    else if (a >= 10) std::snprintf(b, sizeof b, "%.1f", v);
    else std::snprintf(b, sizeof b, "%.2f", v);
    std::string t = b;
    // Thousands apart with a thin space as the grammar's tables write them ("12 480").
    const size_t dot = t.find('.');
    size_t end = dot == std::string::npos ? t.size() : dot;
    const size_t start = (t[0] == '-') ? 1 : 0;
    for (int i = int(end) - 3; i > int(start); i -= 3) t.insert(size_t(i), " ");
    if (t == "-0") t = "0";
    return t;
}

std::string deltaText(double v, double primary, bool integer)
{
    const double d = v - primary;
    const double tol = integer ? 0.5 : std::max(1e-9, std::abs(primary) * 1e-4);
    if (std::abs(d) < tol) return {};
    return (d > 0 ? "+" : "") + numberText(d, integer);
}

Table compare(const Document& doc, const std::string& group)
{
    Table t;
    const Set s = read(doc);
    const int g = s.find(group);
    if (g < 0) return t;
    const Group& G = s.groups[size_t(g)];
    t.group = G.name;
    const double M = metre(doc), m3 = M * M * M;
    for (const Option& op : G.options) {
        Column c;
        c.option = op.name;
        c.primary = same(op.name, G.primary);
        ON_BoundingBox box;
        for (ObjectId id : members(doc, G.name, op.name)) {
            const Object* o = doc.find(id);
            if (!o || !o->geometry) continue;
            ++c.objects;
            if (arch::isArch(*o)) continue;
            ON_wString v;
            if (o->geometry->GetUserString(ON_wString(kLowKey), v)) continue;  // a mass floor's low part
            double vol = 0;
            if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get()); b && b->IsSolid()) vol = brepVolume(*b).value;
            else if (const ON_Extrusion* e = ON_Extrusion::Cast(o->geometry.get()); e && e->IsSolid()) {
                if (std::unique_ptr<ON_Brep> bb(e->BrepForm()); bb) vol = brepVolume(*bb).value;
            } else if (const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get()); m && m->IsClosed()) vol = std::abs(meshVolume(*m));
            else if (const ON_SubD* sd = ON_SubD::Cast(o->geometry.get()); sd && sd->FaceCount() > 0) {
                const ON_Mesh mesh = subdSurfaceMesh(*sd, 2);
                if (mesh.IsClosed()) vol = std::abs(meshVolume(mesh));
            }
            if (vol > 0) {
                c.volume += vol * m3;  // m3: cubic metres in a cubic model unit
                box.Union(o->geometry->BoundingBox());
            }
        }
        // The schedule of the scheme with this option primary (card 51B's numbers).
        const arch::schedule::Table st = arch::schedule::compute(doc, optionFilter(doc, G.name, op.name));
        c.hasFloors = !st.floors.empty();
        c.floorArea = st.gfa, c.lowArea = st.low, c.floors = int(st.floors.size()), c.footprint = st.footprint, c.far = st.far;
        for (const auto& sr : st.structure) {
            c.hasStructure = true;
            c.memberLength += sr.lengthM, c.nodes += sr.nodes, c.panels += sr.panels, c.panelsNotFlat += sr.notFlat, c.members += sr.members;
        }
        for (ObjectId id : members(doc, G.name, op.name))
            if (const Object* o = doc.find(id); o && userString(*o, "struct.layout.role") == "summary")
                if (const std::string d = userString(*o, "struct.layout.deviation_pct"); !d.empty()) c.deviation = std::atof(d.c_str());
        if (box.IsValid()) c.height = (box.m_max.z - box.m_min.z) * M;
        t.columns.push_back(c);
    }
    bool floors = false, volume = false;
    for (const Column& c : t.columns) floors = floors || c.hasFloors, volume = volume || c.volume > 0;
    auto row = [&](const char* key, const char* label, const char* unit, bool integer, auto get) {
        Table::Row r;
        r.key = key, r.label = tr(label), r.unit = unit, r.integer = integer;
        for (const Column& c : t.columns) r.values.push_back(get(c));
        t.rows.push_back(r);
    };
    bool far = false;
    for (const Column& c : t.columns) far = far || c.far.has_value();
    if (floors) {
        row("floor_area", "Floor area", "m2", false, [](const Column& c) { return c.floorArea; });
        row("low_area", "Low headroom", "m2", false, [](const Column& c) { return c.lowArea; });
        row("floors", "Floors", "", true, [](const Column& c) { return double(c.floors); });
        row("footprint", "Footprint", "m2", false, [](const Column& c) { return c.footprint; });
        if (far) row("far", "FAR", "", false, [](const Column& c) { return c.far.value_or(0); });
    }
    bool structure = false, deviation = false;
    for (const Column& c : t.columns) structure = structure || c.hasStructure, deviation = deviation || c.deviation >= 0;
    if (structure) {  // card 52C
        row("member_length", "Member length", "m", false, [](const Column& c) { return c.memberLength; });
        row("members", "Members", "", true, [](const Column& c) { return double(c.members); });
        row("nodes", "Nodes", "", true, [](const Column& c) { return double(c.nodes); });
        row("panels", "Panels", "", true, [](const Column& c) { return double(c.panels); });
        row("panels_not_flat", "Panels not flat", "", true, [](const Column& c) { return double(c.panelsNotFlat); });
        if (deviation) row("deviation", "Deviation", "%", false, [](const Column& c) { return std::max(0.0, c.deviation); });
    }
    if (volume) {
        row("volume", "Volume", "m3", false, [](const Column& c) { return c.volume; });
        row("height", "Height", "m", false, [](const Column& c) { return c.height; });
    }
    row("objects", "Objects", "", true, [](const Column& c) { return double(c.objects); });
    return t;
}

json::Value tableJson(const Table& t)
{
    json::Value v = json::Value::object();
    v.set("group", json::Value::string(t.group));
    json::Value cols = json::Value::array();
    int primary = -1;
    for (int i = 0; i < int(t.columns.size()); ++i) {
        cols.push(json::Value::string(t.columns[size_t(i)].option));
        if (t.columns[size_t(i)].primary) primary = i;
    }
    v.set("options", std::move(cols));
    v.set("primary", json::Value::string(primary >= 0 ? t.columns[size_t(primary)].option : std::string()));
    json::Value rows = json::Value::array();
    for (const auto& r : t.rows) {
        json::Value rv = json::Value::object();
        rv.set("key", json::Value::string(r.key));
        rv.set("label", json::Value::string(r.label));
        rv.set("unit", json::Value::string(r.unit));
        json::Value vals = json::Value::object();
        for (size_t i = 0; i < r.values.size(); ++i) vals.set(t.columns[i].option, json::Value::number(r.integer ? std::round(r.values[i]) : std::round(r.values[i] * 100) / 100));
        rv.set("values", std::move(vals));
        if (primary >= 0) {
            json::Value del = json::Value::object();
            for (size_t i = 0; i < r.values.size(); ++i)
                if (int(i) != primary) del.set(t.columns[i].option, json::Value::number(std::round((r.values[i] - r.values[size_t(primary)]) * 100) / 100));
            rv.set("change_from_primary", std::move(del));
        }
        rows.push(std::move(rv));
    }
    v.set("rows", std::move(rows));
    return v;
}

std::string tableText(const Table& t)
{
    if (t.columns.empty()) return tr("%1: no options.", t.group);
    int primary = -1;
    for (int i = 0; i < int(t.columns.size()); ++i)
        if (t.columns[size_t(i)].primary) primary = i;
    std::string out = t.group + ":";
    for (const Column& c : t.columns) out += "  " + c.option + (c.primary ? "*" : "");
    out += "\n";
    for (const auto& r : t.rows) {
        out += "  " + r.label + (r.unit.empty() ? "" : " (" + r.unit + ")") + ":";
        for (size_t i = 0; i < r.values.size(); ++i) {
            out += "  " + t.columns[i].option + " " + numberText(r.values[i], r.integer);
            if (primary >= 0 && int(i) != primary) {
                const std::string d = deltaText(r.values[i], r.values[size_t(primary)], r.integer);
                if (!d.empty()) out += " (" + d + ")";
            }
        }
        out += "\n";
    }
    return out;
}

std::string tableCsv(const Table& t)
{
    auto q = [](const std::string& s) {
        if (s.find_first_of(",\"\n") == std::string::npos) return s;
        std::string o = "\"";
        for (char c : s) o += c == '"' ? std::string("\"\"") : std::string(1, c);
        return o + "\"";
    };
    std::string out = q(t.group);
    for (const Column& c : t.columns) out += "," + q(c.option + (c.primary ? " (primary)" : ""));
    out += "\n";
    for (const auto& r : t.rows) {
        out += q(r.label + (r.unit.empty() ? "" : " (" + r.unit + ")"));
        for (double v : r.values) {
            char b[48];
            std::snprintf(b, sizeof b, r.integer ? "%.0f" : "%.2f", v);
            out += std::string(",") + b;
        }
        out += "\n";
    }
    return out;
}

DiagramRequest comparisonRequest(const Document& doc, const std::string& group, const SheetOptions& so)
{
    DiagramRequest req;
    req.style = so.style;
    req.view = so.view;
    req.metersPerUnit = metre(doc);
    const Set s = read(doc);
    const int g = s.find(group);
    if (g < 0) return req;
    const Group& G = s.groups[size_t(g)];
    const auto lw = layerWhere(doc, s);
    const Table t = compare(doc, G.name);
    double ground = 1e300;
    for (int oi = 0; oi < int(G.options.size()); ++oi) {
        const Option& op = G.options[size_t(oi)];
        std::vector<ObjectId> ids;
        std::set<ObjectId> mine;
        // Card OPT-AREA: an option holding a whole building (BuildingFromMass's pieces, 51A floors, levels) is drawn by
        // its masses, in the grammar the shared context is drawn in, not as every window frame in one dark block.
        std::vector<const Object*> own, ownMasses;
        bool building = false;
        for (const Object& o : doc.objects()) {
            if (!o.geometry || o.space != ON_nil_uuid) continue;
            const Where w = o.layer >= 0 && o.layer < int(lw.size()) ? lw[size_t(o.layer)] : Where{};
            if (w.group != g || w.option != oi) continue;
            const bool piece = arch::isArch(o) || !userString(o, "mass.building.run").empty();
            building = building || piece;
            if (!piece && arch::massbuilding::isMass(o)) ownMasses.push_back(&o);  // hidden or not (the building hides it)
            else if (!o.hidden) own.push_back(&o);
        }
        if (building && !ownMasses.empty()) own = ownMasses;
        else own.insert(own.end(), ownMasses.begin(), ownMasses.end());
        for (const Object* o : own) {
            ids.push_back(o->id), mine.insert(o->id);
            const ON_BoundingBox b = o->geometry->BoundingBox();
            if (b.IsValid()) ground = std::min(ground, b.m_min.z);
        }
        for (const Object& o : doc.objects()) {
            if (!o.geometry || o.space != ON_nil_uuid || o.hidden) continue;
            const Where w = o.layer >= 0 && o.layer < int(lw.size()) ? lw[size_t(o.layer)] : Where{};
            if (w.group == g) {
                continue;  // its own (above) or another option's
            } else if (w.shared() ? doc.isVisible(o) : w.option == s.groups[size_t(w.group)].primaryIndex()) {
                ids.push_back(o.id);
            } else {
                continue;
            }
            const ON_BoundingBox b = o.geometry->BoundingBox();
            if (b.IsValid()) ground = std::min(ground, b.m_min.z);
        }
        // Title: the option's name in capitals ("OPTION A  方案 A" for a letter or two).
        std::string title;
        if (op.name.size() <= 2) title = "OPTION " + op.name + "  方案 " + op.name;
        else {
            title = op.name;
            std::transform(title.begin(), title.end(), title.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        }
        // Caption: the key numbers.
        std::string caption;
        const Column* c = oi < int(t.columns.size()) ? &t.columns[size_t(oi)] : nullptr;
        if (c) {
            std::vector<std::string> parts;
            if (c->primary) parts.push_back(tr("primary"));
            // Short enough for the band (a tile is about 50 letters wide): the floor area when there are floors, else the volume.
            if (c->hasFloors) parts.push_back(numberText(c->floorArea) + " m2 / " + std::to_string(c->floors) + " " + tr("floors"));
            else if (c->volume > 0) parts.push_back(numberText(c->volume) + " m3");
            if (c->height > 0) parts.push_back(numberText(c->height) + " m " + tr("high"));
            if (parts.empty()) parts.push_back(std::to_string(c->objects) + " " + tr("objects"));
            for (size_t i = 0; i < parts.size(); ++i) caption += (i ? " · " : "") + parts[i];
        }
        DiagramStep step = ids.empty() ? DiagramStep{} : diagramStepFromDocument(doc, ids, title, caption);
        step.title = title, step.caption = caption;
        step.number = oi + 1;
        step.legend = false;
        for (DiagramObject& d : step.objects)
            if (!mine.count(d.id) && (d.role.empty() || d.role.rfind("program:", 0) == 0)) d.role = "context";
        req.steps.push_back(std::move(step));
    }
    if (ground < 1e299) req.ground = ground;
    int cols = so.columns;
    const int n = int(req.steps.size());
    if (cols <= 0) cols = n <= 4 ? std::max(1, n) : std::clamp(int(std::ceil(std::sqrt(double(n)))), 1, 6);
    req.columns = cols;
    return req;
}

Document::LayerOverride drawingOverride(const Document& doc, const std::string& group, const std::string& option)
{
    Document::LayerOverride ov;
    const Set s = read(doc);
    const int g = s.find(group);
    if (g < 0) return ov;
    const int oi = s.groups[size_t(g)].find(option);
    const auto lw = layerWhere(doc, s);
    for (int i = 0; i < int(lw.size()); ++i) {
        if (lw[size_t(i)].group != g) continue;
        if (lw[size_t(i)].option == oi) ov.show.insert(i);
        else ov.hide.insert(i);
    }
    // 35A levels are drawn as large outlines round everything: left out of the side-by-side tiles.
    for (const Object& o : doc.objects())
        if (arch::kindOf(o) == arch::Kind::Level) ov.hideObjects.insert(o.id);
    return ov;
}

std::string summary(const Document& doc)
{
    const Set s = read(doc);
    if (s.groups.empty()) return tr("No design options.");
    std::string out;
    for (const Group& G : s.groups) {
        if (!out.empty()) out += "\n";
        out += G.name + ":";
        for (size_t i = 0; i < G.options.size(); ++i) {
            const Option& o = G.options[i];
            out += (i ? ", " : " ") + o.name + " (" + (same(o.name, G.primary) ? tr("primary") + ", " : std::string()) +
                   std::to_string(members(doc, G.name, o.name).size()) + ")";
        }
    }
    return out;
}

json::Value setJson(const Document& doc)
{
    const Set s = read(doc);
    json::Value out = json::Value::array();
    for (const Group& G : s.groups) {
        json::Value gv = json::Value::object();
        gv.set("group", json::Value::string(G.name));
        gv.set("primary", json::Value::string(G.primary));
        gv.set("layer", json::Value::string(groupLayerPath(G)));
        json::Value os = json::Value::array();
        for (const Option& o : G.options) {
            json::Value ov = json::Value::object();
            ov.set("name", json::Value::string(o.name));
            ov.set("primary", json::Value::boolean(same(o.name, G.primary)));
            ov.set("layer", json::Value::string(optionLayerPath(G, o)));
            json::Value ids = json::Value::array();
            for (ObjectId id : members(doc, G.name, o.name)) ids.push(json::Value::number(double(id)));
            ov.set("objects", std::move(ids));
            if (!o.note.empty()) ov.set("note", json::Value::string(o.note));
            os.push(std::move(ov));
        }
        gv.set("options", std::move(os));
        out.push(std::move(gv));
    }
    return out;
}

}  // namespace dn::options
