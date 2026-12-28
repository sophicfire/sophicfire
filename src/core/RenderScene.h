// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-RENDER (docs/commands/render_window.md): what the render window needs that is not the window itself:
// where its scene is kept in the document, the built-in scenes, the camera and the sun turned into the page's frame
// (metres, Y up, as LiveExport's glTF files: x stays, model z becomes y, model y becomes -z), and the list of object files
// the page reads (/live/state.json). No Qt.

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;
class LiveExport;

namespace render {

// The document text the scene is kept in: a built-in scene's name ("Studio"), or a whole scene's code.
inline constexpr const char* kSceneKey = "sophicfire.render.scene";
// Studio, Daylight, Waterfront, Night: the files data/render_window/scenes/<name>.js.
const std::vector<std::string>& builtinScenes();
// The built-in scene's name as written in builtinScenes() for `text` in any case (surrounding blanks ignored), or empty
// when `text` is not one (it is scene code).
std::string builtinScene(const std::string& text);
// The document's scene: what kSceneKey holds, Studio when nothing.
std::string documentScene(const Document& doc);

// The document's own scenes (written by AI, or a built-in one changed in the window). kSceneKey holds the one shown;
// the others are kept in kOwnScenesKey while another scene is shown, so choosing a built-in one loses nothing:
// {"shown":{"id":2,"from":"Coast"},"kept":[{"id":1,"from":"","code":".."}]}.
inline constexpr const char* kOwnScenesKey = "sophicfire.render.ownscenes";
struct OwnScene {
    int id = 1;
    std::string from;  // the built-in scene it was made from, or empty
    std::string code;
    bool shown = false;
};
std::vector<OwnScene> ownScenes(const Document& doc);  // by number, the shown one among them
// Shows `value` (a built-in scene's name or a scene's code), one undo step. The document's own scene shown before is
// kept when a built-in one or another kept one takes its place; code over code changes the one shown (unless
// one is an environment scene and the other is not); code over a built-in one is a new scene of the document's, made from `from`. False: it is shown already.
bool changeScene(Document& doc, const std::string& value, const std::string& step, const std::string& from = {});
// Takes the document's own scene that is shown out of the document and shows Studio, one undo step. False: a built-in
// one is shown.
bool removeOwnScene(Document& doc, const std::string& step);

// A point and a direction in the page's frame.
std::array<double, 3> pointToPage(const ON_3dPoint& p, double metersPerUnit);
std::array<double, 3> vectorToPage(const ON_3dVector& v);  // unitised

struct Camera {
    std::array<double, 3> eye{}, target{}, up{0, 1, 0};
    double fov = 40;        // perspective: the vertical view angle, degrees
    bool parallel = false;  // a parallel view: `height` metres seen from bottom to top
    double height = 10;
};
// A viewport's camera for the page. Perspective: `lens` the 35 mm lens (the shorter side of the picture is the film's
// 24 mm side), `width` x `height` the viewport's pixels. Parallel: `parallelHeight` the model units seen from bottom
// to top.
Camera pageCamera(const ON_3dPoint& eye, const ON_3dPoint& target, const ON_3dVector& up, bool parallel, double lens,
                  double parallelHeight, int width, int height, double metersPerUnit);
// A named view's camera (its frustum gives the angle or the height).
Camera pageCamera(const ON_3dmView& view, double metersPerUnit);
std::string cameraJson(const Camera& c);  // {"eye":[..],"target":[..],"up":[..],"fov":..,"parallel":..,"height":..}

// Card THREE-MAT: a line of scene code that gives the objects `ids` the material `material`: a preset's name ("brushed
// steel", letters, blanks and hyphens only) becomes sf.preset('...'), anything else is taken as a three.js expression.
std::string materialLine(const std::vector<int>& ids, const std::string& material);
// `code` (a whole scene module) with `line` added to its block of materials chosen in Sophicfire: the module's
// `export function materials(sf) { ... }` marked by kMaterialsBegin / kMaterialsEnd, made at the end when not there.
inline constexpr const char* kMaterialsBegin = "// Materials chosen in Sophicfire (render_window op=material); they come after the scene's own.";
inline constexpr const char* kMaterialsEnd = "}  // end of the materials chosen in Sophicfire";
std::string addMaterialLine(const std::string& code, const std::string& line);
// Card THREE-TEX: the environment image line, `    sf.environment('<path>', { intensity: 1, rotation: 0, background: false });`
// (the path's quotes and backslashes escaped), and the code with it in the materials block, replacing one there before
// (an empty path: taken out).
std::string environmentLine(const std::string& path, double intensity, double rotationDegrees, bool background);
std::string setEnvironmentLine(const std::string& code, const std::string& line);

// The sun for the page: the Shadows settings' direction, or a default afternoon sun when it is below the horizon.
std::array<double, 3> pageSun();

// The objects the page shows: each followed object's file (relative to LiveExport's folder) and how many times it has
// been written, so the page loads only what changed.
class LiveVersions {
public:
    void noteWritten(const std::vector<std::string>& files);  // after a round of LiveExport
    int version(const std::string& file) const;
    // {"objects":[{"id":..,"file":"objects/obj_7.glb","version":..,"name":".."}]} for the objects `live` writes.
    std::string stateJson(const Document& doc, const LiveExport& live) const;

private:
    std::map<std::string, int> m_versions;
};

}  // namespace render
}  // namespace dn
