// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E: a vehicle package as a line drawing (VehicleSheet.h); moved here from tools/vehicle_previews (card 67A).
#include "core/VehicleSheet.h"

#include <algorithm>
#include <cmath>

namespace dn::vehicle {

const ON_3dVector kSideView(0.0, -1.0, 0.04);
const ON_3dVector kThreeQuarterView(0.85, -1.0, 0.55);

namespace {

// Card 67E: from the side, the faces looking straight at the viewer get one tone: the three-tone shading (a light grey
// facing the drawing's left, a darker grey facing its right) split a car's flat flank into grey blotches wherever its
// normal leaned a hair forward or back (the 67B-67D "grey patches": the body is smooth, its zebra is clean).
const DiagramStyle& tileStyle(bool side)
{
    static const DiagramStyle s3 = [] {
        DiagramStyle d = diagramStyle();
        d.id = "vehicle-tile";
        d.hiddenEdges = "none";
        d.groundPlate = 0;
        d.band = 0;
        d.tileWidth = 300, d.tileHeight = 300;
        d.marginSide = 10, d.marginTop = 10, d.marginBottom = 10;
        d.drawScale = 0.5;
        d.ruleGhosts = false;
        d.colors["paper"] = DiagramColor::parse("#e9e9e5");
        return d;
    }();
    static const DiagramStyle s1 = [] {
        DiagramStyle d = s3;
        d.id = "vehicle-tile-side";
        d.colors["side_dark"] = d.color("side_light");
        return d;
    }();
    return side ? s1 : s3;
}

}  // namespace

std::string drawingRole(const std::string& role)
{
    if (role == "person") return "operated";
    if (role == "glass" || role == "waterline" || role == "pane" || role == "window") return "water";
    if (role == "wheel" || role == "gear" || role == "keel" || role == "mast" || role == "trim") return "program:trn";
    if (role == "power" || role == "engine") return "program:off";
    if (role == "luggage") return "program:com";
    return "";
}

DiagramSheet vehicleSheet(const Package& pk, const ON_3dVector& from, bool outsideOnly)
{
    DiagramRequest rq;
    rq.style = &tileStyle(std::fabs(from.x) < 1e-6 * from.Length() || std::fabs(from.y) < 1e-6 * from.Length());
    rq.metersPerUnit = 1;
    rq.columns = 1;
    rq.clipBelowGround = false;
    rq.view.kind = DiagramViewKind::Axon;
    rq.view.from = from;
    DiagramStep step;
    step.legend = false;
    double zmin = 1e300;
    for (const Part& part : pk.parts) {
        if (!part.geometry || part.role == "ground" || part.role == "well" || part.hidden || part.role == "cage") continue;
        if (outsideOnly && pk.family == "car" && (part.role == "person" || part.role == "power" || part.role == "luggage")) continue;
        DiagramObject o;
        o.geometry = part.geometry;
        o.role = drawingRole(part.role);
        step.objects.push_back(std::move(o));
        zmin = std::min(zmin, part.geometry->BoundingBox().m_min.z);
    }
    rq.ground = zmin < 1e299 ? zmin : 0;
    rq.steps = {std::move(step)};
    DiagramSheet sheet = buildDiagram(rq);
    for (DiagramTile& tile : sheet.tiles)
        tile.items.erase(std::remove_if(tile.items.begin(), tile.items.end(), [](const DiagramItem& it) { return it.kind == DiagramItem::Kind::Text; }), tile.items.end());
    return sheet;
}

}  // namespace dn::vehicle
