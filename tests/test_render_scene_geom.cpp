// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SCENE-GEOM (docs/commands/render_window.md): forms the render window's scene code adds, added to the model. A
// page box (metres, Y up) becomes a mesh in the model's units with Z up, the right size and way round, named, coloured,
// with material.Name for a library preset and its key; on layer Render Scene; one undo step; the keys read back for the
// scene's tag only. The built-in scenes mark their staging.
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/RenderSceneGeom.h"
#include "testing.h"

namespace {

// A box in page coordinates (metres, Y up): x0..x1, y0..y1 (up), z0..z1 (towards the viewer).
dn::render::SceneForm pageBox(const std::string& key, const std::string& name, double x0, double y0, double z0, double x1, double y1, double z1)
{
    dn::render::SceneForm f;
    f.key = key;
    f.name = name;
    const double c[8][3] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0}, {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}};
    for (const auto& p : c) f.positions.insert(f.positions.end(), {p[0], p[1], p[2]});
    f.triangles = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    return f;
}

std::string userText(const dn::Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

}  // namespace

TEST(render_scene_geom_tag)
{
    using dn::render::sceneTag;
    CHECK(sceneTag("export default function setup(sf) {}") == sceneTag("export default function setup(sf) {}"));
    CHECK(sceneTag("a") != sceneTag("b"));
    CHECK(sceneTag("").size() == 16);
}

TEST(render_scene_geom_add_and_undo)
{
    dn::Document doc;  // millimetres
    const size_t before = doc.objects().size(), layersBefore = doc.layers().size();
    // A kiosk 2 m wide (x), 4 m tall (page y, up), 1 m deep (page z: towards the viewer is the model's -y), its foot at
    // page z 3..4, i.e. model y -4000..-3000.
    auto kiosk = pageBox("s2", "Kiosk", 1, 0, 3, 3, 4, 4);
    kiosk.colour = ON_Color(200, 120, 40);
    kiosk.material = "Corten Steel";
    auto tree = pageBox("s3#0", "Tree", 10, 0, 0, 11, 6, 1);
    auto flat = pageBox("s4", "Nothing", 0, 0, 0, 0, 0, 0);  // no area: skipped
    doc.beginUndo("Add Scene Objects");
    std::string why;
    const auto r = dn::render::addSceneForms(doc, {kiosk, tree, flat}, 0.001, "abc", "Render Scene", &why);
    doc.endUndo();
    CHECK(r.made.size() == 2 && r.skipped == 1);
    CHECK(doc.layers().size() == layersBefore + 1 && doc.layers()[size_t(r.layer)].name == "Render Scene");
    const dn::Object* k = doc.find(r.made[0]);
    CHECK(k && k->name == "Kiosk" && k->layer == r.layer && k->color == ON_Color(200, 120, 40));
    const ON_Mesh* m = ON_Mesh::Cast(k->geometry.get());
    CHECK(m && m->FaceCount() == 12);
    const ON_BoundingBox b = k->geometry->BoundingBox();
    std::printf("    kiosk box (%.0f, %.0f, %.0f) .. (%.0f, %.0f, %.0f)\n", b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
    CHECK(std::abs(b.m_min.x - 1000) < 1e-6 && std::abs(b.m_max.x - 3000) < 1e-6);
    CHECK(std::abs(b.m_min.y + 4000) < 1e-6 && std::abs(b.m_max.y + 3000) < 1e-6);
    CHECK(std::abs(b.m_min.z) < 1e-6 && std::abs(b.m_max.z - 4000) < 1e-6);
    CHECK(m && m->IsClosed());
    CHECK(userText(*k, dn::render::kSceneFormKey) == "abc:s2");
    CHECK(userText(*k, "material.Name") == "corten steel");
    CHECK(userText(*doc.find(r.made[1]), "material.Name").empty());
    // The keys of this scene only.
    auto keys = dn::render::sceneFormKeys(doc, "abc");
    CHECK(keys.size() == 2 && keys[0] == "s2" && keys[1] == "s3#0");
    CHECK(dn::render::sceneFormKeys(doc, "other").empty());
    // A second add uses the same layer.
    doc.beginUndo("Add Scene Objects");
    const auto r2 = dn::render::addSceneForms(doc, {pageBox("s5", "Car", 0, 0, 0, 4, 1.5, 2)}, 0.001, "abc", "Render Scene", &why);
    doc.endUndo();
    CHECK(r2.layer == r.layer && r2.made.size() == 1);
    // One undo each.
    CHECK(doc.undo());
    CHECK(dn::render::sceneFormKeys(doc, "abc").size() == 2);
    CHECK(doc.undo());
    CHECK(doc.objects().size() == before && dn::render::sceneFormKeys(doc, "abc").empty());
}

// The built-in scenes mark what is staging (ground, sky, water, floor, quay), so they add no forms the model lacks.
TEST(render_scene_geom_builtins_mark_staging)
{
    for (const char* n : {"Studio", "Daylight", "Waterfront", "Night"}) {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR "/data/render_window/scenes/") + n + ".js");
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string s = ss.str();
        CHECK(!s.empty());
        // every mesh the scene adds goes in through sf.stage
        size_t meshes = 0, staged = 0;
        for (size_t at = s.find("new THREE.Mesh("); at != std::string::npos; at = s.find("new THREE.Mesh(", at + 1)) ++meshes;
        for (size_t at = s.find("sf.stage("); at != std::string::npos; at = s.find("sf.stage(", at + 1)) ++staged;
        std::printf("    %s: %zu meshes, %zu staged\n", n, meshes, staged);
        CHECK(staged >= meshes && staged >= 1);
    }
}
