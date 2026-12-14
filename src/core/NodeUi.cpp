// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72A: a node graph's own window (core/NodeUi.h).
#include "core/NodeUi.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeValue.h"
#include "core/nodes/Player.h"
#include "core/nodes/SpecialInputs.h"

namespace dn::nodeui {

using nodes::Data;
using nodes::Graph;
using nodes::Node;
using nodes::NodeId;
using nodes::NodeKind;
using nodes::Port;
using nodes::Type;
using nodes::Value;

namespace {

const std::vector<std::string> kContainers = {"column", "columns", "tabs", "tab", "group"};
const std::vector<std::string> kControls = {"slider", "number", "dropdown", "toggle", "colour", "file", "pick", "button"};
const std::vector<std::string> kOutputs = {"value", "text", "table", "chart", "view3d"};

bool in(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

// Spaces and underscores alike, case ignored ("Very large" = "very_large").
bool sameWord(const std::string& a, const std::string& b)
{
    auto norm = [](std::string s) {
        s = lower(trim(s));
        for (char& c : s)
            if (c == '_') c = ' ';
        return s;
    };
    return norm(a) == norm(b);
}

std::string numberText(double d, int decimals = -1)
{
    char buf[64];
    if (decimals >= 0) std::snprintf(buf, sizeof buf, "%.*f", std::min(decimals, 12), d);
    else std::snprintf(buf, sizeof buf, "%.12g", d);
    return buf;
}

std::optional<bool> yesNo(const std::string& t)
{
    const std::string l = lower(trim(t));
    if (l == "yes" || l == "y" || l == "true" || l == "on" || l == "1") return true;
    if (l == "no" || l == "n" || l == "false" || l == "off" || l == "0") return false;
    return std::nullopt;
}

double firstNumber(const Data& d)
{
    if (d.empty()) return 0;
    const auto c = nodes::convert(d[0], Type::Number);
    return c && c->asNumber() ? *c->asNumber() : 0;
}

std::string firstText(const Data& d) { return d.empty() ? std::string() : nodes::toText(d[0]); }

// Reading order on the canvas (rows of about a node's height, each left to right), as NodePlayer and 71F ask.
std::vector<const Node*> readingOrder(const Graph& g)
{
    std::vector<const Node*> v;
    for (const Node& n : g.nodes()) v.push_back(&n);
    std::stable_sort(v.begin(), v.end(), [](const Node* a, const Node* b) {
        const long ra = long(a->y / 40), rb = long(b->y / 40);
        return ra != rb ? ra < rb : a->x < b->x;
    });
    return v;
}

bool linked(const Graph& g, NodeId id, const std::string& port) { return g.linkInto(id, port).has_value(); }

bool feedsOthers(const Graph& g, NodeId id)
{
    return std::any_of(g.links().begin(), g.links().end(), [&](const nodes::Link& l) { return l.from == id; });
}

// The kinds whose own value a control sets on their "Value" input.
bool valueKind(const std::string& k) { return k == "number" || k == "integer" || k == "slider" || k == "boolean" || k == "text"; }
// Kinds that are inputs of the graph (never shown as results).
bool inputKind(const std::string& k)
{
    return valueKind(k) || k == nodes::kPickKind || k == "input.valuelist" || k == "input.colour" || k == "input.button";
}

// The input a control sets: its own port, else the node's own value ("Value" of the value kinds; empty for the kinds
// that keep it in a setting: Value List, Colour Swatch, Pick from Model, Button).
std::string inPort(const Graph& g, const Item& it)
{
    if (!it.port.empty()) return it.port;
    const Node* n = g.node(it.node);
    return n && valueKind(n->kind) ? "Value" : std::string();
}

const Port* inputPort(const Graph& g, const Item& it)
{
    const NodeKind* k = g.kindOf(it.node);
    const std::string p = inPort(g, it);
    return k && !p.empty() ? k->input(p) : nullptr;
}

// A port's choices without headings: (value, shown).
std::vector<std::pair<std::string, std::string>> portChoices(const Port& p)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (!p.choices) return out;
    for (const auto& [value, label] : p.choices()) {
        if (value.empty() || label.rfind("## ", 0) == 0) continue;
        if (std::any_of(out.begin(), out.end(), [&](const auto& x) { return x.first == value; })) continue;
        out.push_back({value, label.empty() ? value : label});
    }
    return out;
}

bool numberType(Type t) { return t == Type::Number || t == Type::Integer; }

bool geometryNode(const Graph& g, NodeId id)
{
    const NodeKind* k = g.kindOf(id);
    if (!k) return false;
    for (const Port& p : k->outputs)
        if (p.type == Type::Geometry) return true;
    // Any: geometry when it gave some last time.
    return !g.geometryOf(id).empty();
}

int outputIndex(const Graph& g, const Item& it)
{
    const NodeKind* k = g.kindOf(it.node);
    if (!k) return -1;
    if (!it.port.empty()) return k->outputIndex(it.port);
    for (size_t i = 0; i < k->outputs.size(); ++i)
        if (!k->outputs[i].aside) return int(i);
    return k->outputs.empty() ? -1 : 0;
}

std::string newId(const Layout& l)
{
    int most = 0;
    std::function<void(const Item&)> walk = [&](const Item& it) {
        if (it.id.size() > 1 && it.id[0] == 'u') {
            const std::string rest = it.id.substr(1);
            if (!rest.empty() && std::all_of(rest.begin(), rest.end(), [](char c) { return std::isdigit((unsigned char)c); }))
                most = std::max(most, std::atoi(rest.c_str()));
        }
        for (const Item& c : it.items) walk(c);
    };
    walk(l.root);
    return "u" + std::to_string(most + 1);
}

// Whether `child` may go into `parent`; why not.
bool canHold(const std::string& parent, const std::string& child, std::string* why)
{
    if (!isContainer(parent)) {
        if (why) *why = "a " + parent + " holds no items (only column, columns, tabs, tab and group do)";
        return false;
    }
    if (parent == "tabs" && child != "tab") {
        if (why) *why = "tabs holds only tab items (put the " + child + " into a tab)";
        return false;
    }
    if (child == "tab" && parent != "tabs") {
        if (why) *why = "a tab goes only into tabs";
        return false;
    }
    return true;
}

bool holdsId(const Item& it, const std::string& id)
{
    if (it.id == id) return true;
    for (const Item& c : it.items)
        if (holdsId(c, id)) return true;
    return false;
}

Item* parentIn(Item& at, const std::string& id)
{
    for (Item& c : at.items) {
        if (c.id == id) return &at;
        if (Item* p = parentIn(c, id)) return p;
    }
    return nullptr;
}

Item control(const std::string& type, NodeId node, const std::string& port = {})
{
    Item it;
    it.type = type;
    it.node = node;
    it.port = port;
    return it;
}

bool fileLike(const std::string& name)
{
    const std::string l = lower(name);
    return l.find("file") != std::string::npos || l.find("path") != std::string::npos || name.find("文件") != std::string::npos;
}

}  // namespace

// ---------------------------------------------------------------- types

bool isContainer(const std::string& type) { return in(kContainers, type); }
bool isControl(const std::string& type) { return in(kControls, type); }
bool isOutput(const std::string& type) { return in(kOutputs, type); }
bool knownType(const std::string& type) { return isContainer(type) || isControl(type) || isOutput(type); }
const std::vector<std::string>& allTypes()
{
    static const std::vector<std::string> all = [] {
        std::vector<std::string> v = kContainers;
        v.insert(v.end(), kControls.begin(), kControls.end());
        v.insert(v.end(), kOutputs.begin(), kOutputs.end());
        return v;
    }();
    return all;
}

// ---------------------------------------------------------------- JSON

json::Value toJson(const Item& it)
{
    json::Value o = json::Value::object();
    if (!it.id.empty()) o.set("id", json::Value::string(it.id));
    o.set("type", json::Value::string(it.type));
    if (!it.label.empty()) o.set("label", json::Value::string(it.label));
    if (it.node) o.set("node", json::Value::number(double(it.node)));
    if (!it.port.empty()) o.set("port", json::Value::string(it.port));
    if (!it.nodes.empty()) {
        json::Value a = json::Value::array();
        for (NodeId n : it.nodes) a.push(json::Value::number(double(n)));
        o.set("nodes", a);
    }
    if (!std::isnan(it.min)) o.set("min", json::Value::number(it.min));
    if (!std::isnan(it.max)) o.set("max", json::Value::number(it.max));
    if (!std::isnan(it.step)) o.set("step", json::Value::number(it.step));
    if (it.decimals >= 0) o.set("decimals", json::Value::number(it.decimals));
    if (it.collapsed) o.set("collapsed", json::Value::boolean(true));
    if (!it.action.empty()) o.set("action", json::Value::string(it.action));
    if (!it.filter.empty()) o.set("filter", json::Value::string(it.filter));
    if (it.save) o.set("save", json::Value::boolean(true));
    if (!it.style.empty()) o.set("style", json::Value::string(it.style));
    if (it.height > 0) o.set("height", json::Value::number(it.height));
    if (isContainer(it.type)) {
        json::Value a = json::Value::array();
        for (const Item& c : it.items) a.push(toJson(c));
        o.set("items", a);
    }
    return o;
}

json::Value toJson(const Layout& l)
{
    json::Value o = json::Value::object();
    if (!l.title.empty()) o.set("title", json::Value::string(l.title));
    if (l.width > 0) o.set("width", json::Value::number(l.width));
    if (l.height > 0) o.set("height", json::Value::number(l.height));
    o.set("root", toJson(l.root));
    return o;
}

std::optional<Item> itemFromJson(const json::Value& v, std::string* why)
{
    if (!v.isObject()) {
        if (why) *why = "an item is a JSON object {\"type\": ...}";
        return std::nullopt;
    }
    Item it;
    it.id = v.str("id");
    it.type = lower(v.str("type"));
    if (it.type == "color") it.type = "colour";
    if (it.type == "3d" || it.type == "view") it.type = "view3d";
    if (!knownType(it.type)) {
        std::string all;
        for (const std::string& t : allTypes()) all += (all.empty() ? "" : ", ") + t;
        if (why) *why = "unknown item type \"" + v.str("type") + "\" (types: " + all + ")";
        return std::nullopt;
    }
    it.label = v.str("label");
    if (const auto* n = v.get("node"); n && n->isNumber()) it.node = NodeId(n->n);
    it.port = v.str("port");
    if (const auto* a = v.get("nodes"); a && a->isArray())
        for (const json::Value& x : a->items)
            if (x.isNumber()) it.nodes.push_back(NodeId(x.n));
    auto num = [&](const char* k, double& out) {
        if (const auto* x = v.get(k); x && x->isNumber()) out = x->n;
    };
    num("min", it.min);
    num("max", it.max);
    num("step", it.step);
    if (const auto* x = v.get("decimals"); x && x->isNumber()) it.decimals = int(x->n);
    it.collapsed = v.flag("collapsed", false);
    it.action = lower(v.str("action"));
    it.filter = v.str("filter");
    it.save = v.flag("save", false);
    it.style = lower(v.str("style"));
    if (const auto* x = v.get("height"); x && x->isNumber()) it.height = std::max(0, int(x->n));
    if (const auto* a = v.get("items"); a && a->isArray()) {
        if (!isContainer(it.type)) {
            if (why) *why = "a " + it.type + " holds no items";
            return std::nullopt;
        }
        for (const json::Value& x : a->items) {
            auto c = itemFromJson(x, why);
            if (!c) return std::nullopt;
            if (!canHold(it.type, c->type, why)) return std::nullopt;
            it.items.push_back(std::move(*c));
        }
    }
    if (it.type == "button" && !it.action.empty() && it.action != "press" && it.action != "compute" && it.action != "bake") {
        if (why) *why = "a button's action is press, compute or bake";
        return std::nullopt;
    }
    if (it.type == "chart" && !it.style.empty() && it.style != "bars" && it.style != "line") {
        if (why) *why = "a chart's style is bars or line";
        return std::nullopt;
    }
    return it;
}

std::optional<Layout> layoutFromJson(const json::Value& v, std::string* why)
{
    if (!v.isObject()) {
        if (why) *why = "a layout is a JSON object {\"title\": ..., \"root\": {...}}";
        return std::nullopt;
    }
    Layout l;
    l.title = v.str("title");
    l.width = std::max(0, int(v.num("width", 0)));
    l.height = std::max(0, int(v.num("height", 0)));
    if (const auto* r = v.get("root")) {
        auto it = itemFromJson(*r, why);
        if (!it) return std::nullopt;
        l.root = std::move(*it);
    } else if (const auto* items = v.get("items"); items && items->isArray()) {  // a bare list of items: one column
        json::Value r = json::Value::object();
        r.set("type", json::Value::string("column"));
        r.set("items", *items);
        auto it = itemFromJson(r, why);
        if (!it) return std::nullopt;
        l.root = std::move(*it);
    } else {
        l.root.type = "column";
    }
    if (l.root.type != "column") {  // the root is always a column: anything else goes inside one
        Item root;
        root.type = "column";
        if (l.root.type == "tab") l.root.type = "column";
        root.items.push_back(std::move(l.root));
        l.root = std::move(root);
    }
    normalise(l);
    return l;
}

std::optional<Layout> layoutFromText(const std::string& text, std::string* why)
{
    std::string err;
    const auto v = json::parse(text, &err);
    if (!v) {
        if (why) *why = "not JSON: " + err;
        return std::nullopt;
    }
    return layoutFromJson(*v, why);
}

std::string layoutText(const Layout& l, int indent) { return json::write(toJson(l), indent); }

// ---------------------------------------------------------------- kept in the graph

std::optional<Layout> layoutOf(const Graph& g, std::string* why)
{
    if (g.ui().empty()) return std::nullopt;
    return layoutFromText(g.ui(), why);
}

void setLayout(Graph& g, const Layout* l)
{
    if (!l) {
        g.setUi({});
        return;
    }
    Layout c = *l;
    normalise(c);
    g.setUi(layoutText(c));
}

bool graphTextHasUi(const std::string& graphText)
{
    const auto v = json::parse(graphText);
    const json::Value* ui = v ? v->get("ui") : nullptr;
    return ui && ui->isObject();
}

// ---------------------------------------------------------------- making

std::vector<Item> bindableInputs(const Graph& g)
{
    std::vector<Item> out;
    for (const Node* n : readingOrder(g)) {
        const std::string& k = n->kind;
        if (k == nodes::kPickKind) {
            out.push_back(control("pick", n->id));
            continue;
        }
        if (k == "slider") {
            if (!linked(g, n->id, "Value")) out.push_back(control("slider", n->id));
            continue;
        }
        if (k == "number" || k == "integer") {
            if (!linked(g, n->id, "Value")) out.push_back(control("number", n->id));
            continue;
        }
        if (k == "boolean") {
            if (!linked(g, n->id, "Value")) out.push_back(control("toggle", n->id));
            continue;
        }
        if (k == "text") {
            if (!linked(g, n->id, "Value") && fileLike(n->prop("name"))) out.push_back(control("file", n->id));
            continue;
        }
        if (k == "input.valuelist") {
            out.push_back(control("dropdown", n->id));
            continue;
        }
        if (k == "input.colour") {
            out.push_back(control("colour", n->id));
            continue;
        }
        if (k == "input.button") {
            Item b = control("button", n->id);
            b.action = "press";
            out.push_back(b);
            continue;
        }
        const NodeKind* kind = g.kindOf(n->id);
        if (!kind) continue;
        for (const Port& p : kind->inputs) {
            if (linked(g, n->id, p.name)) continue;
            if (p.choices && !portChoices(p).empty()) out.push_back(control("dropdown", n->id, p.name));
            else if (p.type == Type::Text && fileLike(p.name)) out.push_back(control("file", n->id, p.name));
            else if (p.type == Type::Colour) out.push_back(control("colour", n->id, p.name));
        }
    }
    return out;
}

std::vector<Item> bindableOutputs(const Graph& g)
{
    std::vector<Item> out;
    Item view;
    view.type = "view3d";
    for (NodeId id : nodes::playerOutputs(g))
        if (geometryNode(g, id)) view.nodes.push_back(id);
    if (!view.nodes.empty()) out.push_back(view);
    for (const Node* n : readingOrder(g)) {
        if (inputKind(n->kind) || feedsOthers(g, n->id)) continue;
        const NodeKind* k = g.kindOf(n->id);
        if (!k) continue;
        const nodes::NodeState* st = g.state(n->id);
        for (size_t i = 0; i < k->outputs.size(); ++i) {
            const Port& p = k->outputs[i];
            if (p.aside || p.type == Type::Geometry) continue;
            const Data* d = st && i < st->outputs.size() ? &st->outputs[i] : nullptr;
            if (p.type == Type::Any && d && !d->empty() && d->front().asGeometry()) continue;
            bool numeric = numberType(p.type);
            if (p.type == Type::Any && d && !d->empty()) numeric = nodes::convert(d->front(), Type::Number).has_value() && !d->front().asText();
            Item it;
            it.node = n->id;
            it.port = k->outputs.size() > 1 ? p.name : std::string();
            if (numeric) it.type = d && d->size() > 1 ? "chart" : "value";
            else it.type = d && d->size() > 1 ? "table" : "text";
            out.push_back(it);
        }
    }
    return out;
}

Layout autoLayout(const Graph& g, const std::string& title)
{
    Layout l;
    l.title = title.empty() ? "Node graph" : title;
    l.root.type = "column";
    const std::vector<Item> inputs = bindableInputs(g);
    // The canvas's comment frames as sections.
    std::vector<std::pair<std::string, std::vector<Item>>> sections;
    std::vector<Item> loose;
    for (const Item& it : inputs) {
        const nodes::Group* home = nullptr;
        for (const nodes::Group& gr : g.groups())
            if (!gr.name.empty() && std::find(gr.members.begin(), gr.members.end(), it.node) != gr.members.end()) {
                home = &gr;
                break;
            }
        if (!home) {
            loose.push_back(it);
            continue;
        }
        auto s = std::find_if(sections.begin(), sections.end(), [&](const auto& x) { return x.first == home->name; });
        if (s == sections.end()) sections.push_back({home->name, {it}});
        else s->second.push_back(it);
    }
    Item controls;
    controls.type = "column";
    if (sections.size() >= 3) {
        Item tabs;
        tabs.type = "tabs";
        if (!loose.empty()) sections.insert(sections.begin(), {"Inputs", loose});
        for (auto& [name, items] : sections) {
            Item tab;
            tab.type = "tab";
            tab.label = name;
            tab.items = items;
            tabs.items.push_back(tab);
        }
        controls.items.push_back(tabs);
    } else {
        controls.items = loose;
        for (auto& [name, items] : sections) {
            Item grp;
            grp.type = "group";
            grp.label = name;
            grp.items = items;
            controls.items.push_back(grp);
        }
    }
    const std::vector<Item> outputs = bindableOutputs(g);
    const bool geometry = std::any_of(outputs.begin(), outputs.end(), [](const Item& i) { return i.type == "view3d"; });
    if (geometry) {
        Item bake;
        bake.type = "button";
        bake.action = "bake";  // labelled "Add to model" (labelOf), in the window's language
        controls.items.push_back(bake);
    }
    if (outputs.empty()) {
        l.root.items = controls.items;
    } else {
        Item results;
        results.type = "column";
        results.items = outputs;
        Item cols;
        cols.type = "columns";
        cols.items = {controls, results};
        l.root.items.push_back(cols);
    }
    normalise(l);
    return l;
}

// ---------------------------------------------------------------- editing

void normalise(Layout& l)
{
    if (l.root.type.empty()) l.root.type = "column";
    std::set<std::string> used;
    // Ids given first are kept (the first of two alike); the rest get new ones.
    std::function<void(Item&)> keep = [&](Item& it) {
        if (!it.id.empty() && !used.count(it.id)) used.insert(it.id);
        else it.id.clear();
        for (Item& c : it.items) keep(c);
    };
    keep(l.root);
    std::function<void(Item&)> give = [&](Item& it) {
        if (it.id.empty()) {
            int k = 1;
            while (used.count("u" + std::to_string(k))) ++k;
            it.id = "u" + std::to_string(k);
            used.insert(it.id);
        }
        for (Item& c : it.items) give(c);
    };
    give(l.root);
}

Item* find(Layout& l, const std::string& id)
{
    std::function<Item*(Item&)> walk = [&](Item& it) -> Item* {
        if (it.id == id) return &it;
        for (Item& c : it.items)
            if (Item* f = walk(c)) return f;
        return nullptr;
    };
    return walk(l.root);
}

const Item* find(const Layout& l, const std::string& id) { return find(const_cast<Layout&>(l), id); }

Item* parentOf(Layout& l, const std::string& id) { return parentIn(l.root, id); }

std::string addItem(Layout& l, const std::string& parent, int index, Item item, std::string* why)
{
    Item* p = parent.empty() ? &l.root : find(l, parent);
    if (!p) {
        if (why) *why = "no item " + parent + " in the layout";
        return {};
    }
    if (!knownType(item.type)) {
        if (why) *why = "unknown item type \"" + item.type + "\"";
        return {};
    }
    if (!canHold(p->type, item.type, why)) return {};
    // Ids inside the new item that the layout has already are given new ones.
    std::function<void(Item&)> clearTaken = [&](Item& it) {
        if (!it.id.empty() && find(l, it.id)) it.id.clear();
        for (Item& c : it.items) clearTaken(c);
    };
    clearTaken(item);
    if (item.id.empty()) item.id = newId(l);
    const std::string id = item.id;
    const size_t at = index < 0 || size_t(index) > p->items.size() ? p->items.size() : size_t(index);
    p->items.insert(p->items.begin() + long(at), std::move(item));
    normalise(l);
    return id;
}

bool removeItem(Layout& l, const std::string& id, std::string* why)
{
    Item* p = parentOf(l, id);
    if (!p) {
        if (why) *why = id == l.root.id ? "the root cannot be removed" : "no item " + id + " in the layout";
        return false;
    }
    p->items.erase(std::remove_if(p->items.begin(), p->items.end(), [&](const Item& c) { return c.id == id; }), p->items.end());
    return true;
}

bool moveItem(Layout& l, const std::string& id, const std::string& parent, int index, std::string* why)
{
    Item* from = parentOf(l, id);
    if (!from) {
        if (why) *why = id == l.root.id ? "the root cannot be moved" : "no item " + id + " in the layout";
        return false;
    }
    const Item* moving = find(l, id);
    const std::string target = parent.empty() ? l.root.id : parent;
    if (holdsId(*moving, target)) {
        if (why) *why = "an item cannot go inside itself";
        return false;
    }
    Item* to = find(l, target);
    if (!to) {
        if (why) *why = "no item " + target + " in the layout";
        return false;
    }
    if (!canHold(to->type, moving->type, why)) return false;
    Item taken = *moving;
    const auto pos = std::find_if(from->items.begin(), from->items.end(), [&](const Item& c) { return c.id == id; });
    const long fromAt = long(pos - from->items.begin());
    const bool same = from == to;
    from->items.erase(pos);
    to = find(l, target);  // the erase may have moved it
    size_t at = index < 0 || size_t(index) > to->items.size() ? to->items.size() : size_t(index);
    if (same && index >= 0 && long(index) > fromAt) at = std::min(to->items.size(), at);  // the index as seen before the move
    to->items.insert(to->items.begin() + long(at), std::move(taken));
    return true;
}

bool editItem(Layout& l, const std::string& id, const json::Value& fields, std::string* why)
{
    Item* it = find(l, id);
    if (!it) {
        if (why) *why = "no item " + id + " in the layout";
        return false;
    }
    if (!fields.isObject()) {
        if (why) *why = "the changes are a JSON object {\"label\": ...}";
        return false;
    }
    json::Value o = toJson(*it);
    for (const auto& [key, v] : fields.fields) {
        if (key == "id" || key == "items") continue;
        if (v.isNull()) {  // null takes the field away
            o.fields.erase(std::remove_if(o.fields.begin(), o.fields.end(), [&](const auto& f) { return f.first == key; }), o.fields.end());
            continue;
        }
        o.set(key, v);
    }
    o.fields.erase(std::remove_if(o.fields.begin(), o.fields.end(), [](const auto& f) { return f.first == "items"; }), o.fields.end());
    auto changed = itemFromJson(o, why);
    if (!changed) return false;
    if (isContainer(it->type) != isContainer(changed->type) && !it->items.empty()) {
        if (why) *why = "a container with items cannot become a " + changed->type;
        return false;
    }
    if (const Item* p = parentOf(l, id); p && !canHold(p->type, changed->type, why)) return false;
    for (const Item& c : it->items)
        if (!canHold(changed->type, c.type, why)) return false;
    changed->id = it->id;
    changed->items = std::move(it->items);
    *it = std::move(*changed);
    return true;
}

std::vector<std::string> problems(const Layout& l, const Graph& g)
{
    std::vector<std::string> out;
    std::function<void(const Item&, const Item*)> walk = [&](const Item& it, const Item* parent) {
        const std::string who = it.id + " (" + it.type + ")";
        std::string why;
        if (parent && !canHold(parent->type, it.type, &why)) out.push_back(who + ": " + why);
        if (isControl(it.type) || (isOutput(it.type) && it.type != "view3d")) {
            const bool needsNode = !(it.type == "button" && it.action != "press" && !it.action.empty());
            if (!it.node && needsNode) out.push_back(who + ": bound to no node (\"node\": <id>)");
            const Node* n = it.node ? g.node(it.node) : nullptr;
            if (it.node && !n) out.push_back(who + ": node " + std::to_string(it.node) + " is not in the graph");
            const NodeKind* k = n ? g.kindOf(n->id) : nullptr;
            if (n && k && isControl(it.type)) {
                const std::string p = inPort(g, it);
                const Port* port = p.empty() ? nullptr : k->input(p);
                if (!p.empty() && !port) out.push_back(who + ": node " + std::to_string(n->id) + " (" + k->name + ") has no input " + p);
                if (port && linked(g, n->id, p)) out.push_back(who + ": input " + p + " of node " + std::to_string(n->id) + " is fed by a link, so the control changes nothing");
                const std::string& kk = n->kind;
                bool fits = true;
                if (it.type == "pick") fits = kk == nodes::kPickKind;
                else if (it.type == "dropdown") fits = (p.empty() && kk == "input.valuelist") || (port && !portChoices(*port).empty());
                else if (it.type == "toggle") fits = port && (port->type == Type::Boolean || port->type == Type::Any);
                else if (it.type == "slider" || it.type == "number") fits = port && (numberType(port->type) || port->type == Type::Any);
                else if (it.type == "colour") fits = (p.empty() && kk == "input.colour") || (port && (port->type == Type::Colour || port->type == Type::Text || port->type == Type::Any));
                else if (it.type == "file") fits = port && (port->type == Type::Text || port->type == Type::Any);
                else if (it.type == "button") fits = it.action != "press" && !it.action.empty() ? true : kk == "input.button";
                if (port || p.empty())
                    if (!fits) out.push_back(who + ": cannot set " + (p.empty() ? "node " + std::to_string(n->id) + " (" + k->name + ")" : "input " + p + " of node " + std::to_string(n->id) + " (" + k->name + ")"));
            }
            if (n && k && isOutput(it.type)) {
                if (!it.port.empty() && k->outputIndex(it.port) < 0) out.push_back(who + ": node " + std::to_string(n->id) + " (" + k->name + ") has no output " + it.port);
                if (k->outputs.empty()) out.push_back(who + ": node " + std::to_string(n->id) + " (" + k->name + ") gives nothing");
            }
        }
        if (it.type == "view3d")
            for (NodeId id : it.nodes)
                if (!g.node(id)) out.push_back(who + ": node " + std::to_string(id) + " is not in the graph");
        for (const Item& c : it.items) walk(c, &it);
    };
    walk(l.root, nullptr);
    return out;
}

// ---------------------------------------------------------------- using it

std::string labelOf(const Graph& g, const Item& it)
{
    if (!it.label.empty()) return it.label;
    if (it.type == "button") {
        if (it.action == "bake") return "Add to model";
        if (it.action == "compute") return "Compute";
    }
    if (it.type == "view3d") return "Preview";
    const Node* n = it.node ? g.node(it.node) : nullptr;
    if (!n) return it.type;
    if (isControl(it.type) && !it.port.empty() && !valueKind(n->kind)) return it.port;
    if (isOutput(it.type) && !it.port.empty()) {
        const std::string own = n->prop("name");
        return own.empty() ? it.port : own + " " + it.port;
    }
    return nodes::playerName(g, *n);
}

std::pair<double, double> rangeOf(const Graph& g, const Item& it)
{
    double lo = it.min, hi = it.max;
    const Node* n = g.node(it.node);
    if (n && n->kind == "slider" && it.port.empty()) {
        if (std::isnan(lo)) lo = firstNumber(g.inputData(n->id, "Min"));
        if (std::isnan(hi)) hi = firstNumber(g.inputData(n->id, "Max"));
    }
    const double v = n ? firstNumber(g.inputData(n->id, inPort(g, it))) : 0;
    if (std::isnan(lo)) lo = std::min(0.0, v < 0 ? 2 * v : 0.0);
    if (std::isnan(hi)) hi = std::max({10.0, 2 * std::abs(v), lo + 1});
    if (lo > hi) std::swap(lo, hi);
    return {lo, hi};
}

std::vector<std::string> choicesOf(const Graph& g, const Item& it, int* chosen)
{
    std::vector<std::string> out;
    if (chosen) *chosen = -1;
    const Node* n = g.node(it.node);
    if (!n) return out;
    if (it.port.empty() && n->kind == "input.valuelist") {
        const auto items = nodes::special::readListItems(n->prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
        for (const auto& x : items) out.push_back(x.name);
        const auto sel = nodes::special::readSelection(n->prop("valuelist.selected", "0"), items.size());
        if (chosen && !sel.empty()) *chosen = sel.front();
        return out;
    }
    const Port* p = inputPort(g, it);
    if (!p) return out;
    const auto c = portChoices(*p);
    const std::string now = firstText(g.inputData(n->id, p->name));
    for (size_t i = 0; i < c.size(); ++i) {
        out.push_back(c[i].second);
        if (chosen && c[i].first == now) *chosen = int(i);
    }
    return out;
}

std::string controlValue(const Graph& g, const Item& it)
{
    const Node* n = g.node(it.node);
    if (!n) return {};
    if (it.type == "pick") {
        const size_t k = n->refs.size();
        return std::to_string(k) + (k == 1 ? " object" : " objects");
    }
    if (it.type == "dropdown") {
        int at = -1;
        const auto c = choicesOf(g, it, &at);
        return at >= 0 && size_t(at) < c.size() ? c[size_t(at)] : std::string();
    }
    if (it.type == "colour" && it.port.empty() && n->kind == "input.colour") return n->prop("colour.value", "#2080e0");
    if (it.type == "button") return {};
    const std::string p = inPort(g, it);
    if (p.empty()) return {};
    const Data d = g.inputData(n->id, p);
    if (it.type == "toggle") {
        const auto c = d.empty() ? std::nullopt : nodes::convert(d[0], Type::Boolean);
        return c && c->asBoolean() && *c->asBoolean() ? "Yes" : "No";
    }
    if (it.type == "slider" || it.type == "number") return numberText(firstNumber(d), it.decimals);
    if (it.type == "colour" && !d.empty())
        if (const ON_Color* c = d[0].asColour()) return nodes::colourText(*c);
    return firstText(d);
}

bool setControl(Graph& g, const Item& it, const std::string& valueIn, std::string* why)
{
    const std::string value = trim(valueIn);
    const Node* n = g.node(it.node);
    if (!n) {
        if (why) *why = it.node ? "node " + std::to_string(it.node) + " is not in the graph" : it.id + " is bound to no node";
        return false;
    }
    const NodeId id = n->id;
    if (it.type == "pick") {
        if (n->kind != nodes::kPickKind) {
            if (why) *why = "node " + std::to_string(id) + " is not a Pick from Model";
            return false;
        }
        std::vector<std::string> uuids;
        std::string cur;
        for (char c : value + ";") {
            if (c == ';' || c == ',' || std::isspace((unsigned char)c)) {
                if (!cur.empty()) uuids.push_back(cur);
                cur.clear();
            } else
                cur += c;
        }
        // Objects given, never a query by name or layer the node had.
        for (const char* k : {nodes::kRefName, nodes::kRefLayer, nodes::kRefType}) g.setProp(id, k, "", false);
        return g.setRefs(id, uuids);
    }
    if (it.type == "button") {
        if (why) *why = "a button is pressed, not set";
        return false;
    }
    if (it.type == "dropdown") {
        int chosen = -1;
        const auto shown = choicesOf(g, it, &chosen);
        int at = -1;
        for (size_t i = 0; i < shown.size() && at < 0; ++i)
            if (sameWord(shown[i], value)) at = int(i);
        if (at < 0 && it.port.empty() && n->kind == "input.valuelist") {
            const auto items = nodes::special::readListItems(n->prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
            for (size_t i = 0; i < items.size() && at < 0; ++i)
                if (sameWord(items[i].value, value)) at = int(i);
        }
        const Port* p = it.port.empty() && n->kind == "input.valuelist" ? nullptr : inputPort(g, it);
        std::vector<std::pair<std::string, std::string>> pc;
        if (p) pc = portChoices(*p);
        for (size_t i = 0; i < pc.size() && at < 0; ++i)
            if (sameWord(pc[i].first, value)) at = int(i);
        if (at < 0) {
            std::string all;
            for (const auto& s : shown) all += (all.empty() ? "" : ", ") + s;
            if (why) *why = "\"" + value + "\" is not one of " + all;
            return false;
        }
        if (!p) return g.setProp(id, "valuelist.selected", std::to_string(at));
        return g.setValue(id, p->name, {Value::text(pc[size_t(at)].first)});
    }
    if (it.type == "colour" && it.port.empty() && n->kind == "input.colour") {
        const auto c = nodes::readColour(value);
        if (!c) {
            if (why) *why = "not a colour: " + value + " (write #rrggbb or r,g,b)";
            return false;
        }
        return g.setProp(id, "colour.value", nodes::colourText(*c));
    }
    const Port* p = inputPort(g, it);
    if (!p) {
        if (why) *why = "node " + std::to_string(id) + " has no input " + inPort(g, it) + " to set";
        return false;
    }
    if (it.type == "slider" || it.type == "number") {
        auto d = nodes::readNumber(value);
        if (!d) {
            if (why) *why = "not a number: " + value;
            return false;
        }
        double v = *d;
        if (it.type == "slider") {
            const auto [lo, hi] = rangeOf(g, it);
            v = std::clamp(v, lo, hi);
        }
        if (!std::isnan(it.step) && it.step > 0) {
            const double base = std::isnan(it.min) ? 0 : it.min;
            v = base + std::round((v - base) / it.step) * it.step;
        }
        const bool whole = n->kind == "integer" || p->type == Type::Integer || n->prop("number.type") == "integer";
        if (whole) return g.setValue(id, p->name, {Value::integer(std::llround(v))});
        return g.setValue(id, p->name, {Value::number(v)});
    }
    if (it.type == "toggle") {
        const auto b = yesNo(value);
        if (!b) {
            if (why) *why = "not Yes or No: " + value;
            return false;
        }
        return g.setValue(id, p->name, {Value::boolean(*b)});
    }
    if (it.type == "colour") {
        const auto c = nodes::readColour(value);
        if (!c) {
            if (why) *why = "not a colour: " + value + " (write #rrggbb or r,g,b)";
            return false;
        }
        if (p->type == Type::Colour) return g.setValue(id, p->name, {Value::colour(*c)});
        return g.setValue(id, p->name, {Value::text(nodes::colourText(*c))});
    }
    if (it.type == "file") return g.setValue(id, p->name, {Value::text(value)});
    if (why) *why = "a " + it.type + " is not a control";
    return false;
}

bool press(Graph& g, const Item& it, bool down)
{
    const Node* n = g.node(it.node);
    if (!n || n->kind != "input.button") return false;
    nodes::special::setCounter(nodes::special::liveKey(*n, "button"), down ? 1 : 0);
    g.markDirty(n->id);
    return true;
}

Readout readOutput(const Graph& g, const Item& it)
{
    Readout r;
    if (it.type == "view3d") {
        std::vector<NodeId> ids = it.nodes;
        if (ids.empty())
            for (NodeId id : nodes::playerOutputs(g))
                if (geometryNode(g, id)) ids.push_back(id);
        for (NodeId id : ids) {
            const nodes::NodeState* st = g.state(id);
            if (st && !st->error.empty() && r.error.empty()) r.error = st->error;
            for (const auto& x : g.geometryOf(id)) r.geometry.push_back(x);
        }
        return r;
    }
    const Node* n = g.node(it.node);
    if (!n) {
        r.error = "node " + std::to_string(it.node) + " is not in the graph";
        return r;
    }
    const nodes::NodeState* st = g.state(n->id);
    const int idx = outputIndex(g, it);
    if (idx < 0) {
        r.error = "no output " + it.port;
        return r;
    }
    if (!st || (st->outputs.empty() && st->dirty)) {
        r.error = "not computed yet";
        return r;
    }
    if (!st->error.empty()) r.error = st->error;
    if (size_t(idx) >= st->outputs.size()) return r;
    for (const Value& v : st->outputs[size_t(idx)]) {
        if (const auto c = v.asText() ? std::optional<Value>() : nodes::convert(v, Type::Number); c && c->asNumber()) r.numbers.push_back(*c->asNumber());
        r.texts.push_back(nodes::toText(v));
    }
    if (size_t(idx) < st->trees.size())
        for (const nodes::Branch& b : st->trees[size_t(idx)].branches)
            for (size_t i = 0; i < b.items.size(); ++i) r.rows.push_back({nodes::pathText(b.path), std::to_string(i), nodes::toText(b.items[i])});
    return r;
}

std::string readoutText(const Graph& g, const Item& it)
{
    const Readout r = readOutput(g, it);
    if (it.type == "view3d") return std::to_string(r.geometry.size()) + (r.geometry.size() == 1 ? " object" : " objects") + (r.error.empty() ? "" : " (" + r.error + ")");
    if (!r.error.empty() && r.texts.empty()) return "(" + r.error + ")";
    auto list = [&](const std::vector<std::string>& v) {
        std::string s;
        for (size_t i = 0; i < v.size() && i < 8; ++i) s += (i ? ", " : "") + v[i];
        if (v.size() > 8) s += ", ... (" + std::to_string(v.size()) + ")";
        return s;
    };
    if (it.type == "value") {
        std::vector<std::string> t;
        for (double d : r.numbers) t.push_back(numberText(d, it.decimals));
        return t.empty() ? list(r.texts) : list(t);
    }
    if (it.type == "text") return list(r.texts);
    if (it.type == "table") return std::to_string(r.rows.size()) + (r.rows.size() == 1 ? " row" : " rows");
    if (it.type == "chart") {
        if (r.numbers.empty()) return "no numbers";
        const auto [lo, hi] = std::minmax_element(r.numbers.begin(), r.numbers.end());
        return std::to_string(r.numbers.size()) + " numbers, " + numberText(*lo) + " to " + numberText(*hi);
    }
    return {};
}

std::string describe(const Layout& l, const Graph& g)
{
    std::string out = "title: " + (l.title.empty() ? std::string("(none)") : l.title);
    if (l.width > 0 || l.height > 0) out += "  size: " + std::to_string(l.width) + " x " + std::to_string(l.height);
    out += "\n";
    std::function<void(const Item&, int)> walk = [&](const Item& it, int depth) {
        std::string line(size_t(depth) * 2, ' ');
        line += it.id + " " + it.type;
        const std::string label = labelOf(g, it);
        if (!isContainer(it.type) || !it.label.empty()) line += " \"" + label + "\"";
        if (it.node) line += " node " + std::to_string(it.node) + (it.port.empty() ? "" : "." + it.port);
        if (!it.nodes.empty()) {
            line += " nodes";
            for (NodeId n : it.nodes) line += " " + std::to_string(n);
        }
        if (it.type == "slider" || it.type == "number") {
            const auto [lo, hi] = rangeOf(g, it);
            line += " = " + controlValue(g, it) + " [" + numberText(lo) + ".." + numberText(hi) + "]";
            if (!std::isnan(it.step)) line += " step " + numberText(it.step);
        } else if (it.type == "dropdown") {
            const auto c = choicesOf(g, it);
            std::string all;
            for (const auto& s : c) all += (all.empty() ? "" : "|") + s;
            line += " = " + controlValue(g, it) + " (" + all + ")";
        } else if (isControl(it.type) && it.type != "button") {
            line += " = " + controlValue(g, it);
        } else if (it.type == "button") {
            line += " action " + (it.action.empty() ? std::string("press") : it.action);
        } else if (isOutput(it.type)) {
            line += ": " + readoutText(g, it);
        }
        if (it.type == "group" && it.collapsed) line += " (collapsed)";
        out += line + "\n";
        for (const Item& c : it.items) walk(c, depth + 1);
    };
    walk(l.root, 0);
    return out;
}

// ---------------------------------------------------------------- a tool's panel

nodetools::Values toolValues(const nodetools::NodeTool& t, const Graph& g, bool changedOnly)
{
    using K = nodetools::ToolInput::Kind;
    nodetools::Values out;
    for (const nodetools::ToolInput* o : t.options()) {
        const Node* n = g.node(o->node);
        if (!n) continue;
        std::string v;
        switch (o->kind) {
        case K::Number: v = numberText(firstNumber(g.inputData(n->id, "Value"))); break;
        case K::Integer: v = numberText(double(std::llround(firstNumber(g.inputData(n->id, "Value"))))); break;
        case K::Toggle: {
            const Data d = g.inputData(n->id, "Value");
            const auto c = d.empty() ? std::nullopt : nodes::convert(d[0], Type::Boolean);
            v = c && c->asBoolean() && *c->asBoolean() ? "Yes" : "No";
            break;
        }
        case K::Choice: {
            std::string now;
            if (o->port.empty()) {
                const auto items = nodes::special::readListItems(n->prop("valuelist.items", "Circle=0\nSquare=1\nTriangle=2"));
                const auto sel = nodes::special::readSelection(n->prop("valuelist.selected", "0"), items.size());
                now = std::to_string(sel.empty() ? 0 : sel.front());
            } else if (o->port.rfind("prop:", 0) == 0)  // card 77J: a Graph Mapper's graph type
                now = n->prop(o->port.substr(5));
            else
                now = firstText(g.inputData(n->id, o->port));
            const auto it = std::find(o->values.begin(), o->values.end(), now);
            v = it != o->values.end() ? o->choices[size_t(it - o->values.begin())] : o->def;
            break;
        }
        case K::Text: v = firstText(g.inputData(n->id, "Value")); break;  // card 77J
        case K::Colour: v = n->prop("colour.value", o->def); break;
        case K::Point:
            v = numberText(firstNumber(g.inputData(n->id, "X"))) + "," + numberText(firstNumber(g.inputData(n->id, "Y"))) + "," +
                numberText(firstNumber(g.inputData(n->id, "Z")));
            break;
        default: continue;
        }
        if (o->kind == K::Number || o->kind == K::Integer || o->kind == K::Colour || o->kind == K::Point)
            if (const auto c = nodetools::readValue(*o, v)) v = *c;  // within the option's range; card 77J: colour and point as written
        if (changedOnly && v == o->def) continue;
        out[o->name] = v;
    }
    return out;
}

std::vector<std::vector<std::string>> toolPicks(const nodetools::NodeTool& t, const Graph& g)
{
    std::vector<std::vector<std::string>> out;
    for (const nodetools::ToolInput* in : t.geometryInputs()) {
        const Node* n = g.node(in->node);
        out.push_back(n ? n->refs : std::vector<std::string>{});
    }
    return out;
}

std::string toolLine(const nodetools::NodeTool& t, const Graph& g)
{
    std::string line = t.command;
    const nodetools::Values v = toolValues(t, g);
    for (const nodetools::ToolInput* o : t.options())
        if (const auto it = v.find(o->name); it != v.end()) line += " " + o->name + "=" + it->second;
    return line;
}

}  // namespace dn::nodeui
