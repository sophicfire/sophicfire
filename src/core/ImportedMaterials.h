// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card UVMAT, batch 3 (docs/commands/uv_materials_export.md): the materials of an imported file (glTF, OBJ, USD) kept on
// the objects, so that the render window shows them and an export writes them out again: the colour, metallic, roughness
// and opacity, and the images (colour, normal, roughness, occlusion) as the Materials panel writes them (user text
// material.Map ... : core/MaterialLibrary.h). The mesh keeps the file's own texture coordinates; an export writes those
// as they are (core/ExportUv.h: only a mesh without coordinates gets them made).
//
// No Qt.
#pragma once

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

struct ImportedMaterial {
    std::string name;
    ON_Color colour = ON_Color::UnsetColor;  // the base colour (under a colour image: what tints it; unset there: white)
    double metallic = -1, roughness = -1, opacity = -1;  // -1: the file does not say
    std::string map, normalMap, roughnessMap, aoMap;      // image files on disk
    // The roughness image is packed as glTF does it: roughness in green, metallic in blue (written back the same way).
    bool roughnessPacked = false;
    bool cutout = false;  // the colour image's alpha cuts holes (glTF alphaMode MASK, a .mtl's map_d, USD opacity from the image)
    bool hasImages() const { return !map.empty() || !normalMap.empty() || !roughnessMap.empty() || !aoMap.empty(); }
};

// Writes the material on the object: its colour, and with images the same user text the Materials panel writes (plaster
// under them, since an image needs a ready material to sit on), without images the plain keys Metallic / Roughness /
// Opacity the exporters read. Inside the caller's undo step.
void applyImportedMaterial(Document& doc, ObjectId id, const ImportedMaterial& m);

// The user text key that marks a roughness image packed as glTF does it ("material.RoughnessPacked" = "1").
inline constexpr const char* kRoughnessPacked = "material.RoughnessPacked";
bool roughnessPacked(const Object& o);
// The user text key that says the colour image's alpha cuts holes ("material.Cutout" = "1"): leaves, fences, perforated
// sheets. The render window and the exports read it.
inline constexpr const char* kCutout = "material.Cutout";
bool cutout(const Object& o);

// The folders files may be written to (a headless Sophicfire started with --files): kept images go beside the imported
// file only when that is inside one of them, else into "imported_textures" in the first. Empty (the usual): no limit.
void setImportedImageFolders(const std::vector<std::string>& folders);

// Images that were inside an imported file (a .glb, a .usdz, a data: URI), kept as files: in "<name>_textures" beside the
// imported file; where that cannot (or may not) be written, in "imported_textures" of the first folder writing is kept
// to, or with no such folder in the temporary folder (beside() and temporary() say which).
class ImportedImages {
public:
    explicit ImportedImages(const std::string& importedFile);
    // The file `bytes` is kept in (empty: could not be written, or not an image by its first bytes). `name`: what the
    // file calls it (its folders and unsafe characters are dropped; the ending is the image's real kind). The same
    // bytes under the same name twice: one file; other bytes: a number after the name.
    std::string keep(const std::string& name, const std::string& bytes);
    const std::string& folder() const { return m_folder; }  // empty until the first image is kept
    bool beside() const { return m_beside; }
    bool temporary() const { return m_temporary; }  // in the temporary folder: gone some day, to be copied
    // " (those inside the file are now files in <folder>)" as the imports' reports say it; empty when nothing was kept.
    std::string said(const char* inside) const;
    int written() const { return m_written; }

private:
    std::string m_file, m_folder;
    bool m_beside = true, m_temporary = false;
    int m_written = 0;
    std::vector<std::pair<std::string, std::string>> m_kept;  // name asked, file
};

// The kind of image by its first bytes: "png", "jpg", "webp", "ktx2", or "" (none of these).
std::string imageKind(const std::string& bytes);

}  // namespace dn
