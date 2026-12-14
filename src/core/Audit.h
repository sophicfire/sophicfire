// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Audit and Audit3dmFile (docs/commands/analysis_annotation.md): the whole document checked for broken references and
// invalid objects, and a .3dm file on disk read (not opened) and reported on. Report only: nothing is changed.

#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

struct AuditReport {
    int problems = 0;
    int warnings = 0;
    std::string summary;             // the first line
    std::vector<std::string> lines;  // the details, grouped under headings ("Objects:", "Layers:" ...)
    std::string text() const;        // summary and lines, one per line
};

// The open document: objects (invalid geometry, broken, layer / linetype out of range, IDs repeated or nil, block
// instances of missing definitions, on missing pages), layers (parent out of range or in a loop, names repeated among
// siblings, empty names, linetype out of range), blocks (names repeated, empty, containing themselves, members naming
// missing definitions), groups of one member, annotation styles of the same name.
AuditReport auditDocument(const Document& doc);

// A .3dm file read on its own: version, the program that wrote it, units, how many of each thing it holds, the read
// errors openNURBS reports and the invalid objects (the first 20 listed). `problems` 0: it reads cleanly.
AuditReport audit3dmFile(const std::string& path);

}  // namespace dn
