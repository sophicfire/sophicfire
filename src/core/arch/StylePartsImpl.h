// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49B: what the style component files share (StyleParts.cpp: classical and the dispatch; StylePartsChinese.cpp;
// StylePartsMore.cpp: medieval, modern, Japanese, Islamic, decorative). Not for use outside them.

#include <string>
#include <vector>

#include "core/arch/StyleParts.h"

namespace dn::arch::parts::impl {

inline ON_3dPoint P3(double x, double y, double z) { return ON_3dPoint(x, y, z); }

double num(const Values& a, const char* k, double def);
int whole(const Values& a, const char* k, int def);
std::string word(const Values& a, const char* k, const std::string& def);
bool yes(const Values& a, const char* k, bool def);

// Prisms in the component frame: a polygon in the x-z plane (an elevation) pushed from y0 to y1; in the x-y plane (a
// plan) from z0 to z1; in the y-z plane (a side) from x0 to x1.
void elev(Kit& k, const std::vector<V2>& xz, double y0, double y1, const std::vector<std::vector<V2>>& holes = {});
void plan(Kit& k, const std::vector<V2>& xy, double z0, double z1, const std::vector<std::vector<V2>>& holes = {});
void side(Kit& k, const std::vector<V2>& yz, double x0, double x1);
// A level box centred on x = cx, y = cy.
void boxC(Kit& k, double cx, double cy, double z0, double w, double d, double h);
// A rectangle with a hole (a frame) in the elevation plane.
void frameElev(Kit& k, double x0, double z0, double x1, double z1, double bar, double y0, double y1);
// Bars across a rectangle (x0..x1, z0..z1) in the elevation plane: `nx` upright and `nz` level bars inside it.
void gridElev(Kit& k, double x0, double z0, double x1, double z1, int nx, int nz, double bar, double y0, double y1);
// A pane (a thin closed plate) in the elevation plane.
void pane(Kit& k, const std::vector<V2>& xz, double y, double t);
// A polyline offset to both sides (a strip `w` wide) as a closed outline.
std::vector<V2> strip(const std::vector<V2>& line, double w);
// An outline offset outwards by d (a counterclockwise polygon; mitred corners).
std::vector<V2> grow(const std::vector<V2>& ring, double d);

// A spiral (48A's Ionic volute) as points from the outer start to the eye, scaled so its outer radius is 1 round the
// eye at (0, 0); `left` mirrors it.
const std::vector<V2>& voluteSpiral(bool left);
// A volute face: a disc of radius R facing along `n` (its front at `c`), the spiral raised on it, an eye.
void volute(Kit& k, const ON_3dPoint& c, const ON_3dVector& n, const ON_3dVector& up, double R, double t, bool left, bool full);
// An acanthus leaf rising from `base` along up, bending out along `out`: h high, w wide, curling out by `curl`.
void leaf(Kit& k, const ON_3dPoint& base, const ON_3dVector& out, double h, double w, double curl, bool full);

// The family builders: ok false with an empty why when the builder is not theirs.
Made buildClassical(const std::string& b, const Values& a, const Ctx& c, Kit& k);
Made buildChinese(const std::string& b, const Values& a, const Ctx& c, Kit& k);
Made buildMore(const std::string& b, const Values& a, const Ctx& c, Kit& k);

}  // namespace dn::arch::parts::impl
