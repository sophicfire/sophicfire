// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-MAT2 (docs/commands/render_window.md): the material library of the Materials panel and of MCP's
// render_window op=material. The same 25 ready materials as the render window's sf.preset (data/render_window/
// materials.js). A material is given to an object the way the Asset Library's material assets are (core/Assets.cpp):
// the object's own display colour, and user text material.Name (the preset's id), material.Metallic, material.Roughness,
// material.Opacity; glTF / USD export (core/SceneExport.cpp) reads those as PBR values, the render window uses the
// preset by its name (with the values as written, so the panel's controls change it).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn::matlib {

struct Preset {
    const char* id;      // "brushed steel": sf.preset's name, the value of material.Name
    const char* group;   // groups(): "Glass", "Metal", "Concrete", "Stone", "Wood", "Masonry & tile" ... "Light"
    const char* name;    // shown (English; translated by the window)
    const char* colour;  // #rrggbb, sRGB
    double metallic, roughness, opacity;
    double transmission;  // 0 opaque .. 1 clear glass (the swatch, and the render window's glass)
    bool emissive;
    // Card THREE-MAT3: the pattern the swatch ball shows ("", "brick", "grid", "rows", "boards", "stripes", "brushed",
    // "speckle", "noise", "veins", "bands", "wood", "dots", "holes", "mesh"), as the render window draws it at real size.
    const char* pattern = "";
};
// Whether `p` matches the words of a search (every word in its id, English name, group or `translated` name).
bool matchesSearch(const Preset& p, const std::string& query, const std::string& translated = {});
const std::vector<Preset>& presets();
const std::vector<std::string>& groups();          // in the panel's order
const Preset* preset(const std::string& idOrName);  // any case, surrounding blanks ignored

// The material keys (any of them: "material.Name", "material.Metallic" ...; the export also reads them without prefix).
inline constexpr const char* kName = "material.Name";
inline constexpr const char* kMetallic = "material.Metallic";
inline constexpr const char* kRoughness = "material.Roughness";
inline constexpr const char* kOpacity = "material.Opacity";
inline constexpr const char* kPrevious = "material.PreviousColour";  // the colour before (#rrggbb or "layer"), for Remove

// What an object has: its material's name (empty: none, the render window chooses), and the values written.
struct Assigned {
    std::string name;
    double metallic = 0, roughness = 0.5, opacity = 1;
    ON_Color colour;
};
std::optional<Assigned> assigned(const Document& doc, const Object& o);

// Gives `ids` the preset (colour and the four keys). Inside the caller's undo step. How many were changed.
int assign(Document& doc, const std::vector<ObjectId>& ids, const Preset& p);
// The same with values of its own (a saved material asset): `name` a preset's id (the render window builds on it).
int assignValues(Document& doc, const std::vector<ObjectId>& ids, const std::string& name, const ON_Color& colour, double metallic,
                 double roughness, double opacity);
// The preset a material with only these values is closest to (a saved material that names none).
std::string nearestPreset(double metallic, double roughness, double opacity);
// Takes the material keys away and gives the object its colour from before: the render window chooses again.
int remove(Document& doc, const std::vector<ObjectId>& ids);
// One value of the objects that have a material: "Metallic", "Roughness", "Opacity" (0..1), or the colour.
int setValue(Document& doc, const std::vector<ObjectId>& ids, const std::string& key, double value);
int setColour(Document& doc, const std::vector<ObjectId>& ids, const ON_Color& c);
// Every object on layer `layer` (not its sublayers).
std::vector<ObjectId> onLayer(const Document& doc, int layer);

// The selection's material in one line: "" (nothing selected), "mixed", "none" (no material: automatic), or its name.
std::string summary(const Document& doc, const std::vector<ObjectId>& ids);

// ---- card THREE-TEX: the user's own images on a material
// Kinds: "Map" (colour), "NormalMap", "RoughnessMap", "AoMap". Keys material.<Kind> (the absolute path) and
// material.<Kind>Relative (the path from the 3dm's folder, written when the image is inside it), material.TileSize
// ("w,h" metres one image covers), material.TileRotation (degrees), material.TileOffset ("x,y" metres).
const std::vector<std::string>& textureKinds();
struct Textures {
    std::string map, normalMap, roughnessMap, aoMap;  // as stored (absolute)
    double tileW = 1, tileH = 1, rotation = 0;
    bool any() const { return !map.empty() || !normalMap.empty() || !roughnessMap.empty() || !aoMap.empty(); }
};
Textures textures(const Object& o);
// Sets (or, with an empty path, takes away) one kind of image on the objects. A colour map makes the object's colour
// white (the image is the colour; the panel's colour then tints it). Objects with no material get plaster under it.
// `docFolder`: the 3dm's folder (empty: not saved yet) for the relative path.
int setTexture(Document& doc, const std::vector<ObjectId>& ids, const std::string& kind, const std::string& path, const std::string& docFolder);
int setTile(Document& doc, const std::vector<ObjectId>& ids, double w, double h);
int setTileRotation(Document& doc, const std::vector<ObjectId>& ids, double degrees);
// Every image the objects' materials name: (stored, relative) pairs, each once.
std::vector<std::pair<std::string, std::string>> textureReferences(const Document& doc);
// The file to read for an image stored as `stored` (its relative path `relative`): the absolute path if it is there,
// else the relative one from `docFolder`, else a file of the same name in `docFolder`; empty when none is there.
std::string resolveTexture(const std::string& stored, const std::string& relative, const std::string& docFolder);
// Before a save to a file in `folder`: each image's material.<Kind>Relative written (inside the folder) or taken away.
int updateRelativePaths(Document& doc, const std::string& folder);
// The file the render window may serve for `requested` (the path as a material or the scene code wrote it), or empty:
// only images (png, jpg, jpeg, webp, hdr, exr) that an object's material names, or that `sceneCode` names in quotes.
std::string servedImage(const Document& doc, const std::string& docFolder, const std::string& sceneCode, const std::string& requested);
// The images the materials name that cannot be found (as stored).
std::vector<std::string> missingTextures(const Document& doc, const std::string& docFolder);
// `path` relative to `folder` when inside it ("textures/bricks.png"), else empty.
std::string relativeInside(const std::string& path, const std::string& folder);

std::string hexOf(const ON_Color& c);
ON_Color colourOf(const std::string& hex);

}  // namespace dn::matlib
