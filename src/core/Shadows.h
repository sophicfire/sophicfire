// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Shadows (docs/commands/shadows.md): the sun's place from a date, a time and where on earth, and whether the viewports
// show the shadows it casts. One setting for the program, remembered between sessions by the window.

#include <functional>
#include <optional>

#include "opennurbs.h"

namespace dn {

struct ShadowSettings {
    bool on = false;
    int year = 2026, month = 11, day = 15;
    double hours = 14.0;   // local time, 14.5 = 14:30
    double latitude = 30;  // degrees north
    double longitude = 120;  // degrees east
    double timeZone = 8;   // hours ahead of UTC
    double strength = 0.55;  // how dark a shadow is: 0 none, 1 black where the sun does not reach
    bool ground = true;    // the world XY plane (z = 0) catches shadows
    bool operator==(const ShadowSettings&) const = default;
};

const ShadowSettings& shadowSettings();
void setShadowSettings(const ShadowSettings& s);
std::function<void()>& shadowSettingsChanged();

// The way to the sun (unit; x east, y north, z up) from the settings, or nothing when it is below the horizon. Its
// azimuth (degrees from north towards east) and altitude (degrees above the horizon) in `az` / `alt` when given.
std::optional<ON_3dVector> sunDirection(const ShadowSettings& s, double* az = nullptr, double* alt = nullptr);

// The time zone goes with the longitude (15 degrees an hour). `zoneFits`: the zone is one a place there could keep (within
// 4 hours; no real clock is farther off). `setLongitude` moves the place and, when the zone is more than an hour and a half
// off the new place's sun, sets the zone from the longitude.
bool zoneFits(double longitude, double timeZone, double hours = 4);
void setLongitude(ShadowSettings& s, double longitude);

// World to the sun's clip space (an orthographic view along the sunlight) holding `casters` and where their shadows fall
// on the ground (z = 0) when `ground`; depth -1 nearest the sun.
ON_Xform sunClip(const ON_3dVector& toSun, const ON_BoundingBox& casters, bool ground);

}  // namespace dn
