// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SDF-CONV (docs/commands/sdf.md, "SDF-CONV 完成"): an SDF object made a clean SubD (SDFToMesh Output=SubD).
//
// The user, 2026-12-08 ("sdf 物体转成subd，边线、结构线、面等，感觉还是有问题"): dents and pinches where three creases
// meet at a corner, wavy creases along straight edges, fans of thin faces by the blend, a stray ridge on a flat face.
//
// How: the surface (the exact mesh of SdfExact.h, every part's own geometry outside the blends) is laid out as quads
// (QuadRemesh). Its sharp edges are known exactly: the exact mesh's creases, joined into lines with their corners (where
// three or more meet, or a line turns). Then the net is made to follow them:
//   1. every creased point of the net goes onto the nearest true sharp edge (creases with no true edge under them are
//      taken out: they made the stray ridges), every corner of the true edges gets the nearest point of the net, put on
//      it and tagged a corner (the dents and pinches were corners without one); then each true line is traced through
//      the net from corner to corner (the cheapest run of edges, dearer the farther it strays; a loop in two halves),
//      and those runs are the creases (QuadRemesh's own creases stay only along a line that could not be traced);
//   2. along each crease the points are spaced evenly between its corners, on the true edge (no waves, no kinks);
//   3. the other points evened out over the surface (each towards the middle of its faces, put back on the surface),
//      which opens the fans of thin faces along the blend into an even strip;
//   4. the control points moved until the SubD's limit points lie on the surface (the creases' on their edges).
// When the layout's genus is not the surface's (a tunnel QuadRemesh made by mistake), it is laid out again another way.
//
// Card SDF-BAND (docs/commands/sdf.md, "SDF-BAND 完成"): before step 1 the specks of sharp line the patches leave next to a
// band are dropped, and the corners only they met (17 "true corners" on the user's scene were 10 real ones and 7 specks:
// each pinned a corner tag and thin quads round it); points with only two edges (folds) are taken out before step 3; in
// step 3 the crease points slide on their lines to where the grid's lines across meet them. The bands' numbers (faces,
// spread of their edge lengths, rows across) and the loose ends' distance from the SDF are measured.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct SdfSubDSettings {
    int quads = 2000;
    double hardAngle = 30;  // degrees between neighbouring triangles of the exact mesh that make a sharp edge
    bool bandClean = true;  // card SDF-BAND's clean-up (off: SDF-CONV's; used again when openNURBS does not take the net)
};

struct SdfSubDResult {
    std::unique_ptr<ON_SubD> subd;
    std::string why;
    int faces = 0, quads = 0;
    int creases = 0, corners = 0;        // the SubD's creased edges and corner tags
    int trueCorners = 0, cornersPlaced = 0;  // corners of the true sharp edges, and how many got a point of the net
    int genus = -1, surfaceGenus = -1;   // the SubD's, the surface's (exact mesh)
    int extraordinary = 0;               // points with other than four edges (three on a crease's corner is regular)
    int extraordinarySharp = 0;          // of them where the SubD bends sharply (CageTopology's measure)
    int extraordinaryOnCreases = 0;      // of them on a crease or next to one
    double creaseOff = 0;                // largest distance of a crease's limit point from its true edge
    double deviation = 0, meanDeviation = 0;  // limit points from the surface
    double surfaceDeviation = 0, meanSurfaceDeviation = 0;  // the whole limit surface (subdivided twice) from it
    int thinFaces = 0;                   // quads with a corner under 30 degrees or sides more than 4 : 1
    int layouts = 0;                     // layouts tried
    // Card SDF-BAND: the blend bands (the exact mesh's patches): faces of the net there, how even their edges are (the
    // spread of their lengths over their mean), the rows across a band (fewest and most edges from one border to the
    // other); the sharp lines' loose ends (ending inside a blend) and the limit surface's distance from the SDF there.
    int bands = 0, bandFaces = 0, strips = 0;  // strips: bands rebuilt as even strips
    double bandSpread = 0;
    int bandRowsMin = 0, bandRowsMax = 0;
    int twosTaken = 0;                   // points with two edges taken out (folds)
    int looseEnds = 0;
    double looseDeviation = 0;
    double seconds = 0, remeshSeconds = 0, fitSeconds = 0;
    // "1992 faces (1990 quads), 135 creases, 20 corners (20 of 20 true corners), genus 1 (surface 1), extraordinary
    //  points 48 (0 on creases, 0 in sharp places), crease off its edge 0.000, deviation max 0.4 mean 0.05, 0 thin quads"
    std::string text() const;
};

// `mesh`: the surface (closed, in the model; the exact mesh of SdfExact.h with creases kept as split points). `source`:
// per face of the mesh, the part it comes from (-1 a patch in a blend), as SdfExactResult::faceSource (may be empty).
SdfSubDResult sdfSubD(const ON_Mesh& mesh, const std::vector<int>& source, const SdfSubDSettings& s = {});

}  // namespace dn
