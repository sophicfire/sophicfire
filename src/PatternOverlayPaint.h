// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 63A (docs/commands/batch63_pattern_cloth.md): the pattern overlay (core/Pattern.h, patternOverlay) painted over a
// viewport: segment colours, seams in one colour on both sides (yellow when their lengths differ), direction marks and
// names. The same painting serves the pattern view and the 3D view beside it, and the panel tests (into an image).

#include <functional>

#include <QPainter>
#include <QPointF>

#include "core/Pattern.h"

// `project`: world to the widget's pixels (a NaN point: not shown). `labels`: names drawn too.
void paintPatternOverlay(QPainter& p, const dn::PatternOverlay& ov, const std::function<QPointF(const ON_3dPoint&)>& project, bool labels);
