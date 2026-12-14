// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 71E (docs/commands/batch71_blender_unreal.md, "71E 资产库"): the asset library. The things the user and the AI
// reach for again and again (objects and blocks, node groups, styles, components, materials; later poses and pattern
// pieces) kept in one place with names in Chinese and English, a category, tags, a thumbnail, the author and where it
// came from; found by words in either language; placed at a point and seated on the face below.
//
// The idea of an asset browser comes from Blender's public documentation (concepts only: no code, names or pictures of
// it are used). Everything here is our own.
//
// Three sources, listed together:
//   - built in: data/assets/**/*.json (and the .dnnode files they name), compiled into the program;
//   - the user's own: a folder in the settings folder (<settings>/assets: <id>.json, an object's <id>.3dm beside it);
//   - the current document: assets saved into it (document text "Asset.<id>", its objects named by their lasting ids),
//     its block definitions, and its own form and architecture styles.
//
// One record for every kind (format "sophicfire-asset", version 1):
//   {"format": "sophicfire-asset", "version": 1, "kind": "component", "id": "punched-window",
//    "name": "Punched window", "name_zh": "洞口窗", "category": "Windows", "category_zh": "窗",
//    "tags": ["window", "窗", "facade"], "description": "...", "description_zh": "...",
//    "thumbnail": "" (a PNG beside the record; empty: drawn automatically), "author": "Sophicfire",
//    "source": "Built in: component type facade-punched (card 50A)", "payload": {...}}
// The kind is an open word: the kinds below are known (how each is placed, what its payload holds), and later batches
// add theirs with registerKind. A record of a kind not known is still listed and found; placing it says so.
//   object     payload {"recipe": [{"box"|"cylinder"|"sphere"|"cone": ..., "colour": "#rrggbb", "name": ...}], "units": "mm"}
//              or {"file": "<id>.3dm"} (the user's) or {"objects": ["<uuid>", ...]} (the document's): placed as plain
//              objects, their bottom middle at the point, standing on the face (its normal as their up)
//   block      as object, plus "block": "<name>": placed as an instance of that block (made once per document)
//   node_group payload {"node": <a saved subnet node, .dnnode text as JSON>} or {"file": "<x>.dnnode"}: a subnet node
//              in the node editor (dragged there, or placed by MCP)
//   style      payload {"library": "form"|"arch"|<later ones>, "style": "<id>"}: applied to the object below
//              (FormStyle / ArchStyle Style=<id> on it)
//   component  payload {"type": "<component type id>", "sizes": {...}}: placed on the face below (50B: facade on walls,
//              plan on roofs), the opening cut
//   material   payload {"colour": "#rrggbb", "metallic": 0..1, "roughness": 0..1, "opacity": 0..1}: given to the
//              object below (its colour; user text material.* that 71A's export turns into PBR)
//   pose       declared (batch 70B), empty until then
//   pattern    declared (batches 63 and 68: pattern pieces), empty until then
// Plain C++, no Qt; answers in English.

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "opennurbs.h"
#include "core/Document.h"
#include "core/nodes/Json.h"

namespace dn::nodes {
class Graph;
}

namespace dn::assets {

using Json = dn::json::Value;

constexpr const char* kFormat = "sophicfire-asset";
constexpr const char* kDocumentPrefix = "Asset.";  // document text key of an asset saved into the document

enum class Source { Builtin = 0, User = 1, Document = 2 };
const char* sourceName(Source s);                     // "builtin", "user", "document"
std::optional<Source> sourceNamed(const std::string& s);  // also "mine" / "own" for User, "doc" for Document

// ---- kinds
struct KindInfo {
    std::string id, name, nameZh;
    std::string howPlaced;   // one line on what placing it does
    std::string waitsFor;    // non-empty: declared, not made yet ("batch 70B")
    bool needsFace = false;  // placed onto an object (style, component, material)
};
const std::vector<KindInfo>& kinds();
const KindInfo* kind(const std::string& id);
// Adds (or replaces) a kind: later batches (jewelry, vehicles ...) add theirs. Thread-unsafe: call at start-up.
void registerKind(const KindInfo& k);

// ---- the record
struct Asset {
    std::string kind, id;
    std::string name, nameZh;
    std::string category, categoryZh;
    std::vector<std::string> tags;
    std::string description, descriptionZh;
    std::string thumbnail;  // a PNG beside the record (relative), or empty: drawn
    std::string author, source;
    Json payload = Json::object();
    // Where it was read from (not written in the record).
    Source origin = Source::Builtin;
    std::string folder;  // the user's: its folder; built in: its folder inside data/assets ("components")
    std::string key() const { return std::string(sourceName(origin)) + ":" + id; }
    std::string shownName(bool chinese) const;  // the name in that language, else the other
};
bool readAsset(const std::string& text, Asset& out, std::string* why = nullptr);
std::string writeAsset(const Asset& a);
// A file-safe id from a name ("Bench 2 长凳" -> "bench-2-<hash>"); never empty.
std::string makeId(const std::string& name);

// ---- the library
struct Library {
    std::vector<Asset> assets;  // built in first, then the user's, then the document's
    std::vector<std::string> problems;  // records that could not be read (which file, why)
    const Asset* find(const std::string& keyOrId) const;  // "user:bench", or an id (built in, user, document in that order)
    std::vector<std::string> categories(const std::string& kind) const;  // in order of first appearance
};
// The built-in records (data/assets, compiled in): path inside data/assets -> text. Also the .dnnode files.
const std::map<std::string, std::string>& builtinFiles();
// Reads the three sources. `userFolder` empty: none; `doc` null: none.
Library load(const std::string& userFolder, const Document* doc);

// ---- finding
struct Hit {
    const Asset* asset = nullptr;
    double score = 0;
    std::string why;  // which field matched first ("name", "tag 窗" ...)
};
// Words in Chinese or English: every word must match the name (either language), a tag, the category, the kind or the
// description; best first. Empty text: every asset (filtered). `kindFilter`, `sourceFilter` empty: any.
std::vector<Hit> search(const Library& lib, const std::string& text, const std::string& kindFilter = {}, const std::string& sourceFilter = {});

// ---- placing
struct Spot {
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    ON_3dVector normal = ON_3dVector::ZAxis;  // the face's outward normal there (up when on no face)
    ObjectId host = 0;                        // the object hit (0: nothing below: on the construction plane)
    bool inside = false;                      // rayHit: the ray started inside the solid it hit (left it there)
};
// The nearest face of a shown object along the ray (from the line's start in its direction, without end: a viewport's
// view ray is a short line), from the objects' meshes (71A's export mesh cache). Nothing when no face is hit.
std::optional<Spot> rayHit(const Document& doc, const ON_Line& ray, const std::vector<ObjectId>& skip = {});
// The face below `p` (a ray straight down from a little above it); else `p` itself, up, on no host. A point inside a
// solid (a slab's middle, z 0 on a slab standing on z 0) is seated on that solid's top above it.
Spot spotBelow(const Document& doc, const ON_3dPoint& p);
// The point of object `id` nearest `p` and its normal there (MCP place on=).
std::optional<Spot> spotOn(const Document& doc, ObjectId id, const ON_3dPoint& p);

struct Placed {
    bool ok = false;
    std::string why;                // refused: why
    std::string said;               // done: one line
    std::vector<ObjectId> ids;      // the objects made (or changed: material, style host)
    std::string command;            // style: the command to run on `host` (selected first): "FormStyle Style=x"
    ObjectId host = 0;
    std::string nodeAsset;          // node_group: the saved subnet node's text, for the node editor
};
// Places `a` at `at` (inside the caller's undo step). Objects and blocks: their bottom middle at the point, their up
// along the face's normal; a component: placed on the host (refused with 50B's reason); a material: given to the host;
// a style: the command to run (the window runs it); a node group: the node's text (the window adds it).
Placed place(Document& doc, const Asset& a, const Spot& at, const Library* lib = nullptr);

// ---- a node group asset as a node
// Adds a subnet node holding the asset's graph at (x, y) in `g`; its id (0 and `why` when the asset holds none).
std::uint64_t addNodeGroup(dn::nodes::Graph& g, const Asset& a, double x, double y, std::string* why = nullptr);
// The saved subnet node's text of a node_group asset (empty when none).
std::string nodeGroupText(const Asset& a);

// ---- saving
struct SaveRequest {
    std::string kind = "object";  // object, block, material (from the first object's colour); node_group with nodeText
    std::string name, nameZh, category, categoryZh, description, descriptionZh, author;
    std::vector<std::string> tags;
    std::vector<ObjectId> ids;       // object / block / material: the objects
    std::string nodeText;            // node_group: a saved subnet node's text
    Json payload;                    // other kinds (style ...): given whole
    bool toDocument = false;         // into the document (its objects named) instead of the user's folder
};
// Saves a new asset (an id taken by another is made unique): the user's folder gets <id>.json (and <id>.3dm with copies
// of the objects, their bottom middle at the origin); the document gets the record as document text (one undo step of
// its own when none is open). The record, or nothing and `why`.
std::optional<Asset> save(Document& doc, const SaveRequest& r, const std::string& userFolder, std::string* why = nullptr);
// Card 77K (71E's leftover): the user's own assets renamed or taken out of the library. Renaming rewrites the record's
// name (either language; an empty one is kept); its id and files stay. Removing moves its files (<id>.json, the .3dm it
// names, its own PNG) into the folder's "removed" subfolder, which load() does not read: nothing is deleted, and moving
// them back restores it. False and `why` for an id that is not the user's.
bool renameUserAsset(const std::string& userFolder, const std::string& id, const std::string& name, const std::string& nameZh,
                     std::string* why = nullptr);
bool removeUserAsset(const std::string& userFolder, const std::string& id, std::string* why = nullptr);

// ---- thumbnails
// Drawn with no renderer: the asset's meshes (71A's export mesh cache) seen from one fixed view (south-west, above),
// flat shaded with a z-buffer, 2x2 samples a pixel; a material as a ball of its colour; a style as a little mass in its
// colours; a node group as its graph's boxes and wires. Transparent background.
struct Image {
    int width = 0, height = 0;
    std::vector<std::uint8_t> rgba;  // width * height * 4
    bool empty() const { return width <= 0 || height <= 0; }
    std::size_t opaquePixels() const;
};
Image drawThumbnail(const Asset& a, const Document* doc, int size = 128, const Library* lib = nullptr);
std::string encodePng(const Image& im);  // PNG bytes (stored deflate blocks: no compression library)
std::optional<Image> decodePngSize(const std::string& png);  // width and height only (tests)
// The thumbnail's file: a record's own PNG when it names one, else drawn once into `cacheFolder` as
// <id>-<content hash>.png and reused while the asset is the same. `made`: drawn this time. Empty when nothing can be drawn
// (a kind with nothing to show) or the folder cannot be written.
std::string thumbnailFile(const Asset& a, const Document* doc, const std::string& cacheFolder, bool* made = nullptr,
                          const Library* lib = nullptr);
size_t thumbnailsDrawn();  // since the program started (tests: a second call draws none)

// ---- shared by the thumbnails (AssetThumbs.cpp) and placing
namespace detail {
struct Shape {
    std::shared_ptr<const ON_Mesh> mesh;  // card 77J: may be null for a shape of lines or points only
    ON_Xform xf = ON_Xform::IdentityTransformation;
    ON_Color colour = ON_Color(160, 160, 160);
    // Card 77J: polylines (a curve sampled) and points, drawn over the meshes (depth tested) by drawShapes.
    std::vector<std::vector<ON_3dPoint>> lines;
    std::vector<ON_3dPoint> points;
};
// Card 77J: a geometry as a shape to draw: its mesh when it meshes (surfaces, solids, meshes, SubD), else a curve as a
// polyline (sampled finely enough to look smooth), a point or a point cloud as points. Nothing for anything else.
std::optional<Shape> shapeOfGeometry(const std::shared_ptr<const ON_Geometry>& g, ON_Color colour, int meshQuality = 0);
// The meshes a thumbnail draws (object, block, component, material, style); empty for a node group or a kind with
// nothing to show. `doc` may be null (a scratch document in millimetres is used; a document's own assets draw nothing).
std::vector<Shape> shapesOf(const Document* doc, const Asset& a);
// Card 72C: shapes drawn as a thumbnail is (the fixed south-west view, flat shaded, outlined; transparent background).
Image drawShapes(const std::vector<Shape>& shapes, int size, double span = 0);  // span > 0: that many units across (one scale for a set)
}  // namespace detail
// Card 72A: these meshes drawn as a thumbnail is (the fixed south-west view, flat shaded, outlined), `size` pixels a side.
Image drawMeshes(const std::vector<detail::Shape>& shapes, int size);

// One line per asset for listings: "builtin:punched-window  component  Punched window / 洞口窗  [Windows]  window, 窗".
std::string listLine(const Asset& a);
// Its whole description (both languages, kind, tags, author, source, how it is placed).
std::string describe(const Asset& a);

}  // namespace dn::assets
