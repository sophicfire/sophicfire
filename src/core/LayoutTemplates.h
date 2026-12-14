// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Page layout templates (docs/commands/layouts_details.md, "修正：模版"): a page to start from, chosen in NewLayout.
//
// Built in: A3 landscape with one or four details, and A3 / A1 landscape and A4 portrait sheets with a drawing frame and
// a title block (lines and text in page space) around one detail. The user's own: a page saved by SaveLayoutTemplate as
// a 3dm file of its own (the page, its details and its page objects only) in the templates folder.
//
// A template's details are fitted to the model it is used in (their views and places on the paper kept), so a template
// saved from one model frames another.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

struct LayoutTemplate {
    std::string name;         // what NewLayout's Template= takes ("A3-TitleBlock", or a saved one's file name)
    std::string description;  // a line for lists
    std::string path;         // the 3dm file; empty: built in
};

// The folder the user's templates are kept in (set by the window: the app's data folder, or the settings folder given
// by DNURBS_SETTINGS_DIR). Empty: none, only the built-in ones.
void setLayoutTemplateFolder(const std::string& folder);
const std::string& layoutTemplateFolder();

// The built-in templates, then the folder's *.3dm files by name.
std::vector<LayoutTemplate> layoutTemplates();
const std::vector<LayoutTemplate>& builtInLayoutTemplates();
// By name, any case; nullopt when none has it.
std::optional<LayoutTemplate> findLayoutTemplate(const std::string& name);

// A new page from the template, named `pageName` (made apart when taken), its details fitted to the model; its id, or nil
// with `error` set. Inside the caller's undo step.
ON_UUID addPageFromTemplate(Document& doc, const LayoutTemplate& t, const std::string& pageName, std::string* error = nullptr);

// The page saved as a template file (the page, its details and page objects, with their layers); false with `error`.
bool saveLayoutTemplate(const Document& doc, const ON_UUID& page, const std::string& path, std::string* error = nullptr);
// The template file for a name, in the folder (UTF-8 path).
std::string layoutTemplatePath(const std::string& name);
bool layoutTemplateFileExists(const std::string& path);
// A file name for a template name: the characters a file name cannot have replaced.
std::string layoutTemplateFileName(const std::string& name);

}  // namespace dn
