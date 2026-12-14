// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Block attributes and linked blocks (docs/commands/blocks_layers_more.md): a text in a block written as the field
// %<BlockAttributeText("key","prompt","default")>% shows, in each instance, the value that instance keeps under that key
// in its user text (the default where it has none). ConvertTextToBlockAttribute makes such fields,
// AddMissingBlockAttributeKeys gives instances the keys they lack; ExportLinkedBlocks writes linked blocks back to their
// files.

#include <string>
#include <utility>
#include <vector>

#include "core/Document.h"

namespace dn {

struct BlockAttributeField {
    std::string key, prompt, value;  // value: the default
    bool operator==(const BlockAttributeField&) const = default;
};

// The field's text: %<BlockAttributeText("key","prompt","default")>% (quotes in the parts taken out).
std::string blockAttributeFieldText(const BlockAttributeField& f);
// The fields in a text, in order (each key once).
std::vector<BlockAttributeField> blockAttributeFields(const std::string& text);
// The text with its fields shown: the value `attributes` keeps under the key, else the field's default.
std::string expandBlockAttributeFields(const std::string& text,
                                       const std::vector<std::pair<std::string, std::string>>* attributes = nullptr);

// The attribute keys of a block: the fields of its member texts, in member order (each key once).
std::vector<BlockAttributeField> blockAttributeKeys(const Document& doc, const ON_UUID& block);
// AddMissingBlockAttributeKeys for one instance: the keys its block has and it lacks, added to its user text with their
// defaults (inside the caller's undo step). How many were added.
int addMissingBlockAttributeKeys(Document& doc, ObjectId instance);

// The key suggested for a text: its object's name, else its words without spaces and punctuation (at most 31
// characters); "Attribute" when that leaves nothing.
std::string suggestedAttributeKey(const Object& text);
// Whether `key` can be a key: not empty, no quotes, no '%', '<', '>', no line breaks.
bool validAttributeKey(const std::string& key);
// ConvertTextToBlockAttribute for one text (a text object: ON_Text): its words become the field's default under `key`
// (prompt: `prompt`, or the key when empty). False with `why` when it is not a text or is a field already.
bool convertTextToBlockAttribute(Document& doc, ObjectId text, const std::string& key, const std::string& prompt,
                                 std::string* why = nullptr);

// ---- linked blocks
// The blocks that have a linked file (linked only, or linked and embedded), in table order.
std::vector<ON_UUID> linkedBlocks(const Document& doc);
// A document holding the block's members as model objects (its own coordinates), with the layers, linetypes and the
// nested blocks they use.
void blockAsDocument(const Document& doc, const ON_UUID& block, Document& out);
// The block written to a .3dm file at `path` (folders made when missing). False with `why`.
bool exportBlock(const Document& doc, const ON_UUID& block, const std::string& path, std::string* why = nullptr);

}  // namespace dn
