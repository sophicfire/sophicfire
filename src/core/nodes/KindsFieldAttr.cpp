// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): Field to Attribute. A field object (core/Fields.h; picked
// from the model, its geometry carries the field) sampled at every point (face, corner, edge, or the whole) of a geometry
// and written as a number attribute (card 43A), so Element Code (43B: @field), groups and Copy to Points (44A: Scale=field,
// Variant=...) act on it. Also the values as a list.
#include <algorithm>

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

std::vector<NodeKind> fieldAttributeKinds()
{
    std::vector<NodeKind> ks;
    NodeKind k = kind("attr.from_field", "Field to Attribute", "Attributes");
    k.inputs = {in("Geometry", Type::Geometry), whole("Field", Type::Geometry), in("Domain", Type::Text, text("point")), in("Name", Type::Text, text("field"))};
    Port values = out("Values", Type::Number);
    values.list = true;
    k.outputs = {out("Geometry", Type::Geometry), values};
    k.run = [](RunArgs& a, std::string& error) {
        const Value* gv = a.in[0].empty() ? nullptr : &a.in[0][0];
        const auto* g = gv ? gv->asGeometry() : nullptr;
        if (!g || !*g) return error = tr("Geometry takes a mesh, SubD, surface, polysurface, curve or point cloud."), false;
        std::shared_ptr<const FieldDef> field;
        for (const Value& v : a.in[1])
            if (const auto* fg = v.asGeometry(); fg && *fg)
                if (const GeomPtr bare = bareGeometry(*fg))
                    if ((field = fieldOf(*bare))) break;
        if (!field) return error = tr("Field takes a field object (AddField or MCP's fields op=add makes one; pick it from the model)."), false;
        Domain d = Domain::Point;
        if (const std::string w = words(a.in[2]); !w.empty()) {
            const auto r = readDomain(w);
            if (!r) return error = tr("Domain is point, face, corner, edge or whole, not \"%1\".", w), false;
            d = *r;
        }
        std::string name = words(a.in[3]);
        while (!name.empty() && (name.front() == ' ' || name.front() == '@')) name.erase(name.begin());
        while (!name.empty() && name.back() == ' ') name.pop_back();
        if (name.empty()) name = "field";
        const GeomPtr bare = bareGeometry(*g);
        const std::vector<ON_3dPoint> pos = elementPositions(*bare, d);
        if (pos.empty()) return error = tr("The geometry has no elements of that domain."), false;
        const std::vector<double> v = fieldValues(*field, pos);
        auto col = makeColumn(name, d, AType::Number, v.size());
        col->num = v;
        const AttrPtr have = attributesOf(*g);
        std::shared_ptr<const Attributes> cur = have ? have : std::make_shared<Attributes>();
        a.out[0].push_back(Value::geometry(withAttributes(bare, cur->with(col))));
        for (double x : v) a.out[1].push_back(Value::number(x));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A field object's value (0 to 1) at each point (face ...) of a geometry, written as an attribute (field) for Element Code and Copy to Points"));
    ks.push_back(std::move(k));
    return ks;
}

[[maybe_unused]] const bool fieldAttributeKindsAdded = addKindSource([] { return fieldAttributeKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
