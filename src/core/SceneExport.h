// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71A (docs/commands/batch71_blender_unreal.md, "71A 送出去：导出 glTF 和 USD"): the model sent to Blender, Unreal
// and other renderers as glTF 2.0 (.glb, .gltf) or USD text (.usda, packed as .usdz). Both writers are our own, written
// from the public specifications (glTF 2.0 from Khronos; USD's text format and the usdz package rules from Pixar's public
// documentation); no exporter or USD library code is used.
//
// What is written:
//   geometry   surfaces and polysurfaces meshed at one Quality (0 coarse, 1 medium, 2 fine) into the export mesh cache
//              (below; the objects are not touched), meshes as they are, SubD as its subdivided mesh or (USD) as its
//              control cage marked catmullClark, curves (USD, on request) as BasisCurves
//   structure  a root, then the layers as a hierarchy (sublayers inside), the objects in their layer; names, user text
//              and attributes (architecture kind, level and parameters, 60A face names, tags) as glTF extras / USD
//              userProperties; block instances (62E cloners too) as instances: in glTF one mesh shared by many nodes,
//              in USD an instanceable prim referencing the block's prototype
//   materials  the object's colour (else its layer's) and any material values in its user text (Metallic, Roughness,
//              Opacity) as basic PBR; no textures
//   units      metres; glTF turned from Z up to Y up, USD keeps Z up and says so (upAxis "Z", metersPerUnit 1)
// Right after writing, the file is read back by our own readers (39N's glTF reader; this card's minimal .usda reader) and
// the object count, boxes, triangle counts and names compared.
//
// No Qt. Answers in English.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Document.h"
#include "core/ExportUv.h"

namespace dn {

// ---- the export mesh cache ------------------------------------------------------------------------------------------
// The mesh an object (or a block member) is exported as, made once per geometry and quality and kept beside it while the
// geometry lives (registered with core/CacheRegistry.h, so it is let go with the geometry). Meant to be shared: 71B's live
// sync writes only what changed, 71E's asset thumbnails draw these meshes. Quality 0 coarse, 1 medium, 2 fine (as Mesh and
// Export); a SubD gives its subdivided surface (levels by quality: 1, 2, 3). Null for geometry with no faces.
std::shared_ptr<const ON_Mesh> exportMeshCached(const std::shared_ptr<const ON_Geometry>& g, int quality);
// Card UVMAT: the same mesh with texture coordinates (core/ExportUv.h meshWithUv), kept beside it.
// `source`: see meshWithUv (empty: the mesh's own coordinates, its vertices are the export mesh's).
struct ExportUvMesh {
    ON_Mesh mesh;
    std::vector<int> source;
};
std::shared_ptr<const ExportUvMesh> exportMeshUvCached(const std::shared_ptr<const ON_Geometry>& g, int quality, double metresPerUnit);
// How many meshes the cache holds (tests), and how many were made since the program started (a second export of the same
// objects makes none).
size_t exportMeshCacheEntries();
size_t exportMeshesMade();

// ---- export ---------------------------------------------------------------------------------------------------------
enum class SceneFormat { Glb, Gltf, Usda, Usdz };
// By the path's ending (any case); none for another ending.
std::optional<SceneFormat> sceneFormatOf(const std::string& path);
const char* sceneFormatName(SceneFormat f);  // "glb", "gltf", "usda", "usdz"

struct SceneExportOptions {
    int quality = 1;        // 0 coarse, 1 medium, 2 fine
    bool subdCage = true;   // USD: SubD as its control cage (catmullClark); false (and always in glTF): subdivided
    bool curves = false;    // USD: curves as BasisCurves (glTF leaves curves out)
    bool check = true;      // read the file back and compare
    // Card UVMAT (docs/commands/uv_materials_export.md): texture coordinates on every mesh (its own, else made in
    // metres by the render window's rule, core/ExportUv.h) and the materials' images (material.Map, .NormalMap,
    // .RoughnessMap, .AoMap) written into the file, placed by the material's tile size, rotation and offset.
    bool textures = true;
    std::string docFolder;  // the 3dm's folder, to find an image stored by its relative path (empty: not saved)
};

struct SceneExportResult {
    bool ok = false;
    std::string report;               // for the command history and MCP (what was written, the check, what was left out)
    int objects = 0;                  // the chosen objects written
    int skipped = 0;                  // chosen but not written (points, annotations, curves when not asked for ...)
    int meshNodes = 0;                // nodes / prims carrying a mesh (instances counted for each place)
    int instances = 0;                // block instances written as instances (nested ones too)
    int sharedMeshes = 0;             // meshes written once and used by more than one node
    long long triangles = 0;          // as placed (a shared mesh counted at every place)
    long long bytes = 0;              // the file's size (.gltf: with its .bin)
    double seconds = 0;               // writing (and meshing)
    double checkSeconds = 0;          // reading back
    std::string checkedWith;          // which reader checked it
    std::vector<std::string> differences;  // what the read-back found different (empty: it matches)
    // Card UVMAT
    int uvMeshes = 0;                 // meshes written with texture coordinates
    int images = 0;                   // image files written into (or beside) the file
    std::vector<std::string> notes;   // images left out and why (not found, a kind of file the format cannot hold)
};

// Card UVMAT: an object's material as the exporters read it (for the OBJ writer too): its colour (else its layer's),
// the values in its user text, the image files found (png, jpg) and how they lie on the surface.
struct ExportMaterial {
    double r = 0.8, g = 0.8, b = 0.8;  // the colour as shown, 0..1
    double opacity = 1, metallic = 0, roughness = 0.5;
    std::string map, normalMap, roughnessMap, aoMap;
    bool cutout = false;  // the colour image's alpha is holes (a built-in material's drawn pattern: perforated metal)
    // The colour image is a built-in material's drawn pattern with the colour worked into it (r, g, b are 1 then): for
    // .mtl, whose materials cannot tint an image.
    bool tintBaked = false;
    UvPlacement place;
    std::vector<std::string> notes;  // images left out and why
};
ExportMaterial exportMaterialOf(const Document& doc, const Object& o, const std::string& docFolder);

// Writes these objects to `path` (its ending picks the format). Hidden objects given are written too: the caller chooses.
SceneExportResult exportScene(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, const SceneExportOptions& opt = {});

// ---- card 71B: one object in a file of its own (the live sync folder, core/LiveExport.h) --------------------------------
// What reading a written file back should find for one mesh: its name, box (metres, Z up) and triangles.
struct ExportedGprim {
    std::string name;
    ON_BoundingBox box;
    long long triangles = 0;
};
struct ObjectFile {
    bool ok = false;      // false: nothing to write for it (a point, a curve in glTF ...); `why` says
    std::string why;
    std::string bytes;    // the whole file
    std::string name;     // the object's name as written (its own, else its kind and id)
    long long triangles = 0;
    std::vector<ExportedGprim> expected;  // what a reader walking the file finds, in walk order
    // Card UVMAT, f Usda: the images the object's materials name, as (file name, the file to copy from): the layer
    // refers to them as ../textures/<file name> (the live folder's textures/ beside objects/). A .glb holds its own.
    std::vector<std::pair<std::string, std::string>> images;
};
// One object as a file of its own: f Usda gives a layer whose defaultPrim "Object" holds the object's prim and its Looks
// (block prototypes as class prims beside it), for a root layer to reference; f Glb a .glb whose scene root is the object
// (at its place in the model, no layer nodes). Metres; glTF Y up, USD Z up, as exportScene.
ObjectFile exportObjectFile(const Document& doc, ObjectId id, SceneFormat f, const SceneExportOptions& opt = {});
// exportScene's comparison: at most a dozen lines, empty when they match.
std::vector<std::string> compareExported(const std::vector<ExportedGprim>& want, const std::vector<ExportedGprim>& got);
// A USD prim name for any text (letters, digits and _; others become _), and a quoted USD string.
std::string usdPrimName(const std::string& s);
std::string usdQuoted(const std::string& s);
// The document's units as one word ("millimeters" ...), as the files' doc / extras say.
std::string exportUnitsWord(const Document& doc);

// ---- the checks (also for tests) ------------------------------------------------------------------------------------
// glTF 2.0 checked against the specification's structural rules: the .glb header and chunks, asset.version, every index
// in range, accessors inside their buffer views, views inside their buffers, buffers as long as their data, POSITION's
// min / max present and true to the data, indices within the vertex count, a node with one parent at most and no cycles.
struct GltfCheck {
    bool ok = false;
    std::vector<std::string> problems;
    int nodes = 0, meshes = 0, accessors = 0, materials = 0, bufferViews = 0;
    int meshNodes = 0;     // nodes with a mesh
    // Card UVMAT: primitives with TEXCOORD_0 (one pair a vertex, finite), images (in the file or beside it, PNG or
    // JPEG), textures, and how many of the materials' image slots point at one.
    int uvMeshes = 0, images = 0, textures = 0, textureUses = 0;
    int sharedMeshes = 0;  // meshes used by two or more nodes
    int maxMeshUses = 0;   // the most nodes one mesh has
    std::string up;        // asset.extras.up ("Y" when we wrote it)
    std::string units;     // asset.extras.units
    // Each mesh node's name and its POSITION min / max as written (glTF's own axes, metres), in node order.
    struct Node {
        std::string name;
        ON_3dPoint min, max;
        int mesh = -1;
    };
    std::vector<Node> meshNodeList;
};
GltfCheck checkGltf(const std::string& path);

// Our minimal .usda reader (card 71A's round-trip check): the subset our writer uses (and plain hand-written files like
// it). def / class / over prims with their metadata (instanceable, references to a prim of the same file, kind), attributes
// with numbers, tuples, arrays, strings, tokens and paths, relationships; layer metadata (defaultPrim, upAxis,
// metersPerUnit). Prims are walked from the root's def prims (class prims are not drawn), internal references followed
// (an instance shows its prototype's children), xformOp:transform composed. A .usdz is read through its first file.
struct UsdRead {
    std::string upAxis;
    double metersPerUnit = 0;
    std::string defaultPrim;
    int prims = 0;          // prims in the file (prototypes once)
    int instanceable = 0;   // prims marked instanceable
    int materials = 0;      // Material prims
    struct Gprim {
        std::string path;    // as walked (an instance's children under the instance)
        std::string name;    // userProperties:name when there, else the prim's name
        std::string type;    // Mesh, BasisCurves
        std::string subdivisionScheme;
        ON_BoundingBox box;  // in metres (metersPerUnit applied), the file's own axes
        long long triangles = 0;  // a Mesh's faces as triangles (n - 2 each)
        int creases = 0;
        bool underInstance = false;
        // Card UVMAT: the mesh's points and face corners; its primvars:st pairs (-1: it has none); primvars:st:indices
        // (-1: none, the coordinates are one a point) and whether one of them is past the pairs.
        int points = 0, corners = 0;
        int uvs = -1, uvIndices = -1;
        bool uvIndexPast = false;
        bool uvOk() const { return uvs < 0 || (uvIndices < 0 ? uvs == points : uvIndices == corners && !uvIndexPast); }
    };
    std::vector<Gprim> gprims;  // walk order
    std::vector<std::string> problems;  // what could not be read (the reader stops at the first)
    // usdz only: whether the package follows the rules (first file a USD layer, stored, data 64-byte aligned).
    bool usdz = false;
    std::vector<std::string> packageProblems;
    // Card 71B: references to other .usda files (@./objects/a.usda@, @a.usda@</Prim>) are followed, relative to the file
    // read (readUsd only); `layers` counts the files read, `missing` lists referenced files that could not be read.
    int layers = 1;
    std::vector<std::string> missing;
    // Card UVMAT: the image files the materials name (inputs:file), those not found (in the package, or beside the file
    // for readUsd of a .usda), and a usdz's files by name.
    std::vector<std::string> images, missingImages, packageFiles;
};
bool readUsd(const std::string& path, UsdRead& out, std::string* error = nullptr);
bool readUsdaText(const std::string& text, UsdRead& out, std::string* error = nullptr);

}  // namespace dn
