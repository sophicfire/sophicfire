// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Containers.h"

#include <cctype>
#include <utility>

namespace dn {

namespace {

std::string key(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
        if (std::isalnum(c)) out.push_back(char(std::tolower(c)));
    return out;
}

struct Entry {
    const char* name;
    ContainerTarget::Kind kind;
    const char* target;
    bool closest;
};

using K = ContainerTarget::Kind;
// The menu's order. Closest: a sidebar DNURBS does not have is its toolbar's flyout (the sidebar's tools), the
// rendering ones the toolbar tabs that are there (those renderer panels are not made), the right-hand containers the
// panel stack on the right.
const Entry kEntries[] = {
    {"Command History", K::Panel, "commandhistory", false},
    {"Curve", K::Flyout, "tb.curve", false},
    {"Curve drawing sidebar", K::Sidebar, "tb.main", true},
    {"Curve From Object", K::Flyout, "tb.curve_from_object", false},
    {"Curve Tools", K::Tab, "tb.curve_tools", false},
    {"Display Rendering", K::Tab, "tb.display", true},
    {"Help", K::Panel, "help", false},
    {"Hosted sidebar view", K::Panel, "layers", true},
    {"Main", K::Sidebar, "tb.main", false},
    {"Mesh Sidebar", K::Flyout, "tb.side.mesh_tools", true},
    {"Named Views", K::Panel, "namedviews", false},
    {"OSnap", K::Flyout, "tb.object_snap", false},
    {"Point", K::Flyout, "tb.point", false},
    {"Render Sidebar", K::Tab, "tb.render_tools", true},
    {"Right Container", K::Panel, "layers", true},
    {"Scale", K::Flyout, "tb.scale", false},
    {"Selection Filters", K::Panel, "selectionfilters", false},
    {"Solid Tools", K::Tab, "tb.solid_tools", false},
    {"Solids Sidebar", K::Flyout, "tb.side.solid_tools", true},
    {"Standard Toolbars", K::Tab, "tb.standard", false},
    {"SubD Sidebar", K::Sidebar, "tb.sub_d_sidebar", false},
    {"Surface Creation", K::Flyout, "tb.surface_creation", false},
    {"Surface Sidebar", K::Flyout, "tb.side.surface_tools", true},
    {"Surface Tools", K::Tab, "tb.surface_tools", false},
    {"Transform", K::Tab, "tb.transform", false},
};

}  // namespace

std::optional<ContainerTarget> containerTarget(const std::string& name)
{
    const std::string k = key(name);
    if (k.empty()) return std::nullopt;
    for (const Entry& e : kEntries)
        if (key(e.name) == k) return ContainerTarget{e.kind, e.target, e.closest};
    return std::nullopt;
}

const std::vector<std::string>& containerNames()
{
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        for (const Entry& e : kEntries) out.emplace_back(e.name);
        return out;
    }();
    return names;
}

}  // namespace dn
