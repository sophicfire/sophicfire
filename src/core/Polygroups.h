// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Polygroups (docs/commands/remesh_retopo.md): faces of a mesh or SubD sorted into numbered groups (by a selection, by
// the angle between neighbouring faces, by connection), shown in colours, kept with the object, used by QuadRemesh
// (KeepPolygroups: group borders stay edges) and GroupsToCreases (group borders made creases).
//
// Kept as DNURBS's own data: a user string "dnurbs.polygroups" on the geometry (saved in the 3dm and copied with it), the
// group of each face in order (a mesh's m_F order; a SubD's faces by id), run-length coded ("3*12,0*4,..."). A SubD's
// faces also get each group's colour as their per-face colour, so Rhino shows the groups too.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opennurbs.h"

namespace dn {

extern const wchar_t* const kPolygroupsKey;  // L"dnurbs.polygroups"

// The colour shown for group g (well apart from its neighbours' colours).
ON_Color polygroupColour(int g);

// Run-length text of a list of groups and back (empty when the text is not one).
std::string encodePolygroups(const std::vector<int>& groups);
std::vector<int> decodePolygroups(const std::string& text);

// A mesh's groups, one a face (empty when it has none, or they no longer fit its faces).
std::vector<int> meshPolygroups(const ON_Mesh& m);
void setMeshPolygroups(ON_Mesh& m, const std::vector<int>& groups);  // empty: taken off
// A SubD's groups by face id (empty when none). From its own data, else (a file from elsewhere) from its faces' colours.
std::map<unsigned, int> subdPolygroups(const ON_SubD& s);
// Sets them (and the faces' colours); empty takes both off.
void setSubDPolygroups(ON_SubD& s, const std::map<unsigned, int>& groups);

// Groups split where neighbouring faces meet at more than `degrees` (faces of each flat or smooth patch together).
std::vector<int> meshGroupsByAngle(const ON_Mesh& m, double degrees);
std::map<unsigned, int> subdGroupsByAngle(const ON_SubD& s, double degrees);
// One group a connected piece.
std::vector<int> meshGroupsByConnection(const ON_Mesh& m);
std::map<unsigned, int> subdGroupsByConnection(const ON_SubD& s);
// The groups renumbered 0, 1, 2 ... in the order they first come.
void renumberPolygroups(std::vector<int>& groups);
int polygroupCount(const std::vector<int>& groups);

// The borders between groups as polylines: a mesh's edges between faces of different groups (chained), a SubD's limit
// curves under such control edges. Used by QuadRemesh's KeepPolygroups.
std::vector<std::vector<ON_3dPoint>> polygroupBorders(const ON_Geometry& g);

// GroupsToCreases: a copy of the SubD with the control edges between groups creased (`count`: how many). Null when it
// has no groups.
std::unique_ptr<ON_SubD> subdGroupsToCreases(const ON_SubD& s, int* count = nullptr);

// What the viewport shows for a mesh or SubD with groups: one piece a colour (empty when it has no groups).
std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> polygroupColourPieces(
    const std::shared_ptr<const ON_Geometry>& g);

}  // namespace dn
