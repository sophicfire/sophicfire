// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// FlatPanels, the second half (docs/commands/flat_panels.md section 5): what carries the panels and covers their joints.
//
//   lining          from the strips' sides down to the panels' faces, round every opening
//   cover strips    over the joints, all of one width all along, the border too: they hide the uneven joints
//   clips           through the joints, from the strips down to the frame
//   panels
//   pads            from a panel's back down to the frame, one at each side
//   frame           under the joints, all of one width
//
// The strips' width and the frame's are worked out: the least that still reaches over (under) every panel's edge, as the
// gaps are uneven. For studying a design: nothing is worked out about strength, fixing or weather. The idea is the user's
// own Panelizer project's, written again here.

#include <memory>
#include <string>
#include <vector>

#include "core/FlatPanels.h"

namespace dn {

struct FlatFrameOptions {
    bool frame = false, covers = false, fixings = false;
    bool edge = true;    // the border closed: a thin wall along the object's open edges, from the strips to the frame
    bool lining = true;  // the strips turned down round each opening, to the panel's face: no gap seen from the side
    // 0: worked out
    double frameWidth = 0, coverWidth = 0, frameDepth = 0, standoff = 0;
    bool any() const { return frame || covers; }
};

struct FlatFrameResult {
    double frameWidth = 0, coverWidth = 0;    // as made
    double frameNeeds = 0, coverNeeds = 0;    // the widths that reach every panel (not more than 0.42 of the size)
    double frameLeast = 0, coverLeast = 0;    // what they would be if every gap were the least one
    double coverThin = 0, coverWide = 0, frameThin = 0, frameWide = 0;  // the narrowest and widest place, measured
    double edgeThick = 0;  // the wall along the open edges, and how far out past them it stands to go round the panels
    double edgeOut = 0;
    double frameDepth = 0, coverDepth = 0, standoff = 0;
    int bare = 0;      // panel sides the strips (when there are none: the frame) do not reach over
    struct PanelSide {
        int panel = 0, side = 0;
    };
    std::vector<PanelSide> coverBare, frameBare;  // sides left in sight; sides with no frame under them
    int leftOut = 0;   // places too small for strips this wide
    int pads = 0, clips = 0, missing = 0;     // fixings; those that find no place
    std::shared_ptr<const ON_Mesh> frame, covers, fixings;  // each closed
};
FlatFrameResult flatFrame(const FlatPanelResult& r, const FlatPanelOptions& p, const FlatFrameOptions& o);

// Other numbers of types and sizes tried: the ones worth choosing between.
struct FlatPanelPlan {
    std::string name;  // Best, FewestTypes, NarrowestStrips
    int types = 0, panels = 0, tight = 0;
    double size = 0, frameWidth = 0, coverWidth = 0, gapMost = 0, cost = 0;
    bool passes = false;  // no joint too narrow, every panel reached
};
// `tried`: how many were. Empty plans: none could be made.
std::vector<FlatPanelPlan> flatPanelPlans(const FlatPanelBase& b, const FlatPanelOptions& p, double gap, const FlatFrameOptions& o, int* tried = nullptr);

}  // namespace dn
