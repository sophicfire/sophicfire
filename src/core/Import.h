// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Import, Insert and the other file commands' model-side work (docs/commands/file_extras.md). The windows (file dialogs,
// "save changes?" questions) are the UI's; what is decided and done to the model is here, so it can be tested.

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"

namespace dn {

// STL (binary or text) as one mesh, corners at the same place joined into one vertex. `units`: what our own header
// says ("DNURBS binary STL, inches"), else ON::LengthUnitSystem::None (STL keeps none).
bool readStl(const std::string& path, ON_Mesh& mesh, ON::LengthUnitSystem* units = nullptr, std::string* error = nullptr);
// OBJ: a mesh for each object or group in it ("o" and "g" lines), with its name; only the geometry (no materials).
// `units`: what our own first comment says ("# DNURBS OBJ, inches"), else None.
bool readObj(const std::string& path, std::vector<std::pair<std::string, ON_Mesh>>& meshes,
             ON::LengthUnitSystem* units = nullptr, std::string* error = nullptr);
// Card 54C: the same with materials and texture coordinates. A part for each object, group or material change ("usemtl"):
// its material's name and diffuse colour ("Kd" in the "mtllib" file beside it; unset when there is none), and the
// texture coordinates ("vt") on the mesh (m_T; a point used with two texture coordinates becomes two vertices).
struct ObjPart {
    std::string name;
    std::string material;
    ON_Color colour = ON_Color::UnsetColor;
    ON_Mesh mesh;
    // Card UVMAT, batch 3: the rest of the material in the .mtl. Values -1: not said. Images as whole paths (a path in
    // the .mtl is from the .mtl's folder): map_Kd; norm, map_Bump or bump (taken as a normal image); map_Pr.
    double metallic = -1, roughness = -1, opacity = -1;  // Pm, Pr, d (or 1 - Tr)
    std::string map, normalMap, roughnessMap;
    bool cutout = false;             // map_d names the colour image: its alpha cuts holes
    std::vector<std::string> notes;  // lines of the material that are not read (map_Ks, a map_d of another image ...)
};
bool readObjParts(const std::string& path, std::vector<ObjPart>& parts, ON::LengthUnitSystem* units = nullptr,
                  std::string* error = nullptr);

// Card 39T3: faces a mesh cannot keep (a corner outside the points, two corners on one point or at one place) taken out
// before the mesh is added: a quad with two corners at one place becomes the triangle of the other three, any other such
// face is dropped, and points no face uses any more go too. Gives how many faces were dropped; `mended` (when given) how
// many quads became triangles. A mesh with no such face is left exactly as it is.
int mendMeshFaces(ON_Mesh& m, int* mended = nullptr);

// The scale from a file's units to the model's: 25.4 from inches into millimeters; 1 when either is unknown.
double unitScale(ON::LengthUnitSystem from, ON::LengthUnitSystem to);

// Adds the objects of a .3dm, .stl or .obj file (or a DONG VOXEL .json project, as one voxel object: batch 18) to `doc`, moved by `place` (after scaling them from the file's units to
// the model's). A .3dm's layers are merged by name (a layer of the same name is used as it is: colour and the rest stay
// the model's); its groups become new groups. `only3dm`: refuse other kinds (Insert). `ids` gets the new objects;
// `report` what was done (and any scaling), or why nothing was. The undo step is the caller's.
bool importFile(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids,
                std::string& report, bool only3dm = false);

// The objects of `src` (another document, read from a file) added to `doc`, moved by `xf`: layers merged by name, groups
// made new, names, colours and hidden / locked states kept (Import; Rescue3dmFile, docs/commands/tools_files.md).
void addDocumentObjects(Document& doc, const Document& src, const ON_Xform& xf, std::vector<ObjectId>& ids);

// Insert's placing: scaled by `scale` and turned by `degrees` round the construction plane's normal about the file's
// origin, then the origin moved to `at`.
ON_Xform insertTransform(const ON_3dPoint& at, double scale, double degrees, const ON_Plane& cplane = ON_xy_plane);

// ExportAll: the objects shown (not hidden, on layers that are on), in the order added.
std::vector<ObjectId> shownObjects(const Document& doc);

// RevertToSaved: reads the file at `path` back into `doc` after `confirm` says yes (asked once). False (with `report`
// saying why) when there is no file yet, the answer is no, or it cannot be read.
bool revertToSaved(Document& doc, const std::string& path, const std::function<bool()>& confirm, std::string& report);

// CloseAll: each of `count` windows in turn. One with unsaved changes (`modified`) is asked about (`ask`): Save saves it
// first (`save`; a failed save stops), Discard closes it as it is, Cancel stops there and leaves it and the ones after it
// open. Returns how many were closed.
enum class SaveAnswer { Save, Discard, Cancel };
size_t closeInTurn(size_t count, const std::function<bool(size_t)>& modified, const std::function<SaveAnswer(size_t)>& ask,
                   const std::function<bool(size_t)>& save, const std::function<void(size_t)>& close);

}  // namespace dn
