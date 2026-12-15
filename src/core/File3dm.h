// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Reading and writing .3dm files with openNURBS.

#include <string>

#include "Document.h"

namespace dn {

// Call once before any openNURBS use (initialises its global state).
void initOpenNurbs();

// Writes the document. On failure returns false and fills error (UTF-8).
bool write3dm(const Document& doc, const std::string& pathUtf8, std::string* error = nullptr);
// DNURBS_IO_TIMING=1: prints how long since the last stage (opening, saving a large model).
void ioLap(const char* what);

// Replaces the document's content with the file's layers and geometry objects.
// Objects of types DNURBS cannot hold yet are skipped and counted in *skipped; objects openNURBS finds not valid are
// taken in marked broken and counted in *invalid (docs/commands/open_broken_objects.md).
bool read3dm(Document& doc, const std::string& pathUtf8, std::string* error = nullptr, int* skipped = nullptr,
             int* invalid = nullptr);

// Rescue3dmFile (docs/commands/tools_files.md): reads as much of a damaged file as openNURBS can into `doc` (replacing its
// content), and returns whether the whole file read cleanly; `error` says where it stopped, `objectsRead` how many object
// records were read (before any were skipped).
bool read3dmDamaged(Document& doc, const std::string& pathUtf8, std::string* error = nullptr, int* objectsRead = nullptr,
                    int* skipped = nullptr, int* invalid = nullptr);

// The objects DNURBS keeps but cannot show yet (annotations, blocks, point clouds, SubD, ...), as a
// line for the command history ("" when none). They are written back as they are.
std::string notShownSummary(const Document& doc);

}  // namespace dn
