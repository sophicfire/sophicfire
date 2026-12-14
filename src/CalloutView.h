// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39I (docs/commands/callout.md): how callouts look in the viewports and what the window keeps while the user
// works with them (shown or not, hovered, selected, the region's picked points, a drag in progress). Drawn by
// ViewportWidget::drawCallouts (CalloutView.cpp) on top of everything; worked by MainWindowCallouts.cpp.

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <QColor>
#include <QLineF>
#include <QPointF>
#include <QRectF>

#include "core/Callouts.h"

class ViewportWidget;

// Where a callout was drawn in one viewport (for hovering, clicking and dragging).
struct CalloutHit {
    int number = 0;
    QPointF anchor;
    QRectF badge, bubble;  // bubble empty when only the badge shows
    // The region's handles: a point's index, or -1 the sphere's centre, -2 its radius handle.
    std::vector<std::pair<int, QPointF>> handles;
    // A polyhedron's or cage's edges as drawn (point indices and the screen line).
    std::vector<std::pair<std::pair<int, int>, QLineF>> edges;
};

struct CalloutUi {
    bool shown = true;
    int hover = 0;     // the callout under the cursor (0: none)
    int selected = 0;  // the callout picked (its region's handles show)
    std::set<int> points;  // the selected callout's picked region points (-1: a sphere's centre, -2: its radius)
    int hoverHandle = -100;
    // A drag in progress: the region (or bubble place) as it would be, drawn instead of the stored one.
    bool dragging = false;
    std::optional<dn::CalloutRegion> dragRegion;
    std::optional<QPointF> dragBubble;  // the bubble's offset while it is dragged
    std::string readout;                // the size beside the handle while dragging
    QPointF readoutAt;
    std::vector<dn::RegionContent> live;  // what comes inside while dragging (tinted)
    std::optional<QRectF> pointBox;       // a window over region points (screen, in the viewport dragged in)
    const ViewportWidget* boxIn = nullptr;
    std::map<const ViewportWidget*, std::vector<CalloutHit>> hits;
};
CalloutUi& calloutUi();

// The kind's colour (done: grey), a little lighter in the dark theme.
QColor calloutColor(dn::CalloutKind kind, bool done, bool dark);
// A callout's badge, the viewports' and the Callouts panel's (card 39I2): a disc of radius R in the kind's colour, a
// white rim and a soft shadow, its number in white (done: a tick); `selected`: a ring round it. In the painter's font.
void drawCalloutBadge(class QPainter& p, const QPointF& at, double R, const dn::Callout& c, bool dark, bool selected);
// Whether the app shows its dark theme.
bool calloutDarkTheme();
