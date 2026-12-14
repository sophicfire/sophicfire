// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card MTOOLS (docs/commands/model_tools.md): a SubD's control net cut along where a field crosses a level: a tilted plane
// (DrawCut Shape=Plane on a SubD: Cut keeps one side, Slice both) or a line drawn on it (DrawCut Mode=Gap: panels with a
// gap between them, like a hard-surface model's panel seams). Edges the level crosses are split, faces it crosses are cut
// in two between the new points, and each side's faces kept; the open border left is closed with faces (a closed object
// stays closed) and its edges creased (sharp lips) or given a tight loop (soft lips).
//
// Our own construction and code (openNURBS has no SubD cutting; the net is edited as plain lists, core/SubDNet.h).

#include <functional>
#include <string>
#include <vector>

#include "core/SubDNet.h"

namespace dn {

// A signed distance, positive on the side kept first.
using SubDField = std::function<double(const ON_3dPoint&)>;

// The part of `net` where field > level (sign +1) or field < level (sign -1), cut along field == level. `cap` closes each
// closed loop of the cut's border with faces; `sharpLips` creases the border (else a narrow loop is added beside it). The
// pieces that do not touch each other are given apart. Empty with `why` when nothing is on that side.
std::vector<SubDNet> subdSide(const SubDNet& net, const SubDField& field, double level, int sign, bool cap, bool sharpLips,
                              std::string* why = nullptr);

// The field of a plane: the signed distance from it along its normal.
SubDField planeField(const ON_Plane& plane);
// The field of a line drawn in `plane` (points in the plane's x,y): the signed distance from it measured in the plane (the
// height along the plane's normal does not count), positive on its left. An open line runs on straight past its ends; a
// closed one is positive inside.
SubDField lineField(const ON_Plane& plane, const std::vector<ON_2dPoint>& pts, bool closed);

}  // namespace dn
