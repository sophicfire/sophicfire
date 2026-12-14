// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 65C (docs/commands/batch65_arch_style_quality.md, "65C"): a style's type and scale. Some styles are their plan
// type more than their facade: a siheyuan is one storey of halls round a court, a tulou a round ring four storeys high.
// Laid over any mass they used to be squashed into its shape (a siheyuan on a 12 m block became four storeys under a
// pitched roof). A style's `typology` layer says what it wants:
//   {"plan": "siheyuan", "storeys": 1, "storeys_min": 1, "storeys_max": 1, "court_share": 0.4, "ring_depth": 7,
//    "size_min": 14, "size_max": 48}
// and ArchStyle has two ways with a mass (Typology=Keep|Regroup; the style window's "Mass: Keep / Regroup by style"):
//   - Keep (the default): the mass stays as it is; when it does not suit the type, a warning says how far off it is
//     ("Beijing siheyuan is one storey of halls round a court; this mass is 12 m high, about 4 storeys");
//   - Regroup: the mass's footprint is laid out again by the type (a one-storey courtyard ring, a round ring, a court
//     with a gallery round it ...), as new masses the building stands on; the original mass is kept on its own layer.
// Each layout is a method on the footprint's oriented box, never a copy of a building's plan or dimensions. The type's
// measures (ring_plan, court_count, court_gallery, eave_height, court_depth) are registered here, beside card 65A's.
// Plain C++, no Qt.

#include <memory>
#include <string>
#include <vector>

#include "core/nodes/Json.h"

class ON_Brep;
class ON_Geometry;

namespace dn::arch::typology {

using Json = dn::json::Value;

// The plan types, in the order the format lists them.
const std::vector<std::string>& planTypes();
// A plan type's Chinese name ("siheyuan" -> "四合院").
std::string planTypeZh(const std::string& plan);

// What a style's typology layer says (lengths in metres). `has` false when the style writes none.
struct Spec {
    bool has = false;
    std::string plan = "single";  // single, courtyard, siheyuan, round, gallery, skywell, fortress, staggered, point, row (65E-1)
    int storeys = 0, storeysMin = 0, storeysMax = 0;
    double storeyHeight = 0;  // the typical storey (0: the style's proportion)
    double groundHeight = 0;  // the ground storey (0: the style's proportion)
    double topHeight = 0;     // the top storey (0: the style's proportion)
    double courtShare = 0;    // the courts over the plan they lie in (0: none)
    double ringDepth = 0;     // the ranges round a court, wall to wall (0: from courtShare)
    double gallery = 0;       // a gallery round the courts (or round the outside: staggered), its depth (0: none)
    int courts = 0;           // courts one behind the other (0: as many as the footprint's length takes, at most 3)
    double sizeMin = 0, sizeMax = 0;  // one building's side
    std::string note, noteZh;  // what the type is, in words
};
Spec read(const Json& style);

// A mass as the typology sees it: its foot's oriented box and its height, metres.
struct MassShape {
    bool ok = false;
    double width = 0, depth = 0;  // width >= depth
    double height = 0;
    bool hasCourt = false;        // its foot has a hole
};
MassShape shapeOf(const ON_Geometry& mass, double unitsPerMetre, double tol);

// The storeys a style makes of a mass this high (as Building Rules counts them).
int storeysFor(const Json& style, const Spec& t, double heightMetres);

// Keep: how far the mass is from the type. Empty when it suits (or the style has no typology).
struct Judgement {
    bool poor = false;
    int storeys = 0;                 // what the mass gives under the style
    std::vector<std::string> en, zh; // one line each
};
Judgement judge(const Json& style, const MassShape& mass);
// The same over several masses (the first poor one said; how many are poor).
Judgement judge(const Json& style, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double unitsPerMetre, double tol);

// Regroup: the footprint laid out again by the type.
struct Regrouped {
    bool ok = false;
    std::string why;
    std::vector<std::shared_ptr<ON_Brep>> masses;  // closed solids, model units, standing where the mass stood
    Json style;                                    // the style as the layout needs it (a gallery round the courts ...)
    std::string said, saidZh;                      // "a one-storey courtyard ring, 40 x 40 m, court 25 x 26 m"
    int courts = 0, storeys = 0;
    // Card 65F: a layout of separate masses that are one building (a siheyuan's halls and gate): each mass's role
    // ("main", "gate" or ""; empty list: no roles) and its group (the original mass's number; -1: a building of its own).
    // Building Rules builds a group as one building (BuildingShape.h); the masses carry them as attributes.
    std::vector<std::string> roles;
    std::vector<int> groups;
};
Regrouped regroup(const Json& style, const ON_Geometry& mass, double unitsPerMetre, double tol);
// Every mass, each laid out on its own footprint.
Regrouped regroup(const Json& style, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double unitsPerMetre, double tol);

// The type's measures, added to the architecture's table (core/arch/ArchFit.h). Done once.
void registerMeasures();
std::vector<std::string> measureNames();

}  // namespace dn::arch::typology
