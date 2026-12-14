// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 49F (docs/commands/arch_styles.md §12, docs/commands/batch49_styles.md "49F"): styles that are not in the library.
// A style an AI (or the user) writes for an architect, a work or a movement the library lacks goes into the open
// document (document text "ArchStyle.<id>", saved with the file, one undo step) and is used by name like a library
// style; the user can keep it as their own (a .json file in the arch_styles folder of the settings folder), where every
// document finds it. Nothing here writes the library (data/arch_styles).

#include <string>
#include <vector>

#include "core/arch/ArchStyle.h"

namespace dn {
class Document;
}

namespace dn::arch::style {

extern const char* const kDocumentPrefix;  // "ArchStyle."

// The document's own styles as written (JSON texts), in key order.
std::vector<std::string> documentStyleTexts(const Document& doc);
// Hands them to the lookups (setOwnStyles Document); the problems with any not taken.
std::vector<std::string> syncDocument(const Document& doc);

// Checks a style written for the document or the user's folder: an id of lower-case words with dashes that is no
// library style's, the format (validate), a parent that exists, and that it resolves. The style with its id cleaned.
bool checkOwn(const Json& style, Json& cleaned, std::string& why);
// Writes it into the document as one undo step named `step` (or as part of the open one); replaces one of that id.
bool putInDocument(Document& doc, const Json& style, std::string& why, const std::string& step = "Write style");
bool removeFromDocument(Document& doc, const std::string& id, std::string& why);

// The user's folder (the app sets it: <settings folder>/arch_styles; empty in tests and the core until set).
void setUserFolder(const std::string& folder);
std::string userFolder();
// Keeps a document's (or any) style in the user's folder by its id or name: ArchStyle Save=, write_style to=user.
bool saveToUser(const std::string& nameOrId, std::string& path, std::string& why);

// The user's folder: every *.json read (setOwnStyles User); "file: why" for each not taken.
std::vector<std::string> loadUserStyles(const std::string& folder);
// Writes <id>.json into the folder (made when missing) and reads the folder again; the file's path.
bool saveUserStyle(const std::string& folder, const Json& style, std::string& path, std::string& why);
bool removeUserStyle(const std::string& folder, const std::string& id, std::string& why);

// The own styles in one list: "id: name (document | saved)" lines.
std::string ownList();

}  // namespace dn::arch::style
