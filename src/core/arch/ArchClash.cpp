// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 37E (docs/commands/batch37_plan.md): clashes between architecture objects that the objects themselves allow but
// a building does not: a wall ending inside another wall's door or window opening (a partition moved into a window), and a
// stair running through a wall (a stair made longer past its stairwell). Read by every architecture intent's answer (the
// clashes it brought) and by check building.
#include "core/arch/ArchIntent.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/arch/ArchObjectModel.h"

namespace dn::arch::intent {
namespace {

using namespace dn::arch::detail;

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", v);
    return b;
}

// How far two convex polygons in plan overlap: the smallest depth over their edges' normals (<= 0: apart or touching).
double overlapDepth(const Loop& a, const Loop& b)
{
    double depth = std::numeric_limits<double>::infinity();
    for (const Loop* p : {&a, &b}) {
        const size_t n = p->size();
        for (size_t i = 0; i < n; ++i) {
            ON_2dVector e = (*p)[(i + 1) % n] - (*p)[i];
            if (!(e.Length() > 0)) continue;
            e.Unitize();
            const ON_2dVector nrm(-e.y, e.x);
            double a0 = 1e300, a1 = -1e300, b0 = 1e300, b1 = -1e300;
            for (const auto& q : a) a0 = std::min(a0, q.x * nrm.x + q.y * nrm.y), a1 = std::max(a1, q.x * nrm.x + q.y * nrm.y);
            for (const auto& q : b) b0 = std::min(b0, q.x * nrm.x + q.y * nrm.y), b1 = std::max(b1, q.x * nrm.x + q.y * nrm.y);
            depth = std::min(depth, std::min(a1, b1) - std::max(a0, b0));
        }
    }
    return depth;
}

}  // namespace

std::vector<std::string> clashes(const Document& doc)
{
    std::vector<std::string> out;
    Model m = readModel(doc, false);
    if (m.walls.empty() && m.items.empty()) return out;
    resolve(m);
    const double jt = std::max(10 * m.tol, mm(doc, 1));
    const double eps = mm(doc, 5);
    // A wall ending on another's side (a T) inside one of its openings.
    for (size_t i = 0; i < m.walls.size(); ++i) {
        const WallR& A = m.walls[i];
        for (int e = 0; e < 2; ++e) {
            const ON_2dPoint P = e == 0 ? A.a : A.b;
            for (size_t j = 0; j < m.walls.size(); ++j) {
                if (j == i) continue;
                const WallR& B = m.walls[j];
                if (A.z1 <= B.z0 + jt || B.z1 <= A.z0 + jt) continue;
                const double s = (P - B.a) * B.d, h = (P - B.a) * B.n;
                if (!(s > jt && s < B.len - jt && h >= -B.offR - A.t - jt && h <= B.offL + A.t + jt)) continue;
                // A's thickness along B at its end.
                const ON_2dPoint L = P + A.offL * A.n, R = P - A.offR * A.n;
                const double s0 = std::min((L - B.a) * B.d, (R - B.a) * B.d), s1 = std::max((L - B.a) * B.d, (R - B.a) * B.d);
                for (const OpeningR& o : m.openings) {
                    if (o.wall != int(j)) continue;
                    const double o0 = o.along - o.w / 2, o1 = o.along + o.w / 2;
                    const double z0 = B.z0 + o.sill, z1 = z0 + o.h;
                    if (std::min(s1, o1) - std::max(s0, o0) <= eps) continue;
                    if (A.z1 <= z0 + eps || z1 <= A.z0 + eps) continue;
                    out.push_back(label(m, A.item) + " ends inside " + label(m, o.item) + " of " + label(m, B.item) + " (its end at " + num(s0) + ".." +
                                  num(s1) + " along " + label(m, B.item) + ", the " + (o.door ? "door" : "window") + " spans " + num(o0) + ".." + num(o1) +
                                  "): move the wall or the " + (o.door ? "door" : "window") + " (intent set along=, or move the wall)");
                }
            }
        }
    }
    // A stair through a wall it climbs past.
    for (const StairR& S : m.stairs) {
        if (S.footprint.size() < 3) continue;
        for (const WallR& W : m.walls) {
            if (W.z1 <= S.z0 + jt || S.z1 <= W.z0 + jt) continue;
            const double d = overlapDepth(S.footprint, W.plan());
            if (d <= eps) continue;
            out.push_back(label(m, S.item) + " runs into " + label(m, W.item) + " (by " + num(d) + " in plan): shorten or move the stair, or move the wall");
        }
    }
    return out;
}

}  // namespace dn::arch::intent
