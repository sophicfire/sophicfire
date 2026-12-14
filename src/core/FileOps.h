// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Files as a Mac document program has them (docs/commands/files_print.md): Duplicate, Rename, MoveTo, SaveAsTemplate
// (with New Using Template) and ExportWithOrigin. The disk work is here; the windows ask and show.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// ---- Duplicate: a whole copy of a document (objects, layers, pages, views, settings), through a 3dm file's contents.
bool copyDocument(const Document& from, Document& to, std::string* error = nullptr);

// ---- Rename: the file renamed in its folder to `newName` (".3dm" added when it has no extension). The new path in
// `newPath`. False (with why) when the name is empty, has a slash, or a file of that name is there.
bool renameModelFile(const std::string& path, const std::string& newName, std::string& newPath, std::string* error = nullptr);
// ---- MoveTo: the file moved into `folder` under its own name (copied and removed when the folders are on different
// disks). False when the folder is not there or holds a file of that name.
bool moveModelFile(const std::string& path, const std::string& folder, std::string& newPath, std::string* error = nullptr);

// ---- templates (SaveAsTemplate, New Using Template): 3dm files in a folder of their own.
void setModelTemplateFolder(const std::string& folder);
const std::string& modelTemplateFolder();
// The templates' names (file names without ".3dm"), sorted.
std::vector<std::string> modelTemplates();
// The template's file ("" when there is none of that name).
std::string modelTemplatePath(const std::string& name);
// Writes the document as a template named `name` (replacing one of that name); its path in `path`.
bool saveAsTemplate(const Document& doc, const std::string& name, std::string* path = nullptr, std::string* error = nullptr);
// Reads a template into `doc` (a new, untitled model starting from it).
bool newFromTemplate(Document& doc, const std::string& name, std::string* error = nullptr);

// ---- ExportWithOrigin: the objects written to `path` (.3dm, .stl or .obj) moved so `base` is at the origin; the
// model is not changed. `report`: a line for the command history.
bool exportWithOrigin(const Document& doc, const std::vector<ObjectId>& ids, const ON_3dPoint& base, const std::string& path,
                      std::string& report);
// The command (ExportWithOrigin [path]): objects, then the base point; with a path it writes at once, without one it
// leaves the objects and the point here for the window, which asks for the file when the command has finished.
struct ExportWithOriginRequest {
    std::vector<ObjectId> ids;
    ON_3dPoint base = ON_3dPoint::UnsetPoint;
};
std::optional<ExportWithOriginRequest>& pendingExportWithOrigin();
// The formats it writes, for the file window: "3DM Models (*.3dm);;STL (*.stl);;OBJ (*.obj)" is built from these.
const std::vector<std::string>& exportWithOriginExtensions();

}  // namespace dn
