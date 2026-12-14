// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The basic node kinds (docs/commands/nodes.md, 节点).
#include "core/nodes/NodeKinds.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

#include "core/Document.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Expression.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"  // card 37A
#include "core/nodes/ModelRefs.h"     // card 37A

namespace dn::nodes {

const Port* NodeKind::input(const std::string& n) const
{
    const int i = inputIndex(n);
    return i < 0 ? nullptr : &inputs[size_t(i)];
}
const Port* NodeKind::output(const std::string& n) const
{
    const int i = outputIndex(n);
    return i < 0 ? nullptr : &outputs[size_t(i)];
}
int NodeKind::inputIndex(const std::string& n) const
{
    for (size_t i = 0; i < inputs.size(); ++i)
        if (inputs[i].name == n) return int(i);
    return -1;
}
int NodeKind::outputIndex(const std::string& n) const
{
    for (size_t i = 0; i < outputs.size(); ++i)
        if (outputs[i].name == n) return int(i);
    return -1;
}

long long wrapIndex(long long index, long long size)
{
    if (size <= 0) return -1;
    const long long m = index % size;
    return m < 0 ? m + size : m;
}

namespace {

Port in(const char* name, Type t, Data d = {}, bool whole = false)
{
    Port p;
    p.name = name;
    p.type = t;
    p.defaults = std::move(d);
    p.wholeList = whole;
    return p;
}
Port out(const char* name, Type t)
{
    Port p;
    p.name = name;
    p.type = t;
    return p;
}
Data num(double d) { return {Value::number(d)}; }

double number(const Data& d)
{
    const double* v = d.empty() ? nullptr : d[0].asNumber();
    return v ? *v : 0;
}

NodeKind kind(const char* key, const char* name, const char* category)
{
    NodeKind k;
    k.key = key;
    k.name = name;
    k.category = category;
    return k;
}

// A node that passes its one input on (Number, Integer, Boolean, Text).
NodeKind passThrough(const char* key, const char* name, Type t, Data d)
{
    NodeKind k = kind(key, name, "Params");
    k.inputs = {in("Value", t, std::move(d))};
    k.outputs = {out("Value", t)};
    k.run = [](RunArgs& a, std::string&) {
        a.out[0].push_back(a.in[0][0]);
        return true;
    };
    return k;
}

std::vector<NodeKind> basicKinds()
{
    std::vector<NodeKind> ks;
    {
        // Batch 28 card D: a Number node set to Integer (prop "number.type" = "integer") gives whole numbers; set to a
        // number of decimals ("number.decimals", 0 to 6; none: as typed), its numbers are rounded to them.
        NodeKind k = passThrough("number", "Number", Type::Number, num(0));
        k.run = [](RunArgs& a, std::string&) {
            const Value& v = a.in[0][0];
            const double* d = v.asNumber();
            if (d && a.node.prop("number.type") == "integer") {
                a.out[0].push_back(Value::integer((long long)std::llround(*d)));
            } else if (const std::string places = a.node.prop("number.decimals"); d && !places.empty()) {
                const double f = std::pow(10.0, std::clamp(std::atoi(places.c_str()), 0, 6));
                a.out[0].push_back(Value::number(std::round(*d * f) / f));
            } else {
                a.out[0].push_back(v);
            }
            return true;
        };
        ks.push_back(std::move(k));
    }

    {
        NodeKind k = kind("slider", "Slider", "Params");
        k.inputs = {in("Min", Type::Number, num(0)), in("Max", Type::Number, num(10)), in("Value", Type::Number, num(5))};
        k.outputs = {out("Value", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            double lo = number(a.in[0]), hi = number(a.in[1]);
            if (lo > hi) std::swap(lo, hi);
            double v = number(a.in[2]);
            // Batch 24 card N: rounded to the decimals set on the slider (right-click > Decimals), if any.
            if (const std::string d = a.node.prop("slider.decimals"); !d.empty()) {
                const double f = std::pow(10.0, std::clamp(std::atoi(d.c_str()), 0, 12));
                v = std::round(v * f) / f;
            }
            const double c = std::min(hi, std::max(lo, v));
            if (c != v) a.warnings.push_back(tr("The value is kept between Min and Max."));
            a.out[0].push_back(Value::number(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(passThrough("integer", "Integer", Type::Integer, {Value::integer(0)}));
    ks.push_back(passThrough("boolean", "Boolean", Type::Boolean, {Value::boolean(false)}));
    ks.push_back(passThrough("text", "Text", Type::Text, {Value::text("")}));
    {
        NodeKind k = kind("point", "Point", "Vector");
        k.inputs = {in("X", Type::Number, num(0)), in("Y", Type::Number, num(0)), in("Z", Type::Number, num(0))};
        k.outputs = {out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::point(ON_3dPoint(number(a.in[0]), number(a.in[1]), number(a.in[2]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vector", "Vector", "Vector");
        k.inputs = {in("X", Type::Number, num(0)), in("Y", Type::Number, num(0)), in("Z", Type::Number, num(1))};
        k.outputs = {out("Vector", Type::Vector)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::vector(ON_3dVector(number(a.in[0]), number(a.in[1]), number(a.in[2]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("plane", "Plane", "Vector");
        k.inputs = {in("Origin", Type::Point, {Value::point(ON_3dPoint::Origin)}),
                    in("X Axis", Type::Vector, {Value::vector(ON_3dVector::XAxis)}),
                    in("Y Axis", Type::Vector, {Value::vector(ON_3dVector::YAxis)})};
        k.outputs = {out("Plane", Type::Plane)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p(*a.in[0][0].asPoint(), *a.in[1][0].asVector(), *a.in[2][0].asVector());
            if (!p.IsValid()) {
                error = tr("The axes must not be zero or parallel.");
                return false;
            }
            a.out[0].push_back(Value::plane(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list", "List", "List");
        for (const char* n : {"A", "B", "C", "D", "E", "F"}) k.inputs.push_back(in(n, Type::Any, {}, true));
        k.outputs = {out("List", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            for (const Data& d : a.in) a.out[0].insert(a.out[0].end(), d.begin(), d.end());
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.item", "List Item", "List");
        k.inputs = {in("List", Type::Any, {}, true), in("Index", Type::Integer, {Value::integer(0)})};
        k.outputs = {out("Item", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data& list = a.in[0];
            if (list.empty()) {
                error = tr("The list is empty.");
                return false;
            }
            const long long i = wrapIndex(*a.in[1][0].asInteger(), (long long)list.size());
            a.out[0].push_back(list[size_t(i)]);
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.length", "List Length", "List");
        k.inputs = {in("List", Type::Any, {}, true)};
        k.outputs = {out("Length", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::integer((long long)a.in[0].size()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.range", "Range", "List");
        k.inputs = {in("Start", Type::Number, num(0)), in("End", Type::Number, num(1)), in("Count", Type::Integer, {Value::integer(5)})};
        k.outputs = {out("Range", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = *a.in[2][0].asInteger();
            if (n < 1 || n > 100000) {
                error = tr("Count must be between 1 and 100000.");
                return false;
            }
            const double s = number(a.in[0]), e = number(a.in[1]);
            for (long long i = 0; i < n; ++i) a.out[0].push_back(Value::number(n == 1 ? s : s + (e - s) * double(i) / double(n - 1)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("list.series", "Series", "List");
        k.inputs = {in("Start", Type::Number, num(0)), in("Step", Type::Number, num(1)), in("Count", Type::Integer, {Value::integer(5)})};
        k.outputs = {out("Series", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = *a.in[2][0].asInteger();
            if (n < 0 || n > 100000) {
                error = tr("Count must be between 0 and 100000.");
                return false;
            }
            const double s = number(a.in[0]), d = number(a.in[1]);
            for (long long i = 0; i < n; ++i) a.out[0].push_back(Value::number(s + d * double(i)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("expression", "Expression", "Math");
        k.inputs = {in("Expression", Type::Text, {Value::text("x")})};
        for (const char* n : {"x", "y", "z", "a", "b"}) k.inputs.push_back(in(n, Type::Number, num(0)));
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::map<std::string, double> vars;
            static const char* names[] = {"x", "y", "z", "a", "b"};
            for (int i = 0; i < 5; ++i) vars[names[i]] = number(a.in[size_t(i + 1)]);
            std::string why;
            const auto v = evaluateExpression(*a.in[0][0].asText(), vars, &why);
            if (!v) {
                error = tr("Expression: %1", why);
                return false;
            }
            if (!std::isfinite(*v)) {
                error = tr("The result is not a finite number (division by zero?).");
                return false;
            }
            a.out[0].push_back(Value::number(*v));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Card 37A: the objects referenced by pick, or by name / layer / type (core/nodes/ModelRefs.h); their names, layers
        // and kinds beside them.
        NodeKind k = kind("model.pick", "Pick from Model", "Model");
        k.outputs = {out("Geometry", Type::Geometry), out("Names", Type::Text), out("Layers", Type::Text), out("Types", Type::Text)};
        k.readsModel = true;
        k.run = [](RunArgs& a, std::string& error) {
            if (!a.ctx.model) {
                error = tr("There is no model to pick from.");
                return false;
            }
            int missing = 0;
            for (const Object* o : referencedObjects(a.node, *a.ctx.model, &missing)) {
                // Card 43A: a baked object's attributes (its geometry's user data) come back with it.
                if (attr::AttrPtr at = attr::loadFromGeometry(*o->geometry)) a.out[0].push_back(Value::geometry(attr::withAttributes(o->geometry, std::move(at))));
                else a.out[0].push_back(Value::geometry(o->geometry));
                a.out[1].push_back(Value::text(o->name));
                a.out[2].push_back(Value::text(model::layerPath(*a.ctx.model, o->layer)));
                a.out[3].push_back(Value::text(geometryKind(*o->geometry)));
            }
            if (refsByQuery(a.node)) {
                if (a.out[0].empty()) a.warnings.push_back(tr("No objects in the model match (%1).", summarizeRefs(a.node, *a.ctx.model).by));
            } else if (a.node.refs.empty()) {
                a.warnings.push_back(tr("Nothing referenced yet: select objects in the model, then press R on the canvas (Reference Selected), "
                                        "double-click this node or press Use Selected in the panel on the right."));
            }
            if (missing)
                a.warnings.push_back(tr("%1 of %2 referenced objects were deleted from the model: undo the delete, or right-click the node: "
                                        "Remove Deleted, Use Selected.", missing, int(a.node.refs.size())));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // A reroute point (the canvas): a dot a link bends through; it passes its whole list on unchanged. Category
        // "Canvas" is not one the library or the search lists.
        NodeKind k = kind("reroute", "Reroute", "Canvas");
        k.inputs = {in("In", Type::Any, {}, true)};
        k.inputs[0].optional = true;
        k.outputs = {out("Out", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0] = a.in[0];
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

// Batch 23: the editor computes on a second thread, which looks kinds up while the window may add some (a script
// node's ports): looking up shares the lock, adding takes it alone. (Kinds are never removed; a deque keeps every kind
// where it is when more are added.)
std::shared_mutex& kindsMutex()
{
    static std::shared_mutex m;
    return m;
}

// Batch 22: kinds other files add at start-up (addKindSource), made when the list is first used (never during static
// initialisation, when openNURBS's own constants such as ON_3dVector::XAxis may not be set yet).
std::vector<std::function<std::vector<NodeKind>()>>& kindSources()
{
    static std::vector<std::function<std::vector<NodeKind>()>> s;
    return s;
}
bool& kindsBuilt()
{
    static bool b = false;
    return b;
}

std::deque<NodeKind>& kinds()
{
    static std::deque<NodeKind> k = [] {
        std::deque<NodeKind> d;
        // The basic kinds, then batch 22's (docs/commands/nodes.md, 修正 of card A), each category in library order.
        for (auto* make : {&basicKinds, &kindlib::mathKinds, &kindlib::vectorKinds, &kindlib::listKinds, &kindlib::textKinds,
                           &kindlib::logicKinds, &kindlib::curveKinds, &kindlib::surfaceKinds, &kindlib::transformKinds})
            for (NodeKind& n : make()) d.push_back(std::move(n));
        for (NodeKind& t : treeKinds()) d.push_back(std::move(t));  // batch 22 card C
        // Kinds other files add (batch 22, node player card: the script node, saved user kinds).
        for (const auto& source : kindSources())
            for (NodeKind& x : source()) d.push_back(std::move(x));
        kindlib::addAngleUnits(d);  // card N-C: a Radians switch on the nodes that take degrees
        kindsBuilt() = true;
        return d;
    }();
    return k;
}

}  // namespace

const std::deque<NodeKind>& nodeKinds() { return kinds(); }

namespace {
// Card 40F: every kind by its key (the first with that key, as the list was searched before), made with the list and
// kept with it under kindsMutex(); a deque keeps every kind where it is, so the pointers stay good.
std::unordered_map<std::string, NodeKind*>& kindIndex()
{
    static std::unordered_map<std::string, NodeKind*> index = [] {
        std::unordered_map<std::string, NodeKind*> m;
        for (NodeKind& k : kinds()) m.emplace(k.key, &k);
        return m;
    }();
    return index;
}
}  // namespace

const NodeKind* findKind(const std::string& key)
{
    const auto& index = kindIndex();  // built before the lock (building the list may register)
    std::shared_lock<std::shared_mutex> lock(kindsMutex());
    const auto it = index.find(key);
    return it == index.end() ? nullptr : it->second;
}

void registerKind(NodeKind kind)
{
    auto& index = kindIndex();
    std::deque<NodeKind>& all = kinds();
    std::unique_lock<std::shared_mutex> lock(kindsMutex());
    if (const auto it = index.find(kind.key); it != index.end()) {
        *it->second = std::move(kind);
        return;
    }
    all.push_back(std::move(kind));
    index.emplace(all.back().key, &all.back());
}

namespace {
std::vector<std::pair<std::string, std::function<std::optional<NodeKind>(const Node&)>>>& kindMakers()
{
    static std::vector<std::pair<std::string, std::function<std::optional<NodeKind>(const Node&)>>> m;
    return m;
}
}  // namespace

bool addKindSource(std::function<std::vector<NodeKind>()> source)
{
    if (kindsBuilt())
        for (NodeKind& k : source()) registerKind(std::move(k));
    else kindSources().push_back(std::move(source));
    return true;
}

void registerKindMaker(const std::string& prefix, std::function<std::optional<NodeKind>(const Node&)> make)
{
    kindMakers().emplace_back(prefix, std::move(make));
}

const NodeKind* ensureKind(const Node& node)
{
    if (const NodeKind* k = findKind(node.kind)) return k;
    for (const auto& [prefix, make] : kindMakers())
        if (node.kind.rfind(prefix, 0) == 0)
            if (auto k = make(node)) {
                k->key = node.kind;
                registerKind(std::move(*k));
                return findKind(node.kind);
            }
    return nullptr;
}

const std::vector<std::string>& basicCategories()
{
    static const std::vector<std::string> c = {"Params", "Input", "Import", "Math", "Vector", "Point", "Plane", "Grid", "Field", "List", "Tree", "Sets", "Text", "Time", "Logic", "Curve", "Surface", "Intersect", "Transform", "Morph", "Mesh", "Display", "SubD", "Attributes", "SDF", "Physics", "Model",
                                                  "Annotation", "Panels", "Shapes", "Structure", "Learn", "Data", "Subnet", "Architecture", "Music", "Placing", "Jewelry", "Vehicle", "Garment", "Origami", "Generative"};  // card 72H: Generative; card 72E: Origami; card 68A: Garment; card 67A: Vehicle; card 66B: Jewelry; card 66S-1: Placing; card 64A: Music; card 45A: Architecture; card 43A: Attributes; batch 23: Mesh (A), SubD (F), SDF (E), Physics (B), Panels ... Data (C), Subnet (G); batch 24 J: Intersect; K: Point, Plane, Grid, Field, Morph; L: Sets, Time; M: Display; N: Input, Import, Annotation
    return c;
}

}  // namespace dn::nodes
