// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39A (docs/commands/batch39_plan.md): Window > Containers. Each container's name (as the menu gives it) and what
// DNURBS shows for it: one of its panels, a toolbar tab, a page of the left sidebar or a flyout toolbar. Where DNURBS has
// no container of that name, the closest one it has (`closest` set). No Qt: the window does the showing.

#include <optional>
#include <string>
#include <vector>

namespace dn {

struct ContainerTarget {
    enum class Kind { Panel, Tab, Sidebar, Flyout };
    Kind kind = Kind::Panel;
    // Panel: "commandhistory", "help", "namedviews", "layers" or "selectionfilters"; otherwise a toolbar's id.
    std::string target;
    bool closest = false;  // DNURBS has no container by that name: the nearest one shown instead
};

// The container's name in any case, with or without spaces or underscores ("SubD Sidebar", "sub_d_sidebar").
std::optional<ContainerTarget> containerTarget(const std::string& name);
// The containers' names as the menu gives them, in its order.
const std::vector<std::string>& containerNames();

}  // namespace dn
