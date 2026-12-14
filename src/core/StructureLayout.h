// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 52C (docs/commands/batch52_structure.md, "52C"): a candidate structural system drawn on a form. Concept only, to be
// confirmed by a structural engineer.
//
// One of 52A's systems (data/struct_systems) is laid out on the form the way data/struct_layout/layouts.json says: its
// structural lines from a grid source (each system has its own, which can be changed): principal curvature lines
// (core/CurvatureLines.h; triangles round an umbilic), geodesics, even quads (isoparametric lines at about equal
// lengths), triangles, parallel slices both ways, arch lines in one direction with purlins, ribs along the larger
// curvature, a diagrid (angle, storeys a module), a two-layer space frame, planar trusses; shells thickened (OffsetSrf's
// thickening, a mesh when that fails); a regular frame of columns and beams inside the form with brackets out to the
// skin (where the skin is farthest from the frame is marked); a core with cantilever trusses; top trusses with hangers.
// Members get a role (primary, secondary, edge, support, cantilever, bracket), a section type by material and a
// rule-of-thumb size (data/struct_layout/layouts.json, the sizes of data/struct_systems: card 52D replaces these).
// Supports from 52A's reading: edge beams along the ground edges, piers at the support points, columns, masts.
//
// The counts a comparison needs: total member length, nodes, panels and panels not flat (corners farther than
// kWarpShare of the panel's diagonal from one plane).
//
// Lengths in model units (the report says metres).

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/CurvatureLines.h"
#include "core/StructureSuggest.h"
#include "core/nodes/Json.h"
#include "opennurbs.h"

namespace dn::structure {

enum class Grid { Auto, Triangles, Quads, Curvature, Geodesic, Slices, Arches, Ribs, Trusses, SpaceFrame, Diagrid, Shell, Frame, CoreTruss, Suspended };
const char* gridKey(Grid g);   // "triangles", "quads", "curvature" ...
const char* gridName(Grid g);  // "triangles", "even quads", "principal curvature lines" ...
const char* gridNameZh(Grid g);
std::optional<Grid> gridNamed(const std::string& s);  // a key, a prefix of one, or the data's names ("principal_curvature")
// The grid sources a user may pick instead of a system's own (the on-surface ones).
const std::vector<Grid>& surfaceGrids();

enum class Role { Primary, Secondary, Edge, Support, Cantilever, Bracket };
const char* roleKey(Role r);  // "primary", "secondary", "edge", "support", "cantilever", "bracket"
// The layer a role is drawn on: 0 primary, 1 secondary, 2 supports.
int roleLayer(Role r);

constexpr double kWarpShare = 0.005;  // a panel is not flat above half a percent of its diagonal

struct Member {
    ON_Polyline line;
    std::vector<ON_3dVector> up;  // the section's depth direction at each point (empty: any; vertical members)
    Role role = Role::Primary;
    std::string section;          // a key of layouts.json "sections" ("i_beam", "rect_tube" ...)
    std::string what;             // "grid member", "arch", "purlin", "column", "bracket", "edge beam" ...
    double depth = 0, width = 0;  // model units
};

struct Section {
    std::string key, shape, label, labelZh;  // shape: "box", "round", "i", "plate", "line"
    double width = 1;                         // of the depth
};
const Section* sectionNamed(const std::string& key);

struct LayoutRequest {
    std::vector<std::shared_ptr<const ON_Geometry>> forms;
    std::optional<double> groundZ;    // the ground level (model units); none: the forms' lowest point
    std::vector<ON_3dPoint> supports; // support points given (then no automatic search)
    double metersPerUnit = 0.001;
    double tolerance = 0;             // model units (0: from the size)
    std::string system;               // an id or name of data/struct_systems (empty: 52A's first candidate)
    Grid grid = Grid::Auto;           // the system's own, or one of surfaceGrids()
    double spacing = 0;               // model units (0: the system's)
    std::string material;             // "steel", "timber", "concrete" (empty: the system's default)
    std::vector<double> floors;       // floor levels (model units: 51A's); empty: none known
    int storeys = 0;                  // diagrid: storeys a module (0: from the data)
    double storeyHeight = 0;          // model units (0: 3.6 m, or the floors' spacing)
    std::string direction = "auto";   // arches, trusses: "auto" (span the short way), "x", "y"
    bool shell = true;                // thicken shells (a solid; off: only their lines)
    double deviation = -1;            // 52B's (for the comparison): -1 unknown
    const Result* read = nullptr;     // a 52A reading of the same forms to reuse (else read here)
};

struct LayoutResult {
    bool ok = false;
    std::string error;
    bool needSupports = false;
    const System* system = nullptr;
    std::string material;
    Grid grid = Grid::Auto;
    double spacing = 0;                         // model units
    std::vector<Member> members;
    std::vector<std::shared_ptr<ON_Geometry>> shells;  // thickened shells (breps, or meshes when thickening failed)
    double shellThickness = 0;                  // model units
    std::vector<ON_3dPoint> nodes;
    int panels = 0, nonPlanar = 0;
    // Card 52F: the even-triangle panels (Grid::Triangles and the triangles round an umbilic) as one mesh: its points
    // and triangles (indices into triPoints), for checking the grid itself (angles, valences, seams).
    std::vector<ON_3dPoint> triPoints;
    std::vector<std::array<int, 3>> triangles;
    double maxWarp = 0;                         // model units
    std::vector<std::pair<float, float>> panelWarps;  // card 52D: each panel's warp and diagonal (model units)
    struct Capped {
        std::string role;
        double ruleMm = 0, usedMm = 0;  // the size the rule gave, the size drawn (a share of the grid spacing)
    };
    std::vector<Capped> capped;
    double totalLength = 0;                     // model units, all members
    double roleLength[6] = {0, 0, 0, 0, 0, 0};  // by Role
    int roleCount[6] = {0, 0, 0, 0, 0, 0};
    std::vector<UmbilicPoint> umbilics;
    struct Far {
        ON_3dPoint skin, frame;
        double distance = 0;
    };
    std::vector<Far> farthest;  // regular frame + skin: where the skin is farthest from the frame (largest first)
    double longestBracket = 0;
    std::vector<std::string> sizes, sizesZh;  // "Primary: I section 600 mm deep" ...
    std::vector<std::string> notes, notesZh;
    Result read;     // 52A's reading
    double ms = 0;
    double metersPerUnit = 0.001;
};

LayoutResult layout(const LayoutRequest& rq, const Library& lib = builtInLibrary());

// The members as solids (one mesh: boxes, round tubes, I sections, flat plates), only those of `roles` (all when
// empty). Lines ("line" sections) are left out.
ON_Mesh memberMesh(const std::vector<Member>& members, const std::vector<Role>& roles = {});

// The report: the system, grid, sizes, counts and lengths, umbilics, the farthest skin points, notes, the concept line.
std::string layoutReport(const LayoutResult& r, bool zh);
json::Value layoutJson(const LayoutResult& r);

// ---- several systems side by side
struct CompareRow {
    std::string system, name, nameZh, material, grid;
    double score = 0;          // 52A's
    double lengthM = 0;        // total member length, metres
    int nodes = 0, panels = 0, nonPlanar = 0, members = 0;
    double shellMm = 0;        // shell thickness (0: none)
    double deviation = -1;     // 52B's 90th percentile share (-1: not worked out); the same for every system
    double leaveMm = 0;        // card 52D: roughly how deep the structure is (what to leave); 0: nothing to say
    int outOfRange = 0;        // card 52D: checks outside their common range
    double ms = 0;
    bool ok = false;
    std::string error;
};
std::string compareTable(const std::vector<CompareRow>& rows, bool zh);
json::Value compareJson(const std::vector<CompareRow>& rows);
CompareRow compareRow(const LayoutResult& r, double score);

// The empirical-size table (data/struct_layout/layouts.json) as read; card 52D's hook (see its _hook_52D).
const json::Value& layoutData();
// The divisor a 52A size of a span (or cantilever, rise) is taken at: the middle of its range, or by the form's
// curvature for a gridshell member ("by": "curvature": rise/span 0.1 or flatter takes lo, 0.35 or more hi).
double sizeDivisor(const SizeRule& r, const Features& f);

}  // namespace dn::structure
