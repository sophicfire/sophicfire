// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67E (docs/commands/batch67_vehicles.md "67E"): a vehicle's package read off reference pictures (MCP
// reference_image op=vehicle), in the user's modeling order: relations (how many wheels touch the ground, which way it
// faces), masses (the package's numbers), then the command that builds it (Vehicle, whose 67B body makes the surface).
//   - The side view (a plain background; batch 39's objectMask tells the vehicle from it): the ground is the lowest row;
//     the wheels are where the silhouette reaches the ground, each a circle fitted to the lower outline below the body's
//     underside; the picture is scaled by the wheel (its diameter given, or the category's), or by a length given.
//     Read: wheelbase, wheel diameter, length, the overhangs, the roof's height, ground clearance, the bonnet's and the
//     deck's heights, where the roof starts and ends, where the rear glass meets the deck.
//   - A front (or rear) view, when given, scaled by the roof's height from the side: the width and the track.
//   - The category: the nearest of the wheeled categories by the read proportions (a ranking with distances), unless
//     given.
// No image recognition beyond the silhouette and its outline; what it cannot read is said.
// Plain C++, no Qt.

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/ImageMeasure.h"
#include "core/Vehicle.h"

namespace dn::vehicle {

struct ReadOptions {
    double wheelD = 0;        // the wheel's diameter (metres) when known: the scale
    double length = 0;        // or the length (metres)
    std::string category;     // given: not guessed (its wheel diameter is the scale when neither is given)
    int facing = 0;           // +1 the front at the right of the picture, -1 at the left, 0: guess (the roof sits nearer the rear axle)
};

struct SideReading {
    bool ok = false;
    std::string why;
    double metresPerPixel = 0;
    std::string scaleFrom;                  // "the wheel diameter given", "the length given", "the sedan's wheel (assumed)"
    int groundRow = 0;
    std::vector<std::pair<double, double>> wheels;  // each wheel: centre x (pixels), diameter (pixels), rear to front
    bool facingRight = true;
    std::map<std::string, double> values;   // package values in metres (wheelbase, wheel_d, length, ...)
    std::string category;                   // the category used (given or the nearest)
    std::vector<std::pair<std::string, double>> ranking;  // the nearest categories, distance (0 best)
    std::vector<std::string> notes;         // what was guessed, what could not be read
    std::string text() const;
};

SideReading readSideView(const RgbImage& side, const ReadOptions& o = {});
// A front or rear view: the width and the track (metres), scaled so its height is the roof read from the side.
bool readFrontView(const RgbImage& front, double roofMetres, std::map<std::string, double>& values, std::vector<std::string>& notes);

// The Vehicle command line the reading comes to (lengths in model units: unitsPerMetre a metre).
std::string readingCommand(const SideReading& r, double unitsPerMetre, const std::string& language = {});

// A flat side view of a package (looking along +y, the front at the right; for tests and the window): the visible body
// and glass light, the wheels dark, on a white background, `pxPerMetre` pixels a metre with a margin round it.
RgbImage renderSideView(const Package& p, double pxPerMetre, bool frontView = false);

}  // namespace dn::vehicle
