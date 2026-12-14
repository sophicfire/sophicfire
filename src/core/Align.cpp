// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Align.h"

#include <algorithm>
#include <map>
#include <numeric>

namespace dn {

std::vector<std::vector<ObjectId>> alignUnits(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<std::vector<ObjectId>> units;
    std::map<int, std::size_t> byGroup;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        if (o->groups.empty()) {
            units.push_back({id});
            continue;
        }
        const int g = o->groups.back().id;
        auto it = byGroup.find(g);
        if (it == byGroup.end()) {
            byGroup[g] = units.size();
            units.push_back({id});
        } else {
            units[it->second].push_back(id);
        }
    }
    return units;
}

ON_BoundingBox extentIn(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& cp)
{
    // World to plane coordinates: rows are the plane's axes.
    ON_Xform toPlane(1);
    const ON_3dVector ax[3] = {cp.xaxis, cp.yaxis, cp.zaxis};
    for (int r = 0; r < 3; ++r) {
        toPlane[r][0] = ax[r].x;
        toPlane[r][1] = ax[r].y;
        toPlane[r][2] = ax[r].z;
        toPlane[r][3] = -(ax[r] * ON_3dVector(cp.origin));
    }
    ON_BoundingBox box;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) o->geometry->GetTightBoundingBox(box, true, &toPlane);
    return box;
}

std::vector<ON_3dVector> alignMoves(const Document& doc, const std::vector<std::vector<ObjectId>>& units,
                                    const ON_Plane& cp, AlignMode mode, const std::optional<ON_3dPoint>& to)
{
    std::vector<ON_BoundingBox> boxes;
    ON_BoundingBox all;
    for (const auto& u : units) {
        boxes.push_back(extentIn(doc, u, cp));
        all.Union(boxes.back());
    }
    // The target in plane coordinates: the point's, or the extent of everything.
    double tx = 0, ty = 0;
    if (to) {
        const ON_3dVector v = *to - cp.origin;
        tx = v * cp.xaxis;
        ty = v * cp.yaxis;
    }
    std::vector<ON_3dVector> moves;
    for (const ON_BoundingBox& b : boxes) {
        double dx = 0, dy = 0;
        const double cx = 0.5 * (b.m_min.x + b.m_max.x), cy = 0.5 * (b.m_min.y + b.m_max.y);
        switch (mode) {
        case AlignMode::Left: dx = (to ? tx : all.m_min.x) - b.m_min.x; break;
        case AlignMode::Right: dx = (to ? tx : all.m_max.x) - b.m_max.x; break;
        case AlignMode::Bottom: dy = (to ? ty : all.m_min.y) - b.m_min.y; break;
        case AlignMode::Top: dy = (to ? ty : all.m_max.y) - b.m_max.y; break;
        case AlignMode::HorizontalCenters: dx = (to ? tx : 0.5 * (all.m_min.x + all.m_max.x)) - cx; break;
        case AlignMode::VerticalCenters: dy = (to ? ty : 0.5 * (all.m_min.y + all.m_max.y)) - cy; break;
        case AlignMode::Centers:
            dx = (to ? tx : 0.5 * (all.m_min.x + all.m_max.x)) - cx;
            dy = (to ? ty : 0.5 * (all.m_min.y + all.m_max.y)) - cy;
            break;
        }
        moves.push_back(dx * cp.xaxis + dy * cp.yaxis);
    }
    return moves;
}

std::vector<ON_3dVector> distributeMoves(const Document& doc, const std::vector<std::vector<ObjectId>>& units,
                                         const ON_Plane& cp, bool alongX, bool gaps)
{
    const std::size_t n = units.size();
    std::vector<double> lo(n), hi(n);
    for (std::size_t i = 0; i < n; ++i) {
        const ON_BoundingBox b = extentIn(doc, units[i], cp);
        lo[i] = alongX ? b.m_min.x : b.m_min.y;
        hi[i] = alongX ? b.m_max.x : b.m_max.y;
    }
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return lo[a] + hi[a] < lo[b] + hi[b]; });
    std::vector<double> shift(n, 0.0);
    if (n >= 3) {
        const std::size_t f = order.front(), l = order.back();
        if (gaps) {
            double sizes = 0;
            for (std::size_t i : order) sizes += hi[i] - lo[i];
            const double gap = ((hi[l] - lo[f]) - sizes) / double(n - 1);
            double at = hi[f] + gap;
            for (std::size_t k = 1; k + 1 < n; ++k) {
                const std::size_t i = order[k];
                shift[i] = at - lo[i];
                at += (hi[i] - lo[i]) + gap;
            }
        } else {
            const double c0 = 0.5 * (lo[f] + hi[f]), c1 = 0.5 * (lo[l] + hi[l]);
            for (std::size_t k = 1; k + 1 < n; ++k) {
                const std::size_t i = order[k];
                shift[i] = c0 + (c1 - c0) * double(k) / double(n - 1) - 0.5 * (lo[i] + hi[i]);
            }
        }
    }
    std::vector<ON_3dVector> moves;
    for (std::size_t i = 0; i < n; ++i) moves.push_back(shift[i] * (alongX ? cp.xaxis : cp.yaxis));
    return moves;
}

std::size_t applyMoves(Document& doc, const std::vector<std::vector<ObjectId>>& units, const std::vector<ON_3dVector>& moves)
{
    std::size_t moved = 0;
    for (std::size_t i = 0; i < units.size() && i < moves.size(); ++i) {
        if (moves[i].Length() <= 1e-12) continue;
        const ON_Xform xf = ON_Xform::TranslationTransformation(moves[i]);
        for (ObjectId id : units[i]) {
            const Object* o = doc.find(id);
            if (!o) continue;
            std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
            if (g && g->Transform(xf) && doc.replace(id, *g, &xf)) ++moved;
        }
    }
    return moved;
}

}  // namespace dn
