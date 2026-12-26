// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What a SubD shows, kept up to date while its control points move and nothing else changes (Sculpt, docs/commands/
// sculpt.md, 修正 2026-12-22). Subdividing the whole net again at every mouse move took most of a second for a net of a
// few thousand faces. Each point of a subdivided net is a fixed weighted sum of points of the net before it, and each
// point on the smooth surface one of the last net's: the weights are worked out once, then a move works out again only
// the points that hang on the control points that moved.

#include <cstdint>
#include <memory>
#include <vector>

#include "core/Meshing.h"
#include "core/SubD.h"

namespace dn {

// What shows `g`, when it is known without making it (SubD.cpp's cache; Meshing.h's seedDisplayMesh for its faces).
void seedSubDShown(const std::shared_ptr<const ON_Geometry>& g, std::shared_ptr<const SubDShown> shown);

class SubDFollower {
public:
    // Null when it cannot follow this one (drawn flat, sharp edges, or the weights do not give openNURBS's own points):
    // it is then subdivided whole, as before.
    static std::unique_ptr<SubDFollower> make(const ON_SubD& s);
    // Still the level and the look it was made for (the SubD panel's level).
    bool valid() const;
    // The control points' places, in the order of their vertices' ids. False when the count is another.
    bool moveTo(const std::vector<ON_3dPoint>& control);
    std::shared_ptr<const SubDShown> shown() const { return std::make_shared<SubDShown>(m_shown); }
    std::shared_ptr<const DisplayMesh> display() const { return std::make_shared<DisplayMesh>(m_display); }

private:
    // Rows of weights over the level before: point i = sum of weight[k] * before[from[k]], k in start[i] .. start[i+1].
    struct Rows {
        std::vector<int> start{0}, from;
        std::vector<double> weight;
        std::vector<int> useStart, use;  // the other way round: which rows use point j
        void add(int point, double w) { from.push_back(point), weight.push_back(w); }
        void end() { start.push_back(int(from.size())); }
        int count() const { return int(start.size()) - 1; }
        void turnRound(int points);
        ON_3dPoint sum(int row, const std::vector<ON_3dPoint>& before) const;
    };
    void carry(const Rows& rows, const std::vector<int>& changed, const std::vector<ON_3dPoint>& before, std::vector<ON_3dPoint>& after,
               std::vector<int>& changedAfter);
    void setNormal(int v);

    unsigned m_generation = 0;
    std::vector<std::vector<ON_3dPoint>> m_points;  // per level, the control net first
    std::vector<Rows> m_rows;                       // m_rows[l]: level l + 1 over level l; the last: the surface over the last
    std::vector<ON_3dPoint> m_surface;              // the last level's points on the smooth surface
    std::vector<int> m_copyStart, m_copies;         // the shown mesh's vertices at each of them (one a side of a crease)
    std::vector<int> m_faceStart, m_faceOf;         // the faces round each vertex of the shown mesh
    std::vector<std::pair<int, int>> m_wireAt;      // the lines' points: (line, place), listed by m_wireStart
    std::vector<int> m_wireStart, m_shownVertex;    // m_shownVertex: per surface point, its place in SubDShown::vertices or -1
    std::vector<ON_3dVector> m_faceDir;
    std::vector<std::uint32_t> m_stamp;
    std::uint32_t m_now = 0;
    SubDShown m_shown;
    DisplayMesh m_display;
};

}  // namespace dn
