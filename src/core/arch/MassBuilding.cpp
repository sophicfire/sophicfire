// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59C: BuildingFromMass in the document (core/arch/MassBuilding.h). Our own code.
#include "core/arch/MassBuilding.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/DesignOptions.h"
#include "core/StructureQuick.h"
#include "core/StructureLayoutDoc.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/BuildingForm.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/Floors.h"
#include "core/nodes/ModelContent.h"

namespace dn::arch::massbuilding {

namespace {

namespace bld = dn::arch::building;
namespace fm = dn::arch::building::form;
using bld::Region;

constexpr const char* kRun = "mass.building.run";
constexpr const char* kMasses = "mass.building.masses";
constexpr const char* kCrc = "mass.building.crc";
constexpr const char* kArgs = "mass.building.args";
constexpr const char* kSummary = "mass.building.summary";  // card 59G: read_building's
constexpr const char* kBlock = "mass.block";              // card 59G: the pieces one MassForm run made to build on

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string uuidText(const ON_UUID& u)
{
    char b[64];
    ON_UuidToString(u, b);
    return b;
}
std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
std::vector<ObjectId> massesOf(const Document& doc, const std::string& text)
{
    std::vector<ObjectId> out;
    std::stringstream ss(text);
    for (std::string item; std::getline(ss, item, ';');) {
        const ON_UUID u = ON_UuidFromString(item.c_str());
        if (u == ON_nil_uuid) continue;
        if (const Object* o = doc.findUuid(u)) out.push_back(o->id);
    }
    return out;
}

const char* layerOf(bld::Part p)
{
    switch (p) {
    case bld::Part::Slab: return "Building::Slabs";
    case bld::Part::Wall: return "Building::Walls";
    case bld::Part::Glass: return "Building::Glass";
    case bld::Part::Frame: return "Building::Frames";
    case bld::Part::Balcony: return "Building::Balconies";
    case bld::Part::Canopy: return "Building::Canopies";
    case bld::Part::Roof: return "Building::Roof";
    case bld::Part::Core: return "Building::Cores";
    case bld::Part::Floor: return "Building::Floors";
    case bld::Part::Partition: return "Building::Partitions";
    case bld::Part::Stair: return "Building::Stairs";
    case bld::Part::Unit: return "Building::Units";
    case bld::Part::Site: return "Building::Site";  // card 74C4
    }
    return "Building";
}

// The Building Rules node's colours (KindsBuilding.cpp), and a style's materials over them.
ON_Color colourOf(bld::Part p, const std::string& kind, const json::Value* style)
{
    // Card 73A: a piece carrying its own colour in its kind ("awning#c0392b") is that colour.
    if (const size_t h = kind.rfind('#'); h != std::string::npos && kind.size() == h + 7) {
        unsigned rgb = 0;
        if (std::sscanf(kind.c_str() + h + 1, "%6x", &rgb) == 1) return ON_Color(int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255));
    }
    ON_Color plain(200, 200, 200);
    switch (p) {
    case bld::Part::Slab: plain = ON_Color(214, 211, 205); break;
    case bld::Part::Wall: plain = kind == "spandrel" ? ON_Color(196, 199, 202) : ON_Color(236, 232, 224); break;  // card 59F: spandrels
    case bld::Part::Glass: plain = ON_Color(96, 112, 124, 70); break;
    case bld::Part::Frame: plain = kind == "mullion" || kind == "fin" || kind == "skin" ? ON_Color(176, 180, 184) : ON_Color(58, 60, 63); break;
    case bld::Part::Balcony: plain = ON_Color(242, 240, 236); break;
    case bld::Part::Canopy: plain = ON_Color(70, 72, 74); break;
    case bld::Part::Roof: plain = kind == "parapet" || kind == "railing" ? ON_Color(226, 222, 214) : ON_Color(150, 146, 140); break;
    case bld::Part::Core: plain = ON_Color(184, 180, 172); break;
    case bld::Part::Floor: plain = ON_Color(200, 200, 200, 160); break;
    case bld::Part::Partition: plain = ON_Color(228, 224, 216); break;
    case bld::Part::Stair: plain = ON_Color(170, 166, 158); break;
    case bld::Part::Unit: plain = ON_Color(214, 196, 160, 150); break;
    case bld::Part::Site: plain = bld::siteColour(kind); break;  // card 74C4
    }
    if (!style || kind == "spandrel") return plain;
    // Card 73B: a facade's walls in their own material.
    if (p == bld::Part::Wall && kind.size() == 6 && kind.rfind("wall-", 0) == 0) {
        unsigned char rgb[3];
        double t = -1;
        if (dn::arch::style::sideMaterial(*style, kind.substr(5), rgb, &t)) {
            const int alpha = t >= 0 ? int(std::lround(std::clamp(t, 0.0, 1.0) * 255)) : plain.Alpha();
            return ON_Color(rgb[0], rgb[1], rgb[2], alpha);
        }
    }
    // Card 73A: a stick lattice in the style's timber when it names one.
    if (p == bld::Part::Wall && kind == "lattice") {
        unsigned char rgb[3];
        if (dn::arch::style::materialColour(*style, "timber", rgb)) return ON_Color(rgb[0], rgb[1], rgb[2]);
    }
    const char* key = p == bld::Part::Site ? bld::siteMaterial(kind) : p == bld::Part::Wall ? (kind == "base" ? "base" : "wall") : p == bld::Part::Glass ? "glass" : p == bld::Part::Frame ? "frame"
                      : p == bld::Part::Balcony ? "balcony" : p == bld::Part::Canopy ? "canopy" : p == bld::Part::Core ? "core"
                      : p == bld::Part::Slab ? "slab" : p == bld::Part::Roof ? (kind == "parapet" || kind == "railing" ? "wall" : "roof") : nullptr;
    if (!key) return plain;
    unsigned char rgb[3];
    double t = -1;
    if (!dn::arch::style::materialColour(*style, key, rgb, &t)) return plain;
    const int alpha = t >= 0 ? int(std::lround(std::clamp(t, 0.0, 1.0) * 255)) : plain.Alpha();
    return ON_Color(rgb[0], rgb[1], rgb[2], alpha);
}

std::string areaM2(double a, double M)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.0f", a / (M * M));
    return b;
}

}  // namespace

std::string Options::toText() const
{
    std::string s = "Style=" + (style.empty() ? std::string("-") : style) + " Function=" + function + " Storeys=" + std::to_string(storeys) +
                    " StoreyHeight=" + num(storeyHeight) + " Walls=" + walls + " Panels=" + panels + " Window=" + window + " Structure=" + structure +
                    " Floors=" + (floors ? "yes" : "no") + " Detail=" + detail + " Together=" + (together ? "yes" : "no") + " Live=" + (live ? "yes" : "no") + " HideMass=" + (hideMass ? "yes" : "no");
    // Card 59F
    s += " Facade=" + facade + " Module=" + num(module) + " System=" + system + " Fins=" + num(fins) + " Mullion=" + num(mullion) + " DoubleSkin=" + (doubleSkin ? "yes" : "no") + " Grid=" + grid +
         " Planarize=" + (planarize ? "yes" : "no") + " PanelColours=" + (panelColours ? "yes" : "no") + " Division=" + division + " Root=" + root + " Armature=" + armature +
         " Pick=" + (pick.empty() ? std::string("-") : pick);
    return s;
}

Options Options::parse(const std::string& text)
{
    Options o;
    o.facade = "windows";  // card 59F: a run recorded before 59F stays as it was made
    std::stringstream ss(text);
    for (std::string item; ss >> item;) {
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = item.substr(0, eq), v = item.substr(eq + 1);
        if (k == "Style") o.style = v == "-" ? std::string() : v;
        else if (k == "Function") o.function = v;
        else if (k == "Storeys") o.storeys = std::atoi(v.c_str());
        else if (k == "StoreyHeight") o.storeyHeight = std::atof(v.c_str());
        else if (k == "Walls") o.walls = v;
        else if (k == "Panels") o.panels = v;
        else if (k == "Window") o.window = v;
        else if (k == "Structure") o.structure = v;
        else if (k == "Floors") o.floors = v == "yes";
        else if (k == "Detail") o.detail = v;
        else if (k == "Together") o.together = v == "yes";
        else if (k == "Live") o.live = v == "yes";
        else if (k == "HideMass") o.hideMass = v == "yes";
        else if (k == "Facade") o.facade = v;
        else if (k == "Module") o.module = std::atof(v.c_str());
        else if (k == "System") o.system = v;
        else if (k == "Fins") o.fins = std::atof(v.c_str());
        else if (k == "Mullion") o.mullion = std::atof(v.c_str());
        else if (k == "DoubleSkin") o.doubleSkin = v == "yes";
        else if (k == "Grid") o.grid = v;
        else if (k == "Planarize") o.planarize = v == "yes";
        else if (k == "PanelColours") o.panelColours = v == "yes";
        else if (k == "Division") o.division = v;
        else if (k == "Root") o.root = v;
        else if (k == "Armature") o.armature = v;
        else if (k == "Pick") o.pick = v == "-" ? std::string() : v;
    }
    return o;
}

bool isMass(const Object& o)
{
    if (!o.geometry || isArch(o)) return false;
    const ON_Geometry* g = o.geometry.get();
    if (const ON_Brep* b = ON_Brep::Cast(g)) return b->IsSolid();
    if (const ON_Extrusion* e = ON_Extrusion::Cast(g)) return e->IsCapped() == 3 || e->IsSolid();
    if (ON_SubD::Cast(g)) return true;
    if (const ON_Mesh* m = ON_Mesh::Cast(g)) return m->IsClosed();
    return false;
}

namespace {

// The building's input and rules for these masses and options (as make() builds it; card 72F makes it again in memory
// with these). False: nothing to build (`noFoot`: a mass without a plan at its foot).
bool prepare(const Document& doc, const std::vector<ObjectId>& ids, const Options& o, const json::Value& style, bool styled, bld::Input& in, bld::Rules& r,
             ON_BoundingBox& bb, bool& noFoot)
{
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double tol = 1e-3 * M;  // card 77L: the rules' own (BuildingRules.cpp, build), the same in every unit
    std::vector<std::shared_ptr<const ON_Geometry>> geo;
    std::vector<const ON_Geometry*> raw;
    bb = ON_BoundingBox();
    noFoot = false;
    for (ObjectId id : ids)
        if (const Object* x = doc.find(id)) {
            geo.push_back(x->geometry);
            raw.push_back(x->geometry.get());
            bb.Union(fm::cutBox(*x->geometry));
        }
    if (raw.empty() || !bb.IsValid()) return false;
    const double H = bb.m_max.z - bb.m_min.z;
    const auto foot = fm::sections(raw, bb.m_min.z + std::min(0.5 * M, 0.25 * H), tol);
    if (foot.empty()) {
        noFoot = true;
        return false;
    }
    in.footprint = *std::max_element(foot.begin(), foot.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
    in.z0 = bb.m_min.z, in.height = H, in.masses = geo;
    in.planAt = [raw, tol](double z, Region& out) {
        auto rs = fm::sections(raw, z, tol);
        if (rs.empty()) return false;
        out = *std::max_element(rs.begin(), rs.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
        return true;
    };
    r.unit = M;
    r.function = o.function, r.storeys = o.storeys, r.window = o.window, r.walls = o.walls, r.panels = o.panels, r.detail = o.detail;
    if (o.storeyHeight > 0) r.typicalHeight = r.topHeight = o.storeyHeight / M;
    r.facade = o.facade;  // card 59F
    r.curtain.module = o.module > 0 ? o.module / M : 1.5;
    r.curtain.fins = o.fins > 0 ? o.fins / M : 0;
    r.curtain.mullion = o.mullion > 0 ? o.mullion / M : 0;
    r.curtain.system = o.system, r.curtain.doubleSkin = o.doubleSkin, r.curtain.grid = o.grid, r.curtain.planarize = o.planarize;
    r.curtain.division = o.division, r.curtain.root = o.root, r.curtain.armature = o.armature, r.curtain.pick = o.pick;  // card 48D
    if (styled) {
        const auto byHand = [&o](const std::string& name) {
            return (name == "Function" && lower(o.function) != "auto") || (name == "Storeys" && o.storeys > 0) ||
                   ((name == "Typical Height" || name == "Top Height") && o.storeyHeight > 0) || (name == "Window" && lower(o.window) != "auto") ||
                   name == "Detail" || (name == "Facade" && lower(o.facade) != "auto") || (name == "Curtain Module" && o.module > 0) ||
                   (name == "Curtain System" && lower(o.system) != "unitized") || (name == "Fins" && o.fins > 0);
        };
        dn::arch::style::toRules(style, r, byHand);
        r.massing.clear();  // the mass is given: the style's own massing is not made again
        r.massMoves = false;  // card 65B: nor its mass and plan moves (its wall, skin and roof moves are made)
    }
    return true;
}

}  // namespace

Result make(Document& doc, const std::vector<ObjectId>& massIds, const Options& o, const std::string& runIdIn)
{
    Result R;
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double tol = doc.absoluteTolerance();
    std::vector<ObjectId> masses;
    for (ObjectId id : massIds)
        if (const Object* x = doc.find(id); x && isMass(*x)) masses.push_back(id);
    if (masses.empty()) {
        R.why = tr("select one or more masses: closed polysurfaces, extrusions, SubD or closed meshes");
        return R;
    }
    // Card 59G: one cell of a pixel block (or one of a form's stacked boxes) given: the whole block is the building.
    std::string blockNote;
    if (o.together) {
        int added = 0;
        masses = withBlock(doc, masses, &added);
        if (added > 0) blockNote = tr("the rest of its block went with the mass given (%1 more pieces: one building of the whole block)", (long long)added);
    }
    json::Value style;
    const bool styled = !o.style.empty();
    std::string styleRead;  // card 58G: the style the words were read as, when they were no style's id
    if (styled) {
        std::string why;
        if (!dn::arch::style::resolve(o.style, style, why)) {
            // Card 58G (item 18): words, not an id ("modernism", "modern"): read as find_styles reads them. One clear
            // best is used and said; otherwise the three nearest are named (not the whole library's ids).
            const bool words = o.style.find('{') == std::string::npos;
            const auto found = words ? dn::arch::style::find(o.style, {}, {}, {}, 3) : std::vector<dn::arch::style::Found>{};
            std::string again;
            if (!found.empty() && (found.size() == 1 || found[0].score >= 1.5 * found[1].score) && dn::arch::style::resolve(found[0].id, style, again)) {
                styleRead = found[0].id;
            } else if (!found.empty()) {
                std::string near;
                for (const auto& f : found) near += (near.empty() ? "" : ", ") + f.id + " (" + f.name + ")";
                R.why = tr("%1 is no style's id; the nearest are %2: give one of them as Style= (find_styles query=... finds more)", o.style, near);
                return R;
            } else {
                R.why = tr("the style %1 is not known: %2", o.style, why);
                return R;
            }
        }
    }
    std::vector<std::vector<ObjectId>> groups;
    if (o.together) groups.push_back(masses);
    else
        for (ObjectId id : masses) groups.push_back({id});
    std::vector<std::string> notes;
    if (!blockNote.empty()) notes.push_back(blockNote);
    const dn::options::Set optionSet = dn::options::read(doc);
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& ids = groups[gi];
        std::string keys;
        for (ObjectId id : ids)
            if (const Object* x = doc.find(id)) keys += (keys.empty() ? "" : ";") + uuidText(x->uuid);
        bld::Input in;
        bld::Rules r;
        ON_BoundingBox bb;
        bool skip = false;
        if (!prepare(doc, ids, o, style, styled, in, r, bb, skip)) {
            if (skip) notes.push_back(tr("a mass has no plan at its foot (not closed?); left out"));
            continue;
        }
        const bld::Building B = bld::build(in, r, tol);
        if (!B.ok) {
            R.why = B.why;
            return R;
        }
        for (const std::string& w : B.warnings) notes.push_back(w);
        const std::string runId = !runIdIn.empty() && groups.size() == 1 ? runIdIn : uuidText(ON_CreateId());
        const std::string crc = dn::structure::formFingerprint(doc, ids);
        const std::string args = o.toText();
        std::vector<ObjectId> made;
        auto record = [&](ObjectId id, std::vector<std::pair<std::string, std::string>> extra) {
            std::vector<std::pair<std::string, std::string>> s = {{kRun, runId}, {kMasses, keys}, {kCrc, crc}, {kArgs, args}};
            s.insert(s.end(), extra.begin(), extra.end());
            doc.setObjectUserStrings(id, s);
            made.push_back(id);
        };
        // Card 59F: the curtain wall's totals for the schedule (51B), on each of its pieces.
        std::string cwTotals;
        if (B.curtain.panels > 0) {
            char t[256];
            std::snprintf(t, sizeof t, "panels=%d;flat=%d;cold_bent=%d;curved=%d;glass_m2=%.1f;spandrel_m2=%.1f;max_warp_mm=%.0f;grid=%s", B.curtain.panels, B.curtain.flat,
                          B.curtain.coldBent, B.curtain.curved, B.curtain.glassArea / (M * M), B.curtain.spandrelArea / (M * M), B.curtain.maxWarp / M * 1000, B.curtain.grid.c_str());
            cwTotals = t;
        }
        // Card 59G: the run's summary for read_building (on its slabs): storeys, facade, roof.
        std::string summary;
        {
            json::Value S = json::Value::object();
            json::Value st = json::Value::array();
            for (const bld::Storey& s : B.storeys) {
                json::Value e = json::Value::object();
                e.set("storey", json::Value::number(s.index + 1));
                e.set("z", json::Value::number(s.z)), e.set("height", json::Value::number(s.height));
                e.set("area_m2", json::Value::number(std::round(s.area / (M * M) * 10) / 10));
                e.set("low_m2", json::Value::number(std::round(s.lowArea / (M * M) * 10) / 10));
                if (!s.function.empty()) e.set("function", json::Value::string(s.function));
                st.push(std::move(e));
            }
            double low = 0;
            for (const bld::Storey& s : B.storeys) low += s.lowArea;
            S.set("storeys", std::move(st));
            S.set("height", json::Value::number(B.height));
            S.set("gfa_m2", json::Value::number(std::round(B.gfa / (M * M) * 10) / 10));
            S.set("low_m2", json::Value::number(std::round(low / (M * M) * 10) / 10));
            S.set("function", json::Value::string(B.function));
            S.set("walls", json::Value::string(B.onMass ? "the mass's own surface" : "upright storeys"));
            S.set("curved_facades", json::Value::number(B.formFacades));
            json::Value F = json::Value::object();
            F.set("type", json::Value::string(B.curtain.panels > 0 ? "curtain wall" : "windows"));
            if (!B.facadeWhy.empty()) F.set("why", json::Value::string(B.facadeWhy));
            if (B.curtain.panels > 0) {
                F.set("panels", json::Value::number(B.curtain.panels));
                F.set("flat", json::Value::number(B.curtain.flat)), F.set("cold_bent", json::Value::number(B.curtain.coldBent));
                F.set("curved_or_folded", json::Value::number(B.curtain.curved));
                F.set("vision", json::Value::number(B.curtain.vision)), F.set("spandrels", json::Value::number(B.curtain.spandrels));
                F.set("glass_m2", json::Value::number(std::round(B.curtain.glassArea / (M * M) * 10) / 10));
                F.set("spandrel_m2", json::Value::number(std::round(B.curtain.spandrelArea / (M * M) * 10) / 10));
                F.set("module", json::Value::number(B.curtain.module));
                F.set("system", json::Value::string(o.system));
                if (!B.curtain.grid.empty()) F.set("grid", json::Value::string(B.curtain.grid));
                if (!B.curtain.division.empty()) F.set("division", json::Value::string(B.curtain.division));
                F.set("max_warp", json::Value::number(B.curtain.maxWarp));
            } else {
                F.set("windowed_bays", json::Value::number(B.bays));
            }
            S.set("facade", std::move(F));
            if (B.roofSlope >= 0) {
                S.set("roof_slope", json::Value::string("1:" + num(std::round(1 / std::max(B.roofSlope, 1e-6) * 10) / 10)));
                S.set("roof_walkable", json::Value::boolean(B.walkable));
            }
            S.set("cores", json::Value::number(B.cores));
            if (!B.outside.empty()) {
                json::Value out = json::Value::array();
                for (const auto& t : B.outside) out.push(json::Value::string(t));
                S.set("standing_out", std::move(out));
            }
            summary = json::write(S);
        }
        // ---- the pieces (the storeys' volumes and the flats' are left to 51A's floors)
        std::map<std::string, int> layerIdx;
        for (const bld::Piece& p : B.pieces) {
            if (!p.brep || p.part == bld::Part::Floor || p.part == bld::Part::Unit) continue;
            const std::string path = layerOf(p.part);
            if (!layerIdx.count(path)) layerIdx[path] = nodes::model::ensureLayer(doc, path);
            ObjectId id{};
            if (p.part == bld::Part::Slab) {
                // Card 77I (batch46 220/229, C18 "ladder lines"): a slab's outline follows a curved mass a point every few
                // degrees, so its edge drew a ladder of facet seams; marked as facets (card 49B), only real folds show.
                ON_Brep slab(*p.brep);
                slab.SetUserString(L"DNURBS.Facets", L"1");
                id = doc.add(slab, layerIdx[path]);
            } else {
                id = doc.add(*p.brep, layerIdx[path]);
            }
            if (!id) continue;
            const int ns = int(B.storeys.size());
            doc.setObjectName(id, "Building / " + (p.storey >= ns ? std::string("RF") : std::to_string(p.storey + 1) + "F") + " / " + bld::partName(p.part) +
                                      (p.kind.empty() || p.kind == bld::partName(p.part) ? std::string() : " " + p.kind));
            ON_Color col = colourOf(p.part, p.kind, styled ? &style : nullptr);
            if (o.panelColours && p.part == bld::Part::Glass)  // card 59F: what needs bending, at a glance
                col = p.kind == "curtain-flat" ? ON_Color(150, 200, 235) : p.kind == "curtain-bent" ? ON_Color(240, 170, 40) : p.kind == "curtain-curved" ? ON_Color(220, 50, 40) : col;
            doc.setObjectColor(id, col);
            std::vector<std::pair<std::string, std::string>> extra = {
                {"building.storey", std::to_string(p.storey)}, {"building.part", bld::partName(p.part)}, {"building.kind", p.kind}, {"building.function", p.function}};
            if (!p.record.empty()) {
                // Card 59F: the curtain wall's record (the component format's words) and, for the schedule, its totals.
                extra.push_back({"building.component", p.record});
                if (p.part == bld::Part::Glass || (p.part == bld::Part::Wall && p.kind == "spandrel")) extra.push_back({"building.area_m2", num(p.area / (M * M))});
                extra.push_back({"building.curtain", cwTotals});
            }
            if (p.part == bld::Part::Slab) extra.push_back({kSummary, summary});  // card 59G
            record(id, extra);
            R.faces += p.brep->m_F.Count();
        }
        // ---- 51A's floors for the schedule, on a layer turned off
        int floorsMade = 0;
        if (o.floors && !B.storeys.empty()) {
            std::set<ObjectId> before;
            for (const Object& x : doc.objects()) before.insert(x.id);
            floors::Request fr;
            fr.masses = ids;
            fr.makeLevels = true;
            fr.ground = B.storeys[0].z + std::max(0.0, std::min(0.3 * M, B.storeys[0].height * 0.1));
            fr.first = B.storeys[0].height;
            fr.typical = B.storeys.size() > 1 ? B.storeys[1].height : B.storeys[0].height;
            fr.count = int(B.storeys.size());
            fr.cut.cut = 1.2 * M, fr.cut.headroom = 2.2 * M, fr.cut.thickness = 0.3 * M;
            fr.slabThickness = 0.3 * M;
            const floors::Result fres = floors::makeFloors(doc, fr);
            if (!fres.ok) notes.push_back(tr("no floors for the schedule: %1", fres.why));
            const std::string hidden = std::string(kRoot) + "::Floor areas";
            const bool fresh = nodes::model::findLayer(doc, hidden) < 0;
            const int hl = nodes::model::ensureLayer(doc, hidden);
            if (fresh && hl >= 0) {
                Layer L = doc.layers()[size_t(hl)];
                L.visible = false;
                L.color = ON_Color(238, 230, 211);
                doc.setLayer(hl, L);
            }
            std::set<ObjectId> levels(fres.levels.begin(), fres.levels.end());
            std::vector<ObjectId> fresh2;
            for (const Object& x : doc.objects())
                if (!before.count(x.id)) fresh2.push_back(x.id);
            for (ObjectId id : fresh2) {
                if (hl >= 0) doc.setObjectLayer(id, hl);  // the levels too: their outlines would cross the building
                const Object* x = doc.find(id);
                if (!x) continue;
                auto us = x->userStrings;
                us.push_back({kRun, runId});
                doc.setObjectUserStrings(id, us);
                made.push_back(id);
                ++floorsMade;
            }
        }
        // ---- the structure (52C: drawn and kept live by its own run)
        std::string structSaid;
        if (lower(o.structure) != "none") {
            dn::structure::LayoutArgs la;
            const std::string sys = lower(o.structure);
            la.system = sys == "regular" || sys.empty() ? std::string("regular_skin") : sys == "auto" ? std::string() : o.structure;
            la.storeys = int(B.storeys.size());
            la.ground = bb.m_min.z;
            la.live = o.live;
            const dn::structure::LayoutRun lr = dn::structure::layoutAndBake(doc, ids, la);
            if (!lr.result.error.empty()) notes.push_back(tr("no structure: %1", lr.result.error));
            else {
                // Card 59F: the structure's skin is the curtain wall: its quick card (52D) counts the curtain wall's panels.
                if (B.curtain.panels > 0)
                    for (ObjectId id : lr.objects) {
                        const Object* x = doc.find(id);
                        if (!x || userString(*x, "struct.layout.role") != "summary") continue;
                        auto us = x->userStrings;
                        for (auto& [k, v] : us) {
                            if (k == "struct.quick")
                                if (auto jv = json::parse(v))
                                    if (auto q = dn::structure::quickFromJson(*jv)) {
                                        dn::structure::setPanels(*q, B.curtain.panels, B.curtain.flat, B.curtain.coldBent, B.curtain.curved, B.curtain.maxWarp / M * 1000,
                                                                 B.curtain.maxWarpShare);
                                        v = json::write(dn::structure::quickJson(*q));
                                    }
                            if (k == "struct.layout.panels") v = std::to_string(B.curtain.panels);
                            if (k == "struct.layout.panels_not_flat") v = std::to_string(B.curtain.coldBent + B.curtain.curved);
                        }
                        us.push_back({"struct.layout.panels_from", "curtain wall"});
                        doc.setObjectUserStrings(id, us);
                    }
                structSaid = tr(" Structure: %1, %2 members.", lr.result.system ? lr.result.system->name : la.system, (long long)lr.result.members.size());
                for (ObjectId id : lr.objects) made.push_back(id);
            }
        }
        // ---- 51C: a mass in a design option takes its building into the same option
        if (const Object* m0 = doc.find(ids[0])) {
            const dn::options::Where w = dn::options::whereIs(doc, optionSet, *m0);
            if (!w.shared() && size_t(w.group) < optionSet.groups.size() && size_t(w.option) < optionSet.groups[size_t(w.group)].options.size()) {
                const auto& G = optionSet.groups[size_t(w.group)];
                std::string why;
                dn::options::put(doc, G.name, G.options[size_t(w.option)].name, made, &why);
                notes.push_back(tr("in the design option %1 %2 with its mass", G.name, G.options[size_t(w.option)].name));
            }
        }
        double low = 0;
        for (const bld::Storey& s : B.storeys) low += s.lowArea;
        R.objects.insert(R.objects.end(), made.begin(), made.end());
        R.runs.push_back(runId);
        ++R.buildings;
        R.storeys += int(B.storeys.size());
        R.formFacades += B.formFacades;
        R.gfa += B.gfa, R.low += low;
        R.panels += B.curtain.panels, R.flat += B.curtain.flat, R.coldBent += B.curtain.coldBent, R.curved += B.curtain.curved, R.glassArea += B.curtain.glassArea;
        R.outside.insert(R.outside.end(), B.outside.begin(), B.outside.end());
        std::string line = tr("%1 storeys, %2 m2 of floor (%3 m2 under 2.2 m clear), %4 faces", (long long)B.storeys.size(), areaM2(B.gfa, M), areaM2(low, M), (long long)R.faces);
        if (B.onMass) line += tr("; the walls are the mass's own surface (%1 sloped, twisted or curved facades)", (long long)B.formFacades);
        if (B.curtain.panels > 0)  // card 59F
            line += tr("; a curtain wall (%1): %2 panels, %3 flat, %4 cold-bent, %5 curved or folded%6", B.facadeWhy, (long long)B.curtain.panels, (long long)B.curtain.flat,
                       (long long)B.curtain.coldBent, (long long)B.curtain.curved, B.curtain.grid == "curvature" ? tr(", the mullions along the curvature lines") : std::string());
        else if (!B.onMass) line += tr("; upright storeys");
        else line += tr("; windows (%1 windowed bays)", (long long)B.bays);  // card 59G: the walls are the mass's, not upright
        if (B.roofSlope >= 0) line += tr("; its roof slopes 1:%1%2", num(std::round(1 / std::max(B.roofSlope, 1e-6) * 10) / 10), B.walkable ? tr(", walkable: railings along it") : std::string());
        if (floorsMade > 0) line += tr("; floors for the schedule on %1::Floor areas (turned off)", kRoot);
        line += ".";
        line += structSaid;
        R.said += (R.said.empty() ? "" : " ") + line;
    }
    if (R.buildings == 0) {
        R.why = notes.empty() ? tr("nothing was made") : notes.front();
        return R;
    }
    std::sort(notes.begin(), notes.end());
    notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
    for (const std::string& n : notes) R.said += " " + n + ".";
    if (!styleRead.empty()) R.said += tr(" Style=%1 is no style's id: read as %2 (find_styles' best for those words).", o.style, styleRead);
    if (o.hideMass) {
        for (ObjectId id : masses)
            if (const Object* x = doc.find(id)) doc.setState(id, true, x->locked);
        R.said += tr(" The mass is hidden (its surface is the walls'; Show to edit it).");
    }
    if (o.live) R.said += tr(" Live: when the mass changes, the building is made again a second later.");
    R.ok = true;
    return R;
}

std::vector<std::string> stale(const Document& doc)
{
    std::map<std::string, const Object*> runs;
    for (const Object& o : doc.objects()) {
        const std::string run = userString(o, kRun);
        if (!run.empty() && !userString(o, kCrc).empty() && !runs.count(run)) runs[run] = &o;
    }
    std::vector<std::string> out;
    for (const auto& [run, o] : runs) {
        const auto masses = massesOf(doc, userString(*o, kMasses));
        if (masses.empty()) continue;
        if (!Options::parse(userString(*o, kArgs)).live) continue;
        if (dn::structure::formFingerprint(doc, masses) != userString(*o, kCrc)) out.push_back(run);
    }
    return out;
}

void tagBlock(Document& doc, const std::vector<ObjectId>& pieces, const std::string& form)
{
    if (pieces.size() < 2 && form.empty()) return;
    const std::string block = uuidText(ON_CreateId());
    for (ObjectId id : pieces)
        if (const Object* o = doc.find(id)) {
            auto us = o->userStrings;
            if (pieces.size() >= 2) us.push_back({kBlock, block});
            if (!form.empty()) us.push_back({"mass.form", form});
            doc.setObjectUserStrings(id, us);
        }
}

std::vector<ObjectId> withBlock(const Document& doc, const std::vector<ObjectId>& masses, int* added)
{
    std::vector<ObjectId> out = masses;
    std::set<ObjectId> have(masses.begin(), masses.end());
    std::set<std::string> blocks;
    bool cells = false;
    for (ObjectId id : masses)
        if (const Object* o = doc.find(id)) {
            const std::string b = userString(*o, kBlock);
            if (!b.empty()) blocks.insert(b);
            else if (o->name.rfind("Mass / cell", 0) == 0) cells = true;
        }
    for (const Object& o : doc.objects()) {
        if (have.count(o.id) || !isMass(o)) continue;
        const std::string b = userString(o, kBlock);
        if (!b.empty() && blocks.count(b)) out.push_back(o.id), have.insert(o.id);
    }
    if (cells) {
        // Untagged cells (made before card 59G): the cells touching the ones given, and so on.
        const double gap = std::max(doc.absoluteTolerance() * 10, 1e-3 * ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units()));
        std::vector<const Object*> pool;
        for (const Object& o : doc.objects())
            if (!have.count(o.id) && o.name.rfind("Mass / cell", 0) == 0 && userString(o, kBlock).empty() && isMass(o)) pool.push_back(&o);
        std::vector<ON_BoundingBox> frontier;
        for (ObjectId id : out)
            if (const Object* o = doc.find(id)) frontier.push_back(o->geometry->BoundingBox());
        bool grew = true;
        while (grew && !pool.empty()) {
            grew = false;
            for (size_t i = 0; i < pool.size();) {
                const ON_BoundingBox b = pool[i]->geometry->BoundingBox();
                bool touch = false;
                for (const ON_BoundingBox& f : frontier) {
                    bool sep = false;
                    for (int k = 0; k < 3 && !sep; ++k) sep = b.m_min[k] > f.m_max[k] + gap || f.m_min[k] > b.m_max[k] + gap;
                    if (!sep) {
                        touch = true;
                        break;
                    }
                }
                if (touch) {
                    out.push_back(pool[i]->id), have.insert(pool[i]->id), frontier.push_back(b);
                    pool.erase(pool.begin() + long(i));
                    grew = true;
                } else ++i;
            }
        }
    }
    if (added) *added = int(out.size() - masses.size());
    return out;
}

namespace {
Info infoOf(const json::Value& v)
{
    if (v.isObject()) {
        Info m = Info::mapOf();
        for (const auto& [k, x] : v.fields) m.set(k, infoOf(x));
        return m;
    }
    if (v.isArray()) {
        std::vector<Info> l;
        for (const auto& x : v.items) l.push_back(infoOf(x));
        return Info::listOf(std::move(l));
    }
    if (v.isBool()) return Info::of(v.b);
    if (v.isNumber()) return Info::of(v.n);
    if (v.isString()) return Info::of(v.s);
    return Info{};
}
}  // namespace

Info reading(const Document& doc, const std::function<bool(const Object&)>& counts)
{
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    struct Run {
        std::string summary, masses;
        std::map<std::string, int> parts;
        std::set<ObjectId> slabs51A;
        int storeyNames = 0;
        std::set<std::string> storeyTags;
    };
    std::map<std::string, Run> runs;
    std::vector<std::string> order;
    for (const Object& o : doc.objects()) {
        const std::string run = userString(o, kRun);
        if (run.empty()) continue;
        if (counts && !counts(o)) continue;  // card OPT-AREA: another design option's pieces and floors
        if (!runs.count(run)) order.push_back(run);
        Run& r = runs[run];
        if (r.summary.empty()) r.summary = userString(o, kSummary);
        if (r.masses.empty()) r.masses = userString(o, kMasses);
        const std::string part = userString(o, "building.part");
        if (!part.empty()) {
            const std::string kind = userString(o, "building.kind");
            ++r.parts[kind.empty() || kind == part ? part : part + " " + kind];
        } else if (userString(o, kMasses).empty()) {
            r.slabs51A.insert(o.id);  // 51A's floors and levels carry only the run's id
        }
    }
    if (counts)  // card OPT-AREA: a building in another design option left only its levels (shared by every scheme)
        order.erase(std::remove_if(order.begin(), order.end(), [&](const std::string& run) { return runs[run].parts.empty() && runs[run].masses.empty(); }),
                    order.end());
    if (order.empty()) return Info{};
    std::vector<Info> list;
    const auto areas = floors::floorAreas(doc, counts);
    for (const std::string& run : order) {
        const Run& r = runs[run];
        Info b = Info::mapOf();
        b.set("run", Info::of(run));
        std::vector<Info> ms;
        for (ObjectId id : massesOf(doc, r.masses)) ms.push_back(Info::of(int(id)));
        b.set("masses", Info::listOf(std::move(ms)));
        if (auto S = json::parse(r.summary); S && S->isObject())
            for (const auto& [k, x] : S->fields) b.set(k, infoOf(x));
        else
            b.set("note", Info::of("made before card 59G: rebuild it (BuildingFromMass) for its storeys and facade"));
        Info parts = Info::mapOf();
        for (const auto& [k, n] : r.parts) parts.set(k, Info::of(n));
        b.set("pieces", parts);
        // 51A's floors (for the schedule) made with it.
        std::vector<Info> fl;
        double counted = 0, low = 0;
        for (const auto& f : areas) {
            if (!r.slabs51A.count(f.slab)) continue;
            Info e = Info::mapOf();
            e.set("level", Info::of(f.levelName)), e.set("elevation", Info::of(f.elevation));
            e.set("area_m2", Info::of(f.counted / (M * M))), e.set("low_m2", Info::of(f.lowArea / (M * M)));
            fl.push_back(std::move(e));
            counted += f.counted, low += f.lowArea;
        }
        if (!fl.empty()) {
            Info f51 = Info::mapOf();
            f51.set("floors", Info::listOf(std::move(fl)));
            f51.set("counted_m2", Info::of(counted / (M * M))), f51.set("low_m2", Info::of(low / (M * M)));
            b.set("floors_51a", f51);
        }
        b.set("rooms", Info::of("none: BuildingFromMass makes storeys, walls, facade and roof, not rooms (FloorsFromMass Rooms=Yes or intent rooms make them)"));
        list.push_back(std::move(b));
    }
    return Info::listOf(std::move(list));
}

int refresh(Document& doc, std::string* said)
{
    int n = 0;
    for (const std::string& run : stale(doc)) {
        std::vector<ObjectId> ids;
        std::string masses, args;
        for (const Object& o : doc.objects())
            if (userString(o, kRun) == run) {
                ids.push_back(o.id);
                if (masses.empty() && !userString(o, kMasses).empty()) masses = userString(o, kMasses), args = userString(o, kArgs);
            }
        const auto ms = massesOf(doc, masses);
        if (ms.empty()) continue;
        for (ObjectId id : ids) doc.remove(id);
        Options o = Options::parse(args);
        o.structure = "none";  // 52C redraws its own run when the form changes
        o.hideMass = false;    // left as the user has it (shown while it is being edited)
        const Result r = make(doc, ms, o, run);
        ++n;
        if (said) *said += (r.ok ? tr("BuildingFromMass (follows the mass): %1", r.said) : tr("BuildingFromMass (follows the mass): %1.", r.why)) + "\n";
    }
    return n;
}

std::vector<Remade> remake(const Document& doc, const std::vector<ObjectId>& among)
{
    std::vector<Remade> out;
    std::map<std::string, const Object*> runs;
    std::map<std::string, std::vector<ObjectId>> pieces;
    std::vector<std::string> order;
    const std::set<ObjectId> want(among.begin(), among.end());
    std::set<std::string> mine;
    for (const Object& o : doc.objects()) {
        const std::string run = userString(o, kRun);
        if (run.empty()) continue;
        pieces[run].push_back(o.id);
        if (want.count(o.id)) mine.insert(run);
        if (userString(o, kMasses).empty() || runs.count(run)) continue;
        runs[run] = &o;
        order.push_back(run);
    }
    for (const std::string& run : order) {
        if (!want.empty() && !mine.count(run)) {
            bool massGiven = false;
            for (ObjectId m : massesOf(doc, userString(*runs[run], kMasses))) massGiven = massGiven || want.count(m);
            if (!massGiven) continue;
        }
        const Object* o = runs[run];
        Remade R;
        R.run = run;
        R.masses = massesOf(doc, userString(*o, kMasses));
        if (R.masses.empty()) continue;
        const Options opt = Options::parse(userString(*o, kArgs));
        json::Value style;
        const bool styled = !opt.style.empty();
        if (styled) {
            std::string why;
            if (!dn::arch::style::resolve(opt.style, style, why)) continue;
        }
        bld::Input in;
        bld::Rules r;
        ON_BoundingBox bb;
        bool noFoot = false;
        if (!prepare(doc, R.masses, opt, style, styled, in, r, bb, noFoot)) continue;
        R.building = std::make_shared<bld::Building>(bld::build(in, r, doc.absoluteTolerance()));
        if (!R.building->ok) continue;
        R.wall = r.wall * r.unit;
        R.pieces = pieces[run];
        out.push_back(std::move(R));
    }
    return out;
}

}  // namespace dn::arch::massbuilding
