// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 61D (docs/commands/batch61_form_styles.md "61D" item 2): form languages that are not in the library. One an AI
// (or the user) writes for a designer, a sculptor or a movement the library lacks goes into the open document
// (document text "FormStyle.<id>", saved with the file, one undo step) and is used by name like a library language;
// the user can keep it as their own (a .json file in the form_styles folder of the settings folder), where every
// document finds it. Nothing here writes the library (data/form_styles). The same way as the architecture's own styles
// (core/arch/ArchStyleOwn.h), with one more check: a language says a method, never a work's shape (see checkOwn).

#include <string>
#include <vector>

#include "core/FormStyle.h"

namespace dn {
class Document;
}

namespace dn::form::own {

using Json = dn::json::Value;

extern const char* const kDocumentPrefix;  // "FormStyle."

std::vector<std::string> documentTexts(const Document& doc);
// Hands them to the form library (setOwnStyles Document); the problems with any not taken.
std::vector<std::string> syncDocument(const Document& doc);

// Checks a language written for the document or the user's folder: an id of lower-case words with dashes that is no
// library language's, the format (validate), a parent that exists, that it resolves and that its operations are ones
// the executor knows; and the copyright rule: its works and principles name methods, not a work's dimensions (no
// lengths with units, no "exact copy", no trademark signs). The language with its id cleaned.
bool checkOwn(const Json& style, Json& cleaned, std::string& why);
// Notes on a language that passes but could be better (no parent, no recognition criteria, no differs_from).
std::vector<std::string> adviceOn(const Json& style);
bool putInDocument(Document& doc, const Json& style, std::string& why, const std::string& step = "Write form language");
bool removeFromDocument(Document& doc, const std::string& id, std::string& why);

void setUserFolder(const std::string& folder);  // <settings folder>/form_styles
std::string userFolder();
std::vector<std::string> loadUserStyles(const std::string& folder);
bool saveUserStyle(const std::string& folder, const Json& style, std::string& path, std::string& why);
bool removeUserStyle(const std::string& folder, const std::string& id, std::string& why);
// A document's language (by id or name) kept in the user's folder.
bool saveToUser(const std::string& nameOrId, std::string& path, std::string& why);
// "- id: name  [this document's] | [saved: yours]" lines.
std::string ownList();

}  // namespace dn::form::own
