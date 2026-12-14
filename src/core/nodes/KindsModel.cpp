// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): nodes that talk to the model. Queries read the model (they run on
// the model's thread and compute again when it changes); the nodes that make or change layers, blocks, objects'
// attributes, views and settings give values that Bake puts into the model as one undo step (ModelContent.h). Added
// with addKindSource; written from the publicly described behaviour of such nodes, in our own words and code.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

#include "core/AnnotationStyles.h"
#include "core/Blocks.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Tr.h"
#include "core/Units.h"
#include "core/nodes/Json.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

using namespace dn::nodes::model;

namespace {

// The nodes' words, for tools/i18n (the editor translates names and ports when it shows them).
[[maybe_unused]] const char* const kModelWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Query Model Layers"), QT_TRANSLATE_NOOP("DNURBS", "Model Layer"), QT_TRANSLATE_NOOP("DNURBS", "Hide Model Layer"),
    QT_TRANSLATE_NOOP("DNURBS", "Query Block Definitions"), QT_TRANSLATE_NOOP("DNURBS", "Block Definition"), QT_TRANSLATE_NOOP("DNURBS", "Block Instance"),
    QT_TRANSLATE_NOOP("DNURBS", "Import Block Definition"), QT_TRANSLATE_NOOP("DNURBS", "Export Block Definition"),
    QT_TRANSLATE_NOOP("DNURBS", "Query Model Objects"), QT_TRANSLATE_NOOP("DNURBS", "Model Object"), QT_TRANSLATE_NOOP("DNURBS", "Display Attributes"),
    QT_TRANSLATE_NOOP("DNURBS", "Display Colour"), QT_TRANSLATE_NOOP("DNURBS", "Print Colour"), QT_TRANSLATE_NOOP("DNURBS", "Print Width"),
    QT_TRANSLATE_NOOP("DNURBS", "Object Linetype"), QT_TRANSLATE_NOOP("DNURBS", "Visibility Attributes"), QT_TRANSLATE_NOOP("DNURBS", "User Text"),
    QT_TRANSLATE_NOOP("DNURBS", "Explode Object"), QT_TRANSLATE_NOOP("DNURBS", "Unit System"), QT_TRANSLATE_NOOP("DNURBS", "Convert Units"),
    QT_TRANSLATE_NOOP("DNURBS", "Query Model Location"), QT_TRANSLATE_NOOP("DNURBS", "Earth Location"), QT_TRANSLATE_NOOP("DNURBS", "Query Named Views"),
    QT_TRANSLATE_NOOP("DNURBS", "Query Layouts"), QT_TRANSLATE_NOOP("DNURBS", "Query Viewports"), QT_TRANSLATE_NOOP("DNURBS", "Model View"),
    QT_TRANSLATE_NOOP("DNURBS", "Model Viewport"), QT_TRANSLATE_NOOP("DNURBS", "Zoom Extents"), QT_TRANSLATE_NOOP("DNURBS", "Equality Filter"),
    QT_TRANSLATE_NOOP("DNURBS", "Greater Than Filter"), QT_TRANSLATE_NOOP("DNURBS", "Less Than Filter"), QT_TRANSLATE_NOOP("DNURBS", "Contains Text Filter"),
    QT_TRANSLATE_NOOP("DNURBS", "Match Text Filter"), QT_TRANSLATE_NOOP("DNURBS", "And Filter"), QT_TRANSLATE_NOOP("DNURBS", "Or Filter"),
    QT_TRANSLATE_NOOP("DNURBS", "Not Filter"), QT_TRANSLATE_NOOP("DNURBS", "Union Filter"), QT_TRANSLATE_NOOP("DNURBS", "Intersection Filter"),
    QT_TRANSLATE_NOOP("DNURBS", "Filter Content"), QT_TRANSLATE_NOOP("DNURBS", "Group Content"), QT_TRANSLATE_NOOP("DNURBS", "Order Content"),
    QT_TRANSLATE_NOOP("DNURBS", "Content Identity"), QT_TRANSLATE_NOOP("DNURBS", "Duplicate Content"), QT_TRANSLATE_NOOP("DNURBS", "Query Directory"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Layers"), QT_TRANSLATE_NOOP("DNURBS", "Colours"), QT_TRANSLATE_NOOP("DNURBS", "Hidden"), QT_TRANSLATE_NOOP("DNURBS", "Locked"),
    QT_TRANSLATE_NOOP("DNURBS", "Layer"), QT_TRANSLATE_NOOP("DNURBS", "Colour"), QT_TRANSLATE_NOOP("DNURBS", "Linetype"), QT_TRANSLATE_NOOP("DNURBS", "Exists"),
    QT_TRANSLATE_NOOP("DNURBS", "Definition"), QT_TRANSLATE_NOOP("DNURBS", "Objects"), QT_TRANSLATE_NOOP("DNURBS", "Base"), QT_TRANSLATE_NOOP("DNURBS", "Description"),
    QT_TRANSLATE_NOOP("DNURBS", "Names"), QT_TRANSLATE_NOOP("DNURBS", "Counts"), QT_TRANSLATE_NOOP("DNURBS", "Instance"), QT_TRANSLATE_NOOP("DNURBS", "File"),
    QT_TRANSLATE_NOOP("DNURBS", "Write"), QT_TRANSLATE_NOOP("DNURBS", "Exported"), QT_TRANSLATE_NOOP("DNURBS", "Group"), QT_TRANSLATE_NOOP("DNURBS", "IDs"),
    QT_TRANSLATE_NOOP("DNURBS", "Object"), QT_TRANSLATE_NOOP("DNURBS", "ID"), QT_TRANSLATE_NOOP("DNURBS", "Display Mode"), QT_TRANSLATE_NOOP("DNURBS", "Source"),
    QT_TRANSLATE_NOOP("DNURBS", "Width"), QT_TRANSLATE_NOOP("DNURBS", "Keys"), QT_TRANSLATE_NOOP("DNURBS", "Values"), QT_TRANSLATE_NOOP("DNURBS", "Meters"),
    QT_TRANSLATE_NOOP("DNURBS", "Model Units"), QT_TRANSLATE_NOOP("DNURBS", "Target"), QT_TRANSLATE_NOOP("DNURBS", "Latitude"), QT_TRANSLATE_NOOP("DNURBS", "Longitude"),
    QT_TRANSLATE_NOOP("DNURBS", "Elevation"), QT_TRANSLATE_NOOP("DNURBS", "North"), QT_TRANSLATE_NOOP("DNURBS", "Anchor"), QT_TRANSLATE_NOOP("DNURBS", "Location"),
    QT_TRANSLATE_NOOP("DNURBS", "Locations"), QT_TRANSLATE_NOOP("DNURBS", "Targets"), QT_TRANSLATE_NOOP("DNURBS", "Perspective"), QT_TRANSLATE_NOOP("DNURBS", "Lens"),
    QT_TRANSLATE_NOOP("DNURBS", "Widths"), QT_TRANSLATE_NOOP("DNURBS", "Heights"), QT_TRANSLATE_NOOP("DNURBS", "View"), QT_TRANSLATE_NOOP("DNURBS", "Viewport"),
    QT_TRANSLATE_NOOP("DNURBS", "Border"), QT_TRANSLATE_NOOP("DNURBS", "Zoom"), QT_TRANSLATE_NOOP("DNURBS", "Done"), QT_TRANSLATE_NOOP("DNURBS", "Apply"),
    QT_TRANSLATE_NOOP("DNURBS", "Key"), QT_TRANSLATE_NOOP("DNURBS", "Equal"), QT_TRANSLATE_NOOP("DNURBS", "Unequal"), QT_TRANSLATE_NOOP("DNURBS", "Greater Than"),
    QT_TRANSLATE_NOOP("DNURBS", "Greater or Equal"), QT_TRANSLATE_NOOP("DNURBS", "Less Than"), QT_TRANSLATE_NOOP("DNURBS", "Less or Equal"),
    QT_TRANSLATE_NOOP("DNURBS", "Case"), QT_TRANSLATE_NOOP("DNURBS", "Filter"), QT_TRANSLATE_NOOP("DNURBS", "Filters"), QT_TRANSLATE_NOOP("DNURBS", "Filter A"),
    QT_TRANSLATE_NOOP("DNURBS", "Filter B"), QT_TRANSLATE_NOOP("DNURBS", "Content"), QT_TRANSLATE_NOOP("DNURBS", "Rejected"), QT_TRANSLATE_NOOP("DNURBS", "Kind"),
    QT_TRANSLATE_NOOP("DNURBS", "Directory"), QT_TRANSLATE_NOOP("DNURBS", "Depth"), QT_TRANSLATE_NOOP("DNURBS", "Directories"), QT_TRANSLATE_NOOP("DNURBS", "Files"),
    QT_TRANSLATE_NOOP("DNURBS", "Print Colours"), QT_TRANSLATE_NOOP("DNURBS", "Set"), QT_TRANSLATE_NOOP("DNURBS", "Name"), QT_TRANSLATE_NOOP("DNURBS", "Type"),
    QT_TRANSLATE_NOOP("DNURBS", "Pattern"),
};

// ---- helpers

bool given(const Data& d) { return !d.empty(); }

NodeKind modelKind(const char* key, const char* name, const char* category = "Model")
{
    NodeKind k = kind(key, name, category);
    k.mainThread = true;  // reads or writes the model, which lives on the window's thread
    return k;
}
// A node that reads the model: on the model's thread, and computed again when the model changes.
NodeKind queryKind(const char* key, const char* name, const char* category = "Model")
{
    NodeKind k = modelKind(key, name, category);
    k.readsModel = true;
    return k;
}
bool needModel(const RunArgs& a, std::string& error)
{
    if (a.ctx.model) return true;
    error = tr("There is no model to read.");
    return false;
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}
std::string uuidText(const ON_UUID& id)
{
    char b[64] = {};
    ON_UuidToString(id, b);
    return std::string("{") + b + "}";
}

std::shared_ptr<ContentObject> newContent(const char* kind, const std::string& name)
{
    auto c = std::make_shared<ContentObject>();
    c->kind = kind;
    c->fields["name"] = name;
    return c;
}

const char* objectType(const ON_Geometry& g)
{
    if (ON_Annotation::Cast(&g) || ON_TextDot::Cast(&g)) return "Annotation";
    if (ON_InstanceRef::Cast(&g)) return "Block";
    if (ON_Hatch::Cast(&g)) return "Hatch";
    static thread_local std::string kindWord;
    kindWord = geometryKind(g);
    return kindWord.c_str();
}

// A value's key (Filter, Group and Order Content): an attribute ("Name", "Layer", "Colour", "Type", "ID" ...) or a user
// text key. Content (layers, blocks ...) answers "Name" and "Kind" and its fields.
Value keyOf(const Value& v, const std::string& key)
{
    std::string k;
    for (char c : key) k += char(std::tolower(static_cast<unsigned char>(c)));
    if (const ContentObject* c = contentOf(v)) {
        if (k == "kind" || k == "type") return Value::text(c->kind);
        return Value::text(c->field(k == "colour" || k == "color" ? "colour" : k));
    }
    const ON_Geometry* g = geometryOf(v);
    if (!g) return k == "type" ? Value::text(typeName(v.type())) : v;
    const Attrs a = attrsOf(*g);
    if (k == "name") return Value::text(a.name.value_or(""));
    if (k == "layer") return Value::text(a.layer.value_or(""));
    if (k == "colour" || k == "color") return Value::text(a.colour ? model::colourText(*a.colour) : "");
    if (k == "linetype") return Value::text(a.linetype.value_or(""));
    if (k == "type" || k == "kind") return Value::text(objectType(*g));
    if (k == "id") return Value::text(a.uuid.value_or(""));
    if (k == "hidden") return Value::boolean(a.hidden.value_or(false));
    if (k == "locked") return Value::boolean(a.locked.value_or(false));
    if (k == "print width") return Value::number(a.printWidth.value_or(0));
    if (k == "print colour" || k == "print color") return Value::text(a.printColour ? model::colourText(*a.printColour) : "");
    if (k == "display mode") return Value::text(a.displayMode.value_or(""));
    if (k == "style") return Value::text(a.style.value_or(""));
    if (a.userText)
        for (const auto& [uk, uv] : *a.userText)
            if (uk == key) return readTyped(uv);
    return Value::text("");
}

// Compares two values for the filters: as numbers when both read as numbers, else as text. -1, 0, 1.
int compareValues(const Value& a, const Value& b)
{
    const auto na = convert(a, Type::Number), nb = convert(b, Type::Number);
    if (na && nb) {
        const double x = *na->asNumber(), y = *nb->asNumber();
        return x < y ? -1 : x > y ? 1 : 0;
    }
    const std::string sa = toText(a), sb = toText(b);
    return sa < sb ? -1 : sa > sb ? 1 : 0;
}

// Filters travel as JSON text: {"op":"eq","key":...,"value":...}, {"op":"and","items":[...]} ...
std::string filterText(const json::Value& f) { return json::write(f); }
json::Value filterOp(const char* op, const std::string& key, const std::string& value, bool caseSensitive = false)
{
    json::Value f = json::Value::object();
    f.set("op", json::Value::string(op));
    f.set("key", json::Value::string(key));
    f.set("value", json::Value::string(value));
    if (caseSensitive) f.set("case", json::Value::boolean(true));
    return f;
}
json::Value filterOf(const std::vector<std::string>& parts, const char* op)
{
    json::Value f = json::Value::object();
    f.set("op", json::Value::string(op));
    json::Value items = json::Value::array();
    for (const std::string& p : parts)
        if (auto v = json::parse(p)) items.push(*v);
    f.set("items", std::move(items));
    return f;
}
std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool passes(const json::Value& f, const Value& v)
{
    const std::string op = f.str("op");
    if (op == "and" || op == "intersection") {
        for (const json::Value& i : f.items.empty() && f.get("items") ? f.get("items")->items : std::vector<json::Value>{})
            if (!passes(i, v)) return false;
        return true;
    }
    if (op == "or" || op == "union") {
        const json::Value* items = f.get("items");
        if (!items) return false;
        for (const json::Value& i : items->items)
            if (passes(i, v)) return true;
        return false;
    }
    if (op == "not") {
        const json::Value* items = f.get("items");
        return !(items && !items->items.empty() && passes(items->items[0], v));
    }
    const Value got = keyOf(v, f.str("key"));
    const Value want = readTyped(f.str("value"));
    const int c = compareValues(got, want);
    if (op == "eq") return c == 0;
    if (op == "ne") return c != 0;
    if (op == "gt") return c > 0;
    if (op == "ge") return c >= 0;
    if (op == "lt") return c < 0;
    if (op == "le") return c <= 0;
    const bool cs = f.flag("case");
    std::string text = toText(got), pattern = f.str("value");
    if (!cs) {
        text = lowered(text);
        pattern = lowered(pattern);
    }
    if (op == "contains") return text.find(pattern) != std::string::npos;
    if (op == "match") return cs ? wildcard(pattern, text) && wildcard(lowered(pattern), lowered(text)) && [&] {
        // wildcard() ignores case; with Case on the letters must also agree where they are written out.
        for (size_t i = 0, j = 0; i < pattern.size() && j < text.size(); ++i, ++j) {
            if (pattern[i] == '*' || pattern[i] == '?') return true;
            if (pattern[i] != text[j]) return false;
        }
        return true;
    }() : wildcard(pattern, text);
    return false;
}

ON::LengthUnitSystem unitsNamed(const std::string& name, bool& ok)
{
    ok = true;
    const std::string n = lowered(name);
    static const std::vector<std::pair<std::vector<std::string>, ON::LengthUnitSystem>> table = {
        {{"mm", "millimeter", "millimeters", "millimetre", "millimetres"}, ON::LengthUnitSystem::Millimeters},
        {{"cm", "centimeter", "centimeters", "centimetre", "centimetres"}, ON::LengthUnitSystem::Centimeters},
        {{"m", "meter", "meters", "metre", "metres"}, ON::LengthUnitSystem::Meters},
        {{"km", "kilometer", "kilometers", "kilometre", "kilometres"}, ON::LengthUnitSystem::Kilometers},
        {{"in", "inch", "inches", "\""}, ON::LengthUnitSystem::Inches},
        {{"ft", "foot", "feet", "'"}, ON::LengthUnitSystem::Feet},
        {{"yd", "yard", "yards"}, ON::LengthUnitSystem::Yards},
        {{"mi", "mile", "miles"}, ON::LengthUnitSystem::Miles},
        {{"um", "micron", "microns", "micrometer", "micrometers"}, ON::LengthUnitSystem::Microns},
        {{"mil", "mils"}, ON::LengthUnitSystem::Mils},
        {{"dm", "decimeter", "decimeters"}, ON::LengthUnitSystem::Decimeters},
    };
    for (const auto& [names, u] : table)
        if (std::find(names.begin(), names.end(), n) != names.end()) return u;
    ok = false;
    return ON::LengthUnitSystem::None;
}

// ---- layers

NodeKind queryLayers()
{
    NodeKind k = queryKind("model.layers", "Query Model Layers");
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Layers", Type::Text), out("Colours", Type::Text), out("Hidden", Type::Boolean), out("Locked", Type::Boolean),
                 out("Linetype", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        const Document& d = *a.ctx.model;
        const std::string pattern = words(a.in[0]);
        for (int i = 0; i < int(d.layers().size()); ++i) {
            const std::string path = layerPath(d, i);
            if (!wildcard(pattern, path) && !wildcard(pattern, d.layers()[size_t(i)].name)) continue;
            const Layer& l = d.layers()[size_t(i)];
            a.out[0].push_back(Value::text(path));
            a.out[1].push_back(Value::text(model::colourText(l.color)));
            a.out[2].push_back(Value::boolean(!l.visible));
            a.out[3].push_back(Value::boolean(l.locked));
            a.out[4].push_back(Value::text(l.linetype >= 0 && l.linetype < int(d.linetypes().size()) ? utf8(d.linetypes()[size_t(l.linetype)].Name())
                                                                                                    : std::string("Continuous")));
        }
        return true;
    };
    return k;
}

NodeKind modelLayer()
{
    NodeKind k = modelKind("model.layer", "Model Layer");
    k.inputs = {in("Layer", Type::Text, text("Layer 01")), maybe(in("Colour", Type::Text)), maybe(in("Hidden", Type::Boolean)),
                maybe(in("Locked", Type::Boolean)), maybe(in("Linetype", Type::Text)), maybe(in("Print Colour", Type::Text)),
                maybe(in("Print Width", Type::Number))};
    k.outputs = {out("Layer", Type::Geometry), out("Name", Type::Text), out("Colour", Type::Text), out("Hidden", Type::Boolean),
                 out("Locked", Type::Boolean), out("Linetype", Type::Text), out("Exists", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("A layer needs a name."), false;
        Layer l;
        bool exists = false;
        std::string lt = "Continuous";
        if (a.ctx.model)
            if (const int i = findLayer(*a.ctx.model, name); i >= 0) {
                l = a.ctx.model->layers()[size_t(i)];
                exists = true;
                if (l.linetype >= 0 && l.linetype < int(a.ctx.model->linetypes().size())) lt = utf8(a.ctx.model->linetypes()[size_t(l.linetype)].Name());
            }
        auto c = newContent("layer", name);
        if (given(a.in[1])) {
            const auto col = model::readColour(words(a.in[1]));
            if (!col) return error = tr("Not a colour: %1 (write #rrggbb or r,g,b).", words(a.in[1])), false;
            l.color = *col;
            c->fields["colour"] = model::colourText(*col);
        }
        if (given(a.in[2])) l.visible = !yes(a.in[2]), c->fields["hidden"] = yes(a.in[2]) ? "1" : "0";
        if (given(a.in[3])) l.locked = yes(a.in[3]), c->fields["locked"] = yes(a.in[3]) ? "1" : "0";
        if (given(a.in[4])) lt = words(a.in[4]), c->fields["linetype"] = lt;
        if (given(a.in[5])) {
            const auto col = model::readColour(words(a.in[5]));
            if (!col) return error = tr("Not a colour: %1 (write #rrggbb or r,g,b).", words(a.in[5])), false;
            c->fields["printcolour"] = model::colourText(*col);
        }
        if (given(a.in[6])) c->fields["printwidth"] = toText(a.in[6][0]);
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::text(name));
        a.out[2].push_back(Value::text(model::colourText(l.color)));
        a.out[3].push_back(Value::boolean(!l.visible));
        a.out[4].push_back(Value::boolean(l.locked));
        a.out[5].push_back(Value::text(lt));
        a.out[6].push_back(Value::boolean(exists));
        if (!exists && c->fields.size() == 1) a.warnings.push_back(tr("Layer %1 is not in the model: Bake makes it.", name));
        return true;
    };
    return k;
}

NodeKind hideLayer()
{
    NodeKind k = kind("model.layer.hide", "Hide Model Layer", "Model");
    k.inputs = {in("Layer", Type::Text, text("Layer 01")), in("Hidden", Type::Boolean, boolean(true))};
    k.outputs = {out("Layer", Type::Geometry), out("Hidden", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("A layer needs a name."), false;
        auto c = newContent("layer", name);
        c->fields["hidden"] = yes(a.in[1]) ? "1" : "0";
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::boolean(yes(a.in[1])));
        return true;
    };
    return k;
}

// ---- blocks

NodeKind queryBlocks()
{
    NodeKind k = queryKind("model.blocks", "Query Block Definitions");
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Counts", Type::Integer), out("Description", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        for (const BlockDefinition& b : a.ctx.model->blocks()) {
            if (!wildcard(words(a.in[0]), b.name)) continue;
            a.out[0].push_back(Value::text(b.name));
            a.out[1].push_back(Value::integer((long long)b.members.size()));
            a.out[2].push_back(Value::text(b.description));
        }
        return true;
    };
    return k;
}

// The members of a model block as values carrying their attributes.
Data blockMembers(const Document& d, const BlockDefinition& b)
{
    Data out;
    for (const BlockMember& m : b.members) {
        if (!m.object.geometry) continue;
        Object o = m.object;
        o.uuid = ON_nil_uuid;
        Value v = objectValue(d, o);
        if (const auto* g = v.asGeometry()) {
            Attrs at = attrsOf(**g);
            at.uuid.reset();
            std::shared_ptr<ON_Geometry> c(static_cast<ON_Geometry*>((*g)->Duplicate()));
            stripAttrs(*c);
            putAttrs(*c, at);
            v = Value::geometry(c);
        }
        out.push_back(v);
    }
    return out;
}

NodeKind blockDefinition()
{
    NodeKind k = modelKind("model.block", "Block Definition");
    k.inputs = {in("Name", Type::Text, text("Block 01")), maybe(whole("Objects", Type::Geometry)), in("Base", Type::Point, point(0, 0, 0)),
                maybe(in("Description", Type::Text))};
    k.outputs = {out("Definition", Type::Geometry), out("Name", Type::Text), out("Objects", Type::Geometry), out("Exists", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("A block definition needs a name."), false;
        const BlockDefinition* old = a.ctx.model ? a.ctx.model->blockNamed(name) : nullptr;
        const Data& objs = a.in[1];
        if (objs.empty()) {
            if (!old) return error = tr("There is no block definition %1 in the model; give it objects to make one.", name), false;
            a.out[1].push_back(Value::text(name));
            for (const Value& m : blockMembers(*a.ctx.model, *old)) a.out[2].push_back(m);
            a.out[3].push_back(Value::boolean(true));
            return true;
        }
        auto c = newContent("block", name);
        ON_UUID id = old ? old->id : ON_nil_uuid;
        if (ON_UuidIsNil(id)) ON_CreateUuid(id);
        c->fields["id"] = uuidText(id);
        const ON_3dPoint base = pointOf(a.in[2]);
        c->fields["base"] = toText(Value::point(base));
        if (given(a.in[3])) c->fields["description"] = words(a.in[3]);
        for (const Value& v : objs)
            if (const auto* g = v.asGeometry(); g && *g && !contentOf(v)) c->members.push_back(*g);
        if (c->members.empty()) return error = tr("Block definition %1 has no objects.", name), false;
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::text(name));
        for (const auto& m : c->members) a.out[2].push_back(Value::geometry(m));
        a.out[3].push_back(Value::boolean(old != nullptr));
        return true;
    };
    return k;
}

NodeKind blockInstance()
{
    NodeKind k = modelKind("model.block.instance", "Block Instance");
    k.inputs = {in("Definition", Type::Any, text("Block 01")), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Scale", Type::Number, num(1))};
    k.outputs = {out("Instance", Type::Geometry), out("Name", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        ON_UUID id = ON_nil_uuid;
        std::string name;
        if (const ContentObject* c = a.in[0].empty() ? nullptr : contentOf(a.in[0][0]); c && c->kind == "block") {
            id = ON_UuidFromString(c->field("id").c_str());
            name = c->field("name");
        } else {
            name = a.in[0].empty() ? std::string() : toText(a.in[0][0]);
            const BlockDefinition* b = a.ctx.model ? a.ctx.model->blockNamed(name) : nullptr;
            if (!b) return error = tr("There is no block definition %1 in the model.", name), false;
            id = b->id;
        }
        const ON_Plane p = planeOf(a.in[1]);
        const double s = number(a.in[2]);
        if (!(s > 0) && !(s < 0)) return error = tr("Scale must not be zero."), false;
        ON_Xform place;
        place.Rotation(ON_Plane::World_xy, p);
        auto ref = std::make_unique<ON_InstanceRef>();
        ref->m_instance_definition_uuid = id;
        ref->m_xform = place * ON_Xform::DiagonalTransformation(s);
        a.out[0].push_back(geometry(std::move(ref)));
        a.out[1].push_back(Value::text(name));
        return true;
    };
    return k;
}

bool readModelFile(const std::string& path, Document& into, std::string& error)
{
    if (path.empty()) return error = tr("Choose a file first."), false;
    std::string why;
    if (!read3dm(into, path, &why)) return error = tr("Cannot read %1: %2", path, why), false;
    return true;
}

NodeKind importBlock()
{
    NodeKind k = modelKind("model.block.import", "Import Block Definition");
    k.inputs = {in("File", Type::Text, text("")), maybe(in("Name", Type::Text)), in("Link", Type::Boolean, boolean(false))};  // card 72H: Link
    k.outputs = {out("Definition", Type::Geometry), out("Name", Type::Text), out("Objects", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string path = words(a.in[0]);
        Document src;
        if (!readModelFile(path, src, error)) return false;
        std::string name = given(a.in[1]) ? words(a.in[1]) : std::filesystem::path(path).stem().string();
        auto c = newContent("block", name);
        ON_UUID id = ON_nil_uuid;
        if (a.ctx.model)
            if (const BlockDefinition* old = a.ctx.model->blockNamed(name)) id = old->id;
        if (ON_UuidIsNil(id)) ON_CreateUuid(id);
        c->fields["id"] = uuidText(id);
        c->fields["description"] = path;
        if (a.in.size() > 2 && yes(a.in[2])) {  // card 72H: a linked block (the model keeps the link to the file)
            c->fields["linked"] = "yes";
            c->fields["linkedFile"] = path;
        }
        // Card 77F: a file in other units comes in at its real size.
        const double inUnits = a.ctx.model ? ON::UnitScale(src.units(), a.ctx.model->units()) : 1;
        for (const Object& o : src.objects())
            if (o.geometry && o.space == ON_nil_uuid) {
                Value v = objectValue(src, o);
                if (inUnits > 0 && std::abs(inUnits - 1) > 1e-12 && v.asGeometry() && *v.asGeometry()) {
                    std::shared_ptr<ON_Geometry> g(static_cast<ON_Geometry*>((*v.asGeometry())->Duplicate()));
                    g->Transform(ON_Xform::DiagonalTransformation(inUnits));
                    v = Value::geometry(g);
                }
                c->members.push_back(*v.asGeometry());
                a.out[2].push_back(v);
            }
        if (c->members.empty()) return error = tr("%1 has no objects.", path), false;
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::text(name));
        return true;
    };
    return k;
}

NodeKind exportBlock()
{
    NodeKind k = modelKind("model.block.export", "Export Block Definition");
    k.inputs = {in("Definition", Type::Any, text("Block 01")), in("File", Type::Text, text("")), in("Write", Type::Boolean, boolean(false))};
    k.outputs = {out("File", Type::Text), out("Exported", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string path = words(a.in[1]);
        a.out[0].push_back(Value::text(path));
        if (!yes(a.in[2])) {
            a.out[1].push_back(Value::boolean(false));
            a.warnings.push_back(tr("Nothing written: switch Write on to write the file."));
            return true;
        }
        if (path.empty() || !std::filesystem::path(path).is_absolute()) return error = tr("Give the whole path of the file to write."), false;
        Document out;
        if (const ContentObject* c = a.in[0].empty() ? nullptr : contentOf(a.in[0][0]); c && c->kind == "block") {
            for (const auto& m : c->members) addWithAttrs(out, *m);
        } else {
            const std::string name = a.in[0].empty() ? std::string() : toText(a.in[0][0]);
            const BlockDefinition* b = a.ctx.model ? a.ctx.model->blockNamed(name) : nullptr;
            if (!b) return error = tr("There is no block definition %1 in the model.", name), false;
            for (const Value& v : blockMembers(*a.ctx.model, *b)) addWithAttrs(out, **v.asGeometry());
        }
        std::string why;
        if (!write3dm(out, path, &why)) return error = tr("Cannot write %1: %2", path, why), false;
        a.out[1].push_back(Value::boolean(true));
        return true;
    };
    return k;
}

// ---- objects

NodeKind queryObjects()
{
    NodeKind k = queryKind("model.objects", "Query Model Objects");
    k.inputs = {in("Name", Type::Text, text("*")), in("Layer", Type::Text, text("*")), in("Type", Type::Text, text("*")),
                in("Group", Type::Text, text("*")), in("Hidden", Type::Boolean, boolean(false)), in("Locked", Type::Boolean, boolean(true))};
    k.outputs = {out("Objects", Type::Geometry), out("Names", Type::Text), out("Layers", Type::Text), out("IDs", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        const Document& d = *a.ctx.model;
        const std::string name = words(a.in[0]), layer = words(a.in[1]), type = words(a.in[2]), group = words(a.in[3]);
        const bool hidden = yes(a.in[4]), locked = yes(a.in[5]);
        for (const Object& o : d.objects()) {
            if (!o.geometry || o.space != ON_nil_uuid) continue;  // page objects (layouts) left out
            if (!hidden && (o.hidden || !d.layerShown(o.layer))) continue;
            if (!locked && (o.locked || d.layerLocked(o.layer))) continue;
            if (!wildcard(name, o.name)) continue;
            const std::string path = layerPath(d, o.layer);
            if (!wildcard(layer, path) && !wildcard(layer, d.layers()[size_t(o.layer)].name)) continue;
            if (!wildcard(type, objectType(*o.geometry))) continue;
            if (group != "*" && !group.empty()) {
                bool any = false;
                for (const GroupRef& g : o.groups) any = any || wildcard(group, g.name);
                if (!any) continue;
            }
            a.out[0].push_back(objectValue(d, o));
            a.out[1].push_back(Value::text(o.name));
            a.out[2].push_back(Value::text(path));
            a.out[3].push_back(Value::text(uuidText(o.uuid)));
        }
        if (a.out[0].empty()) a.warnings.push_back(tr("No objects in the model match."));
        return true;
    };
    return k;
}

std::shared_ptr<ON_Geometry> copyOf(const ON_Geometry& g) { return std::shared_ptr<ON_Geometry>(static_cast<ON_Geometry*>(g.Duplicate())); }

NodeKind modelObject()
{
    NodeKind k = kind("model.object", "Model Object", "Model");
    k.inputs = {in("Object", Type::Geometry), maybe(in("Name", Type::Text)), maybe(in("Layer", Type::Text)), maybe(in("Colour", Type::Text)),
                maybe(in("Linetype", Type::Text)), maybe(in("Hidden", Type::Boolean)), maybe(in("Locked", Type::Boolean))};
    k.outputs = {out("Object", Type::Geometry), out("Name", Type::Text), out("Layer", Type::Text), out("Colour", Type::Text),
                 out("Linetype", Type::Text), out("Hidden", Type::Boolean), out("Locked", Type::Boolean), out("ID", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Model Object takes geometry."), false;
        Attrs at = attrsOf(*g);
        if (given(a.in[1])) at.name = words(a.in[1]);
        if (given(a.in[2])) at.layer = words(a.in[2]);
        if (given(a.in[3])) {
            const auto c = model::readColour(words(a.in[3]));
            if (!c) return error = tr("Not a colour: %1 (write #rrggbb or r,g,b).", words(a.in[3])), false;
            at.colour = *c;
        }
        if (given(a.in[4])) at.linetype = words(a.in[4]);
        if (given(a.in[5])) at.hidden = yes(a.in[5]);
        if (given(a.in[6])) at.locked = yes(a.in[6]);
        auto c = copyOf(*g);
        putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        a.out[1].push_back(Value::text(at.name.value_or("")));
        a.out[2].push_back(Value::text(at.layer.value_or("")));
        a.out[3].push_back(Value::text(at.colour ? model::colourText(*at.colour) : ""));
        a.out[4].push_back(Value::text(at.linetype.value_or("")));
        a.out[5].push_back(Value::boolean(at.hidden.value_or(false)));
        a.out[6].push_back(Value::boolean(at.locked.value_or(false)));
        a.out[7].push_back(Value::text(at.uuid.value_or("")));
        return true;
    };
    return k;
}

// One attribute read and set: Object, the value (optional) → Object, the value, where it comes from (Object or Layer).
enum class Attr { Colour, PrintColour, PrintWidth, Linetype };
NodeKind attrKind(const char* key, const char* name, const char* port, Type t, Attr which)
{
    NodeKind k = kind(key, name, "Model");
    k.inputs = {in("Object", Type::Geometry), maybe(in(port, t))};
    k.outputs = {out("Object", Type::Geometry), out(port, t), out("Source", Type::Text)};
    k.run = [which](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This node takes geometry."), false;
        Attrs at = attrsOf(*g);
        if (given(a.in[1])) {
            if (which == Attr::PrintWidth) at.printWidth = number(a.in[1]);
            else if (which == Attr::Linetype) at.linetype = words(a.in[1]);
            else {
                const auto c = model::readColour(words(a.in[1]));
                if (!c) return error = tr("Not a colour: %1 (write #rrggbb or r,g,b).", words(a.in[1])), false;
                (which == Attr::Colour ? at.colour : at.printColour) = *c;
            }
        }
        auto c = copyOf(*g);
        putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        bool own = false;
        switch (which) {
        case Attr::Colour:
            own = at.colour.has_value();
            a.out[1].push_back(Value::text(own ? model::colourText(*at.colour) : ""));
            break;
        case Attr::PrintColour:
            own = at.printColour.has_value();
            a.out[1].push_back(Value::text(own ? model::colourText(*at.printColour) : ""));
            break;
        case Attr::PrintWidth:
            own = at.printWidth.has_value();
            a.out[1].push_back(Value::number(at.printWidth.value_or(0)));
            break;
        case Attr::Linetype:
            own = at.linetype.has_value();
            a.out[1].push_back(Value::text(at.linetype.value_or("")));
            break;
        }
        a.out[2].push_back(Value::text(own ? "Object" : "Layer"));
        return true;
    };
    return k;
}

NodeKind displayAttributes()
{
    NodeKind k = kind("model.attr.display", "Display Attributes", "Model");
    k.inputs = {in("Object", Type::Geometry), maybe(in("Colour", Type::Text)), maybe(in("Display Mode", Type::Text))};
    k.outputs = {out("Object", Type::Geometry), out("Colour", Type::Text), out("Display Mode", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This node takes geometry."), false;
        Attrs at = attrsOf(*g);
        if (given(a.in[1])) {
            const auto c = model::readColour(words(a.in[1]));
            if (!c) return error = tr("Not a colour: %1 (write #rrggbb or r,g,b).", words(a.in[1])), false;
            at.colour = *c;
        }
        if (given(a.in[2])) at.displayMode = words(a.in[2]);
        auto c = copyOf(*g);
        putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        a.out[1].push_back(Value::text(at.colour ? model::colourText(*at.colour) : ""));
        a.out[2].push_back(Value::text(at.displayMode.value_or("")));
        return true;
    };
    return k;
}

NodeKind visibility()
{
    NodeKind k = kind("model.attr.visibility", "Visibility Attributes", "Model");
    k.inputs = {in("Object", Type::Geometry), maybe(in("Hidden", Type::Boolean)), maybe(in("Locked", Type::Boolean))};
    k.outputs = {out("Object", Type::Geometry), out("Hidden", Type::Boolean), out("Locked", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This node takes geometry."), false;
        Attrs at = attrsOf(*g);
        if (given(a.in[1])) at.hidden = yes(a.in[1]);
        if (given(a.in[2])) at.locked = yes(a.in[2]);
        auto c = copyOf(*g);
        putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        a.out[1].push_back(Value::boolean(at.hidden.value_or(false)));
        a.out[2].push_back(Value::boolean(at.locked.value_or(false)));
        return true;
    };
    return k;
}

NodeKind userText()
{
    NodeKind k = kind("model.usertext", "User Text", "Model");
    k.inputs = {in("Object", Type::Geometry), maybe(whole("Keys", Type::Text)), maybe(whole("Values", Type::Text))};
    k.outputs = {out("Object", Type::Geometry), out("Keys", Type::Text), out("Values", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This node takes geometry."), false;
        Attrs at = attrsOf(*g);
        auto kv = at.userText.value_or(std::vector<std::pair<std::string, std::string>>{});
        const Data &keys = a.in[1], &vals = a.in[2];
        for (size_t i = 0; i < keys.size(); ++i) {
            const std::string key = toText(keys[i]);
            if (key.empty()) continue;
            const bool remove = vals.empty() || (i < vals.size() && toText(vals[i]).empty());
            const std::string val = vals.empty() ? std::string() : toText(vals[std::min(i, vals.size() - 1)]);
            auto it = std::find_if(kv.begin(), kv.end(), [&](const auto& p) { return p.first == key; });
            if (remove && i < vals.size()) {
                if (it != kv.end()) kv.erase(it);
            } else if (!vals.empty()) {
                if (it != kv.end()) it->second = val;
                else kv.emplace_back(key, val);
            }
        }
        at.userText = kv;
        auto c = copyOf(*g);
        putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        for (const auto& [key, val] : kv) {
            a.out[1].push_back(Value::text(key));
            a.out[2].push_back(Value::text(val));
        }
        return true;
    };
    return k;
}

NodeKind explodeObject()
{
    NodeKind k = modelKind("model.explode", "Explode Object");
    k.inputs = {in("Object", Type::Geometry)};
    k.outputs = {out("Objects", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This node takes geometry."), false;
        const Attrs at = attrsOf(*g);
        auto keep = [&](std::unique_ptr<ON_Geometry> piece, bool ownAttrs = false) {
            if (!piece) return;
            if (!ownAttrs) {
                Attrs pa = at;
                pa.uuid.reset();
                putAttrs(*piece, pa);
            }
            a.out[0].push_back(geometry(std::move(piece)));
        };
        if (const auto* ref = ON_InstanceRef::Cast(g)) {
            const BlockDefinition* b = a.ctx.model ? a.ctx.model->block(ref->m_instance_definition_uuid) : nullptr;
            if (!b) return error = tr("The block this instance shows is not in the model."), false;
            for (const Value& m : blockMembers(*a.ctx.model, *b)) {
                std::unique_ptr<ON_Geometry> c(static_cast<ON_Geometry*>((*m.asGeometry())->Duplicate()));
                c->Transform(ref->m_xform);
                keep(std::move(c), true);
            }
            return true;
        }
        if (const auto* pc = ON_PolyCurve::Cast(g)) {
            for (int i = 0; i < pc->Count(); ++i)
                if (const ON_Curve* s = pc->SegmentCurve(i)) keep(std::unique_ptr<ON_Geometry>(s->DuplicateCurve()));
            return true;
        }
        if (const auto* pl = ON_PolylineCurve::Cast(g)) {
            for (int i = 0; i + 1 < pl->PointCount(); ++i) keep(std::make_unique<ON_LineCurve>(pl->m_pline[i], pl->m_pline[i + 1]));
            return true;
        }
        std::shared_ptr<const ON_Brep> hold;
        const ON_Brep* brep = brepOf(a.in[0], hold);
        if (brep && brep->m_F.Count() > 1) {
            for (int i = 0; i < brep->m_F.Count(); ++i) keep(std::unique_ptr<ON_Geometry>(brep->DuplicateFace(i, false)));
            return true;
        }
        if (const auto* m = ON_Mesh::Cast(g)) {
            ON_SimpleArray<ON_Mesh*> parts;
            const int n = m->GetConnectedComponents(false, false, &parts);
            if (n > 1) {
                for (int i = 0; i < parts.Count(); ++i) keep(std::unique_ptr<ON_Geometry>(parts[i]));
                return true;
            }
            for (int i = 0; i < parts.Count(); ++i) delete parts[i];
        }
        a.out[0].push_back(a.in[0][0]);  // nothing to explode: itself
        return true;
    };
    return k;
}

// ---- units and location

NodeKind unitSystem()
{
    NodeKind k = modelKind("model.units", "Unit System");
    k.inputs = {maybe(in("Name", Type::Text))};
    k.outputs = {out("Name", Type::Text), out("Meters", Type::Number), out("Model Units", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON::LengthUnitSystem model = a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters;
        ON::LengthUnitSystem u = model;
        if (given(a.in[0]) && !words(a.in[0]).empty()) {
            bool ok = false;
            u = unitsNamed(words(a.in[0]), ok);
            if (!ok) return error = tr("Unknown unit: %1 (mm, cm, m, km, in, ft, yd, mi ...).", words(a.in[0])), false;
        }
        a.out[0].push_back(Value::text(unitsName(u)));
        a.out[1].push_back(Value::number(ON::UnitScale(u, ON::LengthUnitSystem::Meters)));
        a.out[2].push_back(Value::text(unitsName(model)));
        return true;
    };
    return k;
}

NodeKind convertUnits()
{
    NodeKind k = modelKind("model.convertunits", "Convert Units");
    k.inputs = {in("Data", Type::Any, num(1)), maybe(in("Source", Type::Text)), in("Target", Type::Text, text("m"))};
    k.outputs = {out("Data", Type::Any)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON::LengthUnitSystem model = a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters;
        bool ok = true;
        const ON::LengthUnitSystem from = given(a.in[1]) && !words(a.in[1]).empty() ? unitsNamed(words(a.in[1]), ok) : model;
        if (!ok) return error = tr("Unknown unit: %1 (mm, cm, m, km, in, ft, yd, mi ...).", words(a.in[1])), false;
        const ON::LengthUnitSystem to = words(a.in[2]).empty() ? model : unitsNamed(words(a.in[2]), ok);
        if (!ok) return error = tr("Unknown unit: %1 (mm, cm, m, km, in, ft, yd, mi ...).", words(a.in[2])), false;
        const double f = ON::UnitScale(from, to);
        const Value& v = a.in[0][0];
        if (const double* d = v.asNumber()) a.out[0].push_back(Value::number(*d * f));
        else if (const long long* i = v.asInteger()) a.out[0].push_back(Value::number(double(*i) * f));
        else {
            if (const std::string* t = v.asText()) {
                if (auto n = readNumber(*t)) {
                    a.out[0].push_back(Value::number(*n * f));
                    return true;
                }
            }
            Value r;
            std::string why;
            if (!transformValue(v, ON_Xform::DiagonalTransformation(f), r, why)) return error = why, false;
            a.out[0].push_back(r);
        }
        return true;
    };
    return k;
}

NodeKind queryLocation()
{
    NodeKind k = queryKind("model.location", "Query Model Location");
    k.outputs = {out("Latitude", Type::Number), out("Longitude", Type::Number), out("Elevation", Type::Number), out("North", Type::Number),
                 out("Anchor", Type::Point), out("Set", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        const EarthLocation& e = a.ctx.model->docExtras().location;
        a.out[0].push_back(Value::number(e.latitude));
        a.out[1].push_back(Value::number(e.longitude));
        a.out[2].push_back(Value::number(e.elevation));
        a.out[3].push_back(Value::number(e.north));
        a.out[4].push_back(Value::point(e.modelPoint));
        a.out[5].push_back(Value::boolean(e.set));
        return true;
    };
    return k;
}

NodeKind earthLocation()
{
    NodeKind k = kind("model.location.set", "Earth Location", "Model");
    k.inputs = {in("Latitude", Type::Number, num(0)), in("Longitude", Type::Number, num(0)), in("Elevation", Type::Number, num(0)),
                in("North", Type::Number, num(90)), in("Anchor", Type::Point, point(0, 0, 0))};
    k.outputs = {out("Location", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const double lat = number(a.in[0]), lon = number(a.in[1]);
        if (lat < -90 || lat > 90) return error = tr("Latitude: -90 to 90 degrees."), false;
        if (lon < -180 || lon > 180) return error = tr("Longitude: -180 to 180 degrees."), false;
        auto c = newContent("location", "");
        c->fields["latitude"] = toText(a.in[0][0]);
        c->fields["longitude"] = toText(a.in[1][0]);
        c->fields["elevation"] = toText(a.in[2][0]);
        c->fields["north"] = toText(a.in[3][0]);
        c->fields["anchor"] = toText(Value::point(pointOf(a.in[4])));
        a.out[0].push_back(content(c));
        return true;
    };
    return k;
}

// ---- viewports

ON_3dPoint cameraTarget(const ON_3dmView& v)
{
    return v.m_vp.TargetPoint().IsValid() ? v.m_vp.TargetPoint() : v.m_vp.CameraLocation() + v.m_vp.CameraDirection() * 100.0;
}

NodeKind queryNamedViews()
{
    NodeKind k = queryKind("view.named", "Query Named Views", "Model");
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Locations", Type::Point), out("Targets", Type::Point), out("Perspective", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        for (const NamedView& v : a.ctx.model->namedViews()) {
            if (!wildcard(words(a.in[0]), v.name)) continue;
            a.out[0].push_back(Value::text(v.name));
            a.out[1].push_back(Value::point(v.view.m_vp.CameraLocation()));
            a.out[2].push_back(Value::point(cameraTarget(v.view)));
            a.out[3].push_back(Value::boolean(v.view.m_vp.IsPerspectiveProjection()));
        }
        return true;
    };
    return k;
}

NodeKind queryLayouts()
{
    NodeKind k = queryKind("view.layouts", "Query Layouts", "Model");
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Widths", Type::Number), out("Heights", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        for (const Page& p : a.ctx.model->pages()) {
            if (!wildcard(words(a.in[0]), p.name)) continue;
            a.out[0].push_back(Value::text(p.name));
            a.out[1].push_back(Value::number(p.width));
            a.out[2].push_back(Value::number(p.height));
        }
        return true;
    };
    return k;
}

NodeKind queryViewports()
{
    NodeKind k = queryKind("view.viewports", "Query Viewports", "Model");
    k.inputs = {in("Name", Type::Text, text("*"))};
    k.outputs = {out("Names", Type::Text), out("Locations", Type::Point), out("Targets", Type::Point)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!needModel(a, error)) return false;
        std::set<std::string> seen;
        for (const ON_3dmView& v : a.ctx.model->viewportViews()) {
            const std::string n = utf8(v.m_name);
            if (!wildcard(words(a.in[0]), n)) continue;
            seen.insert(n);
            a.out[0].push_back(Value::text(n));
            a.out[1].push_back(Value::point(v.m_vp.CameraLocation()));
            a.out[2].push_back(Value::point(cameraTarget(v)));
        }
        // Card 77H: without the window (tests, a headless run) the model's four standard views, as a new model has them in
        // the window, so a graph gives the same names in both (it gave none here and four in the app).
        static const std::vector<std::string> kStandard = {"Top", "Perspective", "Front", "Right"};
        const std::vector<std::string> hooked = modelHooks().viewports ? modelHooks().viewports() : kStandard;
        for (const std::string& n : hooked)
            if (!seen.count(n) && wildcard(words(a.in[0]), n)) {
                a.out[0].push_back(Value::text(n));
                a.out[1].push_back(Value::point(ON_3dPoint::UnsetPoint));
                a.out[2].push_back(Value::point(ON_3dPoint::UnsetPoint));
            }
        return true;
    };
    return k;
}

NodeKind modelView()
{
    NodeKind k = modelKind("view.model", "Model View", "Model");
    k.inputs = {in("Name", Type::Text, text("View 01")), maybe(in("Location", Type::Point)), maybe(in("Target", Type::Point)),
                in("Perspective", Type::Boolean, boolean(true)), in("Lens", Type::Number, num(50))};
    k.outputs = {out("View", Type::Geometry), out("Name", Type::Text), out("Location", Type::Point), out("Target", Type::Point)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]);
        if (name.empty()) return error = tr("A named view needs a name."), false;
        if (!given(a.in[1]) || !given(a.in[2])) {
            // Read the model's view of that name.
            const auto& views = a.ctx.model ? a.ctx.model->namedViews() : std::vector<NamedView>{};
            const int i = namedViewIndex(views, name);
            if (i < 0) return error = tr("There is no named view %1 in the model; give Location and Target to make one.", name), false;
            a.out[1].push_back(Value::text(name));
            a.out[2].push_back(Value::point(views[size_t(i)].view.m_vp.CameraLocation()));
            a.out[3].push_back(Value::point(cameraTarget(views[size_t(i)].view)));
            return true;
        }
        const ON_3dPoint eye = pointOf(a.in[1]), target = pointOf(a.in[2]);
        if (eye.DistanceTo(target) <= 0) return error = tr("The view's location and target must differ."), false;
        auto c = newContent("view", name);
        c->fields["location"] = toText(Value::point(eye));
        c->fields["target"] = toText(Value::point(target));
        c->fields["perspective"] = yes(a.in[3]) ? "1" : "0";
        c->fields["lens"] = toText(a.in[4][0]);
        a.out[0].push_back(content(c));
        a.out[1].push_back(Value::text(name));
        a.out[2].push_back(Value::point(eye));
        a.out[3].push_back(Value::point(target));
        return true;
    };
    return k;
}

NodeKind modelViewport()
{
    NodeKind k = modelKind("view.viewport", "Model Viewport", "Model");
    k.inputs = {in("Viewport", Type::Text, text("Perspective")), in("Location", Type::Point, point(-60, -80, 50)), in("Target", Type::Point, point(0, 0, 0)),
                in("Perspective", Type::Boolean, boolean(true)), in("Lens", Type::Number, num(50)), in("Apply", Type::Boolean, boolean(false))};
    k.outputs = {out("Done", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!yes(a.in[5])) {
            a.out[0].push_back(Value::boolean(false));
            return true;
        }
        if (!modelHooks().setView) return error = tr("Only the editor's window can move a viewport."), false;
        if (!modelHooks().setView(words(a.in[0]), pointOf(a.in[1]), pointOf(a.in[2]), yes(a.in[3]), number(a.in[4])))
            return error = tr("There is no viewport %1.", words(a.in[0])), false;
        a.out[0].push_back(Value::boolean(true));
        return true;
    };
    return k;
}

NodeKind zoomExtents()
{
    NodeKind k = modelKind("view.zoom", "Zoom Extents", "Model");
    k.inputs = {maybe(whole("Geometry", Type::Geometry)), maybe(in("Viewport", Type::Text)), in("Border", Type::Number, num(0.1)),
                in("Zoom", Type::Boolean, boolean(false))};
    k.outputs = {out("Done", Type::Boolean)};
    k.run = [](RunArgs& a, std::string& error) {
        if (!yes(a.in[3])) {
            a.out[0].push_back(Value::boolean(false));
            return true;
        }
        if (!modelHooks().zoom) return error = tr("Only the editor's window can zoom a viewport."), false;
        ON_BoundingBox box;
        for (const Value& v : a.in[0])
            if (const ON_Geometry* g = geometryOf(v)) g->GetBoundingBox(box, true);
        if (!modelHooks().zoom(given(a.in[1]) ? words(a.in[1]) : std::string(), box, std::max(0.0, number(a.in[2]))))
            return error = tr("There is no viewport %1.", words(a.in[1])), false;
        a.out[0].push_back(Value::boolean(true));
        return true;
    };
    return k;
}

// ---- content: filters, grouping, ordering

NodeKind compareFilter(const char* key, const char* name, const char* a1, const char* op1, const char* a2, const char* op2)
{
    NodeKind k = kind(key, name, "Model");
    k.inputs = {in("Key", Type::Text, text("Layer")), in("Value", Type::Any, text(""))};
    k.outputs = {out(a1, Type::Text), out(a2, Type::Text)};
    const std::string o1 = op1, o2 = op2;
    k.run = [o1, o2](RunArgs& a, std::string&) {
        const std::string value = a.in[1].empty() ? std::string() : toText(a.in[1][0]);
        a.out[0].push_back(Value::text(filterText(filterOp(o1.c_str(), words(a.in[0]), value))));
        a.out[1].push_back(Value::text(filterText(filterOp(o2.c_str(), words(a.in[0]), value))));
        return true;
    };
    return k;
}

NodeKind textFilter(const char* key, const char* name, const char* op, const char* port)
{
    NodeKind k = kind(key, name, "Model");
    k.inputs = {in("Key", Type::Text, text("Name")), in(port, Type::Text, text("")), in("Case", Type::Boolean, boolean(false))};
    k.outputs = {out("Filter", Type::Text)};
    const std::string o = op;
    k.run = [o](RunArgs& a, std::string&) {
        a.out[0].push_back(Value::text(filterText(filterOp(o.c_str(), words(a.in[0]), words(a.in[1]), yes(a.in[2])))));
        return true;
    };
    return k;
}

NodeKind combineFilter(const char* key, const char* name, const char* op, bool listInput)
{
    NodeKind k = kind(key, name, "Model");
    if (listInput) k.inputs = {whole("Filters", Type::Text)};
    else if (std::string(op) == "not") k.inputs = {in("Filter", Type::Text)};
    else k.inputs = {in("Filter A", Type::Text), in("Filter B", Type::Text)};
    k.outputs = {out("Filter", Type::Text)};
    const std::string o = op;
    k.run = [o, listInput](RunArgs& a, std::string& error) {
        std::vector<std::string> parts;
        if (listInput)
            for (const Value& v : a.in[0]) parts.push_back(toText(v));
        else
            for (const Data& d : a.in) parts.push_back(words(d));
        for (const std::string& p : parts)
            if (!json::parse(p)) return error = tr("Not a filter: %1", p), false;
        a.out[0].push_back(Value::text(filterText(filterOf(parts, o.c_str()))));
        return true;
    };
    return k;
}

NodeKind filterContent()
{
    NodeKind k = kind("content.filter", "Filter Content", "Model");
    k.inputs = {whole("Content", Type::Any), in("Filter", Type::Text)};
    k.outputs = {out("Content", Type::Any), out("Rejected", Type::Any)};
    k.run = [](RunArgs& a, std::string& error) {
        std::string why;
        const auto f = json::parse(words(a.in[1]), &why);
        if (!f || !f->isObject()) return error = tr("Not a filter: %1", words(a.in[1])), false;
        for (const Value& v : a.in[0]) a.out[passes(*f, v) ? 0 : 1].push_back(v);
        return true;
    };
    return k;
}

NodeKind groupContent()
{
    NodeKind k = kind("content.group", "Group Content", "Model");
    k.inputs = {whole("Content", Type::Any), in("Key", Type::Text, text("Layer"))};
    k.outputs = {out("Content", Type::Any), out("Values", Type::Any)};
    k.wholeTree = true;
    k.run = [](RunArgs& a, std::string&) {
        const Data all = (*a.inTrees)[0].flatten();
        const Data keyd = (*a.inTrees)[1].flatten();
        const std::string key = keyd.empty() ? std::string("Layer") : toText(keyd[0]);
        std::vector<std::pair<Value, Data>> groups;
        for (const Value& v : all) {
            const Value kv = keyOf(v, key);
            auto it = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return compareValues(g.first, kv) == 0 && toText(g.first) == toText(kv); });
            if (it == groups.end()) groups.push_back({kv, {v}});
            else it->second.push_back(v);
        }
        Tree content, values;
        for (size_t i = 0; i < groups.size(); ++i) {
            content.branches.push_back({Path{int(i)}, groups[i].second});
            values.branches.push_back({Path{int(i)}, {groups[i].first}});
        }
        (*a.outTrees)[0] = content;
        (*a.outTrees)[1] = values;
        return true;
    };
    return k;
}

NodeKind orderContent()
{
    NodeKind k = kind("content.order", "Order Content", "Model");
    k.inputs = {whole("Content", Type::Any), in("Key", Type::Text, text("Name"))};
    k.outputs = {out("Content", Type::Any), out("Values", Type::Any)};
    k.run = [](RunArgs& a, std::string&) {
        std::vector<std::pair<Value, Value>> items;
        for (const Value& v : a.in[0]) items.push_back({keyOf(v, words(a.in[1])), v});
        std::stable_sort(items.begin(), items.end(), [](const auto& x, const auto& y) { return compareValues(x.first, y.first) < 0; });
        for (const auto& [kv, v] : items) {
            a.out[0].push_back(v);
            a.out[1].push_back(kv);
        }
        return true;
    };
    return k;
}

NodeKind contentIdentity()
{
    NodeKind k = kind("content.identity", "Content Identity", "Model");
    k.inputs = {in("Content", Type::Any)};
    k.outputs = {out("ID", Type::Text), out("Path", Type::Text), out("Kind", Type::Text)};
    k.run = [](RunArgs& a, std::string&) {
        const Value& v = a.in[0][0];
        if (const ContentObject* c = contentOf(v)) {
            a.out[0].push_back(Value::text(c->field("id")));
            a.out[1].push_back(Value::text(c->field("name")));
            a.out[2].push_back(Value::text(c->kind));
            return true;
        }
        a.out[0].push_back(keyOf(v, "ID"));
        a.out[1].push_back(keyOf(v, "Layer"));
        a.out[2].push_back(keyOf(v, "Type"));
        return true;
    };
    return k;
}

NodeKind duplicateContent()
{
    NodeKind k = kind("content.duplicate", "Duplicate Content", "Model");
    k.inputs = {in("Content", Type::Any), maybe(in("Name", Type::Text))};
    k.outputs = {out("Content", Type::Any)};
    k.run = [](RunArgs& a, std::string&) {
        const Value& v = a.in[0][0];
        if (const ContentObject* c = contentOf(v)) {
            auto d = std::make_shared<ContentObject>(*c);
            d->fields.erase("id");
            if (given(a.in[1])) d->fields["name"] = words(a.in[1]);
            a.out[0].push_back(content(d));
            return true;
        }
        const ON_Geometry* g = geometryOf(v);
        if (!g) {
            a.out[0].push_back(v);
            return true;
        }
        auto c = copyOf(*g);
        Attrs at = attrsOf(*c);
        stripAttrs(*c);
        at.uuid.reset();
        if (given(a.in[1])) at.name = words(a.in[1]);
        putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        return true;
    };
    return k;
}

NodeKind queryDirectory()
{
    NodeKind k = kind("content.dir", "Query Directory", "Model");
    k.inputs = {in("Directory", Type::Text, text("")), in("Depth", Type::Integer, integer(0)), in("Name", Type::Text, text("*"))};
    k.outputs = {out("Directory", Type::Text), out("Directories", Type::Text), out("Files", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        namespace fs = std::filesystem;
        const fs::path dir(words(a.in[0]));
        std::error_code ec;
        if (dir.empty() || !fs::is_directory(dir, ec)) return error = tr("No such folder: %1", words(a.in[0])), false;
        a.out[0].push_back(Value::text(dir.string()));
        const long long depth = std::max(0LL, integerOf(a.in[1]));
        std::vector<std::string> dirs, files;
        for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (it.depth() > depth) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->path().filename().string().rfind('.', 0) == 0) {
                if (it->is_directory(ec)) it.disable_recursion_pending();
                continue;
            }
            if (it.depth() == depth && it->is_directory(ec)) it.disable_recursion_pending();
            if (!wildcard(words(a.in[2]), it->path().filename().string())) continue;
            (it->is_directory(ec) ? dirs : files).push_back(it->path().string());
            if (dirs.size() + files.size() > 100000) break;
        }
        std::sort(dirs.begin(), dirs.end());
        std::sort(files.begin(), files.end());
        for (const auto& d : dirs) a.out[1].push_back(Value::text(d));
        for (const auto& f : files) a.out[2].push_back(Value::text(f));
        return true;
    };
    return k;
}

std::vector<NodeKind> modelKinds()
{
    std::vector<NodeKind> ks = {queryLayers(), modelLayer(), hideLayer(), queryBlocks(), blockDefinition(), blockInstance(), importBlock(),
                                exportBlock(), queryObjects(), modelObject(), displayAttributes(),
                                attrKind("model.attr.colour", "Display Colour", "Colour", Type::Text, Attr::Colour),
                                attrKind("model.attr.printcolour", "Print Colour", "Colour", Type::Text, Attr::PrintColour),
                                attrKind("model.attr.printwidth", "Print Width", "Width", Type::Number, Attr::PrintWidth),
                                attrKind("model.attr.linetype", "Object Linetype", "Linetype", Type::Text, Attr::Linetype), visibility(), userText(),
                                explodeObject(), unitSystem(), convertUnits(), queryLocation(), earthLocation(), queryNamedViews(), queryLayouts(),
                                queryViewports(), modelView(), modelViewport(), zoomExtents(),
                                compareFilter("content.filter.eq", "Equality Filter", "Equal", "eq", "Unequal", "ne"),
                                compareFilter("content.filter.gt", "Greater Than Filter", "Greater Than", "gt", "Greater or Equal", "ge"),
                                compareFilter("content.filter.lt", "Less Than Filter", "Less Than", "lt", "Less or Equal", "le"),
                                textFilter("content.filter.contains", "Contains Text Filter", "contains", "Text"),
                                textFilter("content.filter.match", "Match Text Filter", "match", "Pattern"),
                                combineFilter("content.filter.and", "And Filter", "and", false), combineFilter("content.filter.or", "Or Filter", "or", false),
                                combineFilter("content.filter.not", "Not Filter", "not", false),
                                combineFilter("content.filter.union", "Union Filter", "union", true),
                                combineFilter("content.filter.intersection", "Intersection Filter", "intersection", true), filterContent(), groupContent(),
                                orderContent(), contentIdentity(), duplicateContent(), queryDirectory()};
    return ks;
}

const bool kDescribed = [] {
    const std::pair<const char*, const char*> d[] = {
        {"model.layers", QT_TRANSLATE_NOOP("DNURBS", "The model's layers matching a name (* and ? allowed), with their colour, on, lock and linetype")},
        {"model.layer", QT_TRANSLATE_NOOP("DNURBS", "Reads a layer of the model; the inputs given change it (or make it) when baked")},
        {"model.layer.hide", QT_TRANSLATE_NOOP("DNURBS", "Turns a layer off (or on) in the model when baked")},
        {"model.blocks", QT_TRANSLATE_NOOP("DNURBS", "The model's block definitions matching a name, with how many objects each holds")},
        {"model.block", QT_TRANSLATE_NOOP("DNURBS", "Reads a block definition's objects, or makes one from objects when baked")},
        {"model.block.instance", QT_TRANSLATE_NOOP("DNURBS", "An instance of a block definition placed on a plane at a scale")},
        {"model.block.import", QT_TRANSLATE_NOOP("DNURBS", "A 3dm file's objects as a block definition (made in the model when baked); Link keeps it linked to the file")},
        {"model.block.export", QT_TRANSLATE_NOOP("DNURBS", "Writes a block definition's objects to a 3dm file when Write is on")},
        {"model.objects", QT_TRANSLATE_NOOP("DNURBS", "The model's objects by name, layer, type and group, carrying their attributes")},
        {"model.object", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets an object's name, layer, colour, linetype, hidden and locked")},
        {"model.attr.display", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets an object's display colour and display mode")},
        {"model.attr.colour", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets an object's display colour (empty: its layer's)")},
        {"model.attr.printcolour", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets an object's print colour (empty: its layer's)")},
        {"model.attr.printwidth", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets an object's print width in millimetres (0: its layer's)")},
        {"model.attr.linetype", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets an object's linetype (empty: its layer's)")},
        {"model.attr.visibility", QT_TRANSLATE_NOOP("DNURBS", "Reads and sets whether an object is hidden or locked")},
        {"model.usertext", QT_TRANSLATE_NOOP("DNURBS", "Reads an object's user text; keys with values set them, keys with empty values remove them")},
        {"model.explode", QT_TRANSLATE_NOOP("DNURBS", "Splits an object into its parts: segments, faces, mesh pieces, a block's objects")},
        {"model.units", QT_TRANSLATE_NOOP("DNURBS", "A unit by name (empty: the model's) and how many metres it is")},
        {"model.convertunits", QT_TRANSLATE_NOOP("DNURBS", "Numbers, points and geometry from one unit to another")},
        {"model.location", QT_TRANSLATE_NOOP("DNURBS", "Where on earth the model is: latitude, longitude, elevation, north")},
        {"model.location.set", QT_TRANSLATE_NOOP("DNURBS", "Sets where on earth the model is when baked")},
        {"view.named", QT_TRANSLATE_NOOP("DNURBS", "The model's named views with their camera and target")},
        {"view.layouts", QT_TRANSLATE_NOOP("DNURBS", "The model's page layouts and their paper sizes")},
        {"view.viewports", QT_TRANSLATE_NOOP("DNURBS", "The model's viewports with their camera and target")},
        {"view.model", QT_TRANSLATE_NOOP("DNURBS", "Reads a named view, or saves one from a camera and target when baked")},
        {"view.viewport", QT_TRANSLATE_NOOP("DNURBS", "Puts a viewport's camera at a place looking at a target when Apply is on")},
        {"view.zoom", QT_TRANSLATE_NOOP("DNURBS", "Zooms a viewport to geometry (or everything) when Zoom is on")},
        {"content.filter.eq", QT_TRANSLATE_NOOP("DNURBS", "A filter: a key (Name, Layer, Colour, Type, ID or user text) equal to a value, or not")},
        {"content.filter.gt", QT_TRANSLATE_NOOP("DNURBS", "A filter: a key greater than a value (numbers by size, else by text)")},
        {"content.filter.lt", QT_TRANSLATE_NOOP("DNURBS", "A filter: a key less than a value (numbers by size, else by text)")},
        {"content.filter.contains", QT_TRANSLATE_NOOP("DNURBS", "A filter: a key's text containing some text")},
        {"content.filter.match", QT_TRANSLATE_NOOP("DNURBS", "A filter: a key's text matching a pattern with * and ?")},
        {"content.filter.and", QT_TRANSLATE_NOOP("DNURBS", "A filter passing what both filters pass")},
        {"content.filter.or", QT_TRANSLATE_NOOP("DNURBS", "A filter passing what either filter passes")},
        {"content.filter.not", QT_TRANSLATE_NOOP("DNURBS", "A filter passing what the filter rejects")},
        {"content.filter.union", QT_TRANSLATE_NOOP("DNURBS", "A filter passing what any of the filters passes")},
        {"content.filter.intersection", QT_TRANSLATE_NOOP("DNURBS", "A filter passing what all of the filters pass")},
        {"content.filter", QT_TRANSLATE_NOOP("DNURBS", "Splits objects or content into what a filter passes and what it rejects")},
        {"content.group", QT_TRANSLATE_NOOP("DNURBS", "Objects or content in one branch per value of a key")},
        {"content.order", QT_TRANSLATE_NOOP("DNURBS", "Objects or content sorted by a key")},
        {"content.identity", QT_TRANSLATE_NOOP("DNURBS", "An object's ID, layer and type, or a definition's name and kind")},
        {"content.duplicate", QT_TRANSLATE_NOOP("DNURBS", "A copy of an object or definition without its ID, optionally renamed")},
        {"content.dir", QT_TRANSLATE_NOOP("DNURBS", "The folders and files in a folder, down to a depth, matching a name")},
    };
    for (const auto& [key, text] : d) addKindDescription(key, text);
    return true;
}();

[[maybe_unused]] const bool kModelAdded = addKindSource([] { return modelKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
