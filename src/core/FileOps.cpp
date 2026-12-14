// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Duplicate, Rename, MoveTo, SaveAsTemplate and ExportWithOrigin (docs/commands/files_print.md).
#include "core/FileOps.h"

#include <algorithm>
#include <filesystem>
#include <random>

#include "core/Export.h"
#include "core/File3dm.h"

namespace dn {

namespace fs = std::filesystem;

namespace {
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string& templateFolder()
{
    static std::string f;
    return f;
}

bool hasBadCharacters(const std::string& name)
{
    return name.find('/') != std::string::npos || name.find(':') != std::string::npos || name.find('\\') != std::string::npos;
}
}  // namespace

bool copyDocument(const Document& from, Document& to, std::string* error)
{
    std::error_code ec;
    std::mt19937_64 rng(std::random_device{}());
    const fs::path tmp = fs::temp_directory_path(ec) / ("dnurbs-duplicate-" + std::to_string(rng()) + ".3dm");
    if (ec) {
        if (error) *error = "no folder for a temporary file";
        return false;
    }
    bool ok = write3dm(from, str(tmp), error) && read3dm(to, str(tmp), error);
    fs::remove(tmp, ec);
    return ok;
}

bool renameModelFile(const std::string& path, const std::string& newNameIn, std::string& newPath, std::string* error)
{
    std::string newName = newNameIn;
    while (!newName.empty() && newName.back() == ' ') newName.pop_back();
    while (!newName.empty() && newName.front() == ' ') newName.erase(newName.begin());
    if (newName.empty() || hasBadCharacters(newName) || newName == "." || newName == "..") {
        if (error) *error = "not a file name";
        return false;
    }
    fs::path to = u8(newName);
    if (!to.has_extension()) to += ".3dm";
    const fs::path from = u8(path);
    to = from.parent_path() / to;
    std::error_code ec;
    if (!fs::exists(from, ec)) {
        if (error) *error = "the file is not there";
        return false;
    }
    if (fs::exists(to, ec) && !fs::equivalent(from, to, ec)) {
        if (error) *error = "a file of that name is already there";
        return false;
    }
    fs::rename(from, to, ec);
    if (ec) {
        if (error) *error = ec.message();
        return false;
    }
    newPath = str(to);
    return true;
}

bool moveModelFile(const std::string& path, const std::string& folder, std::string& newPath, std::string* error)
{
    const fs::path from = u8(path), dir = u8(folder);
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        if (error) *error = "the folder is not there";
        return false;
    }
    if (!fs::exists(from, ec)) {
        if (error) *error = "the file is not there";
        return false;
    }
    const fs::path to = dir / from.filename();
    if (fs::exists(to, ec)) {
        if (fs::equivalent(from, to, ec)) {
            newPath = str(to);
            return true;  // already there
        }
        if (error) *error = "a file of that name is already in that folder";
        return false;
    }
    fs::rename(from, to, ec);
    if (ec) {  // another disk: copied, then the original removed
        ec.clear();
        fs::copy_file(from, to, ec);
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        fs::remove(from, ec);
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
    }
    newPath = str(to);
    return true;
}

void setModelTemplateFolder(const std::string& folder) { templateFolder() = folder; }
const std::string& modelTemplateFolder() { return templateFolder(); }

std::vector<std::string> modelTemplates()
{
    std::vector<std::string> out;
    std::error_code ec;
    if (templateFolder().empty() || !fs::is_directory(u8(templateFolder()), ec)) return out;
    for (const auto& e : fs::directory_iterator(u8(templateFolder()), ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string ext = str(e.path().extension());
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (ext == ".3dm") out.push_back(str(e.path().stem()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string modelTemplatePath(const std::string& name)
{
    if (templateFolder().empty() || name.empty() || hasBadCharacters(name)) return std::string();
    const fs::path p = u8(templateFolder()) / u8(name + ".3dm");
    std::error_code ec;
    return fs::is_regular_file(p, ec) ? str(p) : std::string();
}

bool saveAsTemplate(const Document& doc, const std::string& nameIn, std::string* path, std::string* error)
{
    std::string name = nameIn;
    if (name.size() > 4 && (name.ends_with(".3dm") || name.ends_with(".3DM"))) name.resize(name.size() - 4);
    if (name.empty() || hasBadCharacters(name)) {
        if (error) *error = "not a template name";
        return false;
    }
    if (templateFolder().empty()) {
        if (error) *error = "no template folder";
        return false;
    }
    std::error_code ec;
    fs::create_directories(u8(templateFolder()), ec);
    const fs::path p = u8(templateFolder()) / u8(name + ".3dm");
    if (!write3dm(doc, str(p), error)) return false;
    if (path) *path = str(p);
    return true;
}

bool newFromTemplate(Document& doc, const std::string& name, std::string* error)
{
    const std::string p = modelTemplatePath(name);
    if (p.empty()) {
        if (error) *error = "no template of that name";
        return false;
    }
    return read3dm(doc, p, error);
}

std::optional<ExportWithOriginRequest>& pendingExportWithOrigin()
{
    static std::optional<ExportWithOriginRequest> r;
    return r;
}

const std::vector<std::string>& exportWithOriginExtensions()
{
    static const std::vector<std::string> e{".3dm", ".stl", ".obj"};
    return e;
}

bool exportWithOrigin(const Document& doc, const std::vector<ObjectId>& ids, const ON_3dPoint& base, const std::string& path,
                      std::string& report)
{
    std::string ext = str(u8(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (std::find(exportWithOriginExtensions().begin(), exportWithOriginExtensions().end(), ext) == exportWithOriginExtensions().end()) {
        report = "ExportWithOrigin: write a .3dm, .stl or .obj file.";
        return false;
    }
    if (ids.empty() || !base.IsValid()) {
        report = "ExportWithOrigin: nothing to export.";
        return false;
    }
    // A document of their own: the same tables, the objects moved; the model itself is not touched.
    Document out;
    out.reset(doc.layers(), doc.currentLayer());
    out.setUnits(doc.units());
    out.setAbsoluteTolerance(doc.absoluteTolerance());
    out.setLinetypes(doc.linetypes());
    out.setHatchPatterns(doc.hatchPatterns());
    out.setDimStyles(doc.dimStyles());
    out.setBlocks(doc.blocks());
    const ON_Xform move = ON_Xform::TranslationTransformation(ON_3dPoint::Origin - base);
    std::vector<ObjectId> kept;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        Object copy = *o;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        if (!g || !g->Transform(move)) continue;
        copy.geometry = std::shared_ptr<const ON_Geometry>(g.release());
        copy.frame.Transform(move);
        copy.space = ON_nil_uuid;
        out.restore(copy);
        kept.push_back(copy.id);
    }
    if (kept.empty()) {
        report = "ExportWithOrigin: nothing to export.";
        return false;
    }
    if (ext == ".3dm") {
        std::string error;
        if (!write3dm(out, path, &error)) {
            report = "ExportWithOrigin: could not write " + path + ": " + error;
            return false;
        }
        report = "ExportWithOrigin: " + std::to_string(kept.size()) + " objects written to " + str(u8(path).filename()) +
                 ", the base point at the origin.";
        return true;
    }
    const bool ok = exportFile(out, kept, path, 1, report);
    if (ok) report += " (ExportWithOrigin: the base point at the origin.)";
    return ok;
}

}  // namespace dn
