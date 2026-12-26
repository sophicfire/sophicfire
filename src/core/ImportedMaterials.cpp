// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ImportedMaterials.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>

#include "core/MaterialLibrary.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
void put(std::vector<std::pair<std::string, std::string>>& us, const std::string& key, const std::string& value)
{
    for (auto& [k, v] : us)
        if (lower(k) == lower(key)) {
            v = value;
            return;
        }
    us.emplace_back(key, value);
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}
bool slurp(const std::filesystem::path& p, std::string& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

}  // namespace

std::string imageKind(const std::string& b)
{
    if (b.size() >= 8 && b.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) == 0) return "png";
    if (b.size() >= 3 && std::uint8_t(b[0]) == 0xFF && std::uint8_t(b[1]) == 0xD8 && std::uint8_t(b[2]) == 0xFF) return "jpg";
    if (b.size() >= 12 && b.compare(0, 4, "RIFF") == 0 && b.compare(8, 4, "WEBP") == 0) return "webp";
    if (b.size() >= 12 && b.compare(0, 12, "\xABKTX 20\xBB\r\n\x1A\n", 12) == 0) return "ktx2";
    return {};
}

namespace {
bool flag(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (lower(k) == lower(key)) return !v.empty() && v != "0" && lower(v) != "no" && lower(v) != "false";
    return false;
}
}  // namespace
bool roughnessPacked(const Object& o) { return flag(o, kRoughnessPacked); }
bool cutout(const Object& o) { return flag(o, kCutout); }

void applyImportedMaterial(Document& doc, ObjectId id, const ImportedMaterial& m)
{
    const Object* o = doc.find(id);
    if (!o) return;
    auto clamp01 = [](double v) { return std::min(1.0, std::max(0.0, v)); };
    if (!m.hasImages()) {
        if (m.colour != ON_Color::UnsetColor) doc.setObjectColor(id, m.colour);
        auto us = doc.find(id)->userStrings;
        // As the exporters read them back; only what differs from their own defaults (0, 0.5, 1).
        if (m.metallic > 0) put(us, "Metallic", num(clamp01(m.metallic)));
        if (m.roughness >= 0 && std::fabs(m.roughness - 0.5) > 1e-6) put(us, "Roughness", num(clamp01(m.roughness)));
        if (m.opacity >= 0 && m.opacity < 1) put(us, "Opacity", num(clamp01(m.opacity)));
        if (us != doc.find(id)->userStrings) doc.setObjectUserStrings(id, us);
        return;
    }
    const std::vector<ObjectId> one{id};
    if (!m.map.empty()) matlib::setTexture(doc, one, "Map", m.map, std::string());
    if (!m.normalMap.empty()) matlib::setTexture(doc, one, "NormalMap", m.normalMap, std::string());
    if (!m.roughnessMap.empty()) matlib::setTexture(doc, one, "RoughnessMap", m.roughnessMap, std::string());
    if (!m.aoMap.empty()) matlib::setTexture(doc, one, "AoMap", m.aoMap, std::string());
    // The base colour tints a colour image (white: the image as it is); without one it is the colour.
    doc.setObjectColor(id, m.colour != ON_Color::UnsetColor ? m.colour : ON_Color(255, 255, 255));
    matlib::setValue(doc, one, "Metallic", m.metallic >= 0 ? clamp01(m.metallic) : 0.0);
    matlib::setValue(doc, one, "Roughness", m.roughness >= 0 ? clamp01(m.roughness) : 0.5);
    matlib::setValue(doc, one, "Opacity", m.opacity >= 0 ? clamp01(m.opacity) : 1.0);
    const bool packed = m.roughnessPacked && !m.roughnessMap.empty(), holes = m.cutout && !m.map.empty();
    if (packed || holes) {
        auto us = doc.find(id)->userStrings;
        if (packed) put(us, kRoughnessPacked, "1");
        if (holes) put(us, kCutout, "1");
        doc.setObjectUserStrings(id, us);
    }
}

namespace {
std::vector<std::string>& writeFolders()
{
    static std::vector<std::string> folders;
    return folders;
}
std::string canonicalOf(const std::filesystem::path& p)
{
    std::error_code ec;
    const std::filesystem::path c = std::filesystem::weakly_canonical(p, ec);
    return ec ? p.lexically_normal().string() : c.string();
}
bool insideWriteFolders(const std::filesystem::path& p)
{
    const std::string c = canonicalOf(p);
    for (const std::string& f : writeFolders())
        if (c == f || f == "/" || (c.size() > f.size() && c.compare(0, f.size(), f) == 0 && (f.back() == '/' || c[f.size()] == '/'))) return true;
    return false;
}
}  // namespace

void setImportedImageFolders(const std::vector<std::string>& folders)
{
    writeFolders().clear();
    for (const std::string& f : folders)
        if (!f.empty()) writeFolders().push_back(canonicalOf(std::filesystem::u8path(f)));
}

ImportedImages::ImportedImages(const std::string& importedFile) : m_file(importedFile) {}

std::string ImportedImages::said(const char* inside) const
{
    if (m_folder.empty()) return {};
    std::string s = std::string("those inside the ") + inside + " are now files in " + m_folder;
    if (!m_beside) s += m_temporary ? " (the folder beside the file cannot be written; this one is temporary, copy it to keep them)"
                                    : " (the folder beside the file is not one this Sophicfire may write to)";
    return s;
}

std::string ImportedImages::keep(const std::string& name, const std::string& bytes)
{
    const std::string kind = imageKind(bytes);
    if (kind.empty()) return {};
    // the name: no folders, no unsafe characters, the real ending
    std::string stem = name;
    for (char& c : stem)
        if (c == '\\') c = '/';
    if (const size_t s = stem.find_last_of('/'); s != std::string::npos) stem = stem.substr(s + 1);
    if (const size_t d = stem.find_last_of('.'); d != std::string::npos && d > 0) stem = stem.substr(0, d);
    for (char& c : stem)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || (static_cast<unsigned char>(c) & 0x80))) c = '_';
    while (!stem.empty() && stem.front() == '.') stem.erase(stem.begin());
    if (stem.empty()) stem = "image";
    if (stem.size() > 80) stem.resize(80);
    std::error_code ec;
    if (m_folder.empty()) {
        const std::filesystem::path file = std::filesystem::u8path(m_file);
        std::filesystem::path beside = file.parent_path() / (file.stem().string() + "_textures");
        // can it be written to (and, in a Sophicfire kept to folders, may it)?
        bool ok = writeFolders().empty() || insideWriteFolders(beside);
        if (ok) {
            std::filesystem::create_directories(beside, ec);
            ok = !ec;
        }
        if (ok) {
            const auto probe = beside / ".sophicfire_probe";
            std::ofstream t(probe, std::ios::binary | std::ios::trunc);
            ok = bool(t << "x");
            t.close();
            std::filesystem::remove(probe, ec);
        }
        if (!ok) {
            m_beside = false;
            const std::string own = file.stem().string() + "_" + std::to_string(std::hash<std::string>{}(m_file) % 100000000ull);
            if (!writeFolders().empty()) beside = std::filesystem::u8path(writeFolders().front()) / "imported_textures" / own;
            else m_temporary = true, beside = std::filesystem::temp_directory_path(ec) / "sophicfire_imported" / own;
            std::filesystem::create_directories(beside, ec);
            if (ec) return {};
        }
        m_folder = beside.string();
    }
    const std::filesystem::path folder = std::filesystem::u8path(m_folder);
    for (int n = 1; n < 1000; ++n) {
        const std::filesystem::path path = folder / (stem + (n > 1 ? "_" + std::to_string(n) : std::string()) + "." + kind);
        if (std::filesystem::exists(path, ec)) {
            std::string there;
            if (std::filesystem::file_size(path, ec) == bytes.size() && slurp(path, there) && there == bytes) return path.string();  // already kept
            continue;
        }
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        if (!out) return {};
        ++m_written;
        return path.string();
    }
    return {};
}

}  // namespace dn
