// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Shared pieces of the Sketch architectural tools' commands (docs/commands/sketch_1001_*.md): options typed as
// Name=Value (lengths given in millimetres by default and kept in the document's unit, remembered for the next run),
// picking Sketch faces and edges, and a command that picks a face or edge, shows what it would make and makes it on Enter.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SketchPicking.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/ComponentType.h"

namespace dn::s1001cmd {

inline std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
inline bool prefixOf(const std::string& typed, const std::string& name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
inline Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
inline Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
inline Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

// Model units per millimetre.
inline double mmUnit(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units()); }

inline std::string num(double v)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

// Card SK-SIZE: a size rounded down to a round number (1, 1.2, 1.5, 2, 2.5, 3, 4, 5, 6, 8 times a power of ten), the
// same in any unit that is a power of ten of another (25 mm, 0.025 m).
inline double niceSize(double v)
{
    if (!(v > 0) || !std::isfinite(v)) return v;
    const double p = std::pow(10.0, std::floor(std::log10(v)));
    const double m = v / p;
    double best = 1;
    for (double s : {1.0, 1.2, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0})
        if (s <= m * (1 + 1e-9)) best = s;
    return best * p;
}

// ---------------------------------------------------------------- options

class Options {
public:
    enum class Kind { Length, Number, Int, Angle, Choice, Text };
    struct Opt {
        std::string name;
        Kind kind = Kind::Number;
        double value = 0, def = 0;  // a choice's index
        std::vector<std::string> choices;
        bool perPick = false;  // back to its default with every new pick, not remembered (SketchWindow's Left, Right)
        std::string param;     // card 50A: the component type parameter it is (empty: none)
        double libDef = 0;     // the library type's default (a document's own copy of the type may change def)
        std::string text;      // card 50C: a Text option's value (Type: the component type's id)
        // Card SK-SIZE: a size that follows what was picked until the user gives it (typed, clicked or remembered).
        bool autoSize = false;
        bool userSet = false;
    };
    Options& length(const std::string& n, double mm) { return add({n, Kind::Length, mm, mm, {}}); }
    Options& number(const std::string& n, double v) { return add({n, Kind::Number, v, v, {}}); }
    Options& integer(const std::string& n, int v) { return add({n, Kind::Int, double(v), double(v), {}}); }
    Options& angle(const std::string& n, double deg) { return add({n, Kind::Angle, deg, deg, {}}); }
    Options& choice(const std::string& n, std::vector<std::string> cs, int def = 0)
    {
        return add({n, Kind::Choice, double(def), double(def), std::move(cs)});
    }
    Options& yesNo(const std::string& n, bool def) { return choice(n, {"No", "Yes"}, def ? 1 : 0); }
    // Card 50A (docs/commands/components.md): options made from a component type's parameters, in the order given: the
    // parameter frame_width is the option FrameWidth, of its kind (a length, a whole number, an angle, a choice of its
    // words, Yes/No) with the type's default (lengths in millimetres, as ever). begin() takes the document's own copy of
    // the type when it has one; typeValues() gives the options' values back as the type's parameters.
    Options& fromType(const char* typeId, std::initializer_list<const char*> keys)
    {
        m_type = typeId;
        const component::TypePtr t = component::library(typeId);
        for (const char* k : keys) {
            const component::Param* p = t ? t->param(k) : nullptr;
            if (!p) continue;  // (test_components_50a: every Sketch type is whole)
            const std::string n = camelOf(k);
            switch (p->kind) {
            case component::ParamKind::Length: length(n, p->def); break;
            case component::ParamKind::Integer: integer(n, int(p->def)); break;
            case component::ParamKind::Angle: angle(n, p->def); break;
            case component::ParamKind::Number: number(n, p->def); break;
            case component::ParamKind::Choice: choice(n, p->choices, int(p->def)); break;
            case component::ParamKind::Boolean: yesNo(n, p->def != 0); break;
            }
            m_opts.back().param = k;
            m_opts.back().libDef = m_opts.back().def;
        }
        return *this;
    }
    const std::string& typeId() const { return m_type; }
    // Card 50C (docs/commands/batch50_components.md "50C"): a Type option, first in the list: which component type this
    // run makes. Any type with the same recipe as the command's own (a document's duplicate, the Bevel and Step frames,
    // ...), by id or by one of its aliases; remembered like the other options. Choosing one sets the options made from
    // its parameters to its defaults.
    Options& typeOption()
    {
        m_baseType = m_type;
        Opt o{"Type", Kind::Text, 0, 0, {}};
        o.text = m_type;
        m_opts.insert(m_opts.begin(), std::move(o));
        m_typeOpt = true;
        return *this;
    }
    bool hasTypeOption() const { return m_typeOpt; }
    // A typed type: refused (with why) when it does not exist or is made another way.
    bool setType(const std::string& typed, std::string& err)
    {
        std::string id = typed;
        if (!component::find(m_doc, id))
            if (const std::string a = component::typeIdFor(m_doc, typed); !a.empty()) id = a;
        const component::TypePtr t = component::find(m_doc, id);
        const component::TypePtr base = component::library(m_baseType);
        if (!t) {
            err = "There is no component type " + typed + " (ComponentType List shows them).";
            return false;
        }
        if (base && t->builder != base->builder) {
            err = "Type is a type made by " + base->builder + " (as " + m_baseType + "): " + t->id + " is made by " + t->builder + ".";
            return false;
        }
        m_type = t->id;
        for (auto& o : m_opts)
            if (o.kind == Kind::Text && o.name == "Type") o.text = m_type;
        typeDefaults(*t);
        return true;
    }
    // The type these options were made from, for this document (its own copy, else the library's).
    component::TypePtr type(const Document& doc) const
    {
        component::TypePtr t = component::find(&doc, m_type);
        return t ? t : component::library(m_type);
    }
    component::Values typeValues(const component::Type& t) const
    {
        component::Values v = component::defaults(t, component::unitsPerMm(m_unit));
        for (const auto& o : m_opts) {
            if (o.param.empty()) continue;
            v.num[o.param] = o.value;
            if (o.kind == Kind::Choice && size_t(o.value) < o.choices.size()) v.text[o.param] = o.choices[size_t(o.value)];
        }
        return v;
    }
    static std::string camelOf(const std::string& snake)
    {
        std::string out;
        bool up = true;
        for (char c : snake) {
            if (c == '_') {
                up = true;
                continue;
            }
            out += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
            up = false;
        }
        return out;
    }
    // Card SK-SIZE (docs/commands/sketch_1001_draw_edit.md "尺寸跟着模型"): the option added last is sized from what was
    // picked (the build calls sized() with the value it works out) until the user gives it a value: typed, clicked, or
    // remembered from a run where they gave it. Name=Auto puts it back to following the pick.
    Options& autoSized()
    {
        if (!m_opts.empty()) m_opts.back().autoSize = true;
        return *this;
    }
    bool isAuto(const std::string& n) const
    {
        const Opt* o = findC(n);
        return o->autoSize && !o->userSet;
    }
    // The value to build with: the user's, else `autoValue` (shown in the prompt as "25 (auto)").
    double sized(const std::string& n, double autoValue) const
    {
        const Opt* o = findC(n);
        if (!o->autoSize || o->userSet) return o->value;
        m_auto[o->name] = autoValue;
        return autoValue;
    }
    void clearAuto() const { m_auto.clear(); }
    // A command's remembered values forgotten (tests: a run as if the user had never given them).
    static void forget(const std::string& command)
    {
        memory().erase(command);
        unitsMemory().erase(command);
        typeMemory().erase(command);
    }
    // The option added last goes back to its default with every pick and is not remembered.
    Options& perPick()
    {
        if (!m_opts.empty()) m_opts.back().perPick = true;
        return *this;
    }
    void pickMade()
    {
        for (auto& o : m_opts)
            if (o.perPick) o.value = o.def < 0 ? -1 : o.kind == Kind::Length ? o.def * m_unit : o.def;
    }
    // A number option named on its own (clicked in the command line, the user, 2026-11-16: the numbers could not be
    // changed by clicking): its name, so the command asks for the value next; empty otherwise.
    std::string asks(const std::string& text) const
    {
        if (text.find('=') != std::string::npos || text.find(' ') != std::string::npos) return {};
        const Opt* o = const_cast<Options*>(this)->find(text);
        return o && o->kind != Kind::Choice ? o->name : std::string();
    }
    std::string valueText(const std::string& n) const
    {
        const Opt* o = findC(n);
        if (o->kind == Kind::Text) return o->text;
        if (o->autoSize && !o->userSet) return autoText(*o);
        return o->perPick && o->value < 0 ? std::string("Auto") : num(o->value);
    }
    // The asking itself, for every command with these options: true when the input was taken (a clicked number option
    // asked for, its value answered, or the asking given up with Enter or Esc); `err` when the answer was no number.
    bool takeAsk(const Input& in, std::string& err)
    {
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Text) {
                if (apply(m_asking + "=" + in.text, err)) m_asking.clear();
                return true;
            }
            m_asking.clear();
            return in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter;
        }
        if (in.kind == Input::Kind::Text)
            if (const std::string a = asks(in.text); !a.empty()) {
                m_asking = a;
                return true;
            }
        return false;
    }
    bool asking() const { return !m_asking.empty(); }
    std::string askText() const { return m_asking + " <" + valueText(m_asking) + ">"; }

    // Remembered values of this command, or the defaults (lengths from millimetres into the document's unit).
    void begin(const std::string& command, const Document& doc)
    {
        m_command = command;
        m_doc = &doc;
        const double u = mmUnit(doc);
        m_unit = u;
        // Card 50C: this run's type: the one remembered (when the document still has it), else the command's own.
        if (m_typeOpt) {
            m_type = m_baseType;
            if (auto it = typeMemory().find(command); it != typeMemory().end())
                if (const component::TypePtr t = component::find(&doc, it->second); t && component::library(m_baseType) &&
                                                                                    t->builder == component::library(m_baseType)->builder)
                    m_type = t->id;
            for (auto& o : m_opts)
                if (o.kind == Kind::Text && o.name == "Type") o.text = m_type;
        }
        if (!m_type.empty()) {  // card 50A: a document's own copy of the type gives the defaults (card 50C: or the chosen type)
            const component::TypePtr t = component::inDocument(doc, m_type) || m_type != m_baseType ? component::find(&doc, m_type) : nullptr;
            for (auto& o : m_opts)
                if (!o.param.empty()) {
                    const component::Param* p = t ? t->param(o.param) : nullptr;
                    o.def = p && (o.kind != Kind::Choice || p->def < double(o.choices.size())) ? p->def : o.libDef;
                }
        }
        auto& mem = memory()[command];
        for (auto& o : m_opts) {
            if (o.kind == Kind::Text) continue;
            o.value = o.kind == Kind::Length ? o.def * u : o.def;
            o.userSet = false;
            if (auto it = mem.find(o.name); !o.perPick && it != mem.end() && unitsMemory()[command] == int(doc.units())) {
                o.value = it->second;
                o.userSet = true;  // card SK-SIZE: a remembered size stays as it was
            }
        }
        m_auto.clear();
    }
    void remember(const Document& doc) const
    {
        auto& mem = memory()[m_command];
        for (const auto& o : m_opts) {
            if (o.kind == Kind::Text) continue;
            if (o.autoSize && !o.userSet) mem.erase(o.name);  // card SK-SIZE: still following the pick next time
            else mem[o.name] = o.value;
        }
        unitsMemory()[m_command] = int(doc.units());
        if (m_typeOpt) typeMemory()[m_command] = m_type;  // card 50C
    }
    // Applies typed words ("Width=0.9 Height=2.1", "Style=Slab", "Rails" toggles a Yes/No, "Style" steps a choice).
    // False with `err` on the first one that is no option.
    bool apply(const std::string& text, std::string& err)
    {
        std::istringstream words(text);
        bool any = false;
        for (std::string w; words >> w;) {
            const auto eq = w.find('=');
            const std::string name = w.substr(0, eq), value = eq == std::string::npos ? std::string() : w.substr(eq + 1);
            Opt* o = find(name);
            if (!o) {
                err = "Unknown option: \"" + w + "\"";
                return false;
            }
            if (o->kind == Kind::Text) {
                if (value.empty()) {
                    err = "Type " + o->name + "=a component type (ComponentType List).";
                    return false;
                }
                if (!setType(value, err)) return false;
            } else if (o->kind == Kind::Choice) {
                if (value.empty()) {
                    o->value = double((int(o->value) + 1) % int(o->choices.size()));
                } else {
                    bool ok = false;
                    for (size_t i = 0; i < o->choices.size(); ++i)
                        if (prefixOf(value, o->choices[i])) {
                            o->value = double(i);
                            ok = true;
                            break;
                        }
                    if (!ok) {
                        std::string list;
                        for (const auto& c : o->choices) list += (list.empty() ? "" : "|") + c;
                        err = o->name + " is one of " + list + ".";
                        return false;
                    }
                }
            } else if (o->autoSize && lower(value) == "auto") {
                o->userSet = false;  // card SK-SIZE: follows the pick again
            } else if (o->perPick && lower(value) == "auto") {
                o->value = -1;  // follows the pick again
            } else {
                const auto v = parseNumber(value);
                if (!v) {
                    err = "Type " + o->name + "=a number.";
                    return false;
                }
                o->value = o->kind == Kind::Int ? std::round(*v) : *v;
                o->userSet = true;
            }
            any = true;
        }
        if (!any) err = "Type an option as Name=Value.";
        return any;
    }
    bool isOption(const std::string& text) const
    {
        std::istringstream words(text);
        std::string w;
        if (!(words >> w)) return false;
        return const_cast<Options*>(this)->find(w.substr(0, w.find('='))) != nullptr;
    }
    double get(const std::string& n) const { return findC(n)->value; }
    int integer(const std::string& n) const { return int(std::lround(findC(n)->value)); }
    int index(const std::string& n) const { return int(findC(n)->value); }
    bool yes(const std::string& n) const { return index(n) == 1; }
    std::vector<OptionState> states() const
    {
        std::vector<OptionState> out;
        for (const auto& o : m_opts) {
            OptionState s{o.name, o.kind == Kind::Text                ? o.text
                                  : o.kind == Kind::Choice            ? o.choices[size_t(o.value)]
                                  : o.autoSize && !o.userSet          ? autoText(o)
                                  : o.perPick && o.value < 0          ? std::string("Auto")
                                                                      : num(o.value)};
            // Card SK-SIZE (with OPT-CLICK): what each option is, so clicking it on the command line asks properly.
            using K = OptionState::Kind;
            if (o.kind == Kind::Text) s.kind = K::Text;
            else if (o.kind == Kind::Choice && o.choices.size() == 2 && o.choices[0] == "No" && o.choices[1] == "Yes") s.kind = K::Toggle;
            else if (o.kind == Kind::Choice) s.kind = K::Choice, s.choices = o.choices;
            else s.kind = K::Number;
            out.push_back(std::move(s));
        }
        return out;
    }
    std::string signature() const
    {
        std::string s;
        for (const auto& o : m_opts) s += (o.kind == Kind::Text ? o.text : o.autoSize && !o.userSet ? std::string("A") : num(o.value)) + ";";
        return s;
    }

private:
    std::vector<Opt> m_opts;
    std::string m_command;
    double m_unit = 1;
    std::string m_asking;  // a clicked number option waiting for its value
    std::string m_type;    // card 50A: the component type the options were made from (50C: this run's type)
    std::string m_baseType;  // card 50C: the command's own type (the Type option's recipe)
    bool m_typeOpt = false;
    const Document* m_doc = nullptr;
    mutable std::map<std::string, double> m_auto;  // card SK-SIZE: the sizes the last build worked out
    std::string autoText(const Opt& o) const
    {
        const auto it = m_auto.find(o.name);
        return it == m_auto.end() ? std::string("Auto") : num(it->second) + " (auto)";
    }
    // Card 50C: the options made from parameters back to a type's defaults (model units).
    void typeDefaults(const component::Type& t)
    {
        for (auto& o : m_opts) {
            if (o.param.empty()) continue;
            const component::Param* p = t.param(o.param);
            o.def = p && (o.kind != Kind::Choice || p->def < double(o.choices.size())) ? p->def : o.libDef;
            o.value = o.kind == Kind::Length ? o.def * m_unit : o.def;
        }
    }
    static std::map<std::string, std::string>& typeMemory()
    {
        static std::map<std::string, std::string> m;
        return m;
    }
    Options& add(Opt o)
    {
        m_opts.push_back(std::move(o));
        return *this;
    }
    Opt* find(const std::string& name)
    {
        if (name.empty()) return nullptr;
        for (auto& o : m_opts)
            if (lower(o.name) == lower(name)) return &o;
        for (auto& o : m_opts)
            if (prefixOf(name, o.name)) return &o;
        return nullptr;
    }
    const Opt* findC(const std::string& name) const
    {
        for (const auto& o : m_opts)
            if (o.name == name) return &o;
        static Opt none;
        return &none;
    }
    static std::map<std::string, std::map<std::string, double>>& memory()
    {
        static std::map<std::string, std::map<std::string, double>> m;
        return m;
    }
    static std::map<std::string, int>& unitsMemory()
    {
        static std::map<std::string, int> m;
        return m;
    }
};

// ---------------------------------------------------------------- picking

inline std::optional<ON_3dPoint> pointFrom(const CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve)
        if (in.point.IsValid()) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

// The model edge a pick names: a brep edge by its ends, else the edge nearest the point (a polyline object, a loose edge).
inline int edgeOf(const Document& doc, const SketchModel& m, ObjectId id, int brepEdge, const ON_3dPoint& at)
{
    const Object* o = doc.find(id);
    if (const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr; b && brepEdge >= 0 && brepEdge < b->m_E.Count()) {
        const int e = m.findEdge(m.findVertex(b->m_E[brepEdge].PointAtStart()), m.findVertex(b->m_E[brepEdge].PointAtEnd()));
        if (e >= 0) return e;
    }
    if (!at.IsValid()) return -1;
    const ON_BoundingBox box = m.boundingBox();
    return m.edgeNear(at, std::max(10 * m.tolerance(), 2e-2 * box.Diagonal().Length()));
}

inline void addWires(Preview& pv, const SketchModel& m)
{
    for (const auto& e : m.edges())
        if (e.alive && !e.soft && !e.hidden) pv.shapes.push_back({m.point(e.v[0]), m.point(e.v[1])});
}

// Edges in order along a run without branches: its points and whether it closes.
inline bool orderChain(const SketchModel& m, const std::set<int>& edges, std::vector<ON_3dPoint>& pts, bool& closed)
{
    std::map<int, std::vector<int>> at;
    for (int e : edges) {
        at[m.edges()[size_t(e)].v[0]].push_back(e);
        at[m.edges()[size_t(e)].v[1]].push_back(e);
    }
    if (at.empty()) return false;
    int start = -1;
    for (const auto& [v, es] : at) {
        if (es.size() > 2) return false;
        if (es.size() == 1 && start < 0) start = v;
    }
    closed = start < 0;
    if (closed) start = at.begin()->first;
    std::set<int> used;
    int v = start;
    pts = {m.point(v)};
    for (;;) {
        int next = -1;
        for (int e : at[v])
            if (!used.count(e)) {
                next = e;
                break;
            }
        if (next < 0) break;
        used.insert(next);
        v = m.edges()[size_t(next)].v[0] == v ? m.edges()[size_t(next)].v[1] : m.edges()[size_t(next)].v[0];
        if (closed && v == start) break;
        pts.push_back(m.point(v));
    }
    return used.size() == edges.size();
}

// The run of loose edges an edge is part of (just the edge when it bounds a face and `faceOutline` is false; the outline of
// its face when true).
inline bool chainOf(const SketchModel& m, int e, bool faceOutline, std::vector<ON_3dPoint>& pts, bool& closed)
{
    const auto fs = m.facesOfEdge(e);
    if (!fs.empty()) {
        if (faceOutline) {
            pts.clear();
            for (int v : m.faces()[size_t(fs[0])].outer) pts.push_back(m.point(v));
            closed = true;
            return true;
        }
        pts = {m.point(m.edges()[size_t(e)].v[0]), m.point(m.edges()[size_t(e)].v[1])};
        closed = false;
        return true;
    }
    std::set<int> run{e};
    std::vector<int> todo{e};
    while (!todo.empty()) {
        const int x = todo.back();
        todo.pop_back();
        for (int v : m.edges()[size_t(x)].v)
            for (int y : m.edgesAt(v))
                if (m.facesOfEdge(y).empty() && run.insert(y).second) todo.push_back(y);
    }
    if (orderChain(m, run, pts, closed)) return true;
    // Lines that branch (a T, a cross: a plan drawn with SketchLine): only the stretch the edge is on, from branch to branch
    // (the user, 2026-12-07: SketchWall refused lines drawn with Sketch's line tool, while a Polyline worked).
    std::map<int, int> degree;
    for (int x : run) ++degree[m.edges()[size_t(x)].v[0]], ++degree[m.edges()[size_t(x)].v[1]];
    std::set<int> stretch{e};
    for (int end : m.edges()[size_t(e)].v) {
        int v = end, from = e;
        while (degree[v] == 2) {
            int next = -1;
            for (int y : m.edgesAt(v))
                if (y != from && run.count(y)) next = y;
            if (next < 0 || !stretch.insert(next).second) break;  // round a loop: done
            from = next;
            v = m.edges()[size_t(next)].v[0] == v ? m.edges()[size_t(next)].v[1] : m.edges()[size_t(next)].v[0];
        }
    }
    return orderChain(m, stretch, pts, closed);
}

// A path from a pick: a Sketch edge's run of loose lines (or the edge alone), a face's outline, or a curve object (a
// polyline as it is, others sampled).
inline bool pathFrom(const Document& doc, const Input& in, std::vector<ON_3dPoint>& pts, bool& closed, bool faceOutline = false)
{
    const Object* o = doc.find(in.object);
    if (!o) return false;
    if (isSketchObject(*o)) {
        auto m = sketchModelOf(doc, o->id);
        if (!m) return false;
        if (in.kind == Input::Kind::Face) {
            const int f = m->faceForBrepFace(in.part);
            if (f < 0) return false;
            pts.clear();
            for (int v : m->faces()[size_t(f)].outer) pts.push_back(m->point(v));
            closed = true;
            return true;
        }
        const int e = edgeOf(doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point);
        return e >= 0 && chainOf(*m, e, faceOutline, pts, closed);
    }
    const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
    if (!c) return false;
    ON_SimpleArray<ON_3dPoint> a;
    pts.clear();
    if (c->IsPolyline(&a) && a.Count() >= 2) {
        pts.assign(a.Array(), a.Array() + a.Count());
    } else {
        const ON_Interval d = c->Domain();
        for (int i = 0; i <= 200; ++i) pts.push_back(c->PointAt(d.ParameterAt(i / 200.0)));
    }
    closed = c->IsClosed();
    if (closed && pts.size() > 1 && pts.front().DistanceTo(pts.back()) < 1e-9) pts.pop_back();
    return pts.size() >= 2;
}

// ---------------------------------------------------------------- pick a face or edge, see the result, Enter makes it

struct Pick {
    ObjectId id = 0;
    int face = -1, edge = -1;  // model indices (-1: none; face -1 and edge -1 with a selected object: all of it)
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
};
struct Built {
    bool ok = false;
    std::string message;  // why not, or what was made
    std::vector<ON_3dPoint> points;  // point objects to add with it (SketchDivide's Points=Yes)
    std::vector<SketchModel> extras; // new Sketch groups made with it (SketchWindow's frame)
    // Card 50C: run once it is stored (the picked object's id, the extras' new ids); what it says is added to the message.
    std::function<std::string(CommandContext&, ObjectId picked, const std::vector<ObjectId>& extras)> after;
    // Card ALIGN: lines it was lined up with (drawn dashed) and distances shown beside it, in the preview.
    std::vector<ON_Line> guides;
    std::vector<std::pair<ON_3dPoint, std::string>> labels;
};

class PickBuildCommand : public Command {
public:
    // build: from the picked object's model (`result` starts as a copy of it when `inPlace`, else empty) makes the result.
    using Build = std::function<Built(const CommandContext&, const SketchModel& src, const Pick&, const Options&, SketchModel& result)>;
    struct Spec {
        const char* name = "";
        const char* pickText = "";
        bool faces = true, edges = false;
        bool inPlace = false;     // the result replaces the picked object's model; else a new object
        bool group = true;        // a new object made a Sketch group (unless the Group option says No)
        bool selection = false;   // selected Sketch objects (whole) may stand for a pick
        // Card ALIGN: before (and between) picks, what a click on the face under the cursor would make, drawn cheaply
        // (SketchWindow's outline and the lines it would line up with). The window gives the face under the cursor
        // and the pixel size.
        std::function<void(const CommandContext&, const SketchModel& src, const Pick&, const Options&, Preview&)> hover;
    };
    PickBuildCommand(Spec spec, Options opts, Build build) : m_spec(spec), m_opt(std::move(opts)), m_build(std::move(build)) {}
    const char* name() const override { return m_spec.name; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt.begin(m_spec.name, ctx.doc);
        std::string err;
        if (!args.empty() && !m_opt.apply(args, err)) return cancelled(err);
        if (m_spec.selection)
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && isSketchObject(*o)) m_picks.push_back({id, -1, -1, ON_3dPoint::UnsetPoint});
        // Lines and curves chosen first (a wall from a Rectangle: the user, 2026-11-16): each one picked.
        if (m_spec.edges && !m_spec.inPlace) {
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && ON_Curve::Cast(o->geometry.get())) {
                    const auto* c = ON_Curve::Cast(o->geometry.get());
                    if (auto p = curvePick(ctx, id, c->PointAt(c->Domain().ParameterAt(0.25)))) m_picks.push_back(*p);
                }
            if (!m_picks.empty()) {
                // Before the prompt: it shows the sizes worked out. Card 77G: not while options typed with the name are
                // still to come (SketchWall Height=3: "A ring of walls 3000 high" read as the answer).
                const std::string msg = ctx.optionsWaiting ? std::string() : result(ctx).first.message;
                return cont(prompt(), msg);
            }
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        // A clicked number option: asked for, then its value typed (the user, 2026-11-16).
        if (std::string err; m_opt.takeAsk(in, err)) {
            m_cacheKey.clear();
            const std::string msg = !err.empty() ? err : m_picks.empty() ? std::string() : result(ctx).first.message;
            return cont(prompt(), msg);
        }
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && m_opt.isOption(in.text)) {
            std::string err;
            if (!m_opt.apply(in.text, err)) return cont(prompt(), err);
            m_cacheKey.clear();
            const std::string msg = m_picks.empty() || ctx.optionsWaiting ? std::string() : result(ctx).first.message;  // card 77G
            return cont(prompt(), msg);
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_picks.empty()) return cancelled();
            return commit(ctx);
        }
        // Card 58H: a point typed where an edge is asked (a command file, MCP's send_input text=) taken as a click there.
        if (in.kind == Input::Kind::Text && m_spec.edges)
            if (const auto q = parsePoint(in.text, ctx.cplane, std::nullopt)) return input(ctx, Input::picked(*q));
        // A pick (again: another face or edge instead).
        if (in.kind == Input::Kind::Face || in.kind == Input::Kind::Edge || in.kind == Input::Kind::Curve || in.kind == Input::Kind::Point) {
            const Object* o = ctx.doc.find(in.object);
            // Card 58H (batch58_scores item 17): a point typed (no object under it, as MCP's send_input text= gives it):
            // the Sketch object with an edge near it, as if clicked there.
            if (!o && m_spec.edges && in.kind == Input::Kind::Point && in.point.IsValid()) {
                double best = ON_DBL_MAX;
                for (const Object& cand : ctx.doc.objects()) {
                    if (!isSketchObject(cand)) continue;
                    auto m = sketchModelOf(ctx.doc, cand.id);
                    if (!m) continue;
                    const ON_BoundingBox box = m->boundingBox();
                    const double reach = std::max(10 * m->tolerance(), 2e-2 * box.Diagonal().Length());
                    if (m->edgeNear(in.point, reach) < 0) continue;
                    const double d = box.MinimumDistanceTo(in.point);
                    if (d < best) best = d, o = &cand;
                }
            }
            // An ordinary line or curve too, as if it were a Sketch object's edges (the user, 2026-11-16: a wall from a
            // Rectangle drawn with Rectangle was refused).
            if (!m_picks.empty()) m_opt.pickMade();  // picked again: Left, Right... follow the new click (typed before the first pick they stay)
            if (o && !isSketchObject(*o) && m_spec.edges && !m_spec.inPlace && ON_Curve::Cast(o->geometry.get())) {
                const auto p = curvePick(ctx, o->id, in.point);
                if (!p) return cont(prompt(), std::string("Pick ") + m_spec.pickText + ".");
                m_picks = {*p};
                m_cacheKey.clear();
                const std::string msg = result(ctx).first.message;
                return cont(prompt(), msg);
            }
            if (!o || !isSketchObject(*o)) return cont(prompt(), std::string("Pick ") + m_spec.pickText + " of a Sketch object.");
            auto m = sketchModelOf(ctx.doc, o->id);
            Pick p{o->id, -1, -1, in.point};
            if (in.kind == Input::Kind::Face && m_spec.faces) p.face = m->faceForBrepFace(in.part);
            if (p.face < 0 && m_spec.edges) p.edge = edgeOf(ctx.doc, *m, o->id, in.kind == Input::Kind::Edge ? in.part : -1, in.point);
            if (p.face < 0 && p.edge < 0) return cont(prompt(), std::string("No edge near enough there: pick ") + m_spec.pickText + ", clicking close to it.");
            m_picks = {p};
            m_cacheKey.clear();
            const std::string msg = result(ctx).first.message;
            return cont(prompt(), msg);
        }
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_spec.hover && !m_opt.asking() && ctx.faceUnderCursor && cursor.IsValid()) {
            const Object* o = ctx.doc.find(ctx.faceUnderCursor->first);
            if (o && isSketchObject(*o))
                if (auto m = sketchModelOf(ctx.doc, o->id)) {
                    Pick hp{o->id, m->faceForBrepFace(ctx.faceUnderCursor->second), -1, cursor};
                    if (hp.face >= 0 && !(m_picks.size() == 1 && m_picks[0].id == hp.id && m_picks[0].face == hp.face &&
                                          m_picks[0].at.DistanceTo(cursor) < 1e-9))
                        m_spec.hover(ctx, *m, hp, m_opt, pv);
                }
        }
        if (m_picks.empty()) return pv;
        const auto& r = result(ctx);
        for (const auto& m : r.second) addWires(pv, m);
        for (const auto& m : r.first.extras) addWires(pv, m);
        pv.markers = r.first.points;
        for (const ON_Line& l : r.first.guides) pv.guides.push_back({l.from, l.to});
        for (const auto& l : r.first.labels) pv.labels.push_back(l);
        pv.highlight = true;
        pv.readout = r.first.message;
        return pv;
    }

private:
    Spec m_spec;
    Options m_opt;
    Build m_build;
    std::vector<Pick> m_picks;
    mutable std::string m_cacheKey;
    mutable std::pair<Built, std::vector<SketchModel>> m_cache;

    Prompt prompt() const
    {
        Prompt p;
        if (m_opt.asking()) {
            p.text = m_opt.askText();
            return p;
        }
        p.text = m_picks.empty() ? std::string("Pick ") + m_spec.pickText + " (options: Name=Value)"
                                 : std::string("Enter to make it, Name=Value to change it, or pick ") + m_spec.pickText + " again";
        if (m_spec.faces && m_spec.edges) {
            // A face or an edge: what is under the click (a curve, else a face, else an edge), as SketchFollowMe's path.
            p.faceUnderCursor = p.curveUnderCursor = true;
        } else if (m_spec.hover) {
            // Card ALIGN: the face under the cursor followed, the mouse ray and pixel size given (snapping in pixels).
            p.faceUnderCursor = true;
            p.wantsRay = true;
        } else {
            p.pickFaces = m_spec.faces;
            p.pickEdges = p.pickCurve = m_spec.edges;
        }
        p.options = m_opt.states();
        return p;
    }
    const std::pair<Built, std::vector<SketchModel>>& result(const CommandContext& ctx) const
    {
        std::string key = m_opt.signature();
        for (const auto& p : m_picks) key += std::to_string(p.id) + "/" + std::to_string(p.face) + "/" + std::to_string(p.edge) + "/" + num(p.at.x) + num(p.at.y) + num(p.at.z);
        if (key == m_cacheKey) return m_cache;
        m_cacheKey = key;
        m_cache = {};
        m_opt.clearAuto();  // card SK-SIZE: worked out again from this pick
        m_cache.first.ok = true;
        for (const auto& p : m_picks) {
            auto m = modelOf(ctx, p.id);
            if (!m) continue;
            SketchModel out = m_spec.inPlace ? *m : SketchModel(m->tolerance(), m->angleTolerance());
            Built b = m_build(ctx, *m, p, m_opt, out);
            if (!b.ok) {
                m_cache.first = b;
                m_cache.second.clear();
                return m_cache;
            }
            m_cache.first.message = b.message;
            if (b.after) m_cache.first.after = b.after;  // card 50C
            m_cache.first.guides.insert(m_cache.first.guides.end(), b.guides.begin(), b.guides.end());  // card ALIGN
            m_cache.first.labels.insert(m_cache.first.labels.end(), b.labels.begin(), b.labels.end());
            m_cache.first.points.insert(m_cache.first.points.end(), b.points.begin(), b.points.end());
            for (auto& x : b.extras) m_cache.first.extras.push_back(std::move(x));
            m_cache.second.push_back(std::move(out));
        }
        return m_cache;
    }
    Step commit(CommandContext& ctx)
    {
        const auto r = result(ctx);  // a copy: storing changes the document
        if (!r.first.ok) return cont(prompt(), r.first.message);
        for (size_t i = 0; i < m_picks.size() && i < r.second.size(); ++i) {
            if (m_spec.inPlace) {
                storeSketch(ctx.doc, m_picks[i].id, r.second[i]);
            } else {
                const auto ids = storeSketch(ctx.doc, 0, r.second[i]);
                const bool group = m_spec.group && !(hasGroupOption() && !m_opt.yes("Group"));
                if (group)
                    for (ObjectId id : ids) setSketchGroup(ctx.doc, id, true);
            }
        }
        for (const auto& q : r.first.points) ctx.doc.add(ON_Point(q));
        std::vector<ObjectId> extraIds;
        for (const auto& x : r.first.extras)
            for (ObjectId id : storeSketch(ctx.doc, 0, x)) setSketchGroup(ctx.doc, id, true), extraIds.push_back(id);
        std::string more;
        if (r.first.after && !m_picks.empty()) more = r.first.after(ctx, m_picks[0].id, extraIds);  // card 50C
        m_opt.remember(ctx.doc);
        ctx.doc.setSketchParts({});
        return done(r.first.message + more);
    }
    // A Sketch object's model, or an ordinary curve's as a Sketch model: its lines (a curve as short ones), a closed flat one
    // its face.
    std::optional<SketchModel> modelOf(const CommandContext& ctx, ObjectId id) const
    {
        const Object* o = ctx.doc.find(id);
        if (!o) return std::nullopt;
        if (isSketchObject(*o)) return sketchModelOf(ctx.doc, id);
        const auto* c = ON_Curve::Cast(o->geometry.get());
        if (!c) return std::nullopt;
        ON_Polyline pl;
        if (!c->IsPolyline(&pl)) {
            const int n = c->IsLinear(ctx.doc.absoluteTolerance()) ? 1 : 64;
            for (int i = 0; i <= n; ++i) pl.Append(c->PointAt(c->Domain().ParameterAt(double(i) / n)));
        }
        const bool closed = c->IsClosed() && pl.PointCount() > 3;
        if (closed) pl.Remove(pl.PointCount() - 1);
        if (pl.PointCount() < 2) return std::nullopt;
        SketchModel m(ctx.doc.absoluteTolerance());
        m.addPolyline(std::vector<ON_3dPoint>(pl.Array(), pl.Array() + pl.PointCount()), closed);
        return m;
    }
    // A pick on an ordinary curve: its face when it closes one (a ring of walls), else its line nearest `at`.
    std::optional<Pick> curvePick(const CommandContext& ctx, ObjectId id, const ON_3dPoint& at) const
    {
        const auto m = modelOf(ctx, id);
        if (!m) return std::nullopt;
        Pick p{id, -1, -1, at};
        for (int f = 0; f < int(m->faces().size()); ++f)
            if (m->faces()[size_t(f)].alive && m_spec.faces) {
                p.face = f;
                return p;
            }
        double best = 1e300;
        for (int e = 0; e < int(m->edges().size()); ++e) {
            const auto& E = m->edges()[size_t(e)];
            if (!E.alive) continue;
            const ON_Line ln(m->point(E.v[0]), m->point(E.v[1]));
            double t = 0;
            ln.ClosestPointTo(at, &t);
            const double d = ln.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(at);
            if (d < best) best = d, p.edge = e;
        }
        if (p.edge < 0) return std::nullopt;
        return p;
    }
    bool hasGroupOption() const
    {
        for (const auto& s : m_opt.states())
            if (s.name == "Group") return true;
        return false;
    }
};

}  // namespace dn::s1001cmd
