// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// CurveBoolean (docs/commands/curve_boolean.md): the regions planar curves enclose, cut at every crossing, and the
// outlines of the regions picked.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class CurveRegions {
public:
    // All `curves` must lie in one plane (within `tol`); `error` says why not otherwise.
    CurveRegions(const std::vector<const ON_Curve*>& curves, double tol);
    const std::string& error() const { return m_error; }
    const ON_Plane& plane() const { return m_plane; }
    int count() const { return int(m_cycles.size()); }
    // The smallest region holding `p` (taken onto the plane along its normal), or -1.
    int regionAt(const ON_3dPoint& p) const;
    // A region's loops as points (its outline first, then its holes), for drawing.
    std::vector<std::vector<ON_3dPoint>> loops(int region) const;
    // The outlines of the regions `picked`: each as one closed curve. Combined: the outline round the regions
    // together (shared edges left out); otherwise each region's own.
    std::vector<std::unique_ptr<ON_Curve>> outlines(const std::vector<int>& picked, bool combine) const;
    // The input curves (indices) that bound any of `picked`.
    std::vector<int> curvesUsed(const std::vector<int>& picked) const;

private:
    struct Edge {
        std::unique_ptr<ON_Curve> curve;  // from vertex a to vertex b
        int a = -1, b = -1;
        int from = -1;                   // the input curve
        std::vector<ON_2dPoint> poly;    // in the plane, a to b
    };
    // Half-edge h: edge h / 2, forwards when even. Its face: the region on its left (-1 outside).
    int tail(int h) const { return h % 2 ? m_edges[size_t(h / 2)].b : m_edges[size_t(h / 2)].a; }
    int head(int h) const { return h % 2 ? m_edges[size_t(h / 2)].a : m_edges[size_t(h / 2)].b; }
    std::vector<ON_2dPoint> polyOf(int h) const;
    std::vector<ON_2dPoint> cyclePoly(const std::vector<int>& cycle) const;
    std::unique_ptr<ON_Curve> curveOf(const std::vector<int>& cycle) const;

    std::string m_error;
    ON_Plane m_plane;
    double m_tol = 0.001;
    std::vector<ON_3dPoint> m_vertices;
    std::vector<Edge> m_edges;
    std::vector<int> m_next;                 // per half-edge: the next one round its face
    std::vector<int> m_face;                 // per half-edge: its region, or -1
    std::vector<std::vector<std::vector<int>>> m_cycles;  // per region: its outline cycle, then its holes' cycles
    std::vector<double> m_area;              // per region: outline area less the holes'
};

}  // namespace dn
