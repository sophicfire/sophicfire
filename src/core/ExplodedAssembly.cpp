// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45F: ExplodedAssembly's parts, see ExplodedAssembly.h.
#include "core/ExplodedAssembly.h"

#include <memory>

#include "core/Document.h"

namespace dn {

namespace {

std::vector<std::shared_ptr<const ON_Geometry>> piecesOf(const std::shared_ptr<const ON_Geometry>& g)
{
    std::vector<std::shared_ptr<const ON_Geometry>> out;
    if (const auto* b = ON_Brep::Cast(g.get())) {
        ON_SimpleArray<ON_Brep*> parts;
        if (b->GetConnectedComponents(parts, false) > 1) {
            for (int i = 0; i < parts.Count(); ++i) out.emplace_back(parts[i]);
            return out;
        }
        for (int i = 0; i < parts.Count(); ++i) delete parts[i];
    } else if (const auto* m = ON_Mesh::Cast(g.get())) {
        ON_SimpleArray<ON_Mesh*> parts;
        if (m->GetConnectedComponents(false, false, &parts) > 1) {
            for (int i = 0; i < parts.Count(); ++i) out.emplace_back(parts[i]);
            return out;
        }
        for (int i = 0; i < parts.Count(); ++i) delete parts[i];
    }
    out.push_back(g);
    return out;
}

}  // namespace

DiagramStep explodedAssemblyStep(const Document& doc, const std::vector<ObjectId>& ids, const std::string& title)
{
    DiagramStep base = diagramStepFromDocument(doc, ids, title, "");
    DiagramStep step = base;
    step.objects.clear();
    for (const DiagramObject& o : base.objects) {
        // people, trees, labels and lines stay as they are; masses come apart into their pieces
        const ON_Geometry* g = o.geometry.get();
        const bool mass = g && (ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_Extrusion::Cast(g) || ON_Surface::Cast(g));
        if (!mass || !o.role.empty()) {
            step.objects.push_back(o);
            continue;
        }
        const Object* src = doc.find(o.id);
        const std::string name = !o.text.empty() ? o.text : src && !src->name.empty() ? src->name : std::string();
        const auto pieces = piecesOf(o.geometry);
        int k = 0;
        for (const auto& p : pieces) {
            DiagramObject part = o;
            part.geometry = p;
            ++k;
            if (name.empty()) part.text.clear();  // the exploded axon names it P1, P2 ... bottom first
            else part.text = pieces.size() > 1 ? name + " " + std::to_string(k) : name;
            step.objects.push_back(std::move(part));
        }
    }
    return step;
}

DiagramRequest explodedAssemblyRequest(const Document& doc, const std::vector<ObjectId>& ids, double gap)
{
    DiagramRequest rq;
    rq.steps.push_back(explodedAssemblyStep(doc, ids, "EXPLODED ASSEMBLY  爆炸装配"));
    rq.kind = DiagramKind::Exploded;
    rq.explodeBy = "part";
    rq.explodeGap = gap;
    rq.explodeDetail = "full";
    rq.metersPerUnit = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    return rq;
}

}  // namespace dn
