// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67E: a vehicle package as a line drawing (the house diagram grammar: people red, glass and water blue-grey, wheels
// and trim dark), from the side or three-quarters from the front. Shared by the preview tool
// (tools/vehicle_previews) and the Vehicle window, which paints the sheet with JewelrySheetPaint's jewelryTileImage.
// No Qt: the window's build thread makes the sheet, the window's thread paints it.

#include "core/Diagram.h"
#include "core/Vehicle.h"

namespace dn::vehicle {

extern const ON_3dVector kSideView;          // (0, -1, 0.04): from the left side, the front at the right
extern const ON_3dVector kThreeQuarterView;  // (0.85, -1, 0.55): from the front left, above

// The drawing role a package part takes.
std::string drawingRole(const std::string& role);
// The package drawn from `from`. outsideOnly: a car's people, power and luggage left out (they sit inside the body; the
// line drawing paints whole parts far to near, so a large body surface can come out under the boxes inside it).
DiagramSheet vehicleSheet(const Package& pk, const ON_3dVector& from, bool outsideOnly = false);

}  // namespace dn::vehicle
