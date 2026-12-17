// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card SCENE-GEOM (docs/commands/render_window.md): forms the render window's scene code adds that the model does not
// have (a tree, a car, a kiosk; not the scene's staging). The page counts them and gives their meshes (world-placed,
// metres, Y up); here they are added to the model as mesh objects on a layer "Render Scene", each with a key in its user
// text so the page hides the scene's own copy (not there twice).
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn::render {

// The user text an added form carries: "<scene tag>:<the page's key for it>".
inline constexpr const char* kSceneFormKey = "sophicfire.render.scene_form";

// A short, stable tag of a scene's code (FNV-1a, 16 hex digits): the forms' keys are the scene's own.
std::string sceneTag(const std::string& sceneCode);

struct SceneForm {
    std::string key, name, material;  // material: a library preset's name, or empty
    std::optional<ON_Color> colour;
    std::vector<double> positions;    // x, y, z ... in metres, Y up, world
    std::vector<int> triangles;       // three corners each
};
struct SceneFormsAdded {
    std::vector<ObjectId> made;
    int layer = -1;
    int skipped = 0;  // with no triangle that has an area
};
// The forms as mesh objects on the top-level layer `layerName` (made when there is none), in the model's units with
// Z up, each named, coloured, with material.Name when it is a library preset and the key. Call within one undo step.
SceneFormsAdded addSceneForms(Document& doc, const std::vector<SceneForm>& forms, double metersPerUnit, const std::string& tag,
                              const std::string& layerName = "Render Scene", std::string* why = nullptr);
// The page keys of the forms of the scene `tag` the model has now (objects not deleted).
std::vector<std::string> sceneFormKeys(const Document& doc, const std::string& tag);

}  // namespace dn::render
