// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N item 13): numbers for laying things out. A row of numbers
// shaped by a function (a gaussian bump, an S-curve, an arc, a sine, random midpoint displacement), a row scaled so it
// adds up to a given total, values snapped to the nearest allowed one (standard stone sizes, a module, stock widths) with
// the total kept when asked, and a row made symmetric. The same numbers grade stones along a band and window bays along a
// facade: only what they are measured in changes. Plain C++.

#include <string>
#include <vector>

namespace dn::numbers {

enum class RowShape { Gaussian, SCurve, Arc, Sine, Midpoint, Linear };
const std::vector<std::string>& rowShapeNames();  // Gaussian, SCurve, Arc, Sine, Midpoint, Linear
bool rowShapeNamed(const std::string& text, RowShape& out);

// `count` numbers from `from` (the ends) to `to` (the peak, or the far end for SCurve and Linear). `shape` (0..1) is the
// function's own value: the bump's width, the S's steepness, the sine's waves, the midpoint roughness. Seeded (Midpoint).
std::vector<double> distribute(RowShape s, int count, double from, double to, double shape = 0.5, int seed = 1);

// The row scaled so it adds up to `sum` (false when it adds up to 0).
bool fitSum(std::vector<double>& row, double sum);

enum class SnapMode { Nearest, Down, Up };
struct SnapResult {
    std::vector<double> values;
    double total = 0;
    double off = 0;  // total minus the sum asked for (0 when none was asked, or it was met)
};
// Each value moved to an allowed one (nearest, the next below, the next above). With `keepSum` (> 0) values are then
// moved one allowed step at a time, the ones that were rounded most first, until the total is as near the sum as the
// allowed values let it be.
SnapResult snap(const std::vector<double>& row, std::vector<double> allowed, SnapMode mode, double keepSum = 0);

// The row and its mirror: a b c -> a b c c b a, or with `sharedMiddle` a b c b a.
std::vector<double> symmetric(const std::vector<double>& row, bool sharedMiddle);

}  // namespace dn::numbers
