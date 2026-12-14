// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card CAGE3 (docs/commands/section_cage.md, "CAGE3"): where the sections go, read the way a structure drawing is
// built: the axis first, then a section at each place where the outline turns along it (an end, a step, the foot of a
// rise, a peak, the edges and the middle of an arch cut out of the lower outline), each with the reason it is there.
// Between those places the form runs on calmly, so no section is needed there. Methods only: nothing here knows what
// the object is. No Qt.

#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Likeness.h"

namespace dn {

struct StationPick {
    double at = 0;         // along the axis
    std::string why;       // the outline's turn that put it there
    double strength = 0;   // degrees the outline turns there (ends and arches ranked above every turn)
};

struct StationPickOptions {
    int maxCount = 14;        // at most this many (the ends and arches first, then the strongest turns)
    double minGap = 0.02;     // no two closer than this share of the length
    double minTurn = 12;      // degrees: an outline turning less is calm
    double endInset = 0.025;  // the end stations this share of the length in from the ends (the caps bulge past them)
    int bins = 240;           // samples along the axis
};

// The outlines of `soup` along `axis` (the up axis is z unless the axis is z, then y): the top and the bottom seen from
// the side, and the half width seen from above, each sampled at `bins` places by cutting the triangles there; their
// turns (over a window about 1.5 % of the length) picked as stations. `notes` says what was found and left out.
std::vector<StationPick> stationsFromOutline(const TriSoup& soup, int axis, const StationPickOptions& o, std::string& notes);

// The soup cut by the plane square to `axis` at `at`: its cut as polylines (segments chained end to end).
std::vector<std::vector<ON_3dPoint>> sectionLoops(const TriSoup& soup, int axis, double at);

// ---- card CAGE4 (docs/commands/section_cage.md, "CAGE4"): moderate density from the reference itself

// Fill stations between the given ones by the angle rule along the length: `sectionAt(a)` gives a section at any place
// (the same count of points, in the same order, everywhere: its columns are the lengthwise lines); between each two
// stations the lines' turning is summed (the 80th percentile over the columns, so one noisy column does not decide) and
// the gap gets enough stations for about `deg` degrees a gap and at most `maxGap` long, placed by turn and length
// together. The given stations are kept with their reasons; each fill says why it is there.
std::vector<StationPick> fillStations(const std::vector<StationPick>& given, const std::function<std::vector<ON_3dPoint>(double)>& sectionAt, double deg,
                                      double maxGap, int bins = 160);

// The reference read as half sections along `axis`: at each of `bins` places the cut, and on it the farthest crossing
// of `rays` rays from the cut's middle (a centre on the mirror plane, the rays spread by angle over the half from the
// top round to the bottom, scaled by the reference's half width and half height, both sides of the plane read). A ray
// that finds nothing, or finds the surface well inside where the places before and after it along the length have it
// (a wheel arch with the wheel taken out, a gap between parts), is broken there: it is filled by interpolating between
// the nearest good places along the length on either side (never by copying one neighbour); what is still missing at
// an end is filled from the neighbouring rays at the same place.
struct RefSectionOptions {
    int axis = 0;
    int rays = 121;
    int bins = 200;
    bool closeBottom = false;  // false: each section ends at its lower outer corner (an open bottom)
    int calm = 8;              // passes of light smoothing along the length (a faceted reference)
};
struct RefArch {
    double from = 0, to = 0;  // along the axis: where the lower side was broken (filled)
    double crown = 0;         // the highest filled point's height
    double bottom = 0;        // the lower edge's height there
};
struct RefSections {
    bool ok = false;
    std::string why;
    int axis = 0, C = 1, U = 2;
    double lo = 0, hi = 0;         // the reference's extent along the axis
    double halfW = 1, halfH = 1;   // the scale of the rays
    std::vector<double> at, zc;    // per place: where, the rays' centre height
    std::vector<std::vector<double>> r;          // [place][ray] distance along the ray (in its scale)
    std::vector<std::vector<char>> filled;       // [place][ray] filled (broken there)
    std::vector<double> theta;     // each ray's angle (radians, pi/2 the top)
    std::vector<double> endAt;     // each place's own end ray (its lower outer corner, calmed along the length)
    int endRay = 0;                // the half section's last ray (its lower outer corner, or the bottom's centre)
    int filledRays = 0;            // places x rays filled
    std::vector<RefArch> arches;   // runs where the lower side was broken
    std::string notes;
};
RefSections readRefSections(const TriSoup& soup, const RefSectionOptions& o);
// The half section at `at` (rays 0..endRay), interpolated between the places either side, in model coordinates.
std::vector<ON_3dPoint> refSectionAt(const RefSections& s, double at);

// SectionCage FromRef=: the table read off the reference: stations where its outline turns plus fill stations by the
// angle rule (or the stations given), each station's half section sliced from it (arches and gaps filled), its corner
// lines found (turns over `cornerDeg` that most stations share: each a named lengthwise line, a tight pair of support
// loops sized by the reference's turn radius there, or a soft line when the turn is wide), rings across at the top
// outline's turns, then each section resampled by curvature (cageAutoPoints). Fills spec's stations, creases and caps'
// bulges; `stationWhy` says why each station is there; `notes` what was read and filled, with Opening= words for the
// arches found.
struct RefCageOptions {
    bool autoStations = true;
    std::vector<double> stations;  // when not auto
    int maxTurnStations = 14;
    bool fill = true;
    double fillDeg = 15;           // degrees a station gap may turn
    double maxGapShare = 1.0 / 20;  // the longest station gap, a share of the length
    double spanDeg = 15;           // Points=auto: degrees a span of a section may turn
    double maxSpan = 0;            // its longest span (0: from the stations' spacing)
    double cornerDeg = 20;         // a section's corner: it turns more than this over a short stretch
    double cornerShare = 0.25;     // ... at this share of the stations or more (a line along part of the length)
    bool support = true;           // corner lines as tight support pairs (else soft named lines)
    int fair = 8;                  // passes fairing the stations along the length (the fill stations by a half a pass)
    double fairTurn = 0.15;        // ... the turn stations by this much a pass (0: kept as read)
    bool rings = true;             // rings across at the top outline's turns
    RefSectionOptions read;
};
struct CageSpec;
bool cageFromReference(const TriSoup& soup, const RefCageOptions& o, CageSpec& spec, std::vector<std::string>& stationWhy, std::string& notes,
                       std::string& why);

}  // namespace dn
