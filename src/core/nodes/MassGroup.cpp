// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65F: masses carrying their group and role (MassGroup.h).
#include "core/nodes/MassGroup.h"

#include "core/nodes/Attributes.h"

namespace dn::nodes {

namespace at = dn::nodes::attr;

Value groupedMass(const std::shared_ptr<const ON_Geometry>& g, int group, const std::string& role, const std::string& relation, const MassUse& use)
{
    if (!g || (group < 0 && role.empty() && relation.empty() && use.empty())) return Value::geometry(g);
    auto attrs = std::make_shared<at::Attributes>();
    const Value gv = Value::integer(group), rv = Value::text(role);
    if (group >= 0) attrs->columns.push_back(at::makeColumn("group", at::Domain::Detail, at::AType::Integer, 1, &gv));
    attrs->columns.push_back(at::makeColumn("role", at::Domain::Detail, at::AType::Text, 1, &rv));  // card 73D: a role alone (heavy, light)
    if (!relation.empty()) {  // card 74C1
        const Value lv = Value::text(relation);
        attrs->columns.push_back(at::makeColumn("relation", at::Domain::Detail, at::AType::Text, 1, &lv));
    }
    auto text = [&](const char* name, const std::string& v) {
        if (v.empty()) return;
        const Value tv = Value::text(v);
        attrs->columns.push_back(at::makeColumn(name, at::Domain::Detail, at::AType::Text, 1, &tv));
    };
    auto number = [&](const char* name, double v) {
        if (!(v > 0)) return;
        const Value nv = Value::number(v);
        attrs->columns.push_back(at::makeColumn(name, at::Domain::Detail, at::AType::Number, 1, &nv));
    };
    text("function", use.function);  // card 74J: the building's use said on the mass
    text("window", use.window);      // card 74K: the programme's storeys and windows
    number("storeys", use.storeys);
    number("ground_height", use.groundHeight);
    number("storey_height", use.storeyHeight);
    number("window_ratio", use.windowRatio);
    return Value::geometry(at::withAttributes(g, attrs));
}

Data groupedMasses(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const std::vector<int>& groups, const std::vector<std::string>& roles,
                   const std::vector<std::string>& relations, const std::vector<MassUse>& uses)
{
    Data out;
    for (size_t i = 0; i < masses.size(); ++i)
        out.push_back(groupedMass(masses[i], i < groups.size() ? groups[i] : -1, i < roles.size() ? roles[i] : std::string(),
                                  i < relations.size() ? relations[i] : std::string(), i < uses.size() ? uses[i] : MassUse()));
    return out;
}

}  // namespace dn::nodes
