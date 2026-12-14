// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49F: styles kept in the document and in the user's folder (ArchStyleOwn.h).
#include "core/arch/ArchStyleOwn.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "core/Document.h"
#include "core/NamedItems.h"

namespace dn::arch::style {

const char* const kDocumentPrefix = "ArchStyle.";

namespace fs = std::filesystem;

namespace {

std::string cleanId(std::string s)
{
    std::string out;
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 128 && std::isalnum(u)) out += char(std::tolower(u));
        else if ((c == '-' || c == ' ' || c == '_') && !out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out;
}

}  // namespace

std::vector<std::string> documentStyleTexts(const Document& doc)
{
    std::vector<std::pair<std::string, std::string>> keyed;
    const std::string prefix = kDocumentPrefix;
    for (const auto& [k, v] : doc.named().documentText)
        if (k.rfind(prefix, 0) == 0 && k.size() > prefix.size() && !v.empty()) keyed.push_back({k, v});
    std::sort(keyed.begin(), keyed.end());
    std::vector<std::string> out;
    for (auto& kv : keyed) out.push_back(std::move(kv.second));
    return out;
}

std::vector<std::string> syncDocument(const Document& doc) { return setOwnStyles(Origin::Document, documentStyleTexts(doc)); }

bool checkOwn(const Json& style, Json& cleaned, std::string& why)
{
    if (!style.isObject()) return why = "a style is a JSON object {\"id\": ..., \"parent\": ..., \"about\": {...}, ...}", false;
    std::string id = style.str("id");
    if (id.empty())
        if (const Json* a = style.get("about"); a && a->isObject()) id = a->str("name");
    id = cleanId(id);
    if (id.empty()) return why = "the style needs an id (lower-case words with dashes: \"peter-smith\")", false;
    for (const std::string& lid : libraryIds())
        if (lid == id) return why = "\"" + id + "\" is a library style; give yours another id (and \"parent\": \"" + id + "\" to start from it)", false;
    if (const auto p = validate(style); !p.empty()) {
        why = p.front();
        if (p.size() > 1) why += " (and " + std::to_string(p.size() - 1) + " more: describe_style style={...} lists them)";
        return false;
    }
    cleaned = style;
    cleaned.set("id", Json::string(id));
    Json whole;
    if (!resolve(json::write(cleaned), whole, why)) return false;  // the parent exists, no loop
    return true;
}

bool putInDocument(Document& doc, const Json& style, std::string& why, const std::string& step)
{
    Json c;
    if (!checkOwn(style, c, why)) return false;
    doc.changeDocumentText(std::string(kDocumentPrefix) + c.str("id"), json::write(c, 1), step);
    syncDocument(doc);
    return true;
}

bool removeFromDocument(Document& doc, const std::string& id, std::string& why)
{
    const std::string key = std::string(kDocumentPrefix) + cleanId(id);
    bool found = false;
    documentTextValue(doc, key, &found);
    if (!found) {
        why = "the document has no style \"" + id + "\"";
        const auto ids = ownStyleIds(Origin::Document);
        why += ids.empty() ? std::string(" (it has none)") : " (it has: ";
        for (size_t i = 0; i < ids.size(); ++i) why += ids[i] + (i + 1 < ids.size() ? ", " : ")");
        return false;
    }
    doc.changeDocumentText(key, "", "Remove style");
    syncDocument(doc);
    return true;
}

std::vector<std::string> loadUserStyles(const std::string& folder)
{
    std::vector<std::string> texts, problems;
    std::vector<fs::path> files;
    std::error_code ec;
    if (!folder.empty() && fs::is_directory(folder, ec))
        for (const auto& e : fs::directory_iterator(folder, ec))
            if (e.is_regular_file() && e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const fs::path& p : files) {
        std::ifstream f(p, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        texts.push_back(ss.str());
    }
    for (const std::string& w : setOwnStyles(Origin::User, texts)) problems.push_back(w);
    return problems;
}

bool saveUserStyle(const std::string& folder, const Json& style, std::string& path, std::string& why)
{
    if (folder.empty()) return why = "no settings folder", false;
    Json c;
    if (!checkOwn(style, c, why)) return false;
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path p = fs::path(folder) / (c.str("id") + ".json");
    {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f) return why = "cannot write " + p.string(), false;
        f << json::write(c, 1) << "\n";
    }
    path = p.string();
    loadUserStyles(folder);
    return true;
}

bool removeUserStyle(const std::string& folder, const std::string& id, std::string& why)
{
    const fs::path p = fs::path(folder) / (cleanId(id) + ".json");
    std::error_code ec;
    if (folder.empty() || !fs::exists(p, ec)) return why = "no saved style \"" + id + "\" in " + folder, false;
    fs::remove(p, ec);
    if (ec) return why = "cannot remove " + p.string() + ": " + ec.message(), false;
    loadUserStyles(folder);
    return true;
}

namespace {
std::mutex g_folderMutex;
std::string g_folder;
}  // namespace

void setUserFolder(const std::string& folder)
{
    std::lock_guard<std::mutex> lk(g_folderMutex);
    g_folder = folder;
}

std::string userFolder()
{
    std::lock_guard<std::mutex> lk(g_folderMutex);
    return g_folder;
}

bool saveToUser(const std::string& nameOrId, std::string& path, std::string& why)
{
    const std::string folder = userFolder();
    if (folder.empty()) return why = "no settings folder to keep styles in", false;
    Json s;
    if (!resolve(nameOrId, s, why)) return false;
    const std::string id = s.str("id");
    std::string written = ownStyleText(id);
    if (written.empty()) return why = "\"" + id + "\" is a library style: it is everywhere already (write your own with parent \"" + id + "\")", false;
    const auto v = json::parse(written);
    if (!v) return why = "the style does not read", false;
    return saveUserStyle(folder, *v, path, why);
}

std::string ownList()
{
    std::string out;
    for (Origin o : {Origin::Document, Origin::User})
        for (const std::string& id : ownStyleIds(o)) {
            Json s;
            std::string why;
            std::string line = id;
            if (resolve(id, s, why)) line = oneLine(s);
            out += "- " + line + (o == Origin::Document ? "  [this document's]" : "  [saved: yours]") + "\n";
        }
    return out;
}

}  // namespace dn::arch::style
