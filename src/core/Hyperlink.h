// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): Hyperlink's links. What is typed made into
// a link DNURBS will open (http, https, mailto only: other schemes could start a program on the computer from a model
// someone else made), and the links of a set of objects.
#pragma once

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// The link for typed text: "www.example.com" and "example.com/page" get https://; a mail address gets mailto:. Empty
// (with the reason in `why`) when it is not a link DNURBS opens.
std::string hyperlinkOf(const std::string& typed, std::string* why = nullptr);

// Whether DNURBS opens this link (its scheme is http, https or mailto, and it has more than the scheme).
bool hyperlinkOpens(const std::string& url);

// The first of these objects with a link (nullptr: none has one).
const Object* firstLinked(const Document& doc, const std::vector<ObjectId>& ids);

}  // namespace dn
