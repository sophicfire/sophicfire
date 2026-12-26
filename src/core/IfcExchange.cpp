// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card IFC (docs/commands/ifc.md): Import and Export of .ifc files: what the read elements become in the model
// (units, a layer by storey and class, names, colours, groups, user text), the read-back check after writing, and
// the answers' wording.
#include "core/IfcExchange.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "core/Import.h"
#include "core/Measure.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string number(double v, int digits = 6)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*g", digits, v);
    return buf;
}
std::string point(const ON_3dPoint& p) { return number(p.x) + "," + number(p.y) + "," + number(p.z); }
std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::string seconds(double s) { return number(s < 10 ? std::round(s * 100) / 100 : std::round(s * 10) / 10, 4) + " s"; }

const char* unitWord(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Microns: return "microns";
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Kilometers: return "kilometers";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    case ON::LengthUnitSystem::Miles: return "miles";
    case ON::LengthUnitSystem::Mils: return "mils";
    case ON::LengthUnitSystem::Yards: return "yards";
    default: return "no unit";
    }
}
const char* unitSingular(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Microns: return "micron";
    case ON::LengthUnitSystem::Millimeters: return "millimeter";
    case ON::LengthUnitSystem::Centimeters: return "centimeter";
    case ON::LengthUnitSystem::Meters: return "meter";
    case ON::LengthUnitSystem::Kilometers: return "kilometer";
    case ON::LengthUnitSystem::Inches: return "inch";
    case ON::LengthUnitSystem::Feet: return "foot";
    case ON::LengthUnitSystem::Miles: return "mile";
    case ON::LengthUnitSystem::Mils: return "mil";
    case ON::LengthUnitSystem::Yards: return "yard";
    default: return "unit";
    }
}

bool readFile(const std::string& path, std::string& text)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    text = ss.str();
    return true;
}

// "12 IfcWall, 3 IfcSlab", the most first.
std::string classList(const std::map<std::string, int>& classes, size_t most = 12)
{
    std::vector<std::pair<std::string, int>> v(classes.begin(), classes.end());
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string s;
    int rest = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i >= most) {
            rest += v[i].second;
            continue;
        }
        s += (i ? ", " : "") + std::to_string(v[i].second) + " " + v[i].first;
    }
    if (rest) s += ", " + std::to_string(rest) + " of " + std::to_string(v.size() - most) + " other classes";
    return s.empty() ? "nothing" : s;
}

std::string storeyList(const std::vector<IfcStorey>& storeys, double scale)
{
    std::string s;
    for (size_t i = 0; i < storeys.size(); ++i) {
        if (i >= 12) {
            s += " and " + std::to_string(storeys.size() - i) + " more";
            break;
        }
        s += (i ? ", " : "") + (storeys[i].name.empty() ? std::string("(no name)") : storeys[i].name) + " at " + number(storeys[i].elevation * scale);
    }
    return s;
}

// A sublayer's colour by the class on it (an element with a colour of its own in the file keeps that).
ON_Color classColour(const std::string& cls)
{
    static const std::pair<const char*, ON_Color> known[] = {
        {"Wall", ON_Color(190, 190, 185)},   {"Slab", ON_Color(160, 160, 160)},    {"Roof", ON_Color(170, 95, 75)},      {"Door", ON_Color(150, 105, 65)},
        {"Window", ON_Color(120, 170, 210)}, {"Column", ON_Color(135, 135, 150)},  {"Beam", ON_Color(150, 150, 165)},    {"Stair", ON_Color(180, 160, 130)},
        {"Ramp", ON_Color(180, 160, 130)},   {"Railing", ON_Color(90, 90, 90)},    {"Space", ON_Color(150, 190, 230)},   {"Covering", ON_Color(210, 200, 180)},
        {"Furni", ON_Color(170, 130, 90)},   {"Curtain", ON_Color(110, 160, 200)}, {"Plate", ON_Color(130, 175, 205)},   {"Member", ON_Color(120, 120, 130)},
        {"Footing", ON_Color(140, 135, 125)}, {"Pile", ON_Color(140, 135, 125)},   {"Site", ON_Color(120, 150, 100)},    {"Geographic", ON_Color(120, 150, 100)},
        {"Flow", ON_Color(90, 140, 170)},    {"Pipe", ON_Color(90, 140, 170)},     {"Duct", ON_Color(140, 160, 175)}};
    for (const auto& [word, c] : known)
        if (cls.find(word) != std::string::npos) return c;
    return ON_Color(150, 150, 150);
}

int layerUnder(Document& doc, int parent, const std::string& name, std::map<std::pair<int, std::string>, int>& known, int* made, const Layer* like = nullptr)
{
    const auto key = std::make_pair(parent, lower(name));
    if (const auto it = known.find(key); it != known.end()) return it->second;
    int at = -1;
    const auto& layers = doc.layers();
    for (size_t i = 0; i < layers.size() && at < 0; ++i)
        if (layers[i].parent == parent && lower(layers[i].name) == key.second) at = int(i);
    if (at < 0) {
        Layer l = like ? *like : Layer();
        l.name = name;
        l.parent = parent;
        at = doc.addLayer(l);
        if (at >= 0 && made) ++*made;
    }
    known[key] = at;
    return at;
}

// The box of a read piece: a polysurface of straight edges by its corners (its planes may reach past its faces).
ON_BoundingBox pieceBox(const ON_Geometry& g)
{
    ON_BoundingBox box;
    if (const auto* b = ON_Brep::Cast(&g)) {
        bool straight = true;
        for (int i = 0; i < b->m_E.Count() && straight; ++i) straight = b->m_E[i].IsLinear(1e-9);
        if (straight && b->m_V.Count() > 0) {
            for (int i = 0; i < b->m_V.Count(); ++i) box.Set(b->m_V[i].point, true);
            return box;
        }
        for (int i = 0; i < b->m_E.Count(); ++i) {
            ON_BoundingBox eb;
            if (b->m_E[i].GetTightBoundingBox(eb)) box.Union(eb);
        }
        ON_BoundingBox whole = b->BoundingBox();
        // Curved faces can bulge past their edges: the whole box where it is not far larger.
        if (!box.IsValid() || whole.Diagonal().Length() < 1.5 * box.Diagonal().Length()) box.Union(whole);
        return box;
    }
    g.GetBoundingBox(box, true);
    return box;
}

}  // namespace

bool isIfcFile(const std::string& path)
{
    return lower(std::filesystem::u8path(path).extension().string()) == ".ifc";
}

bool importIfc(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report)
{
    if (!isIfcFile(path)) {
        report = "Not an IFC (.ifc) file: " + path;
        return false;
    }
    const std::string file = std::filesystem::u8path(path).filename().string();
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        report = "There is no file " + path + ".";
        return false;
    }
    if (std::filesystem::file_size(std::filesystem::u8path(path), ec) == 0) {
        report = file + " is empty (0 bytes). Nothing was imported.";
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::string text;
    if (!readFile(path, text)) {
        report = "Nothing was imported from " + file + ": it could not be opened.";
        return false;
    }
    IfcReadResult r = readIfc(text, doc.units(), doc.absoluteTolerance());
    text.clear();
    text.shrink_to_fit();
    if (!r.ok) {
        report = "Nothing was imported from " + file + ": " + (r.why.empty() ? std::string("it could not be read") : r.why) + ".";
        return false;
    }
    auto notBroughtIn = [&]() {
        std::string s;
        for (const auto& [what, n] : r.skipped) s += (s.empty() ? " Not brought in: " : "; ") + std::to_string(n) + " x " + what;
        if (!s.empty()) s += ".";
        if (r.noBody) s += " " + count(r.noBody, "element has", "elements have") + " no body in the file (only an axis or an outline) and gave nothing.";
        if (r.failed) s += " " + count(r.failed, "element's body", "elements' bodies") + " could not be made.";
        return s;
    };
    if (r.pieces.empty()) {
        report = "Nothing was imported from " + file + " (" + r.schema + ", " + std::to_string(r.entities) + " entities): it holds no element with a body that could be brought in." + notBroughtIn();
        return false;
    }
    const bool unitless = doc.units() == ON::LengthUnitSystem::None || doc.units() == ON::LengthUnitSystem::Unset;
    const double scale = r.toUnits * (unitless ? 1.0 : unitScale(r.units, doc.units()));
    ON_Xform xf = place;
    if (scale != 1) xf = place * ON_Xform::DiagonalTransformation(scale);
    const bool moves = !xf.IsIdentity();

    std::map<std::pair<int, std::string>, int> layers;
    std::set<int> layersUsed;
    std::map<int, std::vector<ObjectId>> byProduct, byAssembly;  // (an assembly: its parts and those of the assemblies in it)
    std::map<std::string, int> classes;
    std::set<int> productsIn, spaces;
    int layersMade = 0, refused = 0, breps = 0, closed = 0, meshes = 0, coloured = 0;
    bool spaceLayerMade = false;
    ON_BoundingBox box;
    for (IfcPiece& p : r.pieces) {
        if (!p.geometry) continue;
        if (moves && !p.geometry->Transform(xf)) {
            ++refused;
            continue;
        }
        const std::string top = !p.storey.empty() ? p.storey : !p.container.empty() ? p.container : std::string("IFC");
        std::string cls = p.cls.rfind("Ifc", 0) == 0 && p.cls.size() > 3 ? p.cls.substr(3) : p.cls;
        for (const char* tail : {"StandardCase", "ElementedCase"})  // IfcWallStandardCase is a wall: on the Wall sublayer
            if (cls.size() > std::strlen(tail) && cls.compare(cls.size() - std::strlen(tail), std::string::npos, tail) == 0) cls.resize(cls.size() - std::strlen(tail));
        const bool space = p.cls == "IfcSpace";
        const int parent = layerUnder(doc, -1, top, layers, &layersMade);
        Layer like;
        like.color = classColour(cls);
        like.visible = !space;
        const int before = layersMade;
        const int layer = layerUnder(doc, parent, cls, layers, &layersMade, &like);
        if (space && layersMade > before) spaceLayerMade = true;
        const ObjectId id = doc.add(*p.geometry, layer);
        if (!id) {
            ++refused;
            continue;
        }
        layersUsed.insert(layer);
        if (!p.name.empty()) doc.setObjectName(id, p.name);
        if (p.colour != ON_Color::UnsetColor) doc.setObjectColor(id, p.colour), ++coloured;
        std::vector<std::pair<std::string, std::string>> strings;
        strings.emplace_back("ifc_class", p.cls);
        if (!p.guid.empty()) strings.emplace_back("ifc_guid", p.guid);
        if (!p.storey.empty()) {
            strings.emplace_back("ifc_storey", p.storey);
            strings.emplace_back("ifc_storey_elevation", number(p.storeyElevation * scale, 12));
        }
        if (!p.type.empty()) strings.emplace_back("ifc_type", p.type);
        if (!p.tag.empty()) strings.emplace_back("ifc_tag", p.tag);
        if (!p.material.empty()) strings.emplace_back("ifc_material", p.material);
        if (!p.layer.empty()) strings.emplace_back("ifc_layer", p.layer);
        if (p.assembly >= 0 && size_t(p.assembly) < r.assemblies.size()) {
            const IfcAssembly& a = r.assemblies[size_t(p.assembly)];
            if (!a.name.empty()) strings.emplace_back("ifc_assembly", a.name);
            if (!a.guid.empty()) strings.emplace_back("ifc_assembly_guid", a.guid);
            // An assembly in an assembly: the ids from the outermost in, so the model written again nests them as they were.
            if (a.parent >= 0) {
                std::string path = a.guid;
                for (int up = a.parent, guard = 0; up >= 0 && size_t(up) < r.assemblies.size() && guard < 30; up = r.assemblies[size_t(up)].parent, ++guard)
                    path = r.assemblies[size_t(up)].guid + "/" + path;
                strings.emplace_back("ifc_assembly_path", path);
            }
        }
        static const std::string own = "Sophicfire_UserText.";
        for (auto& [k, v] : p.properties) {
            std::string key = k.rfind(own, 0) == 0 ? k.substr(own.size()) : k;
            // Keys the program keeps for itself are not taken from a file: "dnurbs. ..." is its own bookkeeping (an object
            // carrying one would be treated as part of something that is not in this model), "ifc_ ..." is written above.
            if (key.rfind("dnurbs.", 0) == 0 || key.rfind("ifc_", 0) == 0) continue;
            strings.emplace_back(std::move(key), v);
        }
        doc.setObjectUserStrings(id, std::move(strings));
        if (const auto* b = ON_Brep::Cast(p.geometry.get())) {
            ++breps;
            closed += b->IsSolid() ? 1 : 0;
        } else {
            ++meshes;
        }
        const ON_BoundingBox pb = pieceBox(*p.geometry);
        if (pb.IsValid()) box.Union(pb);
        byProduct[p.product].push_back(id);
        for (int a = p.assembly, guard = 0; a >= 0 && size_t(a) < r.assemblies.size() && guard < 30; a = r.assemblies[size_t(a)].parent, ++guard) byAssembly[a].push_back(id);
        if (productsIn.insert(p.product).second) ++classes[p.cls];
        if (space) spaces.insert(p.product);
        ids.push_back(id);
    }
    if (ids.empty()) {
        report = "Nothing was imported from " + file + ": none of its " + std::to_string(r.pieces.size()) + " bodies is a valid object here.";
        return false;
    }
    // An element that came in as several objects: they are one group. An assembly's parts: one group (an object can be
    // in both, and in the group of the assembly its assembly is in).
    int grouped = 0;
    std::map<ObjectId, std::vector<GroupRef>> groupsOf;
    for (const auto& [product, list] : byProduct) {
        if (list.size() < 2) continue;
        const Object* first = doc.find(list[0]);
        GroupRef g{doc.newGroupId(), first ? first->name : std::string()};
        for (ObjectId id : list) groupsOf[id].push_back(g);
        ++grouped;
    }
    for (auto it = byAssembly.rbegin(); it != byAssembly.rend(); ++it) {  // an inner assembly's group before its whole's
        if (it->second.size() < 2) continue;
        GroupRef g{doc.newGroupId(), r.assemblies[size_t(it->first)].name};
        for (ObjectId id : it->second) groupsOf[id].push_back(g);
    }
    for (auto& [id, groups] : groupsOf) doc.setGroups(id, std::move(groups));
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    report = "Imported " + count(long(productsIn.size()), "element", "elements") + " from " + file + " (" + r.schema +
             (r.application.empty() ? std::string() : ", written by " + r.application) + "): " + classList(classes) + ".";
    {
        std::string as;
        if (breps) as += count(breps, "polysurface", "polysurfaces") + " (" + std::to_string(closed) + " closed)";
        if (meshes) as += (as.empty() ? "" : " and ") + count(meshes, "mesh", "meshes");
        report += " They came in as " + as + ".";
    }
    if (!r.storeys.empty()) report += " Storeys: " + storeyList(r.storeys, scale) + ".";
    // Units.
    const std::string fileUnit = r.toUnits != 1 ? "a unit of " + number(r.toUnits) + " meters" : std::string(unitWord(r.units));
    if (unitless) report += " The model has no unit: the numbers are as in the file (" + fileUnit + ").";
    else if (scale == 1) report += " The file is in " + fileUnit + ", as the model.";
    else
        report += " The file is in " + fileUnit + ", the model in " + unitWord(doc.units()) + ": every length was converted (1 " +
                  (r.toUnits != 1 ? std::string("unit") : std::string(unitSingular(r.units))) + " = " + number(scale, 9) + " " + unitWord(doc.units()) + ").";
    if (box.IsValid()) report += " Box: " + point(box.m_min) + " to " + point(box.m_max) + ".";
    report += " Layers: one for each storey with a sublayer for each class (" + count(long(layersUsed.size()), "sublayer", "sublayers") + " used, " + std::to_string(layersMade) +
              " layers new).";
    if (r.openingsCut || r.openingsFailed)
        report += " " + count(r.openingsCut, "opening was", "openings were") + " cut out of the walls and slabs they are in" +
                  (r.openingsFailed ? "; " + count(r.openingsFailed, "opening", "openings") + " could not be cut (the wall is whole there)" : "") + ".";
    if (r.clipsFailed) report += " " + count(r.clipsFailed, "body was", "bodies were") + " left whole where the file clips a part off (the cut could not be done).";
    if (!spaces.empty())
        report += " " + count(long(spaces.size()), "space (IfcSpace) is", "spaces (IfcSpace) are") + " on the Space sublayers" +
                  (spaceLayerMade ? ", which are switched off (they fill the rooms)" : "") + ".";
    if (grouped) report += " " + count(grouped, "element", "elements") + " came in as several objects, each such element a group.";
    if (!byAssembly.empty())
        report += " " + count(long(byAssembly.size()), "assembly (IfcElementAssembly) came in as its parts, a group", "assemblies (IfcElementAssembly) came in as their parts, each a group") +
                  " (a part names its assembly in the user text ifc_assembly).";
    report += " Each object keeps its class, storey, type, material and properties as user text (ifc_class, ifc_storey, Pset.Name ...).";
    if (coloured) report += " " + count(coloured, "object has", "objects have") + " the colour the file gives; the others take their sublayer's.";
    report += notBroughtIn();
    if (refused) report += " " + count(refused, "body was", "bodies were") + " not a valid object here and left out.";
    for (const auto& n : r.notes) report += " " + n;
    report += " (" + seconds(took) + ")";
    return true;
}

IfcExportResult exportIfc(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, const IfcWriteOptions& given)
{
    IfcExportResult out;
    if (!isIfcFile(path)) {
        out.report = "Not an IFC (.ifc) file name: " + path;
        return out;
    }
    IfcWriteOptions options = given;
    for (char& c : options.schema) c = char(std::toupper(static_cast<unsigned char>(c)));
    if (options.schema.empty()) options.schema = "IFC4";
    if (options.schema != "IFC4" && options.schema != "IFC2X3") {
        out.report = "IFC is written as IFC4 (the default) or IFC2X3, not \"" + given.schema + "\". Nothing was written.";
        return out;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::string file = std::filesystem::u8path(path).filename().string();
    if (options.fileName.empty()) options.fileName = file;
    if (options.name.empty()) options.name = std::filesystem::u8path(path).stem().string();
    const std::string text = writeIfc(doc, ids, options, out);
    auto leftOutText = [&]() {
        std::string s;
        for (const auto& [why, n] : out.leftOutWhy) s += " Left out: " + std::to_string(n) + " x " + why + ".";
        if (out.grids) s += " " + count(out.grids, "grid is", "grids are") + " not written.";
        if (out.missing) s += " " + count(out.missing, "id is", "ids are") + " not in the model.";
        return s;
    };
    if (out.elements == 0) {
        out.report = "Nothing to write: " + std::string(ids.empty() ? "no objects were given" : "none of the objects has a body (a surface, polysurface, mesh or SubD)") + "." +
                     leftOutText() + " Nothing was written.";
        return out;
    }
    {
        std::ofstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
        if (f) f.write(text.data(), std::streamsize(text.size()));
        f.flush();
        if (!f) {
            out.report = "The file was not written: " + path + " could not be opened for writing.";
            return out;
        }
    }
    std::error_code ec;
    out.bytes = static_cast<long long>(std::filesystem::file_size(std::filesystem::u8path(path), ec));
    if (ec) out.bytes = 0;

    // Read back from the disk and compared.
    std::string again;
    IfcReadResult back;
    if (!readFile(path, again)) back.why = "it could not be opened";
    else back = readIfc(again, doc.units(), doc.absoluteTolerance());
    out.checked = true;
    std::map<std::string, int> classesBack;
    double volumeBack = 0;
    int elementsBack = 0, assembliesBack = 0, partsBack = 0;
    if (!back.ok) {
        out.differences.push_back("the file could not be read back: " + back.why);
    } else {
        std::set<int> seen;
        ON_BoundingBox boxBack;
        for (const IfcPiece& p : back.pieces) {
            if (!p.geometry) continue;
            if (seen.insert(p.product).second) ++classesBack[p.cls], ++elementsBack;
            if (const auto* b = ON_Brep::Cast(p.geometry.get())) {
                if (b->IsSolid()) volumeBack += brepVolume(*b).value;
            } else if (const auto* m = ON_Mesh::Cast(p.geometry.get())) {
                if (m->IsClosed()) volumeBack += meshVolume(*m);
            }
            const ON_BoundingBox pb = pieceBox(*p.geometry);
            if (pb.IsValid()) boxBack.Union(pb);
        }
        // An assembly has no body: it is counted from the parts that name it.
        for (const IfcAssembly& a : back.assemblies) {
            partsBack += a.parts + (a.body && a.parent >= 0 ? 1 : 0);
            if (a.body) continue;
            ++assembliesBack, ++elementsBack, ++classesBack["IfcElementAssembly"];
        }
        if (assembliesBack != out.assemblies || partsBack != out.parts)
            out.differences.push_back(count(out.assemblies, "assembly", "assemblies") + " of " + count(out.parts, "part", "parts") + " written, " + count(assembliesBack, "assembly", "assemblies") +
                                      " of " + count(partsBack, "part", "parts") + " read back");
        if (elementsBack != out.elements) out.differences.push_back(count(out.elements, "element was", "elements were") + " written, " + std::to_string(elementsBack) + " read back");
        else if (classesBack != out.classes) out.differences.push_back("the classes read back are " + classList(classesBack) + ", not " + classList(out.classes));
        if (back.failed) out.differences.push_back(count(back.failed, "element's body", "elements' bodies") + " could not be made on reading back");
        const double size = out.box.IsValid() ? out.box.Diagonal().Length() : 0;
        if (std::abs(volumeBack - out.volume) > 1e-6 * std::abs(out.volume) + 1e-12)
            out.differences.push_back("the closed bodies' volume is " + number(out.volume, 9) + " as written and " + number(volumeBack, 9) + " read back");
        if (out.box.IsValid() && boxBack.IsValid()) {
            const double off = std::max(out.box.m_min.DistanceTo(boxBack.m_min), out.box.m_max.DistanceTo(boxBack.m_max));
            if (off > 1e-6 * size + doc.absoluteTolerance() * 0.01)
                out.differences.push_back("the box is " + point(out.box.m_min) + " to " + point(out.box.m_max) + " as written and " + point(boxBack.m_min) + " to " + point(boxBack.m_max) +
                                          " read back");
        } else if (out.box.IsValid()) {
            out.differences.push_back("nothing with a size was read back");
        }
    }
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    out.ok = true;

    const bool unitless = doc.units() == ON::LengthUnitSystem::None || doc.units() == ON::LengthUnitSystem::Unset;
    std::string& r = out.report;
    r = "Exported " + count(out.objects, "object", "objects") + " to " + file + " (" + out.schema + ", " + (unitless ? "millimeters" : unitWord(doc.units())) + ", " +
        std::to_string(out.bytes) + " bytes): " + classList(out.classes) + ", in " + count(out.storeys, "storey", "storeys") + " (" + storeyList(out.storeyList, 1) + ")" +
        (out.levels ? ", the model's levels" : "") + ".";
    {
        std::vector<std::string> how;
        if (out.exact) how.push_back(count(out.exact, "body", "bodies") + " as " + (out.exact == 1 ? "its" : "their") + " own flat faces, exactly");
        if (out.faceted)
            how.push_back(count(out.faceted, "curved body", "curved bodies") + " as triangles (" + (options.quality <= 0 ? "coarse: within 0.5%" : options.quality == 1 ? "medium: within 0.1%" : "fine: within 0.02%") +
                          " of each body's size)");
        if (out.meshes) how.push_back(count(out.meshes, "mesh", "meshes") + " as " + (out.meshes == 1 ? "it is" : "they are"));
        for (size_t i = 0; i < how.size(); ++i) r += (i ? ", " : " Written: ") + how[i];
        if (!how.empty()) r += ".";
    }
    if (out.subds) r += " " + count(out.subds, "SubD was", "SubDs were") + " written as NURBS patches cut into triangles.";
    if (out.assemblies > out.named)
        r += " " + count(out.assemblies - out.named, "block instance was written as an assembly (IfcElementAssembly), the objects of its block as its parts",
                         "block instances were written as assemblies (IfcElementAssembly), the objects of their blocks as their parts") +
             ": " + count(out.parts - out.namedParts, "part", "parts") + ".";
    if (out.sharedBodies)
        r += " " + count(out.sharedBodies, "body of a block is in the file once and used", "bodies of blocks are in the file once each and used") + " by " +
             count(out.sharedUses, "part", "parts") + ".";
    if (out.scaled)
        r += " " + count(out.scaled, "block instance is scaled, mirrored or sheared: its parts have", "block instances are scaled, mirrored or sheared: their parts have") +
             " bodies of their own.";
    if (out.named)
        r += " " + count(out.named, "assembly was written for the objects that name it", "assemblies were written for the objects that name them") + " (user text ifc_assembly): " +
             count(out.namedParts, "part", "parts") + ".";
    if (out.instances)
        r += " " + count(out.instances, "block instance that names a class of its own (user text ifc_class) was", "block instances that name a class of their own (user text ifc_class) were") +
             " written as one element each, the objects in it as its bodies.";
    if (out.unrecovered) r += " " + count(out.unrecovered, "curved body's triangles do", "curved bodies' triangles do") + " not close everywhere.";
    for (const auto& [what, n] : out.otherClass) r += " " + std::to_string(n) + " x " + what + " (" + out.schema + " has no such class, or this version does not write it; the class asked for is the element's object type).";
    for (const auto& n : out.notes) r += " " + n;
    r += leftOutText();
    if (out.differences.empty()) {
        r += " Read back: " + count(elementsBack, "element", "elements") + " of the same classes";
        if (out.volume != 0) r += ", closed volume " + number(volumeBack, 9) + " (written: " + number(out.volume, 9) + ")";
        r += ", the same box: it matches.";
    } else {
        r += " Read back, it differs:";
        for (size_t i = 0; i < out.differences.size(); ++i) r += (i ? "; " : " ") + out.differences[i];
        r += ".";
    }
    r += " (" + seconds(out.seconds) + ")";
    return out;
}

}  // namespace dn
