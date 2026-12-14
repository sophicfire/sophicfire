// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 68A: fabric presets (data/garment/fabrics.json). See Fabric.h.
#include "core/SupportFolder.h"
#include "core/Fabric.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "core/nodes/Json.h"

namespace dn::garment {

namespace {

const char* const kBuiltIn =
#include "core/GarmentFabricsData.inc"
    ;

std::mutex& mutex()
{
    static std::mutex m;
    return m;
}
std::string& fileOverride()
{
    static std::string f;
    return f;
}
std::vector<Fabric>& table()
{
    static std::vector<Fabric> t;
    return t;
}
bool& loaded()
{
    static bool b = false;
    return b;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

std::string squash(const std::string& s)
{
    std::string o;
    for (unsigned char c : s) {
        if (c == '_' || c == ' ' || c == '-') continue;
        o += c < 128 ? char(std::tolower(c)) : char(c);
    }
    return o;
}

std::vector<Fabric> parse(const std::string& text)
{
    std::vector<Fabric> out;
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return out;
    if (const json::Value* list = v->get("fabrics"))
        for (const auto& e : list->items) {
            Fabric f;
            f.id = e.str("id");
            if (f.id.empty()) continue;
            f.name = e.str("name", f.id);
            f.nameZh = e.str("name_zh", f.name);
            f.about = e.str("about");
            f.warp = std::clamp(e.num("warp", f.warp), 0.01, 1.0);
            f.weft = std::clamp(e.num("weft", f.weft), 0.01, 1.0);
            f.bias = std::clamp(e.num("bias", f.bias), 0.01, 1.0);
            f.bendingLength = std::clamp(e.num("bending_length", f.bendingLength), 0.2, 20.0);
            f.weight = std::clamp(e.num("weight", f.weight), 5.0, 3000.0);
            f.thickness = std::clamp(e.num("thickness", f.thickness), 0.0, 20.0);
            f.friction = std::clamp(e.num("friction", f.friction), 0.0, 1.0);
            out.push_back(std::move(f));
        }
    return out;
}

const std::vector<Fabric>& loadedTable()
{
    std::lock_guard<std::mutex> lock(mutex());
    if (!loaded()) {
        table() = parse(fabricsText());
        if (table().empty()) table() = parse(kBuiltIn);  // a broken copy of the user's: the built-in one
        loaded() = true;
    }
    return table();
}

}  // namespace

std::string fabricsText()
{
    std::vector<std::filesystem::path> places;
    if (!fileOverride().empty()) places.push_back(fileOverride());
    else if (const char* s = std::getenv("DNURBS_SETTINGS_DIR"); s && *s)
        places.push_back(std::filesystem::path(s) / "garment" / "fabrics.json");
    else if (const std::string h = supportFolder(); !h.empty())
        places.push_back(std::filesystem::path(h) / "Sophicfire" / "garment" / "fabrics.json");
    for (const auto& p : places) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::string t = readFile(p);
            if (!t.empty()) return t;
        }
    }
    return kBuiltIn;
}

void setFabricsFile(const std::string& path)
{
    std::lock_guard<std::mutex> lock(mutex());
    fileOverride() = path;
    loaded() = false;
}

const std::vector<Fabric>& fabrics() { return loadedTable(); }

const Fabric* findFabric(const std::string& name)
{
    const std::string t = squash(name);
    if (t.empty()) return nullptr;
    for (const Fabric& f : fabrics())
        if (squash(f.id) == t || squash(f.name) == t || squash(f.nameZh) == t) return &f;
    // A unique start of an id or name ("pop" for cotton poplin's "poplin" is not a start; "cotton" is).
    const Fabric* only = nullptr;
    for (const Fabric& f : fabrics())
        if (t.size() >= 3 && (squash(f.id).rfind(t, 0) == 0 || squash(f.name).rfind(t, 0) == 0)) {
            if (only) return nullptr;
            only = &f;
        }
    return only;
}

std::string fabricIds()
{
    std::string s;
    for (const Fabric& f : fabrics()) s += (s.empty() ? "" : ", ") + f.id;
    return s;
}

double fabricEdgeStiffness(const Fabric& f, double angle)
{
    const double c = std::cos(angle), s = std::sin(angle), s2 = std::sin(2 * angle);
    const double k = f.warp * c * c + f.weft * s * s + (f.bias - 0.5 * (f.warp + f.weft)) * s2 * s2;
    return std::clamp(k, 0.01, 1.0);
}

double fabricBendFactor(const Fabric& f) { return std::clamp(std::pow(f.bendingLength / 1.6, 2.0), 0.02, 60.0); }

double fabricForce(const Fabric& f) { return std::clamp(-120.0 * std::pow(f.weight / 150.0, 0.25), -240.0, -60.0); }

double fabricFrictionFactor(const Fabric& f) { return std::clamp(f.friction / 0.5, 0.0, 2.0); }

}  // namespace dn::garment
