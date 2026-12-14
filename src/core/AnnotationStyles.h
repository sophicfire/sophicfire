// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Annotation styles and drafting odds and ends (docs/commands/annotation_styles.md): the document's styles looked up,
// copied, read from another file; the annotations using a style or a font; DimVolume's live number.

#include <memory>
#include <string>
#include <vector>

#include "core/Document.h"
#include "opennurbs.h"

namespace dn {

// The styles a document offers: its own list (a new document's standard ones, or a file's), DNURBS's own first when
// the list lacks it. Each with its name.
std::vector<std::shared_ptr<const ON_DimStyle>> annotationStyles(const Document& doc);
// The style named so (any case), or null.
std::shared_ptr<const ON_DimStyle> annotationStyleNamed(const Document& doc, const std::string& name);
std::string styleName(const ON_DimStyle& s);
// A name not taken yet: `base`, else "base 2", "base 3" ...
std::string freeStyleName(const Document& doc, const std::string& base);
// A copy of a style with a new id and a free name ("<name> 2"), added to the document (undoable); its id.
ON_UUID duplicateAnnotationStyle(Document& doc, const ON_DimStyle& style);
// A style put in place of the one with its id (or added when there is none), undoable.
void putAnnotationStyle(Document& doc, const ON_DimStyle& style);
// Deletes a style no annotation uses (false when some do, or it is the last one).
bool deleteAnnotationStyle(Document& doc, const ON_UUID& id);
// The styles in a 3dm file (empty, with `error` set, when it cannot be read).
std::vector<ON_DimStyle> readAnnotationStyles(const std::string& path, std::string* error = nullptr);
// Adds styles from elsewhere: a style whose id or name is taken comes in under a new id and a free name. Gives how many.
int importAnnotationStyles(Document& doc, const std::vector<ON_DimStyle>& styles);

// The annotations (text, leaders, dimensions) whose style is `id` (their own settings aside).
std::vector<ObjectId> annotationsUsingStyle(const Document& doc, const ON_UUID& id);
// The font family an annotation's words are drawn in (its style's, with its own settings); a dot's own font.
std::string annotationFontFamily(const Document& doc, const Object& o);
// The font families used by the document's annotations and dots, sorted.
std::vector<std::string> fontsInUse(const Document& doc);
// Whether an annotation carries settings of its own over its style's (shown as such in the panel).
bool hasOwnSettings(const ON_Geometry& g);

// DimVolume: the words a leader shows for an object's volume, kept live: a field naming the object.
std::string volumeField(const ON_UUID& object);
// The words with their fields worked out (Volume of the object named; "####" when it is gone or not closed). Block
// attribute fields (docs/commands/blocks_layers_more.md) show the value `attributes` (an instance's user text) keeps
// under their key, else their default.
std::string expandTextFields(const Document& doc, const std::string& text,
                             const std::vector<std::pair<std::string, std::string>>* attributes = nullptr);
// A closed object's volume (brep, extrusion, mesh); false when it has none.
bool objectVolume(const ON_Geometry& g, double& volume, ON_3dPoint* centroid = nullptr);

}  // namespace dn
