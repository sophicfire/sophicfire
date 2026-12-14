// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DWG-A (docs/commands/dwg_import.md): a DWG through the user's converter, then our own DXF reader.
#include "core/DwgConvert.h"

#include <cstdio>
#include <filesystem>

namespace dn {

namespace {

DwgToDxf& hook()
{
    static DwgToDxf h;
    return h;
}

std::string lowerExt(const std::string& path)
{
    std::string e = std::filesystem::u8path(path).extension().string();
    for (char& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

}  // namespace

void setDwgToDxf(DwgToDxf convert) { hook() = std::move(convert); }
const DwgToDxf& dwgToDxf() { return hook(); }

std::string noDwgConverterMessage()
{
    return "Opening a DWG needs a free converter, installed once: the ODA File Converter (from the Open Design Alliance; "
           "accept its licence when you install it) or LibreDWG's dwg2dxf. Sophicfire then "
           "runs it in the background each time and reads the DXF it writes. Sophicfire looks for the ODA File Converter where "
           "its installer puts it or where Settings > Files says, and for dwg2dxf on the PATH. A DXF opens without any converter.";
}

const char* odaDownloadUrl() { return "https://www.opendesign.com/guestfiles/oda_file_converter"; }

std::vector<std::string> odaArguments(const std::string& inFolder, const std::string& outFolder, const std::string& version)
{
    // In folder, out folder, output version, output type, recurse (0), audit and repair (1), which files ("*.DWG").
    return {inFolder, outFolder, version, "DXF", "0", "1", "*.DWG"};
}

std::vector<std::string> dwg2dxfArguments(const std::string& dwg, const std::string& dxf)
{
    return {"-y", "-o", dxf, dwg};
}

bool importDrawing(Document& doc, const std::string& path, const DxfOptions& options, std::vector<ObjectId>& ids,
                   std::string& report, bool* noConverter)
{
    if (noConverter) *noConverter = false;
    const std::string file = std::filesystem::u8path(path).filename().string();
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        report = "There is no file " + path + ".";
        return false;
    }
    if (lowerExt(path) != ".dwg") {
        DxfReport rep;
        std::string error;
        if (!importDxf(doc, path, options, ids, rep, error)) {
            report = "Could not read " + file + ": " + error + ".";
            return false;
        }
        report = rep.text(file);
        return true;
    }
    if (!dwgToDxf()) {
        if (noConverter) *noConverter = true;
        report = "Could not open " + file + ". " + noDwgConverterMessage();
        return false;
    }
    bool read = false;
    DxfReport rep;
    std::string error;
    const DwgConversion c = dwgToDxf()(path, [&](const std::string& dxf) {
        read = importDxf(doc, dxf, options, ids, rep, error);
    });
    if (c.noConverter) {
        if (noConverter) *noConverter = true;
        report = "Could not open " + file + ". " + noDwgConverterMessage();
        return false;
    }
    if (!c.ok) {
        report = "Could not convert " + file + (c.converter.empty() ? std::string() : " with the " + c.converter) + ": " + c.error;
        return false;
    }
    if (!read) {
        report = "Could not read the DXF the " + c.converter + " made of " + file + ": " + error + ".";
        return false;
    }
    char buf[200];
    std::snprintf(buf, sizeof buf, " Converted from DWG by the %s in %.1f s.", c.converter.c_str(), c.seconds);
    report = rep.text(file) + buf;
    return true;
}

}  // namespace dn
