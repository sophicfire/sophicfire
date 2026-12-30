// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// 2026-12-30 (a user's report, docs/commands/feedback_0_5_0.md): what a 3dm file from elsewhere says about how things look
// that Sophicfire does not use itself: its materials, embedded images, texture mappings, render contents and render
// settings, and which of them each object and layer has. Kept as read and written back, so opening a Rhino file and
// saving it loses none of it (before: 3 materials and their images in, none out). Sophicfire's own materials are user text
// on the objects (core/MaterialLibrary.h) and are apart from these.
//
// An object holds its look together with the tables it points into, so it takes them along into another document (a
// copy pasted, an exported selection, an import).

#include <memory>
#include <vector>

#include "opennurbs.h"

namespace dn {

class Document;

// A file's tables. Never changed once read (shared by the document and its objects).
struct FileAssets {
    std::vector<ON_ModelComponentReference> components;  // materials, images, texture mappings, render contents, embedded files
    ON_3dmRenderSettings render;
};

struct FileLook {
    std::shared_ptr<const FileAssets> assets;
    ON_UUID material = ON_nil_uuid;  // the object's own material, by its id in the file
    ON::object_material_source source = ON::material_from_layer;
    ON_ObjectRenderingAttributes rendering;  // its texture mappings and the materials other plug-ins gave it
};

// The file's tables; null when it has none of them.
std::shared_ptr<const FileAssets> readFileAssets(const ONX_Model& model);
// The id of the file's material `index` (nil: none).
ON_UUID fileMaterialId(const ONX_Model& model, int index);
// An object's look from its attributes; null when it says nothing (no material of its own or its layer's).
std::shared_ptr<const FileLook> lookFromAttributes(const ONX_Model& model, const ON_3dmObjectAttributes& a, bool layerHasMaterial,
                                                   const std::shared_ptr<const FileAssets>& assets);
// The look of an object moved by `xf`: its texture mappings go with it.
std::shared_ptr<const FileLook> movedLook(const std::shared_ptr<const FileLook>& look, const ON_Xform& xf);

// Writes the tables of a document into a model, then gives objects and layers their materials' indices in it.
class FileLookWriter {
public:
    FileLookWriter(const Document& doc, ONX_Model& model);  // before the layers and the document's settings
    int index(const ON_UUID& material) const;               // -1: not in the file
    void toAttributes(const FileLook* look, ON_3dmObjectAttributes& attrs) const;

private:
    std::vector<std::pair<ON_UUID, int>> m_index;
};

}  // namespace dn
