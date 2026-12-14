// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62E (docs/commands/batch62_live_modeling.md, "62E 克隆器和效果器"): the cloner.* and effector.* nodes. They work
// out the clones with the same code as the document's cloner object (core/Cloner.h: computeClones on a ClonerDef), so a
// graph Cloner (Grid) -> Effector (Field) gives the same clones as a Grid cloner object with a Field effector.
//
//  - cloner.linear, cloner.radial, cloner.grid, cloner.honeycomb, cloner.curve, cloner.surface, cloner.object: Sources (the
//    geometry, several: variants) and the mode's values (the same names as the object's) -> Clones (the clone set, for the
//    effector nodes; not drawn), Geometry (each shown clone: its source moved, turned and scaled into place), Variant (each
//    shown clone's, 1-based), Count.
//  - effector.random, effector.index, effector.field, effector.aim, effector.push, effector.snap: Clones and the kind's
//    values -> the same outputs, the effector added on top of those already on the set (worked out again from the layout,
//    as the object does).
// Category "Scatter", beside Copy to Points.
#include <algorithm>

#include "core/Cloner.h"
#include "core/Fields.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
constexpr const char* kCat = "Scatter";

// The clone set travelling between the nodes: a point cloud of the shown clones carrying the definition (mode, values,
// effectors so far) and the sources. Not saved.
class CloneSetData : public ON_UserData {
    ON_OBJECT_DECLARE(CloneSetData);

public:
    CloneSetData()
    {
        m_userdata_uuid = ON_CLASS_ID(CloneSetData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
    }
    CloneSetData(const CloneSetData& o) : ON_UserData(o), def(o.def), sources(o.sources) {}
    CloneSetData& operator=(const CloneSetData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            def = o.def;
            sources = o.sources;
        }
        return *this;
    }
    std::shared_ptr<const ClonerDef> def;
    std::vector<GeomPtr> sources;
    bool Archive() const override { return false; }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire clone set";
        return true;
    }
};

ON_OBJECT_IMPLEMENT(CloneSetData, ON_UserData, "2a9c4e17-62e0-4f5d-8a31-7c0b52e6d4f8");

Type portType(ModParamType t)
{
    switch (t) {
    case ModParamType::Number: return Type::Number;
    case ModParamType::Integer: return Type::Integer;
    case ModParamType::Bool: return Type::Boolean;
    case ModParamType::Point: return Type::Point;
    case ModParamType::Vector: return Type::Vector;
    case ModParamType::Text: return Type::Text;
    default: return Type::Geometry;
    }
}

Port portOf(const ClonerParamSpec& s)
{
    Data d;
    switch (s.type) {
    case ModParamType::Number: d = num(std::strtod(s.value, nullptr)); break;
    case ModParamType::Integer: d = integer(std::strtoll(s.value, nullptr, 10)); break;
    case ModParamType::Bool: d = boolean(std::string(s.value) == "Yes"); break;
    case ModParamType::Point:
    case ModParamType::Vector: {
        double v[3] = {0, 0, 0};
        std::sscanf(s.value, "%lf,%lf,%lf", &v[0], &v[1], &v[2]);
        d = s.type == ModParamType::Point ? point(v[0], v[1], v[2]) : vector(v[0], v[1], v[2]);
        break;
    }
    case ModParamType::Text: d = text(s.value); break;
    default: return maybe(in(s.name, Type::Geometry));
    }
    Port p = in(s.name, portType(s.type), d);
    if (s.type == ModParamType::Text && std::string(s.value).empty()) p = maybe(p);
    return p;
}

// A value from a port into the parameter (geometry: the bare geometry; a field object's carries its field).
bool fromPort(ModParam& p, const Data& d, std::string& error)
{
    switch (p.type) {
    case ModParamType::Number: p.number = number(d); return finite(p.number, error);
    case ModParamType::Integer: p.number = double(integerOf(d)); return true;
    case ModParamType::Bool: p.flag = yes(d); return true;
    case ModParamType::Point: p.point = pointOf(d); return true;
    case ModParamType::Vector: p.vector = vectorOf(d); return true;
    case ModParamType::Text: p.text = words(d); return true;
    default: {
        p.geometry.reset();
        p.text.clear();
        for (const Value& v : d)
            if (const auto* g = v.asGeometry(); g && *g) {
                p.geometry = bareGeometry(*g);
                break;
            }
        return true;
    }
    }
}

std::vector<ON_BoundingBox> boxesOf(const std::vector<GeomPtr>& sources)
{
    std::vector<ON_BoundingBox> out;
    for (const GeomPtr& g : sources) {
        ON_BoundingBox b = sourceBox(*g);
        if (b.IsValid()) b.Transform(ON_Xform::TranslationTransformation(ON_origin - b.Center()));
        out.push_back(b);
    }
    return out;
}

// Works the clones out and fills the outputs: Clones, Geometry, Variant, Count.
bool give(RunArgs& a, const std::shared_ptr<ClonerDef>& def, const std::vector<GeomPtr>& sources, std::string& error)
{
    std::vector<std::string> problems;
    const auto clones = std::make_shared<const std::vector<Clone>>(computeClones(*def, boxesOf(sources), &problems));
    def->result = clones;
    for (const std::string& p : problems) a.warnings.push_back(p);
    auto cloud = std::make_shared<ON_PointCloud>();
    for (const Clone& c : *clones)
        if (c.visible) cloud->m_P.Append(c.p);
    if (cloud->m_P.Count() == 0) cloud->m_P.Append(ON_3dPoint::Origin);
    auto* ud = new CloneSetData;
    ud->def = def;
    ud->sources = sources;
    if (!cloud->AttachUserData(ud)) delete ud;
    a.out[0].push_back(Value::geometry(cloud));
    long long shown = 0;
    for (const Clone& c : *clones) {
        if (!c.visible || c.variant < 0 || size_t(c.variant) >= sources.size()) continue;
        const GeomPtr& g = sources[size_t(c.variant)];
        std::unique_ptr<ON_Geometry> copy(ON_Geometry::Cast(g->Duplicate()));
        if (!copy) continue;
        const ON_3dPoint anchor = sourceAnchor(*g);
        if (!copy->Transform(c.xf() * ON_Xform::TranslationTransformation(ON_origin - anchor))) {
            error = tr("A clone could not be put in place.");
            return false;
        }
        a.out[1].push_back(geometry(std::move(copy)));
        a.out[2].push_back(Value::integer(c.variant + 1));
        ++shown;
    }
    a.out[3].push_back(Value::integer(shown));
    return true;
}

std::vector<Port> outputs()
{
    Port clones = out("Clones", Type::Geometry);
    clones.aside = true;  // the set itself: given to the effectors, not drawn or baked
    Port geo = out("Geometry", Type::Geometry);
    geo.list = true;
    Port var = out("Variant", Type::Integer);
    var.list = true;
    return {clones, geo, var, out("Count", Type::Integer)};
}

const char* const kModeKeys[] = {"cloner.linear", "cloner.radial", "cloner.grid", "cloner.honeycomb", "cloner.curve", "cloner.surface", "cloner.object"};
const char* const kModeTitles[] = {"Cloner (Linear)", "Cloner (Radial)", "Cloner (Grid)", "Cloner (Honeycomb)", "Cloner (Curve)", "Cloner (Surface)", "Cloner (Object)"};
const char* const kEffKeys[] = {"effector.random", "effector.index", "effector.field", "effector.aim", "effector.push", "effector.snap"};
const char* const kEffTitles[] = {"Effector (Random)", "Effector (Index)", "Effector (Field)", "Effector (Aim)", "Effector (Push)", "Effector (Snap)"};

NodeKind clonerKind(ClonerMode m)
{
    NodeKind k = kind(kModeKeys[int(m)], kModeTitles[int(m)], kCat);
    k.inputs.push_back(whole("Sources", Type::Geometry));
    std::vector<std::string> names = clonerModeParamNames(m);
    for (const std::string& n : names)
        for (const ClonerParamSpec& s : clonerParamSpecs())
            if (n == s.name) k.inputs.push_back(portOf(s));
    k.outputs = outputs();
    k.run = [m, names](RunArgs& a, std::string& error) {
        std::vector<GeomPtr> sources;
        for (const Value& v : a.in[0])
            if (const auto* g = v.asGeometry(); g && *g) sources.push_back(bareGeometry(*g));
        if (sources.empty()) return error = tr("Sources takes the geometry to clone (several: variants)."), false;
        auto def = std::make_shared<ClonerDef>(defaultCloner(m));
        for (size_t i = 0; i < names.size(); ++i) {
            ModParam* p = def->param(names[i]);
            if (!p || !fromPort(*p, a.in[i + 1], error)) return false;
        }
        for (const std::string n : {"Variants", "Plane", "Where"})
            if (ModParam* p = def->param(n); p && std::find(names.begin(), names.end(), n) != names.end()) {
                std::string why;
                if (!setClonerParam(*def, n, p->text, nullptr, why)) return error = why, false;
            }
        return give(a, def, sources, error);
    };
    return k;
}

NodeKind effectorKind(EffectorKind e)
{
    NodeKind k = kind(kEffKeys[int(e)], kEffTitles[int(e)], kCat);
    k.inputs.push_back(in("Clones", Type::Geometry));
    const auto& specs = effectorParamSpecs(e);
    for (const ClonerParamSpec& s : specs) k.inputs.push_back(portOf(s));
    k.outputs = outputs();
    k.run = [e](RunArgs& a, std::string& error) {
        const Value* cv = a.in[0].empty() ? nullptr : &a.in[0][0];
        const auto* cg = cv ? cv->asGeometry() : nullptr;
        const GeomPtr bare = cg && *cg ? bareGeometry(*cg) : nullptr;
        const auto* ud = bare ? CloneSetData::Cast(bare->GetUserData(ON_CLASS_ID(CloneSetData))) : nullptr;
        if (!ud || !ud->def) return error = tr("Clones takes a cloner node's Clones (or another effector's)."), false;
        auto def = std::make_shared<ClonerDef>(*ud->def);
        def->result.reset();
        Effector eff = defaultEffector(e);
        eff.id = "e" + std::to_string(def->nextId++);
        const auto& specs = effectorParamSpecs(e);
        for (size_t i = 0; i < specs.size(); ++i) {
            ModParam* p = eff.param(specs[i].name);
            if (!p || !fromPort(*p, a.in[i + 1], error)) return false;
        }
        if (const ModParam* c = eff.param("Colour"); c && !c->text.empty()) {
            std::string why;
            if (!setEffectorParam(eff, "Colour", c->text, nullptr, why)) return error = why, false;
        }
        for (const char* f : {"Mask", "Field"})
            if (const ModParam* p = eff.param(f); p && p->geometry && !fieldOf(*p->geometry))
                return error = tr("%1 takes a field object (AddField or MCP's fields op=add makes one; pick it from the model).", f), false;
        def->effectors.push_back(std::move(eff));
        return give(a, def, ud->sources, error);
    };
    return k;
}

std::vector<NodeKind> clonerKinds()
{
    std::vector<NodeKind> ks;
    for (int m = 0; m <= int(ClonerMode::Object); ++m) {
        NodeKind k = clonerKind(ClonerMode(m));
        addKindDescription(k.key, clonerModeAbout(ClonerMode(m)));
        ks.push_back(std::move(k));
    }
    for (int e = 0; e <= int(EffectorKind::Snap); ++e) {
        NodeKind k = effectorKind(EffectorKind(e));
        addKindDescription(k.key, effectorKindAbout(EffectorKind(e)));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool clonerKindsAdded = addKindSource([] { return clonerKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
