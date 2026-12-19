// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): the render window's core part. The scene kept in the document
// (a built-in name or code, one undo step each change, Studio when none), model points to the page's metres with Y up,
// the viewport's camera for the page (lens to view angle, parallel height), and the objects' versions so the page
// loads only what changed.
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/RenderScene.h"
#include "testing.h"

namespace {
bool near(double a, double b, double tol = 1e-9) { return std::fabs(a - b) <= tol; }
}  // namespace

TEST(render_scene_document_text_and_undo)
{
    dn::Document doc;
    CHECK(dn::render::documentScene(doc) == "Studio");
    CHECK(dn::render::builtinScenes().size() == 7);  // card THREE-MAT3: Night; card ENV: Coast, Island, Inland
    CHECK(dn::render::builtinScene("island") == "Island");
    CHECK(dn::render::builtinScene("night") == "Night");
    CHECK(dn::render::builtinScene("daylight") == "Daylight");
    CHECK(dn::render::builtinScene("export default function (sf) {}").empty());

    doc.changeDocumentText(dn::render::kSceneKey, "Waterfront", "Render scene Waterfront");
    CHECK(dn::render::documentScene(doc) == "Waterfront");
    const std::string code = "export default function (sf) {\n  sf.renderer.toneMappingExposure = 0.9;\n}\n";
    doc.changeDocumentText(dn::render::kSceneKey, code, "Render scene");
    CHECK(dn::render::documentScene(doc) == code);
    CHECK(doc.undo());
    CHECK(dn::render::documentScene(doc) == "Waterfront");
    CHECK(doc.undo());
    CHECK(dn::render::documentScene(doc) == "Studio");
}

TEST(render_scene_page_axes_and_camera)
{
    // Millimetres to metres; model Z up is the page's Y up, model Y is the page's -Z.
    const auto p = dn::render::pointToPage(ON_3dPoint(1000, 2000, 3000), 0.001);
    CHECK(near(p[0], 1) && near(p[1], 3) && near(p[2], -2));
    const auto v = dn::render::vectorToPage(ON_3dVector(0, 0, 5));
    CHECK(near(v[0], 0) && near(v[1], 1) && near(v[2], 0));

    // A 50 mm lens on a landscape viewport: the vertical angle is the film's 24 mm side, 2 atan(12 / 50).
    const auto c = dn::render::pageCamera(ON_3dPoint(0, -10000, 0), ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1), false, 50, 0,
                                          1600, 900, 0.001);
    CHECK(!c.parallel);
    CHECK(near(c.fov, 2 * std::atan(12.0 / 50) * 180 / M_PI, 1e-6));
    CHECK(near(c.eye[2], 10, 1e-9) && near(c.up[1], 1, 1e-9));
    // Portrait: the 24 mm side is the width, so the vertical angle is wider.
    const auto port = dn::render::pageCamera(ON_3dPoint(0, -10000, 0), ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1), false, 50,
                                             0, 900, 1600, 0.001);
    CHECK(port.fov > c.fov + 1);
    // Parallel: the height seen, in metres.
    const auto par = dn::render::pageCamera(ON_3dPoint(0, 0, 10000), ON_3dPoint(0, 0, 0), ON_3dVector(0, 1, 0), true, 50,
                                            4000, 1600, 900, 0.001);
    CHECK(par.parallel && near(par.height, 4, 1e-9));
    const std::string json = dn::render::cameraJson(c);
    CHECK(json.find("\"fov\"") != std::string::npos && json.find("\"eye\"") != std::string::npos);
}

TEST(render_scene_live_versions)
{
    dn::render::LiveVersions v;
    CHECK(v.version("objects/obj_1.glb") == 0);
    v.noteWritten({"objects/obj_1.glb", "objects/obj_2.glb"});
    v.noteWritten({"objects/obj_2.glb"});
    CHECK(v.version("objects/obj_1.glb") == 1);
    CHECK(v.version("objects/obj_2.glb") == 2);
}

// Card THREE-MAT: op=material's line and the block of materials chosen in Sophicfire.
TEST(render_scene_material_lines)
{
    const std::string a = dn::render::materialLine({3, 7}, "brushed steel");
    CHECK(a == "    sf.material({ ids: [3, 7] }, sf.preset('brushed steel'));");
    const std::string b = dn::render::materialLine({5}, "new THREE.MeshPhysicalMaterial({ transmission: 1 });");
    CHECK(b == "    sf.material({ ids: [5] }, new THREE.MeshPhysicalMaterial({ transmission: 1 }));");
    const std::string scene = "export default function setup(sf) {\n}\n";
    const std::string once = dn::render::addMaterialLine(scene, a);
    CHECK(once.rfind(scene, 0) == 0);
    CHECK(once.find("export function materials(sf) {\n" + a + "\n") != std::string::npos);
    const std::string twice = dn::render::addMaterialLine(once, b);
    // One block, the second line after the first, before the block's end.
    CHECK(twice.find(dn::render::kMaterialsBegin) == twice.rfind(dn::render::kMaterialsBegin));
    CHECK(twice.find(a) < twice.find(b) && twice.find(b) < twice.find(dn::render::kMaterialsEnd));
}

// Card THREE-TEX: the environment image line, put into the materials block and replaced or taken out.
TEST(render_scene_environment_line)
{
    const std::string line = dn::render::environmentLine("/Users/me/HDRI/it's.hdr", 1.5, 90, true);
    CHECK(line == "    sf.environment('/Users/me/HDRI/it\\'s.hdr', { intensity: 1.5, rotation: 90, background: true });");
    const std::string scene = "export default function setup(sf) {\n}\n";
    const std::string mat = dn::render::materialLine({3}, "copper");
    const std::string withMat = dn::render::addMaterialLine(scene, mat);
    const std::string once = dn::render::setEnvironmentLine(withMat, line);
    CHECK(once.find(line) != std::string::npos && once.find(mat) != std::string::npos);
    const std::string other = dn::render::environmentLine("/x/sky.exr", 1, 0, false);
    const std::string twice = dn::render::setEnvironmentLine(once, other);
    CHECK(twice.find(line) == std::string::npos && twice.find(other) != std::string::npos);
    CHECK(twice.find("sf.environment(") == twice.rfind("sf.environment("));
    const std::string none = dn::render::setEnvironmentLine(twice, "");
    CHECK(none.find("sf.environment(") == std::string::npos && none.find(mat) != std::string::npos);
    CHECK(dn::render::setEnvironmentLine(scene, other).find(other) != std::string::npos);  // no block yet: one is made
}

// Card ENV: the three environment scenes are files the page loads, each an environment scene with a block the
// Environment panel writes back; the environment page, its site, weather and the panel are there.
namespace {
std::string readSource(const std::string& rel)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/" + rel, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
}  // namespace

TEST(render_scene_environment_builtins)
{
    for (const std::string n : {"Coast", "Island", "Inland"}) {
        const std::string code = readSource("data/render_window/scenes/" + n + ".js");
        CHECK(code.find("export const renderer = 'environment';") != std::string::npos);
        CHECK(code.find("export const environment = {") != std::string::npos);
        std::string low = n;
        for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
        CHECK(code.find("type: '" + low + "'") != std::string::npos);
    }
    const std::string env = readSource("data/render_window/env/env.js");
    for (const char* w : {"function withEnvironment(code, env)", "type: 'environment_edit'", "applyLive(", "showGo(s)", "walkFor(seconds, keys, turn)",
                          "from '../materials.js'", "createWalker(THREE, Octree, Capsule, { groundAt })", "const SITE_TOOLS", "terrain.shoreline", "vegetation.plants"})
        CHECK(env.find(w) != std::string::npos);
    CHECK(readSource("data/render_window/env/SiteTerrain.js").find("paintAt( x, z )") != std::string::npos);
    for (const char* file : {"SiteTerrain.js", "Weather.js", "EnvApp.js", "env.html"})
        CHECK(!readSource(std::string("data/render_window/env/") + file).empty());
}
