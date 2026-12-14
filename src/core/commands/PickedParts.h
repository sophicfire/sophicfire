// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 37E (docs/commands/batch37_plan.md): a polysurface's faces or edges picked before a command starts (MCP's
// select_parts, Ctrl+Shift click) given to it as if clicked once it starts: faces at their middles, edges at their
// midpoints, in the order picked. The selection is cleared when there are any (they are the command's now). MoveEdge,
// Shell, SplitFace, FoldFace, MergeCoplanarFace, MoveHole, RoundHole, DupEdge, UnjoinEdge start with them, as
// OffsetFace, DraftFace, MoveFace and RemoveFeature do (card 37B).

#include <cstddef>
#include <limits>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"

namespace dn {

inline std::vector<Input> pickedPartInputs(CommandContext& ctx, bool edges, bool asBox = false,
                                           std::size_t most = std::numeric_limits<std::size_t>::max())
{
    std::vector<Input> out;
    const auto picked = edges ? ctx.doc.edgeParts() : ctx.doc.faceParts();
    if (picked.empty()) return out;
    ctx.doc.clearSelection();
    if (asBox) {
        std::vector<std::pair<std::uint64_t, int>> parts;
        for (const auto& [id, i] : picked) parts.push_back({std::uint64_t(id), i});
        out.push_back(edges ? Input::pickedEdges(parts) : Input::pickedFaces(parts));
        return out;
    }
    for (const auto& [id, i] : picked) {
        if (out.size() >= most) break;
        const Object* o = ctx.doc.find(id);
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        if (edges) {
            if (i < 0 || i >= b->m_E.Count()) continue;
            const ON_BrepEdge& e = b->m_E[i];
            out.push_back(Input::pickedEdge(id, i, e.PointAt(e.Domain().Mid())));
        } else {
            if (i < 0 || i >= b->m_F.Count()) continue;
            // A point on the face (its surface's middle when that is inside it; the box centre otherwise).
            const ON_BrepFace& f = b->m_F[i];
            ON_3dPoint at = f.BoundingBox().Center();
            if (const ON_Surface* s = f.SurfaceOf()) {
                const ON_Interval u = s->Domain(0), v = s->Domain(1);
                at = s->PointAt(u.Mid(), v.Mid());
            }
            out.push_back(Input::pickedFace(id, i, at));
        }
    }
    return out;
}

}  // namespace dn
