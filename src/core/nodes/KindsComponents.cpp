// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 50C (docs/commands/batch50_components.md "50C", docs/commands/components.md section 8): the component nodes in
// the Architecture category, on the one set of component types (data/arch_components, a document's own types).
//   arch.component  a type by its id or a 49B alias, its parameters' defaults overridden ("frame_width=80 glass=12";
//                   lengths in the model's units, as ComponentType Edit= takes them): the type as JSON text, which
//                   arch.place (and ComponentType) read like a type of the library.
//   arch.place      a host (a closed polysurface, an extrusion, a Sketch solid) and where components go on it (facade
//                   S and Z, plan X and Y, or points): the host with its openings cut and the components (frame and
//                   glass, an opening type's outline); one that does not fit is left out and says why and the nearest
//                   place that fits. The same placing as PlaceComponent (core/arch/Placement.h); nothing is attached:
//                   baked, they are plain geometry.
// Lengths in the model's units.
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#include "core/Document.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/ComponentType.h"
#include "core/arch/Placement.h"
#include "core/nodes/InputSections.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

constexpr const char* kCat = "Architecture";

[[maybe_unused]] const char* const kComponentWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Component Type"), QT_TRANSLATE_NOOP("DNURBS", "Place Components"), QT_TRANSLATE_NOOP("DNURBS", "Type"),
    QT_TRANSLATE_NOOP("DNURBS", "Parameters"),     QT_TRANSLATE_NOOP("DNURBS", "Kind"),             QT_TRANSLATE_NOOP("DNURBS", "Id"),
    QT_TRANSLATE_NOOP("DNURBS", "Host"),           QT_TRANSLATE_NOOP("DNURBS", "Component"),        QT_TRANSLATE_NOOP("DNURBS", "Mode"),
    QT_TRANSLATE_NOOP("DNURBS", "S"),              QT_TRANSLATE_NOOP("DNURBS", "Z"),                QT_TRANSLATE_NOOP("DNURBS", "X"),
    QT_TRANSLATE_NOOP("DNURBS", "Y"),              QT_TRANSLATE_NOOP("DNURBS", "Points"),           QT_TRANSLATE_NOOP("DNURBS", "Corner"),
    QT_TRANSLATE_NOOP("DNURBS", "Piece"),          QT_TRANSLATE_NOOP("DNURBS", "Width"),            QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Panel"),          QT_TRANSLATE_NOOP("DNURBS", "Depth"),            QT_TRANSLATE_NOOP("DNURBS", "Components"),
    QT_TRANSLATE_NOOP("DNURBS", "Placements"),     QT_TRANSLATE_NOOP("DNURBS", "Refused"),
};

// The document a run reads types and units from (a stand-in in millimetres when the graph has no model).
const Document& docOf(const EvalContext& ctx, std::unique_ptr<Document>& keep)
{
    if (ctx.model) return *ctx.model;
    keep = std::make_unique<Document>();
    return *keep;
}

// A type named on an input: JSON written by arch.component (or by hand), else an id or a 49B alias.
component::TypePtr typeFrom(const Document& doc, const std::string& text, std::string& why)
{
    std::string t = text;
    while (!t.empty() && (t.front() == ' ' || t.front() == '\n')) t.erase(t.begin());
    if (!t.empty() && t.front() == '{') {
        auto j = json::parse(t);
        if (!j || !j->isObject()) {
            why = "the type's JSON does not read";
            return nullptr;
        }
        auto ty = std::make_shared<component::Type>();
        if (!component::read(*j, *ty, why)) return nullptr;
        return ty;
    }
    std::string id = t;
    if (!component::find(&doc, id))
        if (const std::string a = component::typeIdFor(&doc, t); !a.empty()) id = a;
    return component::find(&doc, id, &why);
}

// "frame_width=80 glass=12 style=Bevel" (or one per line, or ; between) into the type's defaults: lengths in the
// model's units (written into the type in millimetres), a choice by its word (any case, a prefix will do), yes / no.
bool override(const component::Type& t, const std::string& text, double perMm, json::Value& json, std::string& why)
{
    std::string s = text;
    for (char& c : s)
        if (c == ';' || c == ',' || c == '\n') c = ' ';
    json::Value* params = json.get("params") ? const_cast<json::Value*>(json.get("params")) : nullptr;
    if (!params) {
        why = "the type has no parameters";
        return false;
    }
    size_t at = 0;
    while (at < s.size()) {
        while (at < s.size() && s[at] == ' ') ++at;
        size_t end = s.find(' ', at);
        if (end == std::string::npos) end = s.size();
        const std::string word = s.substr(at, end - at);
        at = end;
        if (word.empty()) continue;
        const size_t eq = word.find('=');
        if (eq == std::string::npos) {
            why = "write each parameter as name=value (\"" + word + "\")";
            return false;
        }
        std::string key = word.substr(0, eq);
        const std::string value = word.substr(eq + 1);
        // FrameWidth, frame-width and frame_width are the same parameter.
        std::string k2;
        for (size_t i = 0; i < key.size(); ++i) {
            const char c = key[i];
            if (c == '-') k2 += '_';
            else if (std::isupper(static_cast<unsigned char>(c))) {
                if (i > 0 && k2.back() != '_') k2 += '_';
                k2 += char(std::tolower(static_cast<unsigned char>(c)));
            } else k2 += c;
        }
        const component::Param* p = t.param(k2);
        if (!p) {
            why = t.id + " has no parameter " + key;
            return false;
        }
        json::Value* pj = params->get(k2) ? const_cast<json::Value*>(params->get(k2)) : nullptr;
        if (!pj) {
            why = t.id + " has no parameter " + key;
            return false;
        }
        json::Value v;
        switch (p->kind) {
        case component::ParamKind::Choice: {
            std::string lv = value;
            for (char& c : lv) c = char(std::tolower(static_cast<unsigned char>(c)));
            bool ok = false;
            for (const std::string& c : p->choices) {
                std::string lc = c;
                for (char& x : lc) x = char(std::tolower(static_cast<unsigned char>(x)));
                if (!lv.empty() && lc.rfind(lv, 0) == 0) {
                    v = json::Value::string(c);
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                why = k2 + " is one of its choices (ComponentType Describe=" + t.id + ")";
                return false;
            }
            break;
        }
        case component::ParamKind::Boolean: {
            std::string lv = value;
            for (char& c : lv) c = char(std::tolower(static_cast<unsigned char>(c)));
            v = json::Value::boolean(lv == "yes" || lv == "true" || lv == "1" || lv == "on");
            break;
        }
        default: {
            char* e = nullptr;
            const double n = std::strtod(value.c_str(), &e);
            if (!e || *e || value.empty() || !std::isfinite(n)) {
                why = k2 + " takes a number";
                return false;
            }
            v = json::Value::number(p->kind == component::ParamKind::Length && perMm > 0 ? n / perMm : p->kind == component::ParamKind::Integer ? std::round(n) : n);
        }
        }
        pj->set("default", v);
    }
    return true;
}

NodeKind componentKind()
{
    NodeKind k = kind("arch.component", "Component Type", kCat);
    k.inputs = {in("Type", Type::Text, text("arch-window")), maybe(in("Parameters", Type::Text, text("")))};
    k.outputs = {out("Type", Type::Text), out("Id", Type::Text), out("Kind", Type::Text), out("Parameters", Type::Text)};
    k.outputs[3].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::unique_ptr<Document> keep;
        const Document& doc = docOf(a.ctx, keep);
        std::string why;
        const component::TypePtr t = typeFrom(doc, words(a.in[0]), why);
        if (!t) return error = tr("Type: %1.", why.empty() ? std::string("there is no such component type (ComponentType List)") : why), false;
        json::Value j = t->json;
        const double perMm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
        const std::string over = a.in.size() > 1 ? words(a.in[1]) : std::string();
        if (!over.empty() && !override(*t, over, perMm, j, why)) return error = tr("Parameters: %1.", why), false;
        component::Type checked;
        if (!component::read(j, checked, why)) return error = tr("Parameters: %1.", why), false;
        a.out[0].push_back(Value::text(json::write(j)));
        a.out[1].push_back(Value::text(checked.id));
        a.out[2].push_back(Value::text(checked.kind));
        const component::Values v = component::defaults(checked, component::unitsPerMm(perMm));
        for (const component::Param& p : checked.params) {
            std::string s = p.key + "=";
            if (p.kind == component::ParamKind::Choice) s += v.str(p.key, p.choiceText());
            else if (p.kind == component::ParamKind::Boolean) s += v.flag(p.key) ? "Yes" : "No";
            else s += toText(Value::number(v.get(p.key)));
            a.out[3].push_back(Value::text(s));
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A component type (door, window, opening, frame, louvre, stair, or a style part) by its id or another name it has (ComponentType List, describe_component), its parameters' defaults set here: Parameters takes name=value pairs (frame_width=80 glass=12 style=Bevel; lengths in the model's units). Type gives the type as JSON for Place Components (it is not stored in the document: ComponentType Duplicate= does that); Parameters lists every value."));
    return k;
}

NodeKind placeKind()
{
    NodeKind k = kind("arch.place", "Place Components", kCat);
    k.inputs = {in("Host", Type::Geometry),
                in("Component", Type::Text, text("arch-window")),
                in("Mode", Type::Text, text("facade")),
                maybe(whole("S", Type::Number)),
                maybe(whole("Z", Type::Number)),
                maybe(whole("X", Type::Number)),
                maybe(whole("Y", Type::Number)),
                maybe(whole("Points", Type::Point)),
                in("Corner", Type::Integer, integer(0)),
                in("Piece", Type::Integer, integer(0)),
                in("Width", Type::Number, num(0)),
                in("Height", Type::Number, num(0)),
                in("Panel", Type::Text, text("flat")),
                in("Depth", Type::Number, num(0))};
    k.outputs = {out("Host", Type::Geometry), out("Components", Type::Geometry), out("Placements", Type::Text), out("Refused", Type::Integer)};
    k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::unique_ptr<Document> keep;
        const Document& doc = docOf(a.ctx, keep);
        const ON_Geometry* host = geometryOf(a.in[0]);
        if (!host) return error = tr("Host: give a closed polysurface, an extrusion or a Sketch solid."), false;
        std::string why;
        const component::TypePtr type = typeFrom(doc, words(a.in[1]), why);
        if (!type) return error = tr("Component: %1.", why.empty() ? std::string("there is no such component type") : why), false;
        std::string mode = words(a.in[2]);
        for (char& c : mode) c = char(std::tolower(static_cast<unsigned char>(c)));
        place::Mode m = place::Mode::Facade;
        if (mode == "plan") m = place::Mode::Plan;
        else if (mode == "point" || mode == "free") m = place::Mode::Point;
        else if (mode != "facade" && !mode.empty()) return error = tr("Mode is facade, plan or point."), false;
        auto nums = [&](size_t i) {
            std::vector<double> v;
            for (const Value& x : a.in[i])
                if (const double* d = x.asNumber()) v.push_back(*d);
                else if (const long long* n = x.asInteger()) v.push_back(double(*n));
            return v;
        };
        const std::vector<double> S = nums(3), Z = nums(4), X = nums(5), Y = nums(6);
        std::vector<ON_3dPoint> pts;
        for (const Value& x : a.in[7])
            if (const ON_3dPoint* p = x.asPoint()) pts.push_back(*p);
        size_t n = 0;
        if (m == place::Mode::Facade) n = std::max(S.size(), pts.size());
        // Card 50E: X and Y as S and Z: a list of one and a single other (three X, one Y) give one each.
        else if (m == place::Mode::Plan) n = std::max(X.empty() || Y.empty() ? size_t(0) : std::max(X.size(), Y.size()), pts.size());
        else n = pts.size();
        if (n == 0)
            return error = m == place::Mode::Facade ? tr("Give S (lengths along the facade) or Points on the host.")
                         : m == place::Mode::Plan   ? tr("Give X and Y (or Points) for each component.")
                                                    : tr("Give Points on the host."),
                   false;
        if (n > 2000) return error = tr("At most 2000 components at once (%1 given).", (long long)n), false;
        auto pick = [](const std::vector<double>& v, size_t i) { return v.empty() ? 0.0 : v[std::min(i, v.size() - 1)]; };
        std::string panel = words(a.in[12]);
        for (char& c : panel) c = char(std::tolower(static_cast<unsigned char>(c)));
        // The type the node was given stands for itself (a JSON type is no library type).
        const std::string tid = type->id;
        auto types = [type, tid](const std::string& name) -> component::TypePtr { return name == tid ? type : nullptr; };
        std::vector<place::Request> reqs;
        for (size_t i = 0; i < n; ++i) {
            place::Request r;
            r.type = tid;
            r.at.mode = m;
            r.at.corner = int(integerOf(a.in[8]));
            r.at.piece = int(integerOf(a.in[9]));
            r.at.panel = panel == "follow" ? place::Panel::Follow : place::Panel::Flat;
            r.at.depth = std::max(0.0, number(a.in[13]));
            if (const double w = number(a.in[10]); w > 0) r.sizes.set("width", json::Value::number(w));
            if (const double h = number(a.in[11]); h > 0) r.sizes.set("height", json::Value::number(h));
            if (i < pts.size()) r.near = pts[i];
            if (m == place::Mode::Facade) {
                if (i < S.size()) r.at.s = S[i], r.haveS = true;
                if (!Z.empty()) r.at.z = pick(Z, i), r.haveZ = true;
            } else if (m == place::Mode::Plan && !X.empty() && !Y.empty() && (i < X.size() || i < Y.size())) {
                r.at.x = pick(X, i), r.at.y = pick(Y, i), r.haveXY = true;
            }
            reqs.push_back(std::move(r));
        }
        place::OnGeometry g = place::placeOn(doc, *host, reqs, types);
        if (!g.ok) return error = tr("Host: %1.", g.why), false;
        if (!g.why.empty()) a.warnings.push_back(g.why);
        a.out[0].push_back(geometry(std::move(g.host)));
        long long refused = 0;
        for (size_t i = 0; i < g.made.size(); ++i) {
            place::Made& m2 = g.made[i];
            if (!m2.ok) {
                ++refused;
                const std::string line = "refused: " + m2.why + (m2.nearest.empty() ? std::string() : " (nearest that fits: " + m2.nearest + ")");
                a.out[2].push_back(Value::text(line));
                a.warnings.push_back(tr("Component %1: %2", (long long)i, line));
                continue;
            }
            if (m2.geometry) a.out[1].push_back(geometry(std::move(m2.geometry)));
            std::string where = m2.at.mode == place::Mode::Facade ? "S=" + toText(Value::number(m2.at.s)) + " Z=" + toText(Value::number(m2.at.z)) +
                                                                        " Piece=" + std::to_string(m2.at.piece)
                                : m2.at.mode == place::Mode::Plan ? "X=" + toText(Value::number(m2.at.x)) + " Y=" + toText(Value::number(m2.at.y))
                                                                  : "Point=" + toText(Value::point(m2.frame.origin));
            a.out[2].push_back(Value::text(where + " Width=" + toText(Value::number(m2.w)) + " Height=" + toText(Value::number(m2.h))));
        }
        a.out[3].push_back(Value::integer(refused));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Components placed on a host the way PlaceComponent places them, by real lengths: Mode facade (S along the host's horizontal section from its corner, Z above its base), plan (X, Y put straight down: skylights) or point (Points on the host). A list of S (or Points) places one component each, Z for all or one each. Component is a type id or another name it has, or Component Type's output. Gives the host with its openings cut, the components (frame and glass; an opening type's outline), each one's placement, and how many were refused: one that goes past the host's edge, over another opening, too near a corner or on a surface too curved for a flat panel is left out with why and the nearest place that fits. Lengths in the model's units; baked, they are plain geometry."));
    return k;
}

[[maybe_unused]] const bool kComponentsAdded = addKindSource([] { return std::vector<NodeKind>{componentKind(), placeKind()}; });

}  // namespace

}  // namespace dn::nodes::kindlib
