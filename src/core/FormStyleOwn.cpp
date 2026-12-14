// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61D: form languages kept in the document and in the user's folder (FormStyleOwn.h).
#include "core/FormStyleOwn.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "core/Document.h"
#include "core/FormMoves.h"
#include "core/NamedItems.h"

namespace dn::form::own {

const char* const kDocumentPrefix = "FormStyle.";

namespace fsys = std::filesystem;
namespace st = dn::style;

namespace {

std::string cleanId(const std::string& s)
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

std::string lowerAscii(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A length with a unit: "2.4 m", "120mm", "3 metres", "15 米", "30 厘米".
bool hasDimension(const std::string& text)
{
    const std::string t = lowerAscii(text);
    for (size_t i = 0; i < t.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(t[i]))) continue;
        size_t j = i;
        while (j < t.size() && (std::isdigit(static_cast<unsigned char>(t[j])) || t[j] == '.' || t[j] == ',')) ++j;
        size_t k = j;
        while (k < t.size() && t[k] == ' ') ++k;
        for (const char* u : {"mm", "cm", "m ", "m,", "m.", "m)", "metre", "meter", "inch", "feet", "ft", "米", "厘米", "毫米", "公分"}) {
            const size_t n = std::char_traits<char>::length(u);
            if (t.compare(k, n, u) == 0) return true;
        }
        if (k + 1 == t.size() && t[k] == 'm') return true;  // "... 4 m" at the end
        i = j;
    }
    return false;
}

void textsOf(const Json& v, std::vector<std::string>& out)
{
    if (v.isString()) out.push_back(v.s);
    for (const Json& i : v.items) textsOf(i, out);
    for (const auto& [k, f] : v.fields) textsOf(f, out);
}

}  // namespace

std::vector<std::string> documentTexts(const Document& doc)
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

std::vector<std::string> syncDocument(const Document& doc) { return st::formsMutable().setOwnStyles(st::Origin::Document, documentTexts(doc)); }

bool checkOwn(const Json& style, Json& cleaned, std::string& why)
{
    const st::Library& lib = st::forms();
    if (!style.isObject()) return why = "a form language is a JSON object {\"id\": ..., \"parent\": ..., \"about\": {...}, \"sequence\": {\"ops\": [...]}, ...}", false;
    std::string id = style.str("id");
    if (id.empty())
        if (const Json* a = style.get("about"); a && a->isObject()) id = a->str("name");
    id = cleanId(id);
    if (id.empty()) return why = "the language needs an id (lower-case words with dashes: \"peter-smith-objects\")", false;
    for (const std::string& lid : lib.libraryIds())
        if (lid == id) return why = "\"" + id + "\" is a library form language; give yours another id (and \"parent\": \"" + id + "\" to start from it)", false;
    if (const auto p = lib.validate(style); !p.empty()) {
        why = p.front();
        if (p.size() > 1) why += " (and " + std::to_string(p.size() - 1) + " more: describe_style kind=form style={...} lists them)";
        return false;
    }
    // Method only: a work's dimensions or a copy are not a language.
    if (const Json* a = style.get("about"))
        for (const char* f : {"works", "principles", "summary", "summary_zh", "differs_from", "features", "features_zh"})
            if (const Json* v = a->get(f)) {
                std::vector<std::string> texts;
                textsOf(*v, texts);
                for (const std::string& t : texts) {
                    if (hasDimension(t))
                        return why = "about." + std::string(f) + " gives a size (\"" + t.substr(0, 80) +
                                     "\"): a form language writes the method only, never a work's dimensions (sizes go in the shape, shares of it in the layers)",
                               false;
                    const std::string l = lowerAscii(t);
                    for (const char* bad : {"exact copy", "replica", "reproduce", "trademark", "™", "®", "一模一样", "复制", "仿制"})
                        if (l.find(bad) != std::string::npos)
                            return why = "about." + std::string(f) + " says \"" + bad + "\": a form language takes a method, never a copy of a work or a brand", false;
                }
            }
    cleaned = style;
    cleaned.set("id", Json::string(id));
    Json whole;
    if (!lib.resolve(json::write(cleaned), whole, why)) return false;  // the parent exists, no loop
    // Its operations are the executor's (a move not made yet is allowed: it goes into _gaps when run, as in the library).
    Json ops;
    if (!dn::form::opsOf(whole, Json::object(), ops, why)) return false;
    for (const Json& o : ops.items)
        if (!dn::form::moveKind(o.str("op"))) return why = "sequence.ops: no operation \"" + o.str("op") + "\" (describe_style kind=form name=moves lists them)", false;
    return true;
}

std::vector<std::string> adviceOn(const Json& style)
{
    std::vector<std::string> out;
    if (style.str("parent").empty()) out.push_back("no parent: a parent close to it (find_styles kind=form) gives it the defaults it does not write");
    const Json* rec = st::layerOf(style, "recognition");
    if (!rec || !rec->get("criteria") || rec->get("criteria")->items.empty())
        out.push_back("no recognition criteria: 3-5 measurable traits (describe_style kind=form name=criteria) let check style_fit say whether the result reads as it");
    const Json* a = st::layerOf(style, "about");
    if (!a || !a->get("differs_from")) out.push_back("no about.differs_from: one line against each near relative says what makes it itself");
    if (!a || !a->get("name_zh")) out.push_back("no about.name_zh: the Chinese name");
    return out;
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
        why = "the document has no form language \"" + id + "\"";
        const auto ids = st::forms().ownStyleIds(st::Origin::Document);
        why += ids.empty() ? std::string(" (it has none)") : " (it has: ";
        for (size_t i = 0; i < ids.size(); ++i) why += ids[i] + (i + 1 < ids.size() ? ", " : ")");
        return false;
    }
    doc.changeDocumentText(key, "", "Remove form language");
    syncDocument(doc);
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

std::vector<std::string> loadUserStyles(const std::string& folder)
{
    std::vector<std::string> texts;
    std::vector<fsys::path> files;
    std::error_code ec;
    if (!folder.empty() && fsys::is_directory(folder, ec))
        for (const auto& e : fsys::directory_iterator(folder, ec))
            if (e.is_regular_file() && e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const fsys::path& p : files) {
        std::ifstream f(p, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        texts.push_back(ss.str());
    }
    return st::formsMutable().setOwnStyles(st::Origin::User, texts);
}

bool saveUserStyle(const std::string& folder, const Json& style, std::string& path, std::string& why)
{
    if (folder.empty()) return why = "no settings folder", false;
    Json c;
    if (!checkOwn(style, c, why)) return false;
    std::error_code ec;
    fsys::create_directories(folder, ec);
    const fsys::path p = fsys::path(folder) / (c.str("id") + ".json");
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
    const fsys::path p = fsys::path(folder) / (cleanId(id) + ".json");
    std::error_code ec;
    if (folder.empty() || !fsys::exists(p, ec)) return why = "no saved form language \"" + id + "\" in " + folder, false;
    fsys::remove(p, ec);
    if (ec) return why = "cannot remove " + p.string() + ": " + ec.message(), false;
    loadUserStyles(folder);
    return true;
}

bool saveToUser(const std::string& nameOrId, std::string& path, std::string& why)
{
    const std::string folder = userFolder();
    if (folder.empty()) return why = "no settings folder to keep form languages in", false;
    Json s;
    if (!st::forms().resolve(nameOrId, s, why)) return false;
    const std::string id = s.str("id");
    const std::string written = st::forms().ownStyleText(id);
    if (written.empty()) return why = "\"" + id + "\" is a library form language: it is everywhere already (write your own with parent \"" + id + "\")", false;
    const auto v = json::parse(written);
    if (!v) return why = "the language does not read", false;
    return saveUserStyle(folder, *v, path, why);
}

std::string ownList()
{
    std::string out;
    const st::Library& lib = st::forms();
    for (st::Origin o : {st::Origin::Document, st::Origin::User})
        for (const std::string& id : lib.ownStyleIds(o)) {
            Json s;
            std::string why, line = id;
            if (lib.resolve(id, s, why)) line = lib.oneLine(s);
            out += "- " + line + (o == st::Origin::Document ? "  [this document's]" : "  [saved: yours]") + "\n";
        }
    return out;
}

}  // namespace dn::form::own
