// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card DWG-A (docs/commands/dwg_import.md): opening a .dwg. Sophicfire reads DXF itself (core/Dxf.h); a DWG is turned
// into DXF first by a converter the user has installed: the ODA File Converter or LibreDWG's dwg2dxf, run as a program of
// its own. Nothing of either is bundled, downloaded or installed by Sophicfire. The program is found and run by the window
// side (src/DwgConverter.cpp, with Qt's QProcess); the core only asks through the hook below, so Import, Open and the MCP
// tools all go the same way.

#include <functional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/Dxf.h"

namespace dn {

// What a conversion did.
struct DwgConversion {
    bool ok = false;
    bool noConverter = false;  // none installed (or none found): the user is told how to get one
    std::string converter;     // "ODA File Converter", "LibreDWG dwg2dxf"
    std::string program;       // the program run
    double seconds = 0;
    std::string error;         // why it failed
};

// Converts `dwg` to a DXF in a fresh temporary folder, calls `use` with the DXF's path while it is there, then removes the
// folder. `use`'s answer is ignored by the hook (the caller keeps its own); the conversion's outcome is returned.
using DwgToDxf = std::function<DwgConversion(const std::string& dwg, const std::function<void(const std::string& dxf)>& use)>;
void setDwgToDxf(DwgToDxf convert);
const DwgToDxf& dwgToDxf();

// The explanation given when no converter is installed (the dialog's text, and the MCP reply's).
std::string noDwgConverterMessage();
// ODA's own download page (the dialog's button opens it in the browser).
const char* odaDownloadUrl();

// The ODA File Converter's command line: input folder, output folder, output version, output type, recurse, audit and
// the input filter. Kept in this one function so a change to ODA's arguments is made here only.
std::vector<std::string> odaArguments(const std::string& inFolder, const std::string& outFolder,
                                      const std::string& version = "ACAD2018");
// LibreDWG's dwg2dxf: overwrite, the output file, the input file.
std::vector<std::string> dwg2dxfArguments(const std::string& dwg, const std::string& dxf);

// Reads a .dxf or .dwg (through the converter) into `doc`, as importDxf does; `report` is the full report line, with the
// converter and its time for a DWG. `noConverter` (when given) is set when a DWG could not be opened for want of one.
bool importDrawing(Document& doc, const std::string& path, const DxfOptions& options, std::vector<ObjectId>& ids,
                   std::string& report, bool* noConverter = nullptr);

}  // namespace dn
