// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// STEP and IGES files (CadExchange.h; docs/commands/step_iges.md).
#include "core/CadExchange.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>

#include "core/BoundingBox.h"
#include "core/Import.h"
#include "core/LayerNames.h"
#include "core/Measure.h"
#include "core/SubD.h"

namespace dn {

namespace {

CadReader& theReader()
{
    static CadReader r;
    return r;
}
CadWriter& theWriter()
{
    static CadWriter w;
    return w;
}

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

const char* unitWord(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Microns: return "microns";
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Kilometers: return "kilometers";
    case ON::LengthUnitSystem::Microinches: return "microinches";
    case ON::LengthUnitSystem::Mils: return "mils";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    case ON::LengthUnitSystem::Miles: return "miles";
    default: return "no unit";
    }
}

const char* kindWord(bool iges) { return iges ? "IGES" : "STEP"; }

const char* unitSingular(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Microns: return "micron";
    case ON::LengthUnitSystem::Millimeters: return "millimeter";
    case ON::LengthUnitSystem::Centimeters: return "centimeter";
    case ON::LengthUnitSystem::Meters: return "meter";
    case ON::LengthUnitSystem::Kilometers: return "kilometer";
    case ON::LengthUnitSystem::Microinches: return "microinch";
    case ON::LengthUnitSystem::Mils: return "mil";
    case ON::LengthUnitSystem::Inches: return "inch";
    case ON::LengthUnitSystem::Feet: return "foot";
    case ON::LengthUnitSystem::Miles: return "mile";
    default: return "unit";
    }
}

// The unit a file names, in the spellings STEP and IGES files use (lower case); None: not one known here.
ON::LengthUnitSystem unitOfName(const std::string& name)
{
    static const std::pair<const char*, ON::LengthUnitSystem> known[] = {
        {"mm", ON::LengthUnitSystem::Millimeters},      {"millimetre", ON::LengthUnitSystem::Millimeters}, {"millimeter", ON::LengthUnitSystem::Millimeters},
        {"cm", ON::LengthUnitSystem::Centimeters},      {"centimetre", ON::LengthUnitSystem::Centimeters}, {"centimeter", ON::LengthUnitSystem::Centimeters},
        {"m", ON::LengthUnitSystem::Meters},            {"metre", ON::LengthUnitSystem::Meters},           {"meter", ON::LengthUnitSystem::Meters},
        {"km", ON::LengthUnitSystem::Kilometers},       {"kilometre", ON::LengthUnitSystem::Kilometers},   {"kilometer", ON::LengthUnitSystem::Kilometers},
        {"um", ON::LengthUnitSystem::Microns},          {"micrometre", ON::LengthUnitSystem::Microns},     {"micrometer", ON::LengthUnitSystem::Microns},
        {"in", ON::LengthUnitSystem::Inches},           {"inch", ON::LengthUnitSystem::Inches},            {"inches", ON::LengthUnitSystem::Inches},
        {"ft", ON::LengthUnitSystem::Feet},             {"foot", ON::LengthUnitSystem::Feet},              {"feet", ON::LengthUnitSystem::Feet},
        {"mi", ON::LengthUnitSystem::Miles},            {"mile", ON::LengthUnitSystem::Miles},             {"mil", ON::LengthUnitSystem::Mils},
        {"uin", ON::LengthUnitSystem::Microinches},     {"microinch", ON::LengthUnitSystem::Microinches}};
    for (const auto& [word, unit] : known)
        if (name == word) return unit;
    return ON::LengthUnitSystem::None;
}

std::string seconds(double s) { return number(s < 10 ? std::round(s * 100) / 100 : std::round(s * 10) / 10, 4) + " s"; }

// The top-level layer of this name (any case), made when there is none.
int layerNamed(Document& doc, const std::string& name, std::map<std::string, int>& known, int* made)
{
    const std::string key = lower(name);
    if (const auto it = known.find(key); it != known.end()) return it->second;
    int at = -1;
    const auto& layers = doc.layers();
    for (size_t i = 0; i < layers.size() && at < 0; ++i)
        if (layers[i].parent < 0 && lower(layers[i].name) == key) at = int(i);
    if (at < 0) {
        Layer l;
        l.name = name;
        at = doc.addLayer(l);
        if (at >= 0 && made) ++*made;
    }
    known[key] = at;
    return at;
}

// What an object is written as: owned geometry (a brep made of a surface, an extrusion or a SubD; a block's members in
// place) or the object's own.
struct Gathered {
    std::vector<CadWriteItem> items;
    std::vector<std::unique_ptr<ON_Geometry>> owned;
    std::vector<int> objectOf;  // items[i] comes from ids[objectOf[i]]
    std::map<std::string, int> leftOut;  // why -> how many objects
    int subds = 0, instances = 0;
};

void gather(const Document& doc, const ON_Geometry& g, const ON_Xform* xf, const CadWriteItem& as, int object, Gathered& out, int depth)
{
    auto put = [&](const ON_Geometry* own, std::unique_ptr<ON_Geometry> made) {
        CadWriteItem it = as;
        if (xf) {
            if (!made) made.reset(own->Duplicate());
            if (!made || !made->Transform(*xf)) {
                ++out.leftOut["could not be put in its block instance's place"];
                return;
            }
        }
        it.geometry = made ? made.get() : own;
        if (made) out.owned.push_back(std::move(made));
        out.items.push_back(it);
        out.objectOf.push_back(object);
    };
    if (const auto* ref = ON_InstanceRef::Cast(&g)) {
        const BlockDefinition* b = doc.block(ref->m_instance_definition_uuid);
        if (!b || depth > 16) {
            ++out.leftOut[b ? "a block nested too deep" : "an instance of a block that is not in the model"];
            return;
        }
        if (depth == 0) ++out.instances;
        const ON_Xform here = xf ? *xf * ref->m_xform : ref->m_xform;
        for (const BlockMember& m : b->members) {
            if (!m.object.geometry) continue;
            CadWriteItem member = as;
            if (!m.object.name.empty()) member.name = as.name.empty() ? m.object.name : as.name + " / " + m.object.name;
            if (!m.colorByParent) {
                const ON_Color c = doc.displayColor(m.object);
                if (c != ON_Color::UnsetColor) member.colour = c;
            }
            gather(doc, *m.object.geometry, &here, member, object, out, depth + 1);
        }
        return;
    }
    if (ON_Brep::Cast(&g) || ON_Curve::Cast(&g) || ON_Point::Cast(&g)) return put(&g, nullptr);
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Geometry> b(e->BrepForm());
        if (b) return put(nullptr, std::move(b));
        ++out.leftOut["an extrusion that has no polysurface form"];
        return;
    }
    if (const auto* s = ON_Surface::Cast(&g)) {
        std::unique_ptr<ON_Geometry> b(s->BrepForm());
        if (b) return put(nullptr, std::move(b));
        ++out.leftOut["a surface that has no polysurface form"];
        return;
    }
    if (const auto* sd = ON_SubD::Cast(&g)) {
        std::string why;
        std::unique_ptr<ON_Geometry> b = subdToBrep(*sd, doc.absoluteTolerance(), nullptr, &why);
        if (b) {
            ++out.subds;
            return put(nullptr, std::move(b));
        }
        ++out.leftOut["a SubD that could not be made NURBS patches (" + (why.empty() ? std::string("no reason given") : why) + ")"];
        return;
    }
    if (ON_Mesh::Cast(&g)) {
        ++out.leftOut["a mesh (these files carry surfaces: Export it as .obj, .stl or .glb)"];
        return;
    }
    if (ON_PointCloud::Cast(&g)) {
        ++out.leftOut["a point cloud"];
        return;
    }
    ++out.leftOut["not a surface, polysurface, curve or point (text, dimensions, lights and the like are not written)"];
}

// A box from points on the thing itself: along every edge and curve (32 a span where it bends), and a 12 x 12 grid on
// every face that is not flat, within the part of its surface the trims reach. Fast; on bent edges and faces it can
// miss the true extreme by about a thousandth of the bend's radius, and a face cut slantwise can be counted a little
// too large. (The box of the control points will not do: a plane read from a file reaches past its face.)
ON_BoundingBox quickBox(const ON_Geometry& g)
{
    ON_BoundingBox box;
    auto along = [&](const ON_Curve& c) {
        const ON_Interval dom = c.Domain();
        const int spans = std::max(1, c.SpanCount());
        std::vector<double> k(size_t(spans + 1));
        if (!c.GetSpanVector(k.data())) k = {dom.Min(), dom.Max()};
        const int per = c.Degree() <= 1 ? 1 : std::clamp(4096 / spans, 2, 32);
        for (size_t s = 0; s + 1 < k.size(); ++s)
            for (int i = 0; i <= per; ++i) box.Set(c.PointAt(k[s] + (k[s + 1] - k[s]) * i / per), true);
    };
    if (const auto* p = ON_Point::Cast(&g)) box.Set(p->point, true);
    else if (const auto* c = ON_Curve::Cast(&g)) along(*c);
    else if (const auto* b = ON_Brep::Cast(&g)) {
        for (int i = 0; i < b->m_E.Count(); ++i) along(b->m_E[i]);
        for (int i = 0; i < b->m_F.Count(); ++i) {
            const ON_BrepFace& f = b->m_F[i];
            const ON_Surface* s = f.SurfaceOf();
            if (!s || s->IsPlanar(nullptr, 1e-9)) continue;
            ON_Interval u = s->Domain(0), v = s->Domain(1);
            if (const ON_BrepLoop* outer = f.OuterLoop(); outer && outer->m_pbox.IsValid()) {
                u.Intersection(ON_Interval(outer->m_pbox.m_min.x, outer->m_pbox.m_max.x));
                v.Intersection(ON_Interval(outer->m_pbox.m_min.y, outer->m_pbox.m_max.y));
                if (!u.IsIncreasing()) u = s->Domain(0);
                if (!v.IsIncreasing()) v = s->Domain(1);
            }
            for (int a = 0; a <= 12; ++a)
                for (int c = 0; c <= 12; ++c) box.Set(s->PointAt(u.ParameterAt(a / 12.0), v.ParameterAt(c / 12.0)), true);
        }
    } else
        g.GetBoundingBox(box, true);
    return box;
}

struct Tally {
    int closed = 0, open = 0, curves = 0, points = 0;
    long faces = 0;
    ON_BoundingBox box;
    std::set<std::string> names;
    std::vector<const ON_Geometry*> things;  // for the box, measured at the end (boxOf)
};

void tally(const ON_Geometry& g, const std::string& name, Tally& t)
{
    if (const auto* b = ON_Brep::Cast(&g)) {
        ++(b->IsSolid() ? t.closed : t.open);
        t.faces += b->m_F.Count();
    } else if (ON_Curve::Cast(&g))
        ++t.curves;
    else if (ON_Point::Cast(&g))
        ++t.points;
    t.things.push_back(&g);
    if (!name.empty()) t.names.insert(name);
}

// Up to this many faces the box is the exact one (the extremes of the trimmed faces themselves, some 3 ms a face, so at most 0.6 s);
// past it the fast one.
constexpr long kExactBoxFaces = 200;

void boxOf(Tally& t, bool exact)
{
    t.box = ON_BoundingBox();
    for (const ON_Geometry* g : t.things) {
        const ON_BoundingBox bb = exact ? tightBoxIn({g}, ON_Plane::World_xy) : quickBox(*g);
        if (bb.IsValid()) t.box.Union(bb);
    }
}

std::string kinds(const Tally& t)
{
    std::vector<std::string> parts;
    if (t.closed) parts.push_back(count(t.closed, "closed polysurface", "closed polysurfaces"));
    if (t.open) parts.push_back(count(t.open, "open polysurface or surface", "open polysurfaces or surfaces"));
    if (t.curves) parts.push_back(count(t.curves, "curve", "curves"));
    if (t.points) parts.push_back(count(t.points, "point", "points"));
    std::string s;
    for (size_t i = 0; i < parts.size(); ++i) s += (i ? ", " : "") + parts[i];
    return s.empty() ? "nothing" : s;
}

}  // namespace

void setCadExchange(CadReader reader, CadWriter writer)
{
    theReader() = std::move(reader);
    theWriter() = std::move(writer);
}

bool cadExchangeAvailable() { return bool(theReader()) && bool(theWriter()); }

bool isCadFile(const std::string& path, bool* iges)
{
    const std::string ext = lower(std::filesystem::u8path(path).extension().string());
    const bool step = ext == ".step" || ext == ".stp", ig = ext == ".igs" || ext == ".iges";
    if (iges) *iges = ig;
    return step || ig;
}

bool importCad(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report, const CadReadOptions& options)
{
    bool iges = false;
    if (!isCadFile(path, &iges)) {
        report = "Not a STEP (.step, .stp) or IGES (.igs, .iges) file: " + path;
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
    if (!theReader()) {
        report = std::string("Reading ") + kindWord(iges) + " files needs OCCT's STEP and IGES libraries, which this build of Sophicfire does not have. Nothing was imported.";
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    CadReadResult r = theReader()(path, iges, options);
    if (!r.ok) {
        report = "Nothing was imported from " + file + ": " + (r.why.empty() ? std::string("it could not be read") : r.why) + ".";
        return false;
    }
    if (r.pieces.empty()) {
        report = "Nothing was imported from " + file + ": it holds no solids, surfaces, curves or points that could be brought in.";
        for (const auto& n : r.notes) report += " " + n;
        return false;
    }
    const double scale = unitScale(r.units, doc.units());
    ON_Xform xf = place;
    if (scale != 1) xf = place * ON_Xform::DiagonalTransformation(scale);
    const bool moves = !xf.IsIdentity();

    Tally t;
    std::map<std::string, int> layers;
    std::set<std::string> layerNames;
    int layersMade = 0, coloured = 0, named = 0, refused = 0;
    for (CadPiece& p : r.pieces) {
        if (!p.geometry) continue;
        if (moves && !p.geometry->Transform(xf)) {
            ++refused;
            continue;
        }
        int layer = -1;
        if (!p.layer.empty()) {
            layer = layerNamed(doc, p.layer, layers, &layersMade);
            layerNames.insert(lower(p.layer));
        }
        const ObjectId id = doc.add(*p.geometry, layer);
        if (!id) {
            ++refused;
            continue;
        }
        if (!p.name.empty()) doc.setObjectName(id, p.name), ++named;
        if (p.colour != ON_Color::UnsetColor) doc.setObjectColor(id, p.colour), ++coloured;
        tally(*p.geometry, {}, t);
        ids.push_back(id);
    }
    if (ids.empty()) {
        report = "Nothing was imported from " + file + ": none of its " + std::to_string(r.pieces.size()) + " pieces is a valid object here.";
        return false;
    }
    const bool exactBox = t.faces <= kExactBoxFaces;
    boxOf(t, exactBox);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    report = "Imported " + count(long(ids.size()), "object", "objects") + " from " + file + " (" + (r.format.empty() ? kindWord(iges) : r.format) + "): " + kinds(t) + ".";
    // Units: what the file says, and what was done about it.
    const std::string fileUnit = r.fileUnits.empty() ? std::string() : lower(r.fileUnits);
    if (doc.units() == ON::LengthUnitSystem::None || doc.units() == ON::LengthUnitSystem::Unset)
        report += " The model has no unit: the numbers are in millimeters" + (fileUnit.empty() ? std::string() : " (the file is in " + fileUnit + ")") + ".";
    else if (fileUnit.empty())
        report += std::string(" The file names no unit: read as millimeters") + (scale != 1 ? ", scaled by " + number(scale) + " into the model's " + unitWord(doc.units()) : "") + ".";
    else {
        const ON::LengthUnitSystem fu = unitOfName(fileUnit);
        if (fu == doc.units()) report += std::string(" The file is in ") + unitWord(fu) + ", as the model.";
        else if (fu != ON::LengthUnitSystem::None)
            report += std::string(" The file is in ") + unitWord(fu) + ", the model in " + unitWord(doc.units()) + ": every length was converted (1 " + unitSingular(fu) + " = " +
                      number(unitScale(fu, doc.units()), 9) + " " + unitWord(doc.units()) + ").";
        else
            report += " The file's unit is \"" + r.fileUnits + "\"; its lengths were converted to the model's " + unitWord(doc.units()) + ".";
    }
    if (t.box.IsValid()) report += std::string(" Box: ") + (exactBox ? "" : "about ") + point(t.box.m_min) + " to " + point(t.box.m_max) + ".";
    {
        std::vector<std::string> kept;
        if (named) kept.push_back(count(named, "name", "names"));
        if (coloured) kept.push_back(count(coloured, "colour", "colours"));
        if (!layerNames.empty())
            kept.push_back(count(long(layerNames.size()), "layer", "layers") + (layersMade ? " (" + std::to_string(layersMade) + " new)" : ""));
        if (!kept.empty()) {
            report += " From the file:";
            for (size_t i = 0; i < kept.size(); ++i) report += (i ? ", " : " ") + kept[i];
            report += ".";
        }
    }
    if (r.sewnFaces) report += " " + count(r.sewnFaces, "loose face was", "loose faces were") + " joined along their edges.";
    if (r.splitShapes)
        report += " " + count(r.splitShapes, "solid or shell", "solids or shells") + " could not be brought in whole and came in face by face (Join puts them together).";
    if (r.facesLost) report += " " + count(r.facesLost, "face", "faces") + " could not be brought in.";
    if (refused) report += " " + count(refused, "piece was", "pieces were") + " not a valid object here and left out.";
    for (const auto& n : r.notes) report += " " + n;
    report += " (" + seconds(took) + ")";
    return true;
}

CadExportResult exportCad(const Document& doc, const std::vector<ObjectId>& ids, const std::string& path, const std::string& schema)
{
    CadExportResult out;
    bool iges = false;
    if (!isCadFile(path, &iges)) {
        out.report = "Not a STEP (.step, .stp) or IGES (.igs, .iges) file name: " + path;
        return out;
    }
    if (!theWriter() || !theReader()) {
        out.report = std::string("Writing ") + kindWord(iges) + " files needs OCCT's STEP and IGES libraries, which this build of Sophicfire does not have. Nothing was written.";
        return out;
    }
    std::string want = schema;
    for (char& c : want) c = char(std::toupper(static_cast<unsigned char>(c)));
    if (!iges && want != "AP214" && want != "AP242" && want != "AP203") {
        out.report = "STEP is written as AP214 (the default), AP242 or AP203, not \"" + schema + "\". Nothing was written.";
        return out;
    }
    const auto t0 = std::chrono::steady_clock::now();
    Gathered g;
    std::set<int> objects;
    int missing = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        const Object* o = doc.find(ids[i]);
        if (!o || !o->geometry) {
            ++missing;
            continue;
        }
        CadWriteItem as;
        as.name = o->name;
        as.layer = layerFullName(doc, o->layer);
        as.colour = doc.displayColor(*o);
        const size_t before = g.items.size();
        gather(doc, *o->geometry, nullptr, as, int(i), g, 0);
        if (g.items.size() > before) objects.insert(int(i));
    }
    auto leftOutText = [&]() {
        std::string s;
        for (const auto& [why, n] : g.leftOut) s += " Left out: " + std::to_string(n) + " x " + why + ".";
        return s;
    };
    for (const auto& [why, n] : g.leftOut) out.leftOut += n;
    // IGES is plain ASCII: a name with other characters (Chinese, accents) would come out as other characters, so it is
    // not written at all, and said.
    int namesDropped = 0, pointNames = 0;
    bool layersNamed = false;
    if (iges)
        for (CadWriteItem& it : g.items) {
            if (std::any_of(it.name.begin(), it.name.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) it.name.clear(), ++namesDropped;
            // OCCT's IGES writer gives a point no name (measured: curves and surfaces keep theirs).
            if (!it.name.empty() && ON_Point::Cast(it.geometry)) it.name.clear(), ++pointNames;
            layersNamed = layersNamed || !it.layer.empty();
        }
    if (g.items.empty()) {
        out.report = "Nothing to write: " + std::string(ids.empty() ? "no objects were given" : "none of the objects is a surface, polysurface, curve or point") + "." +
                     leftOutText() + " Nothing was written.";
        return out;
    }
    CadWriteOptions wo;
    wo.units = doc.units();
    wo.schema = want;
    const CadWriteResult w = theWriter()(path, iges, g.items, wo);
    if (!w.ok) {
        out.report = "The file was not written: " + (w.why.empty() ? std::string("the writer gave no reason") : w.why) + ".";
        return out;
    }
    std::set<int> failedItems;
    std::map<std::string, int> failedWhy;
    for (const auto& [i, why] : w.failed) failedItems.insert(i), ++failedWhy[why];
    Tally wrote;
    std::set<int> objectsWritten;
    double volume = 0;
    bool volumes = true;
    long facesInClosed = 0;
    for (size_t i = 0; i < g.items.size(); ++i)
        if (!failedItems.count(int(i))) {
            tally(*g.items[i].geometry, g.items[i].name, wrote);
            objectsWritten.insert(g.objectOf[i]);
            if (const auto* b = ON_Brep::Cast(g.items[i].geometry); b && b->IsSolid()) facesInClosed += b->m_F.Count();
        }
    out.objects = int(objectsWritten.size());
    out.closed = wrote.closed, out.open = wrote.open, out.curves = wrote.curves, out.points = wrote.points;
    std::error_code ec;
    out.bytes = static_cast<long long>(std::filesystem::file_size(std::filesystem::u8path(path), ec));
    if (ec) out.bytes = 0;

    // Read back and compared.
    const ON::LengthUnitSystem fileUnit = w.scaledTo != ON::LengthUnitSystem::None ? w.scaledTo : doc.units();
    CadReadResult back = theReader()(path, iges, {});
    out.checked = true;
    Tally read;
    double volumeBack = 0;
    if (!back.ok)
        out.differences.push_back("the file could not be read back: " + back.why);
    else {
        const double s = unitScale(back.units, doc.units());
        volumes = facesInClosed <= 20000;
        for (CadPiece& p : back.pieces) {
            if (!p.geometry) continue;
            if (s != 1) p.geometry->Transform(ON_Xform::DiagonalTransformation(s));
            tally(*p.geometry, p.name, read);
            if (volumes)
                if (const auto* b = ON_Brep::Cast(p.geometry.get()); b && b->IsSolid()) volumeBack += brepVolume(*b).value;
        }
        if (volumes)
            for (size_t i = 0; i < g.items.size(); ++i)
                if (!failedItems.count(int(i)))
                    if (const auto* b = ON_Brep::Cast(g.items[i].geometry); b && b->IsSolid()) volume += brepVolume(*b).value;
        if (read.closed != wrote.closed)
            out.differences.push_back(count(wrote.closed, "closed polysurface was", "closed polysurfaces were") + " written, " + std::to_string(read.closed) + " read back closed");
        // Open pieces may come back joined (loose faces are sewn) or apart: only said when every one is gone.
        if (wrote.open && !read.open && read.closed == wrote.closed) out.differences.push_back("the open polysurfaces and surfaces written were not read back");
        if (read.curves != wrote.curves) out.differences.push_back(count(wrote.curves, "curve was", "curves were") + " written, " + std::to_string(read.curves) + " read back");
        if (read.points != wrote.points) out.differences.push_back(count(wrote.points, "point was", "points were") + " written, " + std::to_string(read.points) + " read back");
        if (volumes && wrote.closed && read.closed == wrote.closed && std::abs(volumeBack - volume) > 1e-6 * std::abs(volume))
            out.differences.push_back("the closed polysurfaces' volume is " + number(volume, 9) + " in the model and " + number(volumeBack, 9) + " read back");
        // The box: exact and to a millionth of the size on models of up to 200 faces; on larger ones the fast box,
        // to five thousandths (it is there to catch a wrong unit or a piece out of place, which are far larger).
        const bool exactBox = wrote.faces <= kExactBoxFaces;
        boxOf(wrote, exactBox);
        boxOf(read, exactBox);
        if (wrote.box.IsValid() && read.box.IsValid()) {
            const double size = wrote.box.Diagonal().Length();
            const double off = std::max(wrote.box.m_min.DistanceTo(read.box.m_min), wrote.box.m_max.DistanceTo(read.box.m_max));
            if (off > (exactBox ? 1e-6 : 5e-3) * size + 1e-9)
                out.differences.push_back("the box is " + point(wrote.box.m_min) + " to " + point(wrote.box.m_max) + " in the model and " + point(read.box.m_min) + " to " +
                                          point(read.box.m_max) + " read back");
        } else if (wrote.box.IsValid())
            out.differences.push_back("nothing with a size was read back");
        int namesLost = 0;
        for (const auto& n : wrote.names) namesLost += read.names.count(n) ? 0 : 1;
        if (namesLost) out.differences.push_back(count(namesLost, "name", "names") + " of " + std::to_string(wrote.names.size()) + " did not come back");
    }
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    out.ok = true;

    const std::string file = std::filesystem::u8path(path).filename().string();
    std::string& r = out.report;
    r = "Exported " + count(out.objects, "object", "objects") + " to " + file + " (" + (w.format.empty() ? kindWord(iges) : w.format) + ", " + unitWord(fileUnit) + ", " +
        std::to_string(out.bytes) + " bytes): " + kinds(wrote) + ".";
    if (w.scaledTo != ON::LengthUnitSystem::None)
        r += std::string(" These files cannot name the model's unit (") + unitWord(doc.units()) + "): the sizes were written in " + unitWord(w.scaledTo) + ".";
    if (g.subds) r += " " + count(g.subds, "SubD was", "SubDs were") + " written as NURBS patches.";
    if (g.instances) r += " " + count(g.instances, "block instance was", "block instances were") + " written as the objects in it, in place.";
    if (namesDropped) r += " " + count(namesDropped, "name was", "names were") + " not written: IGES holds plain ASCII letters only (STEP keeps any name).";
    if (pointNames) r += " " + count(pointNames, "point's name was", "points' names were") + " not written: points in IGES carry no name here.";
    if (layersNamed) r += " IGES has numbered levels, not layer names: the objects of one layer stay together under a number.";
    r += leftOutText();
    for (const auto& [why, n] : failedWhy) r += " Not written: " + std::to_string(n) + " x " + why + ".";
    if (missing) r += " " + count(missing, "id is", "ids are") + " not in the model.";
    if (out.differences.empty()) {
        r += " Read back: " + kinds(read);
        if (volumes && wrote.closed) r += ", volume " + number(volumeBack, 9) + " (the model's: " + number(volume, 9) + ")";
        r += ", the same box: it matches.";
        if (!volumes && wrote.closed) r += " (The volume was not compared: more than 20000 faces.)";
    } else {
        r += " Read back, it differs:";
        for (size_t i = 0; i < out.differences.size(); ++i) r += (i ? "; " : " ") + out.differences[i];
        r += ".";
    }
    r += " (" + seconds(out.seconds) + ")";
    return out;
}

}  // namespace dn
