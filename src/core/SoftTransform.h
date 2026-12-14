// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Soft transforms, DragStrength and Slide (docs/commands/soft_transform.md).
//
// Soft transform: a state, on or off (the status bar's "Soft"). While it is on, moving picked control points (Move,
// Rotate, Scale, the gumball, dragging them) takes the points round them along by a share falling with the distance:
// 1 at a picked point, 0 at the radius. A point's distance is to the nearest picked point of the same object, in space
// (Spatial) or along the lines of its control net (Surface: two layers lying close stay apart). Each point goes
// `share` of the way to where the transform would take it.
//
// DragStrength: a drag (the gumball, control points) goes only this share of the way the cursor went.
//
// Slide: picked control points moved stay on the object's control net (a curve's polygon, a surface's grid of
// quads, a mesh's or SubD's faces): each goes to the point of the net nearest where the move would take it, so the shape
// slides along itself rather than bulging out.

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "core/Document.h"
#include "core/Gumball.h"

namespace dn {

enum class SoftFalloff { Smooth, Linear, Sharp };
const char* softFalloffName(SoftFalloff f);  // "Smooth", "Linear", "Sharp"

struct SoftTransformState {
    bool on = false;
    double radius = 0;  // 0: estimated from the size of the objects whose points move
    SoftFalloff falloff = SoftFalloff::Smooth;
    bool surface = false;  // Distance=Surface (along the control net), else Spatial
    bool operator==(const SoftTransformState&) const = default;
};
// The state (one for the program; the status bar shows it). Changed through setSoftTransform, which tells the listener.
const SoftTransformState& softTransform();
void setSoftTransform(const SoftTransformState& s);
std::function<void()>& softTransformChanged();

// While one of these lives, the soft transform acts with `s` whatever the state (SoftTransform runs Move, Rotate or
// Scale this way); the state itself does not change.
class SoftOverride {
public:
    explicit SoftOverride(const SoftTransformState& s);
    ~SoftOverride();
    SoftOverride(const SoftOverride&) = delete;
    SoftOverride& operator=(const SoftOverride&) = delete;

private:
    const SoftTransformState* m_before;
    SoftTransformState m_state;
};
// What acts now: the override when there is one, else the state.
const SoftTransformState& activeSoftTransform();

// The share at `distance` (1 at 0, 0 at and past the radius). Smooth: (1 − (d/r)²)², flat in the middle and at the edge;
// Linear: 1 − d/r; Sharp: (1 − d/r)³, only near the centre.
double softFalloffWeight(double distance, double radius, SoftFalloff f);

// Each control point's share (as controlPoints(g)): 1 for the picked ones (`picked`), falling with the distance to the
// nearest of them. Surface distance follows the net's lines (curves, single surfaces, meshes, SubDs); for anything
// without a net it is the distance in space.
std::vector<double> softWeights(const ON_Geometry& g, const std::vector<int>& picked, double radius, SoftFalloff f,
                                bool surface);
// The radius used now: the state's, or (when it is 0) a quarter of the diagonal of the box round the objects whose
// control points are picked. 0 when nothing is picked.
double softRadius(const Document& doc, const SoftTransformState& s);
double estimatedSoftRadius(const Document& doc);

// `pts` after `xf` with the shares: each point goes its share of the way from where it is to where xf takes it.
std::vector<ON_3dPoint> softMovedPoints(const std::vector<ON_3dPoint>& pts, const std::vector<double>& weights,
                                        const ON_Xform& xf);

// `g` (object `id`) with its picked control points `picked` transformed by `xf`: softly when the soft transform is on
// (activeSoftTransform), only those points otherwise. Null when it could not be remade. Move, Rotate, Scale, the
// gumball and dragging control points all come here (transformedTarget).
std::unique_ptr<ON_Geometry> pointsTransformed(const Document& doc, const ON_Geometry& g, const std::vector<int>& picked,
                                               const ON_Xform& xf);

// The same spread for moves already worked out (symmetry editing, core/SubDMirrorEdit.h): `pts` holds the picked points
// of each group moved by its transform; while the soft transform is on, every other point follows the group whose share
// at it is largest. Nothing changes while it is off.
void softSpreadGroups(const Document& doc, const ON_Geometry& g, const std::vector<ON_3dPoint>& before,
                      std::vector<ON_3dPoint>& pts, const std::vector<std::pair<std::vector<int>, ON_Xform>>& groups);

// The shares of the points round the picked ones (more than 0, the picked ones left out), by object, for the viewports
// to colour them; and the soft radius. Empty while the soft transform is off or nothing is picked.
struct SoftInfluence {
    double radius = 0;
    std::vector<ON_3dPoint> centres;                        // the picked points (where the reach is drawn round)
    std::vector<std::pair<ON_3dPoint, double>> weighted;    // the other points that follow, with their share
};
SoftInfluence softInfluence(const Document& doc);

// ---- DragStrength

// The share of a drag that is applied, 0.01 to 1 (DragStrength 100% is 1).
double dragStrength();
void setDragStrength(double share);
std::function<void()>& dragStrengthChanged();

// A gumball drag cut down to `share` of itself: moves and extrusions go that share of the way, turns that share of the
// angle, scales that share of the way from 1 to the factor.
GumballDrag strengthenedDrag(const GumballShape& g, GumballPart part, const GumballDrag& d, double share);

// ---- Slide

// The point of the object's control net nearest `p` (a curve's polygon; a surface's grid, each quad as two triangles; a
// mesh's or SubD's faces). Unset for anything without a net.
ON_3dPoint nearestOnControlNet(const ON_Geometry& g, const ON_3dPoint& p);
// `g` with the picked control points moved by `move` and then put back onto the net as it was. Null when nothing could
// be remade.
std::unique_ptr<ON_Geometry> slidPoints(const ON_Geometry& g, const std::vector<int>& picked, const ON_3dVector& move,
                                        double tol);

}  // namespace dn
