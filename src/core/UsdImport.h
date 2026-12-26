// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card USD-IN (docs/commands/usd_import.md): USD files read into the model. The text format is read by our own code
// (core/UsdText.h) and composed here; a binary file (.usdc, most .usdz, a binary .usd) is first turned into one flattened
// text file by the USD tool usdcat where the computer has it (macOS does), then read the same way. No USD library is
// linked and none of its code is used.
//
//   composed here   references inside the file and to other USD text files, payloads, inherits, specializes, sublayers,
//                   the variants the file chooses, values said to change over time (their default, else their first)
//   geometry        Mesh (triangles and quads kept, larger faces cut into triangles; a mesh the file says is a
//                   catmullClark cage: a SubD with its creases), Cube, Sphere, Cylinder, Cone, Capsule, Plane (exact),
//                   BasisCurves and NurbsCurves (curves), NurbsPatch (a surface; trim curves not read), Points (a point
//                   cloud), instanceable prims and PointInstancer (blocks and their instances)
//   with it         each object in its place (every xformOp), names, a sublayer for each prim that groups several
//                   objects, the bound material's colour (UsdPreviewSurface diffuseColor, else displayColor), custom
//                   attributes as user text
//   units           metersPerUnit into the model's unit, Y up turned to Z up
// Counted and said, not brought in: cameras, lights, skeletons, blend shapes, volumes, per-face materials (the whole
// mesh's is used), guide and proxy geometry, textures.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"

namespace dn {

// .usd, .usda, .usdc, .usdz (any case).
bool isUsdFile(const std::string& path);

struct UsdPiece {
    std::unique_ptr<ON_Geometry> geometry;  // in the file's unit and axes, in its place; null for an instance
    int proto = -1;                         // an instance: which of UsdReadResult::protos
    ON_Xform xf = ON_Xform::IdentityTransformation;  // an instance's place (file unit and axes)
    std::string name;
    std::string path;  // the prim's path in the file ("/root/Block/Cube")
    std::string type;  // "Mesh", "Sphere", "BasisCurves" ...
    std::vector<std::string> groups;  // the prims above it that hold several objects, from the top: its layer
    ON_Color colour = ON_Color::UnsetColor;
    std::string material;                           // the bound material's name
    double metallic = -1, roughness = -1, opacity = -1;  // from the material; -1: not said
    // Card UVMAT, batch 3: the material's images as the file names them, made whole paths: a file on disk, or
    // "usdz:/inner/path" (inside the package being read), or "/a/file.usdz[inner/path]" (as the USD tool writes it).
    std::string map, normalMap, roughnessMap, aoMap;
    bool roughnessPacked = false;  // the roughness is the image's green (glTF's packing)
    bool cutout = false;           // the opacity is the colour image's alpha: it cuts holes
    ON_Color imageTint = ON_Color::UnsetColor;  // what multiplies the colour image (the texture's scale); unset: nothing
    std::vector<std::pair<std::string, std::string>> strings;  // custom attributes
    bool hidden = false;  // invisible in the file
    int group = 0;        // pieces of one prim that gave several (a BasisCurves of many curves): the same number, > 0
};

struct UsdProto {
    std::string name;
    std::vector<UsdPiece> pieces;  // in the prototype's own space
};

struct UsdReadResult {
    bool ok = false;
    std::string why;         // when not ok
    bool needsTool = false;  // not ok because a layer is binary: the USD tool can flatten it
    std::vector<UsdPiece> pieces;
    std::vector<UsdProto> protos;
    double metersPerUnit = 0.01;  // USD's own default (centimetres) when the file does not say
    bool unitSaid = false;
    std::string upAxis = "Y";  // USD's own default when the file does not say
    bool upSaid = false;
    std::string writtenBy;  // the file's comment or creator, when it has one
    long long prims = 0;    // prims written in the files read
    int layers = 1;         // files read
    std::map<std::string, int> made;     // "Mesh": 4 (objects by the kind of prim they came from)
    std::map<std::string, int> skipped;  // "Camera": 1 (prims of kinds not brought in)
    std::map<std::string, int> failed;   // "Mesh: its face list does not fit its points": 1
    int subds = 0;            // meshes brought in as SubD
    int subdAsMesh = 0;       // catmullClark cages brought in as meshes (too large, or not a valid SubD)
    int ngons = 0;            // faces of more than four sides cut into triangles
    int animated = 0;         // values that change over time, read at their default or first value
    int invisible = 0;        // objects invisible in the file (brought in hidden)
    int guides = 0;           // guide and proxy prims left out
    int inactive = 0;         // prims switched off (active = false) left out
    int faceMaterials = 0;    // meshes with materials by face (the mesh's own material is used)
    int textured = 0;         // materials whose colour is a texture (the image is kept when its file is found: UsdPiece::map)
    int trimmed = 0;          // NurbsPatch prims whose trim curves were not read
    int softCreases = 0;      // SubD creases weaker than full, brought in as full creases
    int variantsChosen = 0, variantsUnset = 0;
    int instances = 0;        // instances of blocks
    int instancesLeftOut = 0; // of a PointInstancer with more than the limit
    std::vector<std::string> missing;  // referenced files or prims that are not there
    std::vector<std::string> notes;
};

// Reads a layer another one refers to: `path` as resolved (the referring file's folder joined with what it says); false
// when it is not there. Without one, files are read from disk.
using UsdFiles = std::function<bool(const std::string& path, std::string& bytes)>;

// A USD text file, composed and made into pieces. `file` is where it is (for what it refers to; may be empty).
UsdReadResult readUsdText(const std::string& text, const std::string& file = std::string(), const UsdFiles& files = {});

// The folders USD files may be read from: the file itself and every layer it refers to (references, payloads,
// sublayers). Empty (as it starts): anywhere. A headless Sophicfire started with --files sets it: a USD file in an
// allowed folder must not bring in a file from somewhere else on the machine. While it is set, a binary file is not
// handed whole to the USD tool (which would follow the references itself): each layer is turned into text alone and
// put together by Sophicfire's own code, every layer checked.
void setUsdReadFolders(const std::vector<std::string>& folders);
// Whether `path` may be read: always when no folders are set, else only inside them (links followed first). The imports
// ask this for every file another file names (an image of a material).
bool readAllowedByFolders(const std::string& path);
const std::vector<std::string>& usdReadFolders();

// The USD tool that flattens binary files: DNURBS_USDCAT when set ("none": no tool), else /usr/bin/usdcat (macOS has
// it), else usdcat on the PATH. Empty when there is none.
std::string usdConverter();

// Import of a .usd / .usda / .usdc / .usdz file: its objects added to `doc`, scaled to the model's unit, turned Z up
// and moved by `place`. False with the reason in `report` (the model is then as it was).
bool importUsd(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report);

}  // namespace dn
