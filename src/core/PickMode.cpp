// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PickMode.h"

#include "core/Command.h"
#include "core/Document.h"
#include "core/SubDPicking.h"
#include "core/Tr.h"

namespace dn {

unsigned solidPickKinds(unsigned f)
{
    if (f & kObjectKinds) return 0;
    return ((f & SelectSubDEdges) ? unsigned(SubDPickEdges) : 0u) | ((f & SelectSubDFaces) ? unsigned(SubDPickFaces) : 0u);
}

bool subdLettersApply(const Document& doc)
{
    if (!doc.subdParts().empty()) return true;
    auto isSubD = [&](ObjectId id) {
        const Object* o = doc.find(id);
        return o && ON_SubD::Cast(o->geometry.get());
    };
    for (ObjectId id : doc.selected())
        if (isSubD(id)) return true;
    for (const auto& [id, points] : doc.selectedPoints())
        if (!points.empty() && isSubD(id)) return true;
    return false;
}

std::string pickModeHint(SubDMode mode, const ON_Geometry& g)
{
    if (mode == SubDMode::Object) return {};
    const bool subd = ON_SubD::Cast(&g) != nullptr, mesh = ON_Mesh::Cast(&g) != nullptr;
    const bool solid = ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g) || ON_Surface::Cast(&g);
    if (mode == SubDMode::Vertex) {
        if (subd) return tr("Point mode: click closer to one of the SubD's points (2 picks edges, 3 faces, 0 whole objects).");
        if (solid)
            return tr("Point mode: a solid's points are not picked directly. Run SolidPtOn to show the corners of a flat-faced "
                      "solid and drag them, or press 2 / 3 to drag its edges / faces.");
        if (mesh || ON_Curve::Cast(&g))
            return tr("Point mode: run PointsOn to show this object's points and drag them (0 picks whole objects).");
    } else if (mode == SubDMode::Edge) {
        if (subd || solid) return tr("Edge mode: click closer to an edge (3 picks faces, 0 whole objects).");
        if (mesh) return tr("Edge mode: a mesh's edges are not picked directly (3 picks its faces, 0 the whole mesh).");
    } else if (subd || solid || mesh) {
        return tr("Face mode: click inside a face (2 picks edges, 0 whole objects).");
    }
    return tr("Points, edges and faces are picked now, not whole objects: press 0 (Object) to pick this one.");
}

}  // namespace dn
