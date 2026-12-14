// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59F (docs/commands/batch59_curved_architecture.md, "59F 幕墙"): a curtain wall on one storey of one facade, the
// default facade of large, tall, public and curved buildings (core/arch/BuildingRules.cpp chooses it and lays the
// mullion lines out over the storeys).
//
// A band is the facade's true surface between two heights (at(u, z), u the length along the facade's foot), its rows
// (the transom heights: the slab line, the top of the spandrel, mid-storey) and its mullion lines (each one's u at the
// foot and at the head: upright lines, or slanted along a principal curvature direction). Every cell between two lines
// and two rows is one panel on the four nodes on the surface: vision glass, or an opaque spandrel at the slab. Each
// panel is measured by 52D's flatness rule (core/StructureQuick.h: flat, within cold-bent glass, beyond it: a curved or
// folded panel) and its glass goes to the piece of its kind. 59B's planarize (core/Panelize.h) can move the nodes along
// the surface's normal first so every panel is flat.
//
// Light on purpose (59C2's curved ribbon frames were the heaviest part of a curved building's display): glass is one
// four-cornered face a panel (exactly flat where the panel is, a ruled twist where it is cold bent), mullions and
// transoms straight members of three faces (the face out and the two sides) from node to node, fins thin plates.
// Options: the stick look (strong mullions, transoms nearly flush) or unitized (slim even frames), vertical fins out
// from the mullions, a double skin (49B's double-skin: a second glass skin out by its gap, walkways at the slabs).
// Plain C++ and openNURBS; our own code.

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn::structure {
struct Flatness;
}

namespace dn::arch::building::curtain {

struct Params {
    double m = 1;               // model units per metre
    double module = 1.5;        // metres between mullions along the true surface
    bool stick = false;         // stick look; else unitized
    double fins = 0;            // metres the fins stand out (0: none)
    double mullion = 0;         // metres a mullion is wide (0: the system's own, 55 mm unitized, 65 mm stick)
    double mullionDepth = 0;    // metres a mullion stands out from the glass (0: the system's own, 50 mm, 90 mm stick)
    double transom = 0;         // metres a transom is high (0: 55 mm)
    bool doubleSkin = false;
    double skinGap = 0.8;       // metres between the skins (49B's double-skin)
    bool planarize = false;     // 59B: the nodes moved so every panel is flat
    bool detailed = true;       // false: glass and spandrels only (whole districts)
};

using SurfaceAt = std::function<ON_3dPoint(double u, double z)>;
using NormalAt = std::function<ON_3dVector(double u, double z)>;

struct Band {
    SurfaceAt at;               // the true surface
    NormalAt normal;            // outward, unit
    double L = 0;               // the facade's length at its foot
    bool closed = false;        // wrapped all the way round: line K-1's cell runs to line 0
    bool straight = false;      // one upright plane (panels flat; simple detail merges the columns)
    std::vector<double> rows;   // transom heights, foot first
    std::vector<char> spandrel; // per row of cells (rows.size() - 1): opaque
    std::vector<double> u0, u1; // each mullion line's u at the foot row and at the head row (open: first 0, last L)
    std::vector<char> strong;   // per line: a primary mullion (card 48D's armature lines): wider and standing out more
    bool last = false;          // an open run's last mullion too (else the next facade's first stands there)
    bool head = false;          // the head row's transoms too (the facade's top band)
};

// Faces as four corners each (counterclockwise seen from outside).
struct Quads {
    std::vector<ON_3dPoint> pts;
    std::vector<std::array<int, 4>> quads;
    std::vector<int> bay;        // per quad: its column (mullion bay)
    std::vector<double> bearing; // per quad: degrees clockwise from north it looks to (-1: level)
    double area = 0;
    void add(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, const ON_3dVector& want, int bay);
    bool empty() const { return quads.empty(); }
};

struct Out {
    Quads glass[3];              // vision glass by kind: flat, cold-bent, curved or folded
    Quads spandrel, frame, fins, skin, skinFrame, walkway;
    int kinds[3] = {0, 0, 0};    // every panel (vision and spandrel) by kind
    int vision = 0, spandrels = 0, columns = 0;
    double glassArea = 0, spandrelArea = 0;  // model units squared
    double maxWarp = 0, maxWarpShare = 0;    // model units, and over the diagonal
    double planarMove = 0;       // the most a node was moved to make panels flat (model units)
};

// One band of curtain wall into `out`.
void build(const Band& b, const Params& p, const dn::structure::Flatness& f, Out& out);

// The panels of a band measured only (no geometry): kinds counted into kinds[3] (the grid chooser's dry run).
void measure(const Band& b, const Params& p, const dn::structure::Flatness& f, int kinds[3]);

// Equal arc-length lines along a run of length L about `module` apart (model units): open runs from 0 to L (both ends
// lines), wrapped runs K lines from `start`.
std::vector<double> divide(double L, double module, bool closed, double start = 0);

// The slope du/dz of the principal curvature direction nearest upright at (u, z), from the surface's derivatives over
// hu and hz (0 where there is none: a plane, a cylinder's upright lines, an umbilic). At most `most`.
double principalSlope(const SurfaceAt& at, const NormalAt& normal, double u, double z, double hu, double hz, double most = 0.7);

}  // namespace dn::arch::building::curtain
