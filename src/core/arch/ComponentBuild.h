// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 50A (docs/commands/components.md): component types built. The Sketch builders (sketch.*) call the Sketch
// tools' own modelling functions (core/Sketch1001.h) with the type's recipe arguments; 35A's arch.opening is built by
// the door and window objects themselves (core/arch/ArchObjectBuild.cpp) and 45C's facade.opening by Building Rules
// (core/arch/BuildingRules.cpp), each reading the same arguments. Plain C++, no Qt.

#include <string>

#include "core/Sketch1001.h"
#include "core/arch/ComponentType.h"
#include "core/arch/StyleParts.h"

namespace dn::component {

// Where a Sketch type is built. Face builders: `src` and `face` (the picked face; sketch.through_wall and sketch.opening
// change `out` in place, which is a copy of src); stairs: the two points `a` and `b`.
struct SketchTarget {
    SketchModel* out = nullptr;
    const SketchModel* src = nullptr;
    int face = -1;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;  // the click on the face
    // sketch.through_wall: placed exactly (below 0: by the click); the frame goes into frameOut, the place into placed.
    double left = -1, right = -1, sill = -1;
    SketchModel* frameOut = nullptr;
    s1001::Placed* placed = nullptr;
    ON_3dPoint a = ON_3dPoint::UnsetPoint, b = ON_3dPoint::UnsetPoint;
    double unit = 1;  // model units per millimetre
};

struct Built {
    bool ok = false;
    int count = 0;  // louvres, holes, bars ... (1 for a single part)
    std::string why;
};

// Builds a Sketch type with these parameter values (model units; see defaults()). Refused for other builders.
Built buildSketch(const Type& t, const Values& params, SketchTarget& target);
// The builder families.
inline bool isSketchBuilder(const std::string& b) { return b.rfind("sketch.", 0) == 0; }

// 35A's arch.opening: the frame and leaf / pane sizes of a door or window type (model units, before the limits the
// wall and the opening's width put on them).
struct OpeningKit {
    bool door = false;
    double frameWidth = 0, frameDepth = 0, leaf = 0, glass = 0;
};
bool openingKit(const Type& t, const FromMm& fromMm, OpeningKit& out, std::string* why = nullptr);

// 45C's facade.opening: the layout rule and the frame of a facade opening type (model units).
struct FacadeKit {
    std::string layout;
    double reveal = 0, frameDepth = 0, frameWidth = 0, mullion = 0, paneWidth = 0, paneWidthTall = 0;
};
bool facadeKit(const Type& t, const FromMm& fromMm, FacadeKit& out, std::string* why = nullptr);
// The library facade type for a 45C window word (punched, french, door, curtain, ribbon, shopfront, lattice).
std::string facadeTypeFor(const std::string& word);

// ---- card 49B (docs/commands/style_components.md): style components, builders style.* (core/arch/StyleParts.h).
inline bool isStyleType(const Type& t) { return dn::arch::parts::isStyleBuilder(t.builder); }
// A style type's module in model units: its "module" parameter (a length), or the fen of its cai-fen "grade".
double styleModule(const Type& t, const Values& params, const FromMm& fromMm);
// A style type's parameters: its defaults with `over` laid on (numbers in modules, words for choices, 0 / 1 for
// yes / no; "module" a length in model units, "grade" a whole number).
Values styleParams(const Type& t, const Values& over, const FromMm& fromMm);
// A style type built into a kit at the kit's place (its own frame: x along, y out, z up).
dn::arch::parts::Made buildStyle(const Type& t, const Values& over, const FromMm& fromMm, bool full, dn::arch::parts::Kit& k);
// A type named by its id or one of its aliases (any case; spaces and _ as -), from a document's types and the
// library; empty when none is.
std::string typeIdFor(const Document* doc, const std::string& name);

}  // namespace dn::component
