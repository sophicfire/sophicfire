// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1: the scales of the scale-free tools (data/scales.json). See Scales.h.
#include "core/SupportFolder.h"
#include "core/Scales.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "core/Document.h"
#include "core/Units.h"
#include "core/nodes/Json.h"

namespace dn::scales {

namespace {

const char* const kBuiltIn =
#include "core/ScalesData.inc"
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
std::vector<Scale>& table()
{
    static std::vector<Scale> t;
    return t;
}
bool& loaded()
{
    static bool b = false;
    return b;
}

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

Scale readScale(const json::Value& v)
{
    Scale s;
    s.id = v.str("id");
    s.name = v.str("name", s.id);
    s.nameZh = v.str("name_zh", s.name);
    s.about = v.str("about");
    s.unit = v.str("unit", "mm");
    s.toMm = s.unit == "m" ? 1000 : s.unit == "cm" ? 10 : 1;
    s.size = v.num("size", s.size), s.sizeMin = v.num("size_min", s.sizeMin), s.gap = v.num("gap", s.gap);
    s.margin = v.num("margin", s.margin), s.step = v.num("step", s.step);
    s.clearance = v.num("clearance", s.clearance), s.minThickness = v.num("min_thickness", s.minThickness), s.bead = v.num("bead", s.bead);
    s.holder = v.num("holder", s.holder), s.wall = v.num("wall", s.wall), s.lip = v.num("lip", s.lip);
    s.above = v.num("above", s.above), s.through = v.num("through", s.through), s.holeRatio = v.num("hole_ratio", s.holeRatio);
    s.piece = v.str("piece", s.piece), s.pieceHeight = v.num("piece_height", s.pieceHeight), s.sink = v.num("sink", s.sink);
    s.material = v.str("material"), s.density = v.num("density", s.density), s.weightUnit = v.str("weight_unit", "g");
    if (const json::Value* c = v.get("check")) {
        s.minWall = c->num("min_wall"), s.minHolder = c->num("min_holder");
        s.balance = c->str("balance", "stands");
        s.maxTilt = c->num("max_tilt"), s.minMarginRatio = c->num("min_margin_ratio"), s.minTipAngle = c->num("min_tip_angle");
        s.balanceRule = c->str("balance_rule");
    }
    if (const json::Value* k = v.get("keep")) {
        s.keepHeights = k->flag("heights");
        if (const json::Value* names = k->get("names"))
            for (const auto& e : names->items)
                if (e.isString()) s.keepNames.push_back(e.s);
        if (const json::Value* sizes = k->get("sizes"))
            for (const auto& e : sizes->items) s.keep.push_back({e.str("name"), e.num("value")});
    }
    // Card 66S-2: the decoration and joint tools' defaults; missing ones from the scale's own sizes.
    {
        Scale::Made& m = s.made;
        const double b = s.bead, t = s.minThickness;
        m.motif = "Milgrain", m.reliefDepth = 0.6 * b, m.reliefTile = 16 * b;
        m.cell = 5 * b, m.frame = t, m.panel = 1.3 * t, m.smooth = 0.35;
        m.textHeight = 2.4 * b, m.textRaise = b, m.textDepth = 0.4 * b;
        m.domeRise = 0.35, m.domeShell = t;
        m.knuckle = 4 * b, m.pin = 1.6 * b, m.play = s.clearance, m.knuckleGap = 2 * s.clearance, m.knuckles = 3, m.hingeLength = 0;
        if (const json::Value* d = v.get("made")) {
            m.motif = d->str("motif", m.motif);
            m.reliefDepth = d->num("relief_depth", m.reliefDepth), m.reliefTile = d->num("relief_tile", m.reliefTile);
            m.cell = d->num("lattice_cell", m.cell), m.frame = d->num("lattice_frame", m.frame);
            m.panel = d->num("lattice_thickness", m.panel), m.smooth = d->num("lattice_smooth", m.smooth);
            m.textHeight = d->num("text_height", m.textHeight), m.textRaise = d->num("text_raise", m.textRaise);
            m.textDepth = d->num("text_depth", m.textDepth);
            m.domeRise = d->num("dome_rise", m.domeRise), m.domeShell = d->num("dome_shell", m.domeShell);
            m.knuckle = d->num("hinge_knuckle", m.knuckle), m.pin = d->num("hinge_pin", m.pin), m.play = d->num("hinge_play", m.play);
            m.knuckleGap = d->num("hinge_gap", m.knuckleGap), m.knuckles = int(d->num("hinge_knuckles", m.knuckles));
            m.hingeLength = d->num("hinge_length", m.hingeLength);
        }
        if (m.knuckles < 3) m.knuckles = 3;
        if (m.knuckles % 2 == 0) ++m.knuckles;
    }
    return s;
}

std::vector<Scale> parse(const std::string& text)
{
    std::vector<Scale> out;
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return out;
    if (const json::Value* list = v->get("scales"))
        for (const auto& e : list->items)
            if (!e.str("id").empty()) out.push_back(readScale(e));
    return out;
}

const std::vector<Scale>& loadedTable()
{
    std::lock_guard<std::mutex> lock(mutex());
    if (!loaded()) {
        table() = parse(scalesText());
        // A broken copy of the user's: the built-in one.
        if (table().size() < 4) table() = parse(kBuiltIn);
        loaded() = true;
    }
    return table();
}

}  // namespace

std::string scalesText()
{
    std::vector<std::filesystem::path> places;
    if (!fileOverride().empty()) places.push_back(fileOverride());
    else if (const char* s = std::getenv("DNURBS_SETTINGS_DIR"); s && *s)
        places.push_back(std::filesystem::path(s) / "scales.json");
    else if (const std::string h = supportFolder(); !h.empty())
        places.push_back(std::filesystem::path(h) / "Sophicfire" / "scales.json");
    for (const auto& p : places) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::string t = readFile(p);
            if (!t.empty()) return t;
        }
    }
    return kBuiltIn;
}

void setScalesFile(const std::string& path)
{
    std::lock_guard<std::mutex> lock(mutex());
    fileOverride() = path;
    loaded() = false;
}

const std::vector<Scale>& all() { return loadedTable(); }

const Scale* find(const std::string& text)
{
    const std::string t = lower(text);
    if (t.empty()) return nullptr;
    const Scale* found = nullptr;
    int matches = 0;
    for (const Scale& s : all()) {
        if (lower(s.id) == t || lower(s.name) == t || s.nameZh == text) return &s;
        if (lower(s.id).rfind(t, 0) == 0) found = &s, ++matches;
    }
    return matches == 1 ? found : nullptr;
}

const Scale& jewelry()
{
    if (const Scale* s = find("Jewelry")) return *s;
    static const Scale fallback = [] {
        Scale s;
        s.id = s.name = "Jewelry";
        return s;
    }();
    return all().empty() ? fallback : all().front();
}

std::string names()
{
    std::string out;
    const auto& t = all();
    for (size_t i = 0; i < t.size(); ++i) out += (i ? (i + 1 == t.size() ? " or " : ", ") : "") + t[i].id;
    return out;
}

double toModel(const Scale& s, ON::LengthUnitSystem units)
{
    return s.toMm * ON::UnitScale(ON::LengthUnitSystem::Millimeters, units);
}
double toModel(const Scale& s, const Document& doc) { return toModel(s, doc.units()); }

double gramsToWeightUnit(const Scale& s, double grams)
{
    if (s.weightUnit == "kg") return grams / 1000;
    if (s.weightUnit == "t") return grams / 1e6;
    return grams;
}

const Scale& guessFromSize(double diagonalMm, bool modelInMetres)
{
    const char* id = diagonalMm < 80     ? "Jewelry"
                     : diagonalMm < 1500 ? "Product"
                     : modelInMetres || diagonalMm >= 12000 ? "Architecture"
                                                            : "Sculpture";
    if (const Scale* s = find(id)) return *s;
    return jewelry();
}

std::string lengthText(double modelLength, ON::LengthUnitSystem units)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.4g", modelLength);
    return std::string(buf) + " " + unitsShort(units);
}

}  // namespace dn::scales
