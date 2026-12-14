// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card FORMUSE (docs/commands/batch61_form_styles.md "FORMUSE"): a form language applied to a real base. The order is
// the base first (base_surface: a SectionCage cage planned at the outline's turns, a structure line at each turn, checked
// for likeness), then the language as the "how" (radius tiers, split lines, where the details gather). This file holds
// what the executor needs to work on such a base and to say what it kept:
//   - the base's named loops (SectionCage's creases, tight pairs and soft lines, openings' rims) read off its object as
//     chains of points on its smooth surface, so grooves can follow them and the result can say they were kept;
//   - a SubD base made NURBS (ToNURBS's conversion) for the moves that cut and round polysurfaces, said in a note;
//   - the likeness of a result to the base it was made on (each view's silhouette overlap), so a language that moved
//     the big form too far is said, never passed quietly.
// No Qt.

#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/SubD.h"
#include "opennurbs.h"

namespace dn::form {

// A named line of a base: one or more chains of points on its smooth surface (a lengthwise line of a mirrored cage is
// two chains, one each side; a ring is one closed chain).
struct BaseLoop {
    std::string name;
    std::vector<std::vector<ON_3dPoint>> chains;
    std::vector<bool> closed;   // per chain
    bool ring = false;          // a station's ring (true) or a lengthwise line (false)
    bool soft = false;          // named only (a gentle turn, or a line kept for later steps: a split line's place)
    double tight = 0;           // a tight pair of support loops at radius `tight` (a crisp turn)
    bool rim = false;           // an opening's rim (NAME.rim)
};

// The named loops of a SectionCage base (its user texts base.handle.NAME / cage.loop.NAME and its spec); empty when
// the object is not such a base.
std::vector<BaseLoop> baseLoopsOf(const Document& doc, ObjectId id);
// The same for a SubD and the texts it carries (tests, the test bases).
std::vector<BaseLoop> baseLoopsOf(const ON_SubD& subd, const std::vector<std::pair<std::string, std::string>>& userStrings);

// A loop's chains as one path: a closed chain as it is; a lengthwise line's two mirrored chains joined end to end across
// the ends of the body, the joins pulled onto `body`'s surface (the shortest way over the cap). Points `step` apart at
// most (0: as the chains give them). Empty when the loop has no chain.
std::vector<ON_3dPoint> loopPath(const BaseLoop& loop, const ON_Brep* body, bool& closed);

// A SubD base made NURBS for the moves that need a polysurface (ToNURBS's conversion); null with why. Card FORMFIX: with
// `merge` (the default) as ToNURBS Merge=Yes: the patches that are one smooth piece made one surface (the vessel base:
// 544 patches to 85 faces, so the kernel's cuts and rounds are quicker and close up); `stats` the counts.
std::shared_ptr<const ON_Geometry> baseAsNurbs(const ON_SubD& subd, double tol, std::string& why, bool merge = true, SubDToBrepStats* stats = nullptr);

// The share (0..1) of a loop's points lying on `result` within `within` (model units): 1 the line is still on the
// surface everywhere.
double loopKept(const ON_Geometry& result, const BaseLoop& loop, double within);

// Each view's silhouette overlap (IoU) of `result` against `base` (side, top, front); the lowest, and its view. -1 when
// it could not be measured.
struct BaseLikeness {
    double lowest = -1;
    std::string view;
    std::vector<std::pair<std::string, double>> views;
    std::string why;
};
BaseLikeness likenessToBase(const ON_Geometry& base, const ON_Geometry& result);
// The drop in likeness a language may make on a base before it is said (an overlap under 1 - this in any view).
constexpr double kLikenessDropAllowed = 0.15;

// Card FORMUSE: the two test bases made the base-surface way with SectionCage (stations at the outline's turns, a
// structure line at each turn sized by its radius, moderate density), in millimetres: "shell" a hand-held product shell
// (130 x 52 x 24) and "vessel" a lamp or vessel body (84 across, 100 high). Its SectionCage line, for tests and docs.
std::string testBaseLine(const std::string& which);

}  // namespace dn::form
