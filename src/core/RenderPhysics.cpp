// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-PHYS (docs/commands/render_window.md): see RenderPhysics.h.
#include "core/RenderPhysics.h"

#include <algorithm>
#include <memory>
#include <set>

#include "core/Cage.h"

namespace dn::render {

ON_Xform pageMatrixToModel(const std::array<double, 16>& m, double s)
{
    // D in page space: rows r, columns c, from column-major m.
    auto D = [&](int r, int c) { return m[size_t(c * 4 + r)]; };
    // A = s P, P: model (x, y, z) -> page (x, z, -y). P^-1: page (X, Y, Z) -> model (X, -Z, Y).
    // M = A^-1 D A: rotation P^-1 R P, translation P^-1 t / s.
    const int pageOf[3] = {0, 2, 1};       // model axis i is page axis pageOf[i]
    const double sign[3] = {1, -1, 1};     // with this sign (model y = -page Z)
    ON_Xform x(1.0);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) x.m_xform[i][j] = sign[i] * sign[j] * D(pageOf[i], pageOf[j]);
    for (int i = 0; i < 3; ++i) x.m_xform[i][3] = sign[i] * D(pageOf[i], 3) / (s > 0 ? s : 1);
    x.m_xform[3][0] = x.m_xform[3][1] = x.m_xform[3][2] = 0;
    x.m_xform[3][3] = 1;
    return x;
}

std::vector<ObjectId> moveObjects(Document& doc, const std::vector<ObjectId>& ids, const ON_Xform& xf)
{
    std::vector<ObjectId> can, done;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && o->geometry && doc.isSelectable(*o)) can.push_back(id);
    const std::vector<ObjectId> own = withoutCaptivesOfMoved(doc, can);
    for (ObjectId id : own) {
        const Object* o = doc.find(id);
        if (!o) continue;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g || !g->Transform(xf)) continue;
        if (doc.replace(id, *g, &xf)) done.push_back(id);
    }
    // the captives went with their cage
    for (ObjectId id : can)
        if (std::find(own.begin(), own.end(), id) == own.end()) done.push_back(id);
    return done;
}

PhysicsBake bakePhysics(Document& doc, const std::vector<std::pair<ObjectId, ON_Xform>>& moved, const std::string& wanted,
                        bool hideOriginals, std::string* why)
{
    PhysicsBake out;
    std::set<std::string> names;
    int existing = -1;
    for (size_t i = 0; i < doc.layers().size(); ++i) {
        names.insert(doc.layers()[i].name);
        if (!wanted.empty() && doc.layers()[i].name == wanted && doc.layers()[i].parent < 0) existing = int(i);
    }
    if (existing >= 0) {
        out.layer = existing;
        out.layerName = wanted;
    } else {
        std::string name = wanted.empty() ? std::string("Physics result") : wanted;
        if (wanted.empty())
            for (int k = 2; names.count(name); ++k) name = "Physics result " + std::to_string(k);
        Layer l;
        l.name = name;
        l.color = ON_Color(190, 80, 40);
        out.layer = doc.addLayer(l);
        out.layerName = name;
    }
    if (out.layer < 0) {
        if (why) *why = "the layer could not be made";
        return out;
    }
    for (const auto& [id, xf] : moved) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        const Object orig = *o;
        ON_Geometry* g = orig.geometry->Duplicate();
        if (!g) continue;
        if (!g->Transform(xf)) { delete g; continue; }
        ON_Plane frame = orig.frame;
        frame.Transform(xf);
        const ObjectId nid = doc.add(*g, out.layer, &frame);
        delete g;
        if (!nid) continue;
        if (!orig.name.empty()) doc.setObjectName(nid, orig.name);
        if (orig.color != ON_Color::UnsetColor) doc.setObjectColor(nid, orig.color);
        if (!orig.userStrings.empty()) doc.setObjectUserStrings(nid, orig.userStrings);
        if (!orig.tags.empty()) doc.setObjectTags(nid, orig.tags);
        out.made.push_back(nid);
        if (hideOriginals && doc.setState(id, true, orig.locked)) out.hidden.push_back(id);
    }
    if (out.made.empty() && why) *why = "nothing moved";
    return out;
}

}  // namespace dn::render
