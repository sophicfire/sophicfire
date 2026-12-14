// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 46A: one unit rule for the architecture family of node kinds (Lengths.h).
#include "core/nodes/Lengths.h"

#include <cmath>
#include <map>
#include <mutex>
#include <sstream>

#include "core/Document.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/NodeKinds.h"

namespace dn::nodes {

using namespace kindlib;

namespace {

thread_local const Lengths* t_current = nullptr;

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif
// What each length is for, as the kinds give it (translated where the message is made).
[[maybe_unused]] const char* const kWhatWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "it"),         QT_TRANSLATE_NOOP("DNURBS", "a storey"),     QT_TRANSLATE_NOOP("DNURBS", "a slab"),
    QT_TRANSLATE_NOOP("DNURBS", "cores"),      QT_TRANSLATE_NOOP("DNURBS", "a bay"),        QT_TRANSLATE_NOOP("DNURBS", "a sill"),
    QT_TRANSLATE_NOOP("DNURBS", "a wall"),     QT_TRANSLATE_NOOP("DNURBS", "a balcony"),    QT_TRANSLATE_NOOP("DNURBS", "a canopy"),
    QT_TRANSLATE_NOOP("DNURBS", "a setback"),  QT_TRANSLATE_NOOP("DNURBS", "a parapet"),    QT_TRANSLATE_NOOP("DNURBS", "a road"),
    QT_TRANSLATE_NOOP("DNURBS", "a pavement"), QT_TRANSLATE_NOOP("DNURBS", "a kerb"),       QT_TRANSLATE_NOOP("DNURBS", "a lot"),
    QT_TRANSLATE_NOOP("DNURBS", "a building"), QT_TRANSLATE_NOOP("DNURBS", "a tower"),      QT_TRANSLATE_NOOP("DNURBS", "a terrain"),
    QT_TRANSLATE_NOOP("DNURBS", "a terrain cell"), QT_TRANSLATE_NOOP("DNURBS", "a hill"),   QT_TRANSLATE_NOOP("DNURBS", "a terrace"),
    QT_TRANSLATE_NOOP("DNURBS", "a contour interval"), QT_TRANSLATE_NOOP("DNURBS", "a mast"), QT_TRANSLATE_NOOP("DNURBS", "a pavilion"),
    QT_TRANSLATE_NOOP("DNURBS", "a facade"),   QT_TRANSLATE_NOOP("DNURBS", "a wind height"), QT_TRANSLATE_NOOP("DNURBS", "window spacing"),
    QT_TRANSLATE_NOOP("DNURBS", "a corridor"),
};

struct Rule {
    LengthSpec spec;
    std::vector<std::pair<std::string, double>> oldDefaults;  // inputs whose default became -1: what it was
};

std::mutex& rulesMutex()
{
    static std::mutex m;
    return m;
}
std::map<std::string, Rule>& rules()
{
    static std::map<std::string, Rule> r;
    return r;
}

struct Scope {
    const Lengths* before;
    explicit Scope(const Lengths* l) : before(t_current) { t_current = l; }
    ~Scope() { t_current = before; }
};

std::string numberText(double v)
{
    std::ostringstream s;
    s.precision(10);
    s << v;
    return s.str();
}

// "mm" ... for the typed unit: Metre 0 the model's, 1 metres, 1000 millimetres.
std::string shortUnit(double perMetre)
{
    if (std::fabs(perMetre - 1000) < 1e-9) return "mm";
    if (std::fabs(perMetre - 100) < 1e-9) return "cm";
    if (std::fabs(perMetre - 1) < 1e-9) return "m";
    if (std::fabs(perMetre - 0.001) < 1e-12) return "km";
    if (std::fabs(perMetre - 1 / 0.0254) < 1e-6) return "in";
    if (std::fabs(perMetre - 1 / 0.3048) < 1e-6) return "ft";
    return "units";
}

// The listed attributes of a geometry value scaled (lengths by f, areas by f*f).
Value scaledAttributes(const Value& v, const std::vector<std::pair<std::string, int>>& names, double f)
{
    if (names.empty()) return v;
    const attr::AttrPtr a = attr::attributesOf(v);
    if (!a || a->empty()) return v;
    std::shared_ptr<const attr::Attributes> cur = a;
    bool any = false;
    for (const auto& [name, power] : names) {
        const attr::ColumnPtr c = cur->findPtr(name);
        if (!c || c->type != attr::AType::Number) continue;
        auto copy = std::make_shared<attr::Column>(*c);
        const double k = std::pow(f, power);
        for (double& x : copy->num) x *= k;
        cur = cur->with(copy);
        any = true;
    }
    return any ? attr::withAttributes(v, cur) : v;
}

// A geometry, point or plane value scaled about the world origin, its attributes kept (listed ones scaled too).
Value scaledGeometry(const Value& v, double f, const std::vector<std::pair<std::string, int>>& attrs)
{
    if (v.empty()) return v;
    Value out;
    std::string why;
    const ON_Xform x = ON_Xform::DiagonalTransformation(f);
    if (!transformValue(v, x, out, why)) return v;
    if (geometryOf(v)) {
        if (const attr::AttrPtr a = attr::attributesOf(v); a && !a->empty()) out = attr::withAttributes(out, a);
        out = scaledAttributes(out, attrs, f);
    }
    return out;
}

bool spatial(Type t) { return t == Type::Geometry || t == Type::Point || t == Type::Plane; }

}  // namespace

const Lengths& lengths()
{
    static const Lengths none;
    return t_current ? *t_current : none;
}

std::string lengthUnitWord(double perMetre)
{
    const std::string s = shortUnit(perMetre);
    if (s == "mm") return tr("millimetres");
    if (s == "cm") return tr("centimetres");
    if (s == "m") return tr("metres");
    if (s == "km") return tr("kilometres");
    if (s == "in") return tr("inches");
    if (s == "ft") return tr("feet");
    return tr("units of %1 m", numberText(1 / perMetre));
}

bool usesLengthRule(const std::string& kind)
{
    static const bool made = (nodeKinds(), true);  // the kinds are made (and their rules recorded) on first use
    (void)made;
    std::lock_guard<std::mutex> lock(rulesMutex());
    return rules().count(kind) != 0;
}

void markBefore46A(Node& n)
{
    if (!usesLengthRule(n.kind)) return;
    n.props[kLegacyUnitsProp] = kLegacyUnitsValue;
    std::lock_guard<std::mutex> lock(rulesMutex());
    const auto it = rules().find(n.kind);
    if (it == rules().end()) return;
    for (const auto& [name, old] : it->second.oldDefaults)
        if (!n.values.count(name)) n.values[name] = Data{Value::number(old)};
}

int convertMetreValues(Graph& g, double m)
{
    int changed = 0;
    std::vector<std::pair<NodeId, std::vector<std::string>>> todo;
    for (const Node& n : g.nodes()) {
        const std::string list = n.prop("metres");
        if (list.empty()) continue;
        std::vector<std::string> names;
        std::string cur;
        for (char ch : list + ",") {
            if (ch == ',') {
                while (!cur.empty() && cur.front() == ' ') cur.erase(cur.begin());
                while (!cur.empty() && cur.back() == ' ') cur.pop_back();
                if (!cur.empty()) names.push_back(cur);
                cur.clear();
            } else cur += ch;
        }
        todo.push_back({n.id, names});
    }
    for (const auto& [id, names] : todo) {
        const Node* n = g.node(id);
        if (!n) continue;
        const NodeKind* k = findKind(n->kind);
        if (std::fabs(m - 1) > 1e-12)
            for (const std::string& name : names) {
                const auto it = n->values.find(name);
                if (it == n->values.end()) continue;
                const Port* p = k ? k->input(name) : nullptr;
                Data d;
                for (const Value& v0 : it->second) {
                    Value v = v0;
                    if (v.asText() && p && p->type != Type::Text && p->type != Type::Any)
                        if (auto c = convert(v, p->type)) v = *c;
                    if (const double* x = v.asNumber()) d.push_back(Value::number(*x * m));
                    else if (v.asPoint() || v.asPlane()) d.push_back(scaledGeometry(v, m, {}));
                    else if (const ON_3dVector* w = v.asVector()) d.push_back(Value::vector(*w * m));
                    else d.push_back(v);
                }
                g.setValue(id, name, std::move(d));
                ++changed;
            }
        g.setProp(id, "metres", "", true);
    }
    return changed;
}

void withLengths(NodeKind& k, LengthSpec spec)
{
    Rule rule;
    for (const LengthInput& li : spec.inputs) {
        Port* p = nullptr;
        for (Port& q : k.inputs)
            if (q.name == li.name) p = &q;
        if (!p) continue;
        if (li.metres >= 0 && !p->defaults.empty())
            if (const double* d = p->defaults.front().asNumber(); d && *d != -1) {
                rule.oldDefaults.push_back({li.name, *d});
                p->defaults = num(-1);
            }
    }
    int metreIndex = k.inputIndex("Metre");
    if (metreIndex < 0) {
        k.inputs.push_back(in("Metre", Type::Number, num(0)));
        metreIndex = int(k.inputs.size()) - 1;
    }
    // Which inputs and outputs, by index.
    struct In {
        size_t index;
        LengthInput rule;
    };
    std::vector<In> lens;
    for (const LengthInput& li : spec.inputs) {
        const int i = k.inputIndex(li.name);
        if (i >= 0) lens.push_back({size_t(i), li});
    }
    std::vector<size_t> spaceIn, spaceOut;
    std::vector<std::pair<size_t, int>> numberOut;
    if (spec.mode == LengthMode::WorkInMetres) {
        for (size_t i = 0; i < k.inputs.size(); ++i)
            if (spatial(k.inputs[i].type)) spaceIn.push_back(i);
        for (size_t i = 0; i < k.outputs.size(); ++i)
            if (spatial(k.outputs[i].type)) spaceOut.push_back(i);
        for (const auto& [name, power] : spec.outputs)
            if (const int i = k.outputIndex(name); i >= 0) numberOut.push_back({size_t(i), power});
    }
    rule.spec = spec;
    {
        std::lock_guard<std::mutex> lock(rulesMutex());
        rules()[k.key] = rule;
    }
    const auto run = k.run;
    const LengthMode mode = spec.mode;
    const auto attrs = spec.attributes;
    const size_t mi = size_t(metreIndex);
    k.run = [run, mode, attrs, mi, lens, spaceIn, spaceOut, numberOut](RunArgs& a, std::string& error) {
        Lengths L;
        L.model = a.ctx.model ? ON::UnitScale(ON::LengthUnitSystem::Meters, a.ctx.model->units()) : 1.0;
        if (!(L.model > 0) || !std::isfinite(L.model)) L.model = 1;
        L.legacy = a.node.prop(kLegacyUnitsProp) == kLegacyUnitsValue;
        L.metreInput = mi < a.in.size() ? number(a.in[mi]) : 0;
        if (L.legacy) {
            // As before 46A: nothing converted, built-in sizes as they were.
            Scope scope(&L);
            return run(a, error);
        }
        if (!std::isfinite(L.metreInput) || L.metreInput < 0) return error = tr("Metre is 0 (lengths in the model's units), 1 (typed in metres) or how many typed units make a metre (1000: millimetres)."), false;
        L.metre = L.model;
        L.typed = L.metreInput > 0 ? L.model / L.metreInput : 1;
        Scope scope(&L);
        const bool inMetres = mode != LengthMode::Model;
        const double toMetres = 1 / L.model;
        std::vector<Data> in = a.in;
        const std::string modelWord = lengthUnitWord(L.model);
        const std::string typedUnit = shortUnit(L.metreInput > 0 ? L.metreInput : L.model);
        for (const In& l : lens) {
            Data& d = in[l.index];
            const double f = std::pow(L.typed, l.rule.power);
            for (Value& v : d) {
                double x = 0;
                if (const double* p = v.asNumber()) x = *p;
                else if (const long long* q = v.asInteger()) x = double(*q);
                else continue;
                double model = 0;
                if (x < 0 && l.rule.metres >= 0) model = l.rule.metres * std::pow(L.metre, l.rule.power);
                else model = x * f;
                const double metres = model * std::pow(toMetres, l.rule.power);
                if (l.rule.power == 1 && x > 0 && std::isfinite(metres)) {
                    const char* what = l.rule.what ? l.rule.what : "it";
                    if (l.rule.least > 0 && metres < l.rule.least) {
                        const std::string mean = L.metreInput == 1 ? std::string()
                                                                   : tr(" Did you mean %1 m = %2? (Or set Metre=1 to type metres.)", numberText(x), numberText(x * L.model));
                        error = tr("%1 %2: the model is in %3, so that is %4 %5, too small for %6 (at least %7 m).%8", tr(l.rule.name), numberText(x), modelWord,
                                   numberText(x), typedUnit, tr(what), numberText(l.rule.least), mean);
                        return false;
                    }
                    if (l.rule.most > 0 && metres > l.rule.most) {
                        const std::string mean = std::fabs(L.model - 1000) < 1e-9 || L.metreInput == 1000
                                                     ? std::string()
                                                     : tr(" Did you mean %1 mm = %2?", numberText(x), numberText(x * L.model / 1000));
                        error = tr("%1 %2: the model is in %3, so that is %4 %5, too large for %6 (at most %7 m).%8", tr(l.rule.name), numberText(x), modelWord,
                                   numberText(x), typedUnit, tr(what), numberText(l.rule.most), mean);
                        return false;
                    }
                }
                v = Value::number(inMetres ? metres : model);
            }
        }
        if (mode != LengthMode::WorkInMetres || std::fabs(L.model - 1) < 1e-12) {
            RunArgs b{a.node, in, a.out, a.warnings, a.ctx, a.item, a.items, a.inTrees, a.outTrees, a.inner, a.groups, a.joinRuns, a.previousInner};
            return run(b, error);
        }
        // The whole run in metres.
        for (size_t i : spaceIn)
            for (Value& v : in[i]) v = scaledGeometry(v, toMetres, attrs);
        std::vector<size_t> before(a.out.size());
        for (size_t i = 0; i < a.out.size(); ++i) before[i] = a.out[i].size();
        RunArgs b{a.node, in, a.out, a.warnings, a.ctx, a.item, a.items, a.inTrees, a.outTrees, a.inner, a.groups, a.joinRuns, a.previousInner};
        if (!run(b, error)) return false;
        for (size_t i : spaceOut)
            if (i < a.out.size())
                for (size_t j = before[i]; j < a.out[i].size(); ++j) a.out[i][j] = scaledGeometry(a.out[i][j], L.model, attrs);
        for (const auto& [i, power] : numberOut)
            if (i < a.out.size()) {
                const double f = std::pow(L.model, power);
                for (size_t j = before[i]; j < a.out[i].size(); ++j)
                    if (const double* x = a.out[i][j].asNumber()) a.out[i][j] = Value::number(*x * f);
            }
        return true;
    };
}

}  // namespace dn::nodes
