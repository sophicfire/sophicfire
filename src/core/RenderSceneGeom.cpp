// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/RenderSceneGeom.h"

#include <cmath>
#include <cstdio>

#include "core/MaterialLibrary.h"

namespace dn::render {

std::string sceneTag(const std::string& code)
{
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : code) {
        h ^= c;
        h *= 1099511628211ull;
    }
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

SceneFormsAdded addSceneForms(Document& doc, const std::vector<SceneForm>& forms, double metersPerUnit, const std::string& tag,
                              const std::string& layerName, std::string* why)
{
    SceneFormsAdded out;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == layerName && doc.layers()[i].parent < 0) out.layer = int(i);
    const double toModel = metersPerUnit > 0 ? 1.0 / metersPerUnit : 1.0;
    for (const SceneForm& f : forms) {
        const size_t n = f.positions.size() / 3;
        ON_Mesh mesh(int(f.triangles.size() / 3), int(n), false, false);
        // page (x, y up, z towards the viewer) to the model (x, y, z up): (x, -z, y)
        for (size_t v = 0; v < n; ++v)
            mesh.SetVertex(int(v), ON_3dPoint(f.positions[3 * v] * toModel, -f.positions[3 * v + 2] * toModel, f.positions[3 * v + 1] * toModel));
        int faces = 0;
        for (size_t t = 0; t + 2 < f.triangles.size(); t += 3) {
            const int a = f.triangles[t], b = f.triangles[t + 1], c = f.triangles[t + 2];
            if (a < 0 || b < 0 || c < 0 || size_t(a) >= n || size_t(b) >= n || size_t(c) >= n || a == b || b == c || a == c) continue;
            const ON_3dVector e = ON_CrossProduct(mesh.Vertex(b) - mesh.Vertex(a), mesh.Vertex(c) - mesh.Vertex(a));
            if (!(e.Length() > 1e-14)) continue;
            mesh.SetTriangle(faces++, a, b, c);
        }
        if (!faces) {
            ++out.skipped;
            continue;
        }
        mesh.m_F.SetCount(faces);
        mesh.CullUnusedVertices();
        mesh.ComputeVertexNormals();
        if (out.layer < 0) {
            Layer l;
            l.name = layerName;
            l.color = ON_Color(60, 130, 90);
            out.layer = doc.addLayer(l);
            if (out.layer < 0) {
                if (why) *why = "the layer could not be made";
                return out;
            }
        }
        const ObjectId id = doc.add(mesh, out.layer);
        if (!id) {
            ++out.skipped;
            continue;
        }
        if (!f.name.empty()) doc.setObjectName(id, f.name);
        if (f.colour) doc.setObjectColor(id, *f.colour);
        std::vector<std::pair<std::string, std::string>> text{{kSceneFormKey, tag + ":" + f.key}};
        if (!f.material.empty() && matlib::preset(f.material)) text.emplace_back(matlib::kName, matlib::preset(f.material)->id);
        doc.setObjectUserStrings(id, text);
        out.made.push_back(id);
    }
    if (out.made.empty() && why) *why = "no form had a triangle with an area";
    return out;
}

std::vector<std::string> sceneFormKeys(const Document& doc, const std::string& tag)
{
    std::vector<std::string> keys;
    const std::string prefix = tag + ":";
    for (const auto& o : doc.objects()) {
        for (const auto& [k, v] : o.userStrings)
            if (k == kSceneFormKey && v.compare(0, prefix.size(), prefix) == 0) keys.push_back(v.substr(prefix.size()));
    }
    return keys;
}

}  // namespace dn::render
