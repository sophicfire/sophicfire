// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card IFC (docs/commands/ifc.md): the model written as an IFC file. A project, a site, a building and its storeys
// (the model's levels), then each object as an element of its class (a building object as a wall, a slab, a door ...;
// an object that says its class in the user text ifc_class as that; the rest as building element proxies) with its
// body, name, colour, layer, material and properties. A block instance is an assembly (IfcElementAssembly) with no body
// of its own, the objects of its block the elements that are its parts. A body whose faces are all flat with straight edges is written
// as its polygons, exactly; a curved one as triangles within the precision asked for; a mesh as it is.
// Written from the IFC schema's public description (buildingSMART); no other program's code was looked at.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

#include "core/IfcExchange.h"
#include "core/IfcFile.h"
#include "core/Import.h"
#include "core/LayerNames.h"
#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/arch/ArchIntent.h"
#include "core/arch/ArchObject.h"
#include "core/nodes/Attributes.h"

namespace dn {

namespace {

using Loop = std::vector<int>;

// One body of an element: points and faces (each a list of loops, the outline first; a triangle is one loop of three).
struct Body {
    bool polygons = false;  // the polysurface's own flat faces (else triangles)
    bool fromMesh = false;
    bool apart = false;     // several closed solids that may touch: points at one place are one only within each
    bool closed = false;
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<Loop>> faces;
    ON_Color colour = ON_Color::UnsetColor;
};

// The polysurface's faces as polygons; false when a face is not flat or an edge not straight.
bool polygonBody(const ON_Brep& b, double tol, Body& out)
{
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (!b.m_E[i].IsLinear(tol)) return false;
    const bool solid = b.IsSolid();
    const bool inward = solid && b.SolidOrientation() < 0;
    std::vector<int> at(size_t(b.m_V.Count()), -1);
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s || !s->IsPlanar(nullptr, tol)) return false;
        std::vector<Loop> loops;
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* l = f.Loop(li);
            if (!l || (l->m_type != ON_BrepLoop::outer && l->m_type != ON_BrepLoop::inner)) return false;
            Loop loop;
            for (int ti = 0; ti < l->TrimCount(); ++ti) {
                const ON_BrepTrim* t = l->Trim(ti);
                if (!t || t->m_ei < 0 || t->m_vi[0] < 0) return false;
                const size_t vi = size_t(t->m_vi[0]);
                if (at[vi] < 0) at[vi] = int(out.pts.size()), out.pts.push_back(b.m_V[int(vi)].point);
                if (loop.empty() || loop.back() != at[vi]) loop.push_back(at[vi]);
            }
            if (loop.size() > 1 && loop.front() == loop.back()) loop.pop_back();
            if (loop.size() < 3) return false;
            if (f.m_bRev != inward) std::reverse(loop.begin(), loop.end());
            if (l->m_type == ON_BrepLoop::outer) loops.insert(loops.begin(), std::move(loop));
            else loops.push_back(std::move(loop));
        }
        if (loops.empty()) return false;
        out.faces.push_back(std::move(loops));
    }
    out.polygons = true;
    out.closed = solid;
    return !out.faces.empty();
}

// A closed body of several shells (a door's frame and its leaf) as one body a shell: faces that share a point belong
// together.
std::vector<Body> shells(Body&& whole)
{
    std::vector<int> group(whole.pts.size());
    for (size_t i = 0; i < group.size(); ++i) group[i] = int(i);
    auto root = [&](int i) {
        while (group[size_t(i)] != i) i = group[size_t(i)] = group[size_t(group[size_t(i)])];
        return i;
    };
    for (const auto& f : whole.faces)
        for (const Loop& l : f)
            for (int i : l) group[size_t(root(i))] = root(f[0][0]);
    std::map<int, size_t> at;
    std::vector<Body> out;
    std::vector<int> ix(whole.pts.size(), -1);  // a point is in one shell only
    for (auto& f : whole.faces) {
        const int r = root(f[0][0]);
        auto it = at.find(r);
        if (it == at.end()) {
            it = at.emplace(r, out.size()).first;
            out.emplace_back();
            out.back().polygons = whole.polygons, out.back().closed = whole.closed, out.back().colour = whole.colour, out.back().fromMesh = whole.fromMesh;
        }
        Body& b = out[it->second];
        for (Loop& l : f)
            for (int& i : l) {
                if (ix[size_t(i)] < 0) ix[size_t(i)] = int(b.pts.size()), b.pts.push_back(whole.pts[size_t(i)]);
                i = ix[size_t(i)];
            }
        b.faces.push_back(std::move(f));
    }
    return out;
}

struct PointHash {
    size_t operator()(const std::array<double, 3>& p) const
    {
        size_t h = 1469598103934665603ull;
        for (double v : p) {
            unsigned long long bits = 0;
            if (v == 0) v = 0;  // -0 as 0
            std::memcpy(&bits, &v, sizeof bits);
            h = (h ^ bits) * 1099511628211ull;
        }
        return h;
    }
};

// Every side of every triangle is used once each way: a closed surface with its faces turned one way.
bool closedTriangles(const Body& b)
{
    std::unordered_map<unsigned long long, int> sides;
    sides.reserve(b.faces.size() * 3);
    auto key = [](int a, int c) { return (static_cast<unsigned long long>(static_cast<unsigned>(a)) << 32) | static_cast<unsigned>(c); };
    for (const auto& f : b.faces)
        for (const Loop& l : f)
            for (size_t i = 0; i < l.size(); ++i) ++sides[key(l[i], l[(i + 1) % l.size()])];
    if (sides.empty()) return false;
    for (const auto& [k, n] : sides) {
        if (n != 1) return false;
        const auto back = sides.find(key(int(k & 0xffffffffu), int(k >> 32)));
        if (back == sides.end() || back->second != 1) return false;
    }
    return true;
}

// The mesh's faces as triangles, points at one place made one. `apart`: only within each piece of the mesh (faces that
// share a vertex), so that solids that touch in one mesh, the members of a frame, stay solids of their own.
void triangleBody(const ON_Mesh& m, Body& out, bool apart = false)
{
    std::vector<int> piece(apart ? size_t(m.m_V.Count()) : 0);
    for (size_t i = 0; i < piece.size(); ++i) piece[i] = int(i);
    auto root = [&](int i) {
        while (piece[size_t(i)] != i) i = piece[size_t(i)] = piece[size_t(piece[size_t(i)])];
        return i;
    };
    if (apart)
        for (int i = 0; i < m.m_F.Count(); ++i) {
            const ON_MeshFace& f = m.m_F[i];
            if (!f.IsValid(m.m_V.Count())) continue;
            for (int k = 1; k < 4; ++k) piece[size_t(root(f.vi[k]))] = root(f.vi[0]);
        }
    const bool dbl = m.HasDoublePrecisionVertices();
    std::map<int, std::unordered_map<std::array<double, 3>, int, PointHash>> places;  // a piece -> its points
    std::vector<int> index(size_t(m.m_V.Count()), -1);
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p = dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
        const auto [it, fresh] = places[apart ? root(i) : 0].emplace(std::array<double, 3>{p.x, p.y, p.z}, int(out.pts.size()));
        if (fresh) out.pts.push_back(p);
        index[size_t(i)] = it->second;
    }
    auto tri = [&](int a, int b, int c) {
        if (a < 0 || b < 0 || c < 0 || a >= m.m_V.Count() || b >= m.m_V.Count() || c >= m.m_V.Count()) return;
        const int x = index[size_t(a)], y = index[size_t(b)], z = index[size_t(c)];
        if (x == y || y == z || x == z) return;
        out.faces.push_back({Loop{x, y, z}});
    };
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        tri(f.vi[0], f.vi[1], f.vi[2]);
        if (f.vi[3] != f.vi[2]) tri(f.vi[0], f.vi[2], f.vi[3]);
    }
    out.closed = closedTriangles(out);
}

// The volume inside a closed body, from its faces (each loop as a fan; a hole's loop runs the other way and takes away).
double volumeOf(const Body& b)
{
    if (!b.closed || b.pts.empty()) return 0;
    const ON_3dPoint c = b.pts[0];
    double v = 0;
    for (const auto& f : b.faces)
        for (const Loop& l : f)
            for (size_t i = 1; i + 1 < l.size(); ++i)
                v += ON_TripleProduct(b.pts[size_t(l[0])] - c, b.pts[size_t(l[i])] - c, b.pts[size_t(l[i + 1])] - c);
    return v / 6;
}

struct Gathered {
    std::vector<Body> bodies;
    std::map<std::string, int> leftOut;  // why -> how many
    int subds = 0, instances = 0, exact = 0, faceted = 0, meshes = 0, unrecovered = 0;
};

// The colour an element is written with: the object's own, else its layer's; none when that is black, the colour of a
// layer nobody gave a colour (a BIM program then shows the element in its class's usual colour, not as a black block).
ON_Color colourToWrite(const Document& doc, const Object& o)
{
    const ON_Color c = doc.displayColor(o);
    if (o.color == ON_Color::UnsetColor && (c.Red() | c.Green() | c.Blue()) == 0) return ON_Color::UnsetColor;
    return c;
}

void gather(const Document& doc, const ON_Geometry& g, const ON_Xform* xf, ON_Color colour, int quality, Gathered& out, int depth)
{
    auto brep = [&](const ON_Brep& given) {
        std::unique_ptr<ON_Brep> moved;
        if (xf) {
            moved = std::make_unique<ON_Brep>(given);
            if (!moved->Transform(*xf)) {
                ++out.leftOut["could not be put in its block instance's place"];
                return;
            }
            if (xf->Determinant() < 0) moved->Flip();
        }
        const ON_Brep& b = moved ? *moved : given;
        Body body;
        body.colour = colour;
        if (polygonBody(b, doc.absoluteTolerance() * 0.01, body)) {
            ++out.exact;
            if (body.closed) {
                for (Body& shell : shells(std::move(body))) out.bodies.push_back(std::move(shell));
                return;
            }
        } else {
            body = Body();
            body.colour = colour;
            int unrecovered = 0;
            const ON_Mesh m = closedMesh(b, meshQuality(b, quality), &unrecovered);
            triangleBody(m, body);
            if (body.faces.empty()) {
                ++out.leftOut["a surface that could not be cut into facets"];
                return;
            }
            out.unrecovered += unrecovered ? 1 : 0;
            ++out.faceted;
        }
        out.bodies.push_back(std::move(body));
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
            ON_Color c = colour;
            if (!m.colorByParent)
                if (const ON_Color own = colourToWrite(doc, m.object); own != ON_Color::UnsetColor) c = own;
            gather(doc, *m.object.geometry, &here, c, quality, out, depth + 1);
        }
        return;
    }
    if (const auto* b = ON_Brep::Cast(&g)) return brep(*b);
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (b) return brep(*b);
        ++out.leftOut["an extrusion that has no polysurface form"];
        return;
    }
    if (const auto* m = ON_Mesh::Cast(&g)) {
        Body body;
        body.colour = colour;
        body.fromMesh = true;
        ON_Mesh moved;
        if (xf) {
            moved = *m;
            moved.Transform(*xf);
            if (xf->Determinant() < 0) moved.Flip();
        }
        triangleBody(xf ? moved : *m, body);
        if (!body.closed && !body.faces.empty()) {  // several solids that touch: each closed by itself
            Body each;
            each.colour = colour, each.fromMesh = true;
            triangleBody(xf ? moved : *m, each, true);
            if (each.closed) body = std::move(each), body.apart = true;
        }
        if (volumeOf(body) < 0)  // a solid's faces look outward
            for (auto& f : body.faces)
                for (Loop& l : f) std::reverse(l.begin(), l.end());
        if (body.faces.empty()) {
            ++out.leftOut["a mesh without faces"];
            return;
        }
        ++out.meshes;
        out.bodies.push_back(std::move(body));
        return;
    }
    if (const auto* sd = ON_SubD::Cast(&g)) {
        std::string why;
        std::unique_ptr<ON_Brep> b = subdToBrep(*sd, doc.absoluteTolerance(), nullptr, &why);
        if (b) {
            ++out.subds;
            return brep(*b);
        }
        ++out.leftOut["a SubD that could not be made NURBS patches (" + (why.empty() ? std::string("no reason given") : why) + ")"];
        return;
    }
    if (const auto* s = ON_Surface::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(s->BrepForm());
        if (b) return brep(*b);
        ++out.leftOut["a surface that has no polysurface form"];
        return;
    }
    if (ON_Curve::Cast(&g)) ++out.leftOut["a curve (an IFC element needs a body: ExtrudeCrv, Pipe or PlanarSrf makes one)"];
    else if (ON_Point::Cast(&g) || ON_PointCloud::Cast(&g)) ++out.leftOut["a point or point cloud"];
    else ++out.leftOut["not a surface, polysurface, mesh or SubD (text, dimensions, lights and the like are not written)"];
}

// ---- classes: what follows an element's Tag in each schema (null: the schema has no such class)
struct ClassInfo {
    const char* name;
    const char* ifc4;
    const char* ifc2x3;
    const char* instead2x3;  // the class written in IFC2X3 when it has none of this name (null: a proxy)
};
const ClassInfo kClasses[] = {
    {"IfcWall", ",$", "", nullptr},
    {"IfcSlab", ",$", ",$", nullptr},
    {"IfcColumn", ",$", "", nullptr},
    {"IfcBeam", ",$", "", nullptr},
    {"IfcStair", ",$", ",.NOTDEFINED.", nullptr},
    {"IfcStairFlight", ",$,$,$,$,$", ",$,$,$,$", nullptr},
    {"IfcRamp", ",$", ",.NOTDEFINED.", nullptr},
    {"IfcRampFlight", ",$", "", nullptr},
    {"IfcRoof", ",$", ",.NOTDEFINED.", nullptr},
    {"IfcRailing", ",$", ",$", nullptr},
    {"IfcCurtainWall", ",$", "", nullptr},
    {"IfcPlate", ",$", "", nullptr},
    {"IfcMember", ",$", "", nullptr},
    {"IfcCovering", ",$", ",$", nullptr},
    {"IfcFooting", ",$", ",.NOTDEFINED.", nullptr},
    {"IfcPile", ",$,$", ",.NOTDEFINED.,$", nullptr},
    {"IfcBuildingElementProxy", ",$", ",$", nullptr},
    {"IfcBuildingElementPart", ",$", "", nullptr},
    {"IfcFurnishingElement", "", "", nullptr},
    {"IfcFurniture", ",$", nullptr, "IfcFurnishingElement"},
    {"IfcSystemFurnitureElement", ",$", nullptr, "IfcFurnishingElement"},
    {"IfcTransportElement", ",$", ",$,$,$", nullptr},
    {"IfcElementAssembly", ",$,$", ",$,.NOTDEFINED.", nullptr},
    {"IfcDiscreteAccessory", ",$", "", nullptr},
    {"IfcFastener", ",$", "", nullptr},
    {"IfcMechanicalFastener", ",$,$,$", ",$,$", nullptr},
    {"IfcVirtualElement", "", "", nullptr},
    {"IfcShadingDevice", ",$", nullptr, nullptr},
    {"IfcChimney", ",$", nullptr, nullptr},
    {"IfcGeographicElement", ",$", nullptr, nullptr},
    {"IfcCivilElement", "", nullptr, nullptr},
    {"IfcDistributionElement", "", "", nullptr},
    {"IfcDistributionFlowElement", "", "", nullptr},
    {"IfcDistributionChamberElement", ",$", "", nullptr},
    {"IfcDistributionControlElement", "", ",$", nullptr},
    {"IfcFlowTerminal", "", "", nullptr},
    {"IfcFlowSegment", "", "", nullptr},
    {"IfcFlowFitting", "", "", nullptr},
    {"IfcFlowController", "", "", nullptr},
    {"IfcFlowMovingDevice", "", "", nullptr},
    {"IfcFlowStorageDevice", "", "", nullptr},
    {"IfcFlowTreatmentDevice", "", "", nullptr},
    {"IfcEnergyConversionDevice", "", "", nullptr},
    // IFC4's kinds of the above: one more value each; IFC2X3 has only the general class.
    {"IfcSanitaryTerminal", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcLightFixture", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcAirTerminal", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcOutlet", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcElectricAppliance", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcLamp", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcWasteTerminal", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcStackTerminal", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcFireSuppressionTerminal", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcSpaceHeater", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcMedicalDevice", ",$", nullptr, "IfcFlowTerminal"},
    {"IfcPipeSegment", ",$", nullptr, "IfcFlowSegment"},
    {"IfcDuctSegment", ",$", nullptr, "IfcFlowSegment"},
    {"IfcCableSegment", ",$", nullptr, "IfcFlowSegment"},
    {"IfcCableCarrierSegment", ",$", nullptr, "IfcFlowSegment"},
    {"IfcPipeFitting", ",$", nullptr, "IfcFlowFitting"},
    {"IfcDuctFitting", ",$", nullptr, "IfcFlowFitting"},
    {"IfcCableCarrierFitting", ",$", nullptr, "IfcFlowFitting"},
    {"IfcValve", ",$", nullptr, "IfcFlowController"},
    {"IfcDamper", ",$", nullptr, "IfcFlowController"},
    {"IfcSwitchingDevice", ",$", nullptr, "IfcFlowController"},
    {"IfcAirTerminalBox", ",$", nullptr, "IfcFlowController"},
    {"IfcElectricDistributionBoard", ",$", nullptr, "IfcFlowController"},
    {"IfcPump", ",$", nullptr, "IfcFlowMovingDevice"},
    {"IfcFan", ",$", nullptr, "IfcFlowMovingDevice"},
    {"IfcTank", ",$", nullptr, "IfcFlowStorageDevice"},
    {"IfcFilter", ",$", nullptr, "IfcFlowTreatmentDevice"},
    {"IfcBoiler", ",$", nullptr, "IfcEnergyConversionDevice"},
    {"IfcCoil", ",$", nullptr, "IfcEnergyConversionDevice"},
    {"IfcUnitaryEquipment", ",$", nullptr, "IfcEnergyConversionDevice"},
    {"IfcSolarDevice", ",$", nullptr, "IfcEnergyConversionDevice"},
    {"IfcSensor", ",$", nullptr, "IfcDistributionControlElement"},
    {"IfcAlarm", ",$", nullptr, "IfcDistributionControlElement"},
};

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string upper(std::string s)
{
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
const ClassInfo* classInfo(const std::string& name)
{
    const std::string key = lower(name);
    for (const ClassInfo& c : kClasses)
        if (lower(c.name) == key) return &c;
    return nullptr;
}

const char* archClass(arch::Kind k)
{
    switch (k) {
    case arch::Kind::Wall: return "IfcWall";
    case arch::Kind::Door: return "IfcDoor";
    case arch::Kind::Window: return "IfcWindow";
    case arch::Kind::Room: return "IfcSpace";
    case arch::Kind::Slab: return "IfcSlab";
    case arch::Kind::Stair: return "IfcStair";
    case arch::Kind::Roof: return "IfcRoof";
    case arch::Kind::Column: return "IfcColumn";
    case arch::Kind::Beam: return "IfcBeam";
    case arch::Kind::Railing: return "IfcRailing";
    case arch::Kind::CurtainWall: return "IfcCurtainWall";
    default: return nullptr;
    }
}

// A 22-character id made from a text: the same text always gives the same id (the project, the storeys, the relations).
std::string guidOf(const std::string& text)
{
    unsigned long long a = 1469598103934665603ull, b = 0x9E3779B97F4A7C15ull;
    for (unsigned char c : text) {
        a = (a ^ c) * 1099511628211ull;
        b = (b ^ (c + 0x7Full)) * 0x100000001B3ull;
        b ^= b >> 29;
    }
    ON_UUID u;
    u.Data1 = static_cast<ON__UINT32>(a >> 32);
    u.Data2 = static_cast<ON__UINT16>(a >> 16);
    u.Data3 = static_cast<ON__UINT16>(a);
    for (int i = 0; i < 8; ++i) u.Data4[i] = static_cast<unsigned char>(b >> (8 * i));
    return ifc::guid(u);
}

std::string numberText(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    return buf;
}

struct W {
    std::string out;
    long long next = 1;
    bool v4 = true;
    long long add(const std::string& body)
    {
        const long long id = next++;
        out += '#';
        out += std::to_string(id);
        out += '=';
        out += body;
        out += ";\n";
        return id;
    }
    static std::string ref(long long id) { return "#" + std::to_string(id); }
    static std::string str(const std::string& s) { return s.empty() ? std::string("$") : "'" + ifc::encode(s) + "'"; }
    static std::string refs(const std::vector<long long>& ids)
    {
        std::string s = "(";
        for (size_t i = 0; i < ids.size(); ++i) s += (i ? "," : "") + ref(ids[i]);
        return s + ")";
    }
    static std::string xyz(const ON_3dPoint& p) { return "(" + ifc::real(p.x) + "," + ifc::real(p.y) + "," + ifc::real(p.z) + ")"; }
    long long point(const ON_3dPoint& p) { return add("IFCCARTESIANPOINT(" + xyz(p) + ")"); }
};

// A user text's value as an IFC value: true/false, a whole number or a number where the text is exactly how that is
// written again on reading; anything else as text.
std::string propertyValue(const std::string& v)
{
    if (v == "true") return "IFCBOOLEAN(.T.)";
    if (v == "false") return "IFCBOOLEAN(.F.)";
    if (!v.empty() && v.size() < 30) {
        char* e = nullptr;
        const long long i = std::strtoll(v.c_str(), &e, 10);
        if (e && *e == 0 && std::to_string(i) == v) return "IFCINTEGER(" + v + ")";
        const double d = std::strtod(v.c_str(), &e);
        if (e && *e == 0 && std::isfinite(d) && numberText(d) == v) return "IFCREAL(" + ifc::real(d) + ")";
    }
    if (v.empty()) return "$";
    return (v.size() <= 255 ? "IFCLABEL('" : "IFCTEXT('") + ifc::encode(v) + "')";
}

struct Storey {
    std::string name, key;  // key: the level's, as building objects name it
    double elevation = 0;
    std::string guid;
    long long id = 0, placement = 0;
    std::vector<long long> elements, spaces;
};

struct Element {
    const Object* o = nullptr;
    std::string cls, written;  // the class asked for, and the one written
    std::string extra;         // what follows the Tag
    std::string name, guid, objectType, tag, material, layer;
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> psets;  // set -> (name, IFC value)
    std::vector<Body> bodies;
    ON_BoundingBox box;
    ON_3dPoint origin = ON_3dPoint::Origin;  // where its placement is: the corner its points are counted from; an assembly's: where its instance puts the block's base point
    int storey = 0;
    bool space = false;
    bool assembly = false;               // an IfcElementAssembly: no body of its own; its parts are the elements that name it as parent
    int parent = -1;                     // the assembly it is a part of (its place among the elements, before this one)
    long long placement = 0, id = 0;     // as written
    // An element of a block instance that is turned and moved only (no scale, no mirror): it has a frame of its own,
    // `local`, counted from its assembly's frame (the model's, for an assembly in no other), and its body is its
    // block's in the block's own coordinates: one body for every such instance.
    bool framed = false;
    ON_Xform local = ON_Xform::IdentityTransformation;
    ON_Xform world = ON_Xform::IdentityTransformation;  // the block's coordinates to the model's
    int shape = -1;                                      // its body: a place among the shapes
};

// The body of one object of a block, in the block's coordinates, in one colour.
struct Shape {
    std::vector<Body> bodies;  // points counted from `corner`
    ON_3dPoint corner = ON_3dPoint::Origin;
    Gathered counts;           // what one use of it adds to the counts (its bodies are in `bodies`)
    int uses = 0;
    long long map = 0;         // its IfcRepresentationMap, once written
};

// What an object is, in a word: the name of an element that must have one and was given none.
const char* kindWord(const ON_Geometry* g)
{
    if (ON_Mesh::Cast(g)) return "Mesh";
    if (ON_SubD::Cast(g)) return "SubD";
    if (ON_Extrusion::Cast(g)) return "Extrusion";
    if (const ON_Brep* b = ON_Brep::Cast(g)) return b->m_F.Count() == 1 ? "Surface" : b->IsSolid() ? "Solid" : "Polysurface";
    if (ON_Surface::Cast(g)) return "Surface";
    return "Object";
}

// Whether `x` turns and moves only (no scale, mirror or shear); its entries a rounding away from 0, 1 and -1 are made those.
bool turnsAndMoves(ON_Xform& x)
{
    if (std::abs(x[3][0]) > 1e-12 || std::abs(x[3][1]) > 1e-12 || std::abs(x[3][2]) > 1e-12 || std::abs(x[3][3] - 1) > 1e-12) return false;
    ON_3dVector c[3];
    for (int j = 0; j < 3; ++j) c[j] = ON_3dVector(x[0][j], x[1][j], x[2][j]);
    for (int i = 0; i < 3; ++i)
        for (int j = i; j < 3; ++j)
            if (std::abs(c[i] * c[j] - (i == j ? 1.0 : 0.0)) > 1e-9) return false;
    if (ON_TripleProduct(c[0], c[1], c[2]) < 0) return false;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            double& v = x[i][j];
            if (std::abs(v) < 1e-12) v = 0;
            else if (std::abs(v - 1) < 1e-12) v = 1;
            else if (std::abs(v + 1) < 1e-12) v = -1;
        }
        if (!std::isfinite(x[i][3])) return false;
    }
    x[3][0] = x[3][1] = x[3][2] = 0, x[3][3] = 1;
    return true;
}

std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

// ---- pieces of a building made by rule: BuildingFromMass and ArchStyle make one object a storey for each part of the
// building (its slab, its walls, its glass ...) and say on it which part, which kind of it and which storey:
// BuildingFromMass in user text (building.part ...), ArchStyle and Building Rules in attributes.
struct BuildingMark {
    std::string part, kind;
    int storey = -1;       // 0 the ground storey; the roof's pieces the storey count
    std::string run;       // the BuildingFromMass run that made it (its levels carry the same)
    std::string building;  // which building it is a piece of
    explicit operator bool() const { return !part.empty(); }
};

BuildingMark buildingMark(const Object& o)
{
    BuildingMark m;
    auto whole = [](const std::string& t) {
        char* end = nullptr;
        const long v = std::strtol(t.c_str(), &end, 10);
        return !t.empty() && end && *end == 0 && v >= 0 && v < 100000 ? int(v) : -1;
    };
    m.part = userText(o, "building.part");
    if (!m.part.empty()) {
        m.kind = userText(o, "building.kind");
        m.storey = whole(userText(o, "building.storey"));
        m.run = userText(o, "mass.building.run");
        m.building = "run:" + m.run;
        return m;
    }
    // The members of its structure (one mesh for each group), and its core.
    if (const std::string role = userText(o, "struct.layout.role"); !role.empty()) {
        if (role.rfind("solids:", 0) == 0) m.part = "structure", m.kind = lower(role.substr(7));
        else if (role == "core") m.part = "core";
        return m;
    }
    if (!o.geometry) return m;
    const nodes::attr::AttrPtr a = nodes::attr::loadFromGeometry(*o.geometry);
    if (!a) return m;
    auto text = [&](const char* name) -> std::string {
        const nodes::attr::Column* c = a->find(name);
        if (!c || c->size() == 0) return {};
        if (c->type == nodes::attr::AType::Text) return c->txt[0];
        if (c->type == nodes::attr::AType::Integer) return std::to_string(c->ints[0]);
        return {};
    };
    const int storey = whole(text("storey"));
    if (storey < 0) return m;  // "part" alone may be anybody's word
    m.part = text("part"), m.kind = text("kind"), m.storey = storey;
    m.building = "baked:" + userText(o, "dnurbs.bake") + ":" + text("building");
    return m;
}

// The class of such a piece, and its predefined type where the schema has one that says more ("" : none; `both`: IFC2X3
// has it too). A null class: the piece is no building element with a class of its own (planting, the site): a proxy.
struct MarkClass {
    const char* cls = nullptr;
    const char* type = "";
    bool both = false;
};

MarkClass markClass(const BuildingMark& m)
{
    std::set<std::string> words;  // of its kind: "roof post", "column-south"
    for (size_t i = 0; i < m.kind.size();) {
        size_t j = i;
        while (j < m.kind.size() && std::isalpha(static_cast<unsigned char>(m.kind[j]))) ++j;
        if (j > i) words.insert(lower(m.kind.substr(i, j - i)));
        i = j + 1;
    }
    auto any = [&](std::initializer_list<const char*> list) {
        return std::any_of(list.begin(), list.end(), [&](const char* w) { return words.count(w) > 0; });
    };
    if (m.part == "structure") return {any({"support", "supports"}) ? "IfcColumn" : "IfcMember"};
    if (m.part == "site" || m.part == "floor" || m.part == "unit") return {};
    if (any({"plant", "plants", "garden", "planting"})) return {};
    if (any({"rail", "rails", "railing", "balustrade"})) return {"IfcRailing"};
    if (any({"column", "columns", "post", "posts", "pilaster", "pilasters"})) return {"IfcColumn"};
    if (any({"beam", "beams", "lintel"})) return {"IfcBeam"};
    if (any({"steps", "stair", "stairs"})) return {"IfcStair"};
    if (any({"door", "doors"})) return {"IfcDoor"};
    if (any({"parapet"})) return {"IfcWall", ".PARAPET."};
    if (any({"cornice", "string", "trim"})) return {"IfcCovering"};
    if (m.part == "slab") return {"IfcSlab", ".FLOOR.", true};
    if (m.part == "wall") return any({"spandrel"}) ? MarkClass{"IfcPlate"} : any({"bracket"}) ? MarkClass{"IfcMember"} : MarkClass{"IfcWall"};
    if (m.part == "core") return {"IfcWall"};
    if (m.part == "partition") return {"IfcWall", ".PARTITIONING."};
    if (m.part == "glass") return any({"curtain", "skin"}) ? MarkClass{"IfcCurtainWall"} : MarkClass{"IfcWindow"};
    if (m.part == "frame") return any({"mullion"}) ? MarkClass{"IfcMember", ".MULLION."} : MarkClass{"IfcMember"};
    if (m.part == "balcony" || m.part == "canopy") return {"IfcSlab"};
    if (m.part == "roof") return any({"skylight"}) ? MarkClass{"IfcWindow"} : MarkClass{"IfcRoof"};
    if (m.part == "stair") return {"IfcStair"};
    return {};
}

}  // namespace

std::string writeIfc(const Document& doc, const std::vector<ObjectId>& ids, const IfcWriteOptions& options, IfcExportResult& result)
{
    W w;
    const std::string schema = upper(options.schema).empty() ? std::string("IFC4") : upper(options.schema);
    w.v4 = schema != "IFC2X3";
    const bool v4 = w.v4;
    const double tol = doc.absoluteTolerance() > 0 ? doc.absoluteTolerance() : 0.001;
    const double quantum = tol * 1e-3;
    auto snap = [&](double v) { return std::round(v / quantum) * quantum; };

    // ---- the storeys: the model's levels from the lowest up
    std::vector<Storey> storeys;
    std::map<std::string, std::string> runOfLevel;  // a level's key -> the BuildingFromMass run that made it
    for (const Object& o : doc.objects()) {
        if (arch::kindOf(o) != arch::Kind::Level) continue;
        const auto d = arch::dataOf(o);
        if (!d) continue;
        Storey s;
        s.name = !o.name.empty() ? o.name : d->params.str("name");
        s.elevation = d->params.num("elevation", d->pts.empty() ? 0 : d->pts[0].z);
        s.key = arch::key(o.uuid);
        s.guid = ifc::guid(o.uuid);
        if (const std::string run = userText(o, "mass.building.run"); !run.empty()) runOfLevel[s.key] = run;
        storeys.push_back(std::move(s));
    }
    std::stable_sort(storeys.begin(), storeys.end(), [](const Storey& a, const Storey& b) { return a.elevation < b.elevation; });
    for (size_t i = 0; i < storeys.size(); ++i)
        if (storeys[i].name.empty()) storeys[i].name = "Level " + std::to_string(i + 1);
    const bool fromLevels = !storeys.empty();
    result.levels = int(storeys.size());
    std::map<std::string, std::vector<int>> levelsOfRun;  // each BuildingFromMass building's own levels, the lowest first
    for (size_t i = 0; i < storeys.size(); ++i)
        if (auto it = runOfLevel.find(storeys[i].key); it != runOfLevel.end()) levelsOfRun[it->second].push_back(int(i));
    // Where each storey of a building made by rule stands: the top of its floor slab; without one (a roof), the top of the
    // walls and cores under it, or its lowest piece when that is higher.
    std::map<ObjectId, BuildingMark> marks;
    std::map<std::pair<std::string, int>, double> floorAt;
    std::map<std::string, bool> roofStorey;  // whether a building's top storey is its roof: no glass, frames or stairs in it
    {
        std::map<std::string, std::pair<int, bool>> tops;
        std::map<std::pair<std::string, int>, double> lowest, wallTop;
        for (const ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o || !o->geometry) continue;
            BuildingMark m = buildingMark(*o);
            if (!m) continue;
            if (ON_BoundingBox box; m.storey >= 0 && o->geometry->GetBoundingBox(box, false)) {
                const std::pair<std::string, int> at(m.building, m.storey);
                if (m.part == "slab" && (m.kind.empty() || m.kind == "slab" || m.kind == "floor")) {
                    auto [it, fresh] = floorAt.emplace(at, box.m_max.z);
                    if (!fresh) it->second = std::min(it->second, box.m_max.z);
                } else if (m.part != "balcony" && m.part != "canopy" && m.part != "site") {
                    auto [it, fresh] = lowest.emplace(at, box.m_min.z);
                    if (!fresh) it->second = std::min(it->second, box.m_min.z);
                }
                if (m.part == "core" || (m.part == "wall" && (m.kind.empty() || m.kind == "wall"))) {
                    auto [it, fresh] = wallTop.emplace(at, box.m_max.z);
                    if (!fresh) it->second = std::min(it->second, box.m_max.z);
                }
            }
            if (m.storey >= 0) {
                auto& [n, roof] = tops.try_emplace(m.building, -1, true).first->second;
                if (m.storey > n) n = m.storey, roof = true;
                if (m.storey == n && (m.part == "glass" || m.part == "frame" || m.part == "stair" || m.part == "partition")) roof = false;
            }
            marks.emplace(id, std::move(m));
        }
        for (const auto& [b, t] : tops) roofStorey[b] = t.second;
        for (const auto& [at, z] : lowest) {
            const auto under = wallTop.find({at.first, at.second - 1});
            floorAt.emplace(at, under == wallTop.end() ? z : std::max(z, under->second));
        }
    }

    // ---- the elements
    Gathered all;
    std::vector<Element> elements;
    std::set<std::string> guids;
    for (const Storey& s : storeys) guids.insert(s.guid);
    int missing = 0, grids = 0, levelsGiven = 0, objectsWritten = 0;
    auto tally = [&](const Gathered& g) {
        for (const auto& [why, n] : g.leftOut) all.leftOut[why] += n;
        all.subds += g.subds, all.instances += g.instances, all.exact += g.exact, all.faceted += g.faceted, all.meshes += g.meshes, all.unrecovered += g.unrecovered;
    };
    // An id no other element of this file has.
    auto unique = [&](std::string g) {
        while (g.empty() || guids.count(g)) g = guidOf("again:" + g + ":" + std::to_string(guids.size()));
        guids.insert(g);
        return g;
    };
    // A model object's id: the one it came with (user text ifc_guid), else from its own fixed id in the model.
    auto objectGuid = [&](const Object& o, ObjectId id) {
        std::string g = userText(o, "ifc_guid");
        if (!ifc::isGuid(g) || guids.count(g)) g = ON_UuidIsNil(o.uuid) ? std::string() : ifc::guid(o.uuid);
        if (g.empty() || guids.count(g)) g = guidOf("object:" + std::to_string(id) + ":" + std::to_string(elements.size()));
        return unique(std::move(g));
    };
    // A block instance is written as an assembly of the objects in its block, unless it says itself what it is (user
    // text ifc_class other than IfcElementAssembly: then it is one element of that class, the objects in it its bodies).
    auto asAssembly = [&](const Object& o) {
        const std::string c = lower(userText(o, "ifc_class"));
        return c.empty() || c == "ifcelementassembly";
    };

    // What an element says of itself: its class (as asked for and as written), name, type, tag, material, layer and
    // properties. `o`: the object it is written for (a model object, or an object of a block); `source`: whose kind,
    // name and parameters it takes; `otherwise`: the class of an object that names none; `part`: it is a part of an
    // assembly; `levelKey`: the level a building object names.
    auto describe = [&](Element& e, const Object& o, const Object& source, arch::Kind kind, const char* otherwise, bool part, std::string* levelKey) {
        e.o = &o;
        const auto data = kind != arch::Kind::None ? arch::dataOf(source) : std::nullopt;
        e.name = !source.name.empty() ? source.name : data ? data->params.str("name") : std::string();
        e.cls = userText(o, "ifc_class");
        if (e.cls.empty() && archClass(kind)) e.cls = archClass(kind);
        MarkClass marked;  // a piece of a building made by rule says what it is
        if (e.cls.empty() && std::strcmp(otherwise, "IfcElementAssembly") != 0) {
            auto it = marks.find(o.id);
            const BuildingMark m = it != marks.end() && doc.find(o.id) == &o ? it->second : buildingMark(o);
            marked = markClass(m);
            if (marked.cls) e.cls = marked.cls;
            if (m) e.objectType = m.kind.empty() ? m.part : m.kind;
        }
        if (e.cls.empty()) e.cls = otherwise;
        if (const std::string type = userText(o, "ifc_type"); !type.empty()) e.objectType = type;
        e.tag = userText(o, "ifc_tag");
        e.material = userText(o, "ifc_material");
        e.layer = layerFullName(doc, o.layer);

        // The class as written.
        std::string cls = e.cls;
        for (const char* tail : {"StandardCase", "ElementedCase"})
            if (cls.size() > std::strlen(tail) && cls.compare(cls.size() - std::strlen(tail), std::string::npos, tail) == 0) cls.resize(cls.size() - std::strlen(tail));
        const std::string key = lower(cls);
        auto number = [&](const char* k) {
            const json::Value* v = data ? data->params.get(k) : nullptr;
            return v && v->isNumber() && v->n > 0 ? ifc::real(v->n) : std::string("$");
        };
        if (key == "ifcspace" && !part) {  // (a space is a part of a storey, never of an assembly: there, a proxy that says so)
            e.written = "IfcSpace", e.space = true;
            e.extra = v4 ? ",$,.ELEMENT.,$,$" : ",$,.ELEMENT.,.INTERNAL.,$";
        } else if (key == "ifcdoor" || key == "ifcwindow") {
            e.written = key == "ifcdoor" ? "IfcDoor" : "IfcWindow";
            e.extra = "," + number("height") + "," + number("width") + (v4 ? ",$,$,$" : "");
        } else if (key == "ifcsite" && v4) {
            e.written = "IfcGeographicElement", e.extra = ",.TERRAIN.";  // the site itself is written once, above the building
        } else if (const ClassInfo* c = classInfo(cls); c && (v4 ? c->ifc4 : c->ifc2x3)) {
            e.written = c->name, e.extra = v4 ? c->ifc4 : c->ifc2x3;
        } else if (c && !v4 && c->instead2x3) {
            e.written = c->instead2x3, e.extra = classInfo(c->instead2x3)->ifc2x3;
            if (e.objectType.empty()) e.objectType = c->name;
        } else {
            e.written = "IfcBuildingElementProxy", e.extra = ",$";
            if (e.objectType.empty()) e.objectType = e.cls;
        }
        if (kind == arch::Kind::Slab && e.written == "IfcSlab") e.extra = ",.FLOOR.";
        if (marked.cls && *marked.type && (v4 || marked.both)) e.extra = std::string(",") + marked.type;
        // A proxy has to have a name (the schema's rule HasObjectName, IFC2X3's WR1): one without is named by what it is.
        if (e.written == "IfcBuildingElementProxy" && e.name.empty()) e.name = kindWord(source.geometry.get());

        // Properties: user text "Set.Name" into that set, other user text into Sophicfire_UserText, a building object's
        // parameters into Sophicfire.
        auto put = [&](const std::string& set, const std::string& name, const std::string& value) {
            for (auto& [s, props] : e.psets)
                if (s == set) {
                    props.emplace_back(name, value);
                    return;
                }
            e.psets.push_back({set, {{name, value}}});
        };
        for (const auto& [k, v] : o.userStrings) {
            if (k.empty() || k.rfind("ifc_", 0) == 0) continue;
            if (k.rfind("dnurbs.", 0) == 0) continue;  // the program's own bookkeeping (which room a volume stands for ...): not for a file
            const size_t dot = k.find('.');
            if (dot != std::string::npos && dot > 0 && dot + 1 < k.size()) put(k.substr(0, dot), k.substr(dot + 1), propertyValue(v));
            else put("Sophicfire_UserText", k, propertyValue(v));
        }
        if (data) {
            put("Sophicfire", "kind", "IFCLABEL('" + ifc::encode(arch::kindName(kind)) + "')");
            for (const auto& [k, v] : data->params.fields) {
                if (k == "name") continue;
                if (k == "level") {
                    if (levelKey) *levelKey = v.isString() ? v.s : std::string();
                    continue;
                }
                if (v.isNumber()) put("Sophicfire", k, "IFCREAL(" + ifc::real(v.n) + ")");
                else if (v.isBool()) put("Sophicfire", k, v.b ? "IFCBOOLEAN(.T.)" : "IFCBOOLEAN(.F.)");
                else if (v.isString() && !v.s.empty()) put("Sophicfire", k, "IFCLABEL('" + ifc::encode(v.s) + "')");
            }
        }
    };

    // Its points: from the corner of its box, on a grid a thousandth of the tolerance fine.
    auto place = [&](Element& e) {
        ON_BoundingBox box;
        for (const Body& b : e.bodies)
            for (const ON_3dPoint& p : b.pts) box.Set(p, true);
        const ON_3dPoint origin(snap(box.m_min.x), snap(box.m_min.y), snap(box.m_min.z));
        e.box = ON_BoundingBox();
        for (Body& b : e.bodies)
            for (ON_3dPoint& p : b.pts) {
                p = ON_3dPoint(snap(p.x - origin.x), snap(p.y - origin.y), snap(p.z - origin.z));
                e.box.Set(p + origin, true);
            }
        e.box.m_min = origin;
        e.origin = origin;  // the corner the points are counted from
    };

    // The storey of an element that is not a part of an assembly: its level, the storey its user text names, or (left
    // at -1 here) the highest one not above its foot.
    auto storeyOf = [&](Element& e, const Object& o, const std::string& levelKey) {
        e.storey = -1;
        const std::string named = userText(o, "ifc_storey");
        if (fromLevels) {
            for (size_t i = 0; i < storeys.size() && e.storey < 0; ++i)
                if (!levelKey.empty() && storeys[i].key == levelKey) e.storey = int(i);
            for (size_t i = 0; i < storeys.size() && e.storey < 0; ++i)
                if (!named.empty() && storeys[i].name == named) e.storey = int(i);
        } else if (!named.empty()) {
            for (size_t i = 0; i < storeys.size() && e.storey < 0; ++i)
                if (storeys[i].name == named) e.storey = int(i);
            if (e.storey < 0) {
                Storey s;
                s.name = named;
                const std::string at = userText(o, "ifc_storey_elevation");
                char* end = nullptr;
                const double z = std::strtod(at.c_str(), &end);
                s.elevation = !at.empty() && end && *end == 0 && std::isfinite(z) ? z : e.box.m_min.z;
                s.guid = guidOf("storey:" + named);
                e.storey = int(storeys.size());
                storeys.push_back(std::move(s));
            }
        }
        if (e.storey >= 0) return;
        // A piece of a building made by rule: the storey it is a piece of, not the one its foot happens to be in (a
        // balcony hangs below its own floor).
        const auto mark = marks.find(o.id);
        if (mark == marks.end() || mark->second.storey < 0) return;
        const BuildingMark& m = mark->second;
        if (const auto own = levelsOfRun.find(m.run); !m.run.empty() && own != levelsOfRun.end()) {
            e.storey = own->second[std::min(size_t(m.storey), own->second.size() - 1)];  // (the roof: the top storey)
            return;
        }
        const auto floor = floorAt.find({m.building, m.storey});
        if (floor == floorAt.end()) return;
        const double z = snap(floor->second);
        if (fromLevels) {  // levels of the model, not made with the building: the highest not above its floor
            for (size_t i = 0; i < storeys.size(); ++i)
                if (storeys[i].elevation <= z + tol) e.storey = int(i);
            return;
        }
        // No levels: storeys named as the pieces are, "1F", "2F" ... "RF"; a building that stands at another height has
        // its own, "B2 1F".
        const auto top = floorAt.upper_bound({m.building, std::numeric_limits<int>::max()});
        const int last = top == floorAt.begin() ? m.storey : std::prev(top)->first.second;
        const auto roofOnly = roofStorey.find(m.building);
        const bool roof = m.storey > 0 && m.storey == last && roofOnly != roofStorey.end() && roofOnly->second;
        const std::string base = roof ? std::string("RF") : std::to_string(m.storey + 1) + "F";
        for (int b = 1; e.storey < 0; ++b) {
            const std::string name = (b == 1 ? std::string() : "B" + std::to_string(b) + " ") + base;
            auto at = std::find_if(storeys.begin(), storeys.end(), [&](const Storey& s) { return s.name == name; });
            if (at == storeys.end()) {
                Storey s;
                s.name = name, s.elevation = z, s.guid = guidOf("storey:" + name);
                e.storey = int(storeys.size());
                storeys.push_back(std::move(s));
            } else if (std::abs(at->elevation - z) <= std::max(tol, 1e-9)) {
                e.storey = int(at - storeys.begin());
            }
        }
    };

    // The body of the `i`th object of a block in the block's own coordinates, in the colour it is shown in: made once,
    // and used by every instance that is turned and moved only. -1: the object has no body (what it is is counted, each
    // time, as when its body is made for the instance).
    std::vector<Shape> shapes;
    std::map<std::string, int> shapeAt;
    auto shapeOf = [&](const BlockDefinition& b, size_t i, ON_Color c, int depth) {
        const std::string key = ifc::guid(b.id) + ":" + std::to_string(i) + ":" + (c == ON_Color::UnsetColor ? std::string("-") : std::to_string(static_cast<unsigned int>(c)));
        auto it = shapeAt.find(key);
        if (it == shapeAt.end()) {
            Shape s;
            gather(doc, *b.members[i].object.geometry, nullptr, c, options.quality, s.counts, depth + 1);
            Element e;
            e.bodies = std::move(s.counts.bodies);
            s.counts.bodies.clear();
            if (!e.bodies.empty()) {
                place(e);
                s.corner = e.origin;
                s.bodies = std::move(e.bodies);
            }
            shapes.push_back(std::move(s));
            it = shapeAt.emplace(key, int(shapes.size()) - 1).first;
        }
        tally(shapes[size_t(it->second)].counts);
        return shapes[size_t(it->second)].bodies.empty() ? -1 : it->second;
    };
    // Whether an instance, and every instance in its block that is an assembly too, is turned and moved only.
    std::function<bool(const ON_InstanceRef&, int)> turnedOnly = [&](const ON_InstanceRef& ref, int depth) {
        ON_Xform x = ref.m_xform;
        if (depth > 16 || !turnsAndMoves(x)) return false;
        const BlockDefinition* b = doc.block(ref.m_instance_definition_uuid);
        if (!b) return true;
        for (const BlockMember& m : b->members) {
            const auto* inner = m.object.geometry ? ON_InstanceRef::Cast(m.object.geometry.get()) : nullptr;
            if (inner && asAssembly(m.object) && !turnedOnly(*inner, depth + 1)) return false;
        }
        return true;
    };

    // A block instance as an assembly: an IfcElementAssembly with no body of its own, and each object of its block as
    // an element that is a part of it, with that object's own class, name, colour, layer, material and properties (an
    // instance in the block: an assembly in the assembly). The assembly stands where the instance puts the block's base
    // point; its parts are placed from there. `framed`: the instance is turned and moved only, so the assembly takes
    // its turn too and its parts use their block's bodies (else the parts' bodies are made where the instance puts
    // them, in the model's axes). Its place among the elements, before its parts; -1 when nothing in the block has a body.
    std::function<int(const Object&, const ON_InstanceRef&, const ON_Xform*, ON_Color, int, const std::string&, int, bool)> assemble;
    assemble = [&](const Object& o, const ON_InstanceRef& ref, const ON_Xform* xf, ON_Color colour, int parent, const std::string& guid, int depth, bool framed) -> int {
        const BlockDefinition* b = doc.block(ref.m_instance_definition_uuid);
        if (!b || depth > 16) {
            ++all.leftOut[b ? "a block nested too deep" : "an instance of a block that is not in the model"];
            return -1;
        }
        const ON_Xform here = xf ? *xf * ref.m_xform : ref.m_xform;
        const size_t at = elements.size();
        elements.emplace_back();
        for (size_t i = 0; i < b->members.size(); ++i) {
            const BlockMember& m = b->members[i];
            if (!m.object.geometry) continue;
            ON_Color c = colour;
            if (!m.colorByParent)
                if (const ON_Color own = colourToWrite(doc, m.object); own != ON_Color::UnsetColor) c = own;
            // A part's id: from its assembly's and its place in the block (the block's objects are the same in every
            // instance: an id of their own would be in the file once for each).
            const std::string partGuid = unique(guidOf("part:" + guid + ":" + std::to_string(i)));
            if (const auto* inner = ON_InstanceRef::Cast(m.object.geometry.get()); inner && asAssembly(m.object)) {
                assemble(m.object, *inner, &here, c, int(at), partGuid, depth + 1, framed);
                continue;
            }
            Element e;
            if (framed) {
                const int s = shapeOf(*b, i, c, depth);
                if (s < 0) continue;
                Shape& shape = shapes[size_t(s)];
                ++shape.uses;
                e.framed = true, e.shape = s, e.world = here;
                e.local = ON_Xform::TranslationTransformation(shape.corner - ON_3dPoint::Origin);
                for (const Body& body : shape.bodies)
                    for (const ON_3dPoint& p : body.pts) e.box.Set(here * (shape.corner + p), true);
            } else {
                Gathered g;
                gather(doc, *m.object.geometry, &here, c, options.quality, g, depth + 1);
                tally(g);
                if (g.bodies.empty()) continue;
                e.bodies = std::move(g.bodies);
            }
            const arch::Kind kind = arch::kindOf(m.object);
            describe(e, m.object, m.object, kind == arch::Kind::Room ? arch::Kind::None : kind, "IfcBuildingElementProxy", true, nullptr);
            e.guid = partGuid;
            e.parent = int(at);
            e.storey = -1;
            if (!framed) place(e);
            elements.push_back(std::move(e));
        }
        if (elements.size() == at + 1) {
            elements.pop_back();
            return -1;
        }
        Element a;
        describe(a, o, o, arch::Kind::None, "IfcElementAssembly", parent >= 0, nullptr);
        a.assembly = true;
        a.parent = parent;
        a.storey = -1;
        a.guid = guid;
        if (a.name.empty()) a.name = b->name;
        if (a.objectType.empty()) a.objectType = b->name;  // instances of one block say the same type
        const ON_3dPoint base = here * ON_3dPoint::Origin;
        a.origin = ON_3dPoint(snap(base.x), snap(base.y), snap(base.z));
        if (framed) {
            a.framed = true, a.world = here, a.local = ref.m_xform;
            turnsAndMoves(a.local);
        }
        for (size_t i = at + 1; i < elements.size(); ++i)
            if (elements[i].parent == int(at)) a.box.Union(elements[i].box);
        elements[at] = std::move(a);
        return int(at);
    };

    // An assembly its parts name: objects that carry the user text ifc_assembly (a name), with ifc_assembly_guid (its
    // id) and ifc_assembly_path (the ids of the assemblies it is in, the outermost first, '/' between) when they came
    // from a file, are written as the parts of that assembly, so an assembly read from a file is one again when the
    // model is written. The assembly's place among the elements (it comes before its parts), -1 when the object names none.
    std::map<std::string, int> wholes;                       // an assembly's id, or "name:" and its name -> its place
    std::vector<std::pair<int, const Object*>> wholesFrom;   // each with the first object that named it
    int scaled = 0;
    auto wholeOf = [&](const Object& o) -> int {
        const std::string name = userText(o, "ifc_assembly");
        std::string path = userText(o, "ifc_assembly_path");
        if (path.empty()) path = userText(o, "ifc_assembly_guid");
        std::vector<std::string> chain;
        for (size_t from = 0; from <= path.size();) {
            const size_t to = std::min(path.find('/', from), path.size());
            if (const std::string one = path.substr(from, to - from); ifc::isGuid(one)) chain.push_back(one);
            from = to + 1;
        }
        if (chain.empty() && name.empty()) return -1;
        if (chain.empty()) chain.push_back("name:" + name);
        int whole = -1;
        for (size_t k = 0; k < chain.size(); ++k) {
            auto it = wholes.find(chain[k]);
            if (it == wholes.end()) {
                const ClassInfo* info = classInfo("IfcElementAssembly");
                Element a;
                a.assembly = true;
                a.cls = a.written = info->name;
                a.extra = v4 ? info->ifc4 : info->ifc2x3;
                a.parent = whole;
                a.storey = -1;
                a.guid = unique(ifc::isGuid(chain[k]) ? chain[k] : guidOf("assembly:" + name));
                elements.push_back(std::move(a));
                it = wholes.emplace(chain[k], int(elements.size()) - 1).first;
                wholesFrom.emplace_back(it->second, &o);
            }
            whole = it->second;
        }
        if (elements[size_t(whole)].name.empty()) elements[size_t(whole)].name = name;  // (the name is the innermost one's)
        return whole;
    };

    std::set<ObjectId> rooms;  // the room objects among `ids`
    for (const ObjectId id : ids)
        if (const Object* o = doc.find(id); o && arch::kindOf(*o) == arch::Kind::Room) rooms.insert(id);
    for (const ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) {
            ++missing;
            continue;
        }
        arch::Kind kind = arch::kindOf(*o);
        if (kind == arch::Kind::Level) {
            ++levelsGiven;
            continue;
        }
        if (kind == arch::Kind::Grid) {
            ++grids;
            continue;
        }
        if (const auto* ref = ON_InstanceRef::Cast(o->geometry.get()); ref && asAssembly(*o)) {
            const bool framed = turnedOnly(*ref, 0);
            const int whole = wholeOf(*o);
            const int at = assemble(*o, *ref, nullptr, colourToWrite(doc, *o), whole, objectGuid(*o, id), 0, framed);
            if (at < 0) continue;
            if (whole < 0) storeyOf(elements[size_t(at)], *o, {});
            if (!framed) ++scaled;
            ++objectsWritten;
            continue;
        }
        // Rooms. A room object is its outline: it is written as an IfcSpace with its volume, the outline from its floor
        // up to its clear height. The plain solid "Room <name>" that stands for a room in the model is that same space:
        // left to its room when the room is written too, else written as the space, with the room's name and parameters.
        const Object* source = o;  // whose kind, name and parameters the element takes
        std::unique_ptr<ON_Brep> roomBody;
        if (kind == arch::Kind::Room) {
            roomBody = arch::intent::roomVolume(doc, id);
            if (!roomBody) {
                ++all.leftOut["a room whose outline does not close (no volume to write)"];
                continue;
            }
        } else if (const std::string k = userText(*o, arch::intent::kVolumeKey); !k.empty()) {
            if (const Object* r = arch::byKey(doc, k); r && arch::kindOf(*r) == arch::Kind::Room) {
                if (rooms.count(r->id)) continue;
                source = r, kind = arch::Kind::Room;
            }
        }
        Gathered g;
        gather(doc, roomBody ? static_cast<const ON_Geometry&>(*roomBody) : *o->geometry, nullptr, colourToWrite(doc, *o), options.quality, g, 0);
        tally(g);
        if (g.bodies.empty()) continue;
        Element e;
        e.bodies = std::move(g.bodies);
        std::string levelKey;
        describe(e, *o, *source, kind, "IfcBuildingElementProxy", false, &levelKey);
        e.guid = objectGuid(*o, id);
        place(e);
        if (!e.space) e.parent = wholeOf(*o);
        if (e.parent < 0) storeyOf(e, *o, levelKey);
        else e.storey = -1;
        elements.push_back(std::move(e));
        ++objectsWritten;
    }
    // An assembly its parts name: its box from its parts (the assemblies in it come after it), then its place and its
    // storey (the one its first part names, or by its foot).
    if (!wholes.empty()) {
        std::set<int> named;
        for (const auto& [at, from] : wholesFrom) named.insert(at);
        for (size_t i = elements.size(); i-- > 0;)
            if (elements[i].parent >= 0 && named.count(elements[i].parent) && elements[i].box.IsValid()) elements[size_t(elements[i].parent)].box.Union(elements[i].box);
        for (const auto& [at, from] : wholesFrom) {
            Element& a = elements[size_t(at)];
            if (a.box.IsValid()) a.origin = ON_3dPoint(snap(a.box.m_min.x), snap(a.box.m_min.y), snap(a.box.m_min.z));
            if (a.parent < 0) storeyOf(a, *from, {});
        }
    }
    if (storeys.empty()) {
        Storey s;
        s.name = "Level 1";
        s.guid = guidOf("storey:Level 1");
        storeys.push_back(std::move(s));
    }
    // Storeys made from user text come in the order met: sorted now, the elements' numbers with them.
    {
        std::vector<int> order(storeys.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return storeys[size_t(a)].elevation < storeys[size_t(b)].elevation; });
        std::vector<int> now(storeys.size());
        std::vector<Storey> sorted;
        for (size_t i = 0; i < order.size(); ++i) now[size_t(order[i])] = int(i), sorted.push_back(std::move(storeys[size_t(order[i])]));
        storeys = std::move(sorted);
        for (Element& e : elements)
            if (e.storey >= 0 && e.parent < 0) e.storey = now[size_t(e.storey)];
    }
    for (Element& e : elements) {
        if (e.parent >= 0) {  // a part: in its assembly's storey (the assembly comes before it)
            e.storey = elements[size_t(e.parent)].storey;
            continue;
        }
        if (e.storey >= 0) continue;
        e.storey = 0;
        for (size_t i = 0; i < storeys.size(); ++i)
            if (storeys[i].elevation <= e.box.m_min.z + tol) e.storey = int(i);
    }

    // ---- the file
    const std::time_t now = options.time ? std::time_t(options.time) : std::time(nullptr);
    const long long org = w.add("IFCORGANIZATION($,'Sophicfire',$,$,$)");
    const long long app = w.add("IFCAPPLICATION(" + W::ref(org) + ",'1','Sophicfire','Sophicfire')");
    const long long person = w.add("IFCPERSON($,'Unknown',$,$,$,$,$,$)");
    const long long pao = w.add("IFCPERSONANDORGANIZATION(" + W::ref(person) + "," + W::ref(org) + ",$)");
    const std::string oh = W::ref(w.add("IFCOWNERHISTORY(" + W::ref(pao) + "," + W::ref(app) + ",$," + (v4 ? "$" : ".ADDED.") + ",$,$,$," + std::to_string((long long)now) + ")"));

    // Units: the model's.
    const ON::LengthUnitSystem units = doc.units();
    long long lengthUnit = 0;
    {
        const char* prefix = nullptr;
        bool si = true;
        switch (units) {
        case ON::LengthUnitSystem::Microns: prefix = ".MICRO."; break;
        case ON::LengthUnitSystem::Millimeters: prefix = ".MILLI."; break;
        case ON::LengthUnitSystem::Centimeters: prefix = ".CENTI."; break;
        case ON::LengthUnitSystem::Meters: prefix = "$"; break;
        case ON::LengthUnitSystem::Kilometers: prefix = ".KILO."; break;
        case ON::LengthUnitSystem::None:
        case ON::LengthUnitSystem::Unset: prefix = ".MILLI."; result.notes.push_back("The model has no unit: the file says millimeters."); break;
        default: si = false; break;
        }
        if (si) {
            lengthUnit = w.add(std::string("IFCSIUNIT(*,.LENGTHUNIT.,") + prefix + ",.METRE.)");
        } else {
            const char* name = units == ON::LengthUnitSystem::Inches ? "inch" : units == ON::LengthUnitSystem::Feet ? "foot" : units == ON::LengthUnitSystem::Miles ? "mile"
                               : units == ON::LengthUnitSystem::Mils ? "mil" : units == ON::LengthUnitSystem::Yards ? "yard" : "unit";
            const long long metre = w.add("IFCSIUNIT(*,.LENGTHUNIT.,$,.METRE.)");
            const long long dim = w.add("IFCDIMENSIONALEXPONENTS(1,0,0,0,0,0,0)");
            const long long measure = w.add("IFCMEASUREWITHUNIT(IFCLENGTHMEASURE(" + ifc::real(unitScale(units, ON::LengthUnitSystem::Meters)) + ")," + W::ref(metre) + ")");
            lengthUnit = w.add("IFCCONVERSIONBASEDUNIT(" + W::ref(dim) + ",.LENGTHUNIT.,'" + name + "'," + W::ref(measure) + ")");
        }
    }
    const long long areaUnit = w.add("IFCSIUNIT(*,.AREAUNIT.,$,.SQUARE_METRE.)");
    const long long volumeUnit = w.add("IFCSIUNIT(*,.VOLUMEUNIT.,$,.CUBIC_METRE.)");
    const long long angleUnit = w.add("IFCSIUNIT(*,.PLANEANGLEUNIT.,$,.RADIAN.)");
    const long long unitSet = w.add("IFCUNITASSIGNMENT(" + W::refs({lengthUnit, areaUnit, volumeUnit, angleUnit}) + ")");

    const long long origin = w.point(ON_3dPoint::Origin);
    const long long wcs = w.add("IFCAXIS2PLACEMENT3D(" + W::ref(origin) + ",$,$)");
    const long long context = w.add("IFCGEOMETRICREPRESENTATIONCONTEXT($,'Model',3," + ifc::real(tol) + "," + W::ref(wcs) + ",$)");
    const std::string body = W::ref(w.add("IFCGEOMETRICREPRESENTATIONSUBCONTEXT('Body','Model',*,*,*,*," + W::ref(context) + ",$,.MODEL_VIEW.,$)"));

    const std::string projectName = options.name.empty() ? std::string("Sophicfire model") : options.name;
    const long long project = w.add("IFCPROJECT('" + guidOf("project:" + projectName) + "'," + oh + "," + W::str(projectName) + ",$,$,$,$," + W::refs({context}) + "," + W::ref(unitSet) + ")");
    const long long sitePlacement = w.add("IFCLOCALPLACEMENT($," + W::ref(wcs) + ")");
    const long long site = w.add("IFCSITE('" + guidOf("site") + "'," + oh + ",'Site',$,$," + W::ref(sitePlacement) + ",$,$,.ELEMENT.,$,$,$,$,$)");
    const long long buildingPlacement = w.add("IFCLOCALPLACEMENT(" + W::ref(sitePlacement) + "," + W::ref(wcs) + ")");
    const long long building = w.add("IFCBUILDING('" + guidOf("building") + "'," + oh + ",'Building',$,$," + W::ref(buildingPlacement) + ",$,$,.ELEMENT.,$,$,$)");
    std::vector<long long> storeyIds;
    for (Storey& s : storeys) {
        const long long at = w.point(ON_3dPoint(0, 0, s.elevation));
        const long long axis = w.add("IFCAXIS2PLACEMENT3D(" + W::ref(at) + ",$,$)");
        s.placement = w.add("IFCLOCALPLACEMENT(" + W::ref(buildingPlacement) + "," + W::ref(axis) + ")");
        s.id = w.add("IFCBUILDINGSTOREY('" + s.guid + "'," + oh + "," + W::str(s.name) + ",$,$," + W::ref(s.placement) + ",$,$,.ELEMENT.," + ifc::real(s.elevation) + ")");
        storeyIds.push_back(s.id);
    }
    int relation = 0;
    auto relGuid = [&](const char* kind) { return "'" + guidOf(std::string("relation:") + kind + ":" + std::to_string(++relation)) + "'"; };
    w.add("IFCRELAGGREGATES(" + relGuid("aggregates") + "," + oh + ",$,$," + W::ref(project) + "," + W::refs({site}) + ")");
    w.add("IFCRELAGGREGATES(" + relGuid("aggregates") + "," + oh + ",$,$," + W::ref(site) + "," + W::refs({building}) + ")");
    w.add("IFCRELAGGREGATES(" + relGuid("aggregates") + "," + oh + ",$,$," + W::ref(building) + "," + W::refs(storeyIds) + ")");

    std::map<unsigned int, long long> styles;                  // colour -> what a styled item refers to
    std::map<std::string, std::vector<long long>> layers;      // layer -> shape representations
    std::map<std::string, std::vector<long long>> materials;   // material -> elements
    result.box = ON_BoundingBox();
    result.volume = 0;
    // The bodies as a shape representation (its id).
    auto writeBodies = [&](const std::vector<Body>& given) -> long long {
        // What the bodies are written as: triangle sets when all are triangles (IFC4), closed polygon bodies when all are
        // closed, else surface models.
        bool allTriangles = true, allClosed = true;
        for (const Body& b : given) allTriangles = allTriangles && !b.polygons, allClosed = allClosed && b.closed;
        const bool tessellation = v4 && allTriangles;
        // A closed shell is one connected piece: a mesh of several solids is as many shells (a triangle set may hold them all).
        std::vector<Body> split;
        if (!tessellation && std::any_of(given.begin(), given.end(), [](const Body& b) { return b.apart; }))
            for (const Body& b : given) {
                if (!b.apart) split.push_back(b);
                else
                    for (Body& one : shells(Body(b))) split.push_back(std::move(one));
            }
        const std::vector<Body>& bodies = split.empty() ? given : split;
        std::vector<long long> items;
        for (const Body& b : bodies) {
            long long item = 0;
            if (tessellation) {
                std::string list = "IFCCARTESIANPOINTLIST3D((";
                for (size_t i = 0; i < b.pts.size(); ++i) list += (i ? "," : "") + W::xyz(b.pts[i]);
                const long long pl = w.add(list + "))");
                std::string set = "IFCTRIANGULATEDFACESET(" + W::ref(pl) + ",$," + (b.closed ? ".T." : ".F.") + ",(";
                for (size_t i = 0; i < b.faces.size(); ++i) {
                    const Loop& l = b.faces[i][0];
                    set += (i ? ",(" : "(") + std::to_string(l[0] + 1) + "," + std::to_string(l[1] + 1) + "," + std::to_string(l[2] + 1) + ")";
                }
                item = w.add(set + "),$)");
            } else {
                std::vector<long long> pts(b.pts.size(), 0);
                std::vector<long long> faces;
                faces.reserve(b.faces.size());
                for (const auto& f : b.faces) {
                    std::vector<long long> bounds;
                    for (size_t li = 0; li < f.size(); ++li) {
                        std::vector<long long> loop;
                        for (int i : f[li]) {
                            if (!pts[size_t(i)]) pts[size_t(i)] = w.point(b.pts[size_t(i)]);
                            loop.push_back(pts[size_t(i)]);
                        }
                        const long long pl = w.add("IFCPOLYLOOP(" + W::refs(loop) + ")");
                        bounds.push_back(w.add(std::string(li == 0 ? "IFCFACEOUTERBOUND(" : "IFCFACEBOUND(") + W::ref(pl) + ",.T.)"));
                    }
                    faces.push_back(w.add("IFCFACE(" + W::refs(bounds) + ")"));
                }
                if (allClosed) {
                    const long long shell = w.add("IFCCLOSEDSHELL(" + W::refs(faces) + ")");
                    item = w.add("IFCFACETEDBREP(" + W::ref(shell) + ")");
                } else {
                    const long long shell = w.add(std::string(b.closed ? "IFCCLOSEDSHELL(" : "IFCOPENSHELL(") + W::refs(faces) + ")");
                    item = w.add("IFCSHELLBASEDSURFACEMODEL(" + W::refs({shell}) + ")");
                }
            }
            items.push_back(item);
            if (b.colour != ON_Color::UnsetColor) {
                const unsigned int rgb = (unsigned(b.colour.Red()) << 16) | (unsigned(b.colour.Green()) << 8) | unsigned(b.colour.Blue());
                auto it = styles.find(rgb);
                if (it == styles.end()) {
                    const long long c = w.add("IFCCOLOURRGB($," + ifc::real(b.colour.Red() / 255.0) + "," + ifc::real(b.colour.Green() / 255.0) + "," + ifc::real(b.colour.Blue() / 255.0) + ")");
                    const long long shading = w.add("IFCSURFACESTYLESHADING(" + W::ref(c) + (v4 ? ",$)" : ")"));
                    long long style = w.add("IFCSURFACESTYLE($,.BOTH.," + W::refs({shading}) + ")");
                    if (!v4) style = w.add("IFCPRESENTATIONSTYLEASSIGNMENT(" + W::refs({style}) + ")");
                    it = styles.emplace(rgb, style).first;
                }
                w.add("IFCSTYLEDITEM(" + W::ref(item) + "," + W::refs({it->second}) + ",$)");
            }
        }
        return w.add("IFCSHAPEREPRESENTATION(" + body + ",'Body','" + (tessellation ? "Tessellation" : allClosed ? "Brep" : "SurfaceModel") + "'," + W::refs(items) + ")");
    };
    long long asItIs = 0;  // the operator of a mapped item that leaves its shape where it is
    std::map<int, std::vector<long long>> partsOf;             // assembly (its place among the elements) -> its parts
    for (Element& e : elements) {
        const Storey& st = storeys[size_t(e.storey)];
        const Element* whole = e.parent >= 0 ? &elements[size_t(e.parent)] : nullptr;
        // Its placement: from its storey, or (a part) from its assembly.
        const ON_3dPoint corner = e.origin;
        long long axis = 0;
        if (e.framed) {
            // From its assembly's frame (the world's axes when the assembly is one its parts name), turned as it is.
            const ON_Xform& f = e.local;
            ON_3dPoint to(f[0][3], f[1][3], f[2][3]);
            if (whole && !whole->framed) to -= whole->origin - ON_3dPoint::Origin;
            if (!whole) to.z -= st.elevation;
            const long long at = w.point(ON_3dPoint(snap(to.x), snap(to.y), snap(to.z)));
            const ON_3dVector x(f[0][0], f[1][0], f[2][0]), z(f[0][2], f[1][2], f[2][2]);
            if (x == ON_3dVector::XAxis && z == ON_3dVector::ZAxis) {
                axis = w.add("IFCAXIS2PLACEMENT3D(" + W::ref(at) + ",$,$)");
            } else {
                const long long dz = w.add("IFCDIRECTION(" + W::xyz(ON_3dPoint(z.x, z.y, z.z)) + ")");
                const long long dx = w.add("IFCDIRECTION(" + W::xyz(ON_3dPoint(x.x, x.y, x.z)) + ")");
                axis = w.add("IFCAXIS2PLACEMENT3D(" + W::ref(at) + "," + W::ref(dz) + "," + W::ref(dx) + ")");
            }
        } else {
            const long long at = w.point(whole ? ON_3dPoint(snap(corner.x - whole->origin.x), snap(corner.y - whole->origin.y), snap(corner.z - whole->origin.z))
                                               : ON_3dPoint(corner.x, corner.y, corner.z - st.elevation));
            axis = w.add("IFCAXIS2PLACEMENT3D(" + W::ref(at) + ",$,$)");
        }
        const long long placement = w.add("IFCLOCALPLACEMENT(" + W::ref(whole ? whole->placement : st.placement) + "," + W::ref(axis) + ")");
        e.placement = placement;
        std::string shapeRef = "$";  // an assembly has no body of its own
        if (!e.assembly) {
            // Its body: its own, or (an object of a block placed without scale or mirror) its block's, which is in the
            // file once when several instances use it.
            Shape* shared = e.shape >= 0 ? &shapes[size_t(e.shape)] : nullptr;
            const std::vector<Body>& bodies = shared ? shared->bodies : e.bodies;
            for (const Body& b : bodies) {
                if (b.closed) result.volume += volumeOf(b);
                for (const ON_3dPoint& p : b.pts) result.box.Set(shared ? e.world * (shared->corner + p) : p + corner, true);
            }
            long long rep = 0;
            if (shared && shared->uses > 1) {
                if (!shared->map) shared->map = w.add("IFCREPRESENTATIONMAP(" + W::ref(wcs) + "," + W::ref(writeBodies(bodies)) + ")");
                if (!asItIs) asItIs = w.add("IFCCARTESIANTRANSFORMATIONOPERATOR3D($,$," + W::ref(origin) + ",$,$)");
                const long long item = w.add("IFCMAPPEDITEM(" + W::ref(shared->map) + "," + W::ref(asItIs) + ")");
                rep = w.add("IFCSHAPEREPRESENTATION(" + body + ",'Body','MappedRepresentation'," + W::refs({item}) + ")");
            } else {
                rep = writeBodies(bodies);
            }
            shapeRef = W::ref(w.add("IFCPRODUCTDEFINITIONSHAPE($,$," + W::refs({rep}) + ")"));
            if (!e.layer.empty()) layers[e.layer].push_back(rep);
        }
        std::string line = upper(e.written) + "('" + e.guid + "'," + oh + "," + W::str(e.name) + ",$," + W::str(e.objectType) + "," + W::ref(placement) + "," + shapeRef;
        if (!e.space) line += "," + W::str(e.tag);
        const long long element = w.add(line + e.extra + ")");
        e.id = element;
        // In its storey; a part is in its assembly only (the assembly is what the storey holds).
        if (whole) partsOf[e.parent].push_back(element);
        else (e.space ? storeys[size_t(e.storey)].spaces : storeys[size_t(e.storey)].elements).push_back(element);
        if (!e.material.empty()) materials[e.material].push_back(element);
        for (const auto& [set, props] : e.psets) {
            std::vector<long long> ps;
            for (const auto& [name, value] : props) ps.push_back(w.add("IFCPROPERTYSINGLEVALUE(" + W::str(name) + ",$," + value + ",$)"));
            const long long pset = w.add("IFCPROPERTYSET('" + guidOf("pset:" + e.guid + ":" + set) + "'," + oh + "," + W::str(set) + ",$," + W::refs(ps) + ")");
            w.add("IFCRELDEFINESBYPROPERTIES('" + guidOf("psetrel:" + e.guid + ":" + set) + "'," + oh + ",$,$," + W::refs({element}) + "," + W::ref(pset) + ")");
        }
        ++result.classes[e.written];
        if (e.written != e.cls) {
            std::string asked = e.cls;
            for (const char* tail : {"StandardCase", "ElementedCase"})
                if (asked.size() > std::strlen(tail) && asked.compare(asked.size() - std::strlen(tail), std::string::npos, tail) == 0) asked.resize(asked.size() - std::strlen(tail));
            if (lower(asked) != lower(e.written)) ++result.otherClass[e.cls + " as " + e.written];
        }
    }
    for (const Storey& s : storeys) {
        if (!s.elements.empty()) w.add("IFCRELCONTAINEDINSPATIALSTRUCTURE(" + relGuid("contained") + "," + oh + ",$,$," + W::refs(s.elements) + "," + W::ref(s.id) + ")");
        if (!s.spaces.empty()) w.add("IFCRELAGGREGATES(" + relGuid("aggregates") + "," + oh + ",$,$," + W::ref(s.id) + "," + W::refs(s.spaces) + ")");
    }
    for (const auto& [whole, list] : partsOf)
        w.add("IFCRELAGGREGATES(" + relGuid("aggregates") + "," + oh + ",$,$," + W::ref(elements[size_t(whole)].id) + "," + W::refs(list) + ")");
    for (const auto& [name, list] : materials) {
        const long long m = w.add("IFCMATERIAL(" + W::str(name) + (v4 ? ",$,$)" : ")"));
        w.add("IFCRELASSOCIATESMATERIAL(" + relGuid("material") + "," + oh + ",$,$," + W::refs(list) + "," + W::ref(m) + ")");
    }
    for (const auto& [name, reps] : layers) w.add("IFCPRESENTATIONLAYERASSIGNMENT(" + W::str(name) + ",$," + W::refs(reps) + ",$)");

    result.objects = objectsWritten;
    result.elements = int(elements.size());
    {
        std::set<int> named;
        for (const auto& [at, from] : wholesFrom) named.insert(at);
        for (const Element& e : elements) {
            if (e.assembly) ++result.assemblies, result.named += named.count(int(&e - elements.data())) ? 1 : 0;
            else if (e.parent >= 0) ++result.parts, result.namedParts += named.count(e.parent) ? 1 : 0;
        }
    }
    for (const Shape& s : shapes)
        if (s.uses > 1) ++result.sharedBodies, result.sharedUses += s.uses;
    result.scaled = scaled;
    result.storeys = int(storeys.size());
    result.exact = all.exact, result.faceted = all.faceted, result.meshes = all.meshes;
    result.subds = all.subds, result.instances = all.instances, result.unrecovered = all.unrecovered;
    result.leftOutWhy = all.leftOut;
    for (const auto& [why, n] : all.leftOut) result.leftOut += n;
    result.missing = missing, result.grids = grids;
    (void)levelsGiven;
    for (const Storey& s : storeys) result.storeyList.push_back({s.name, s.elevation});
    result.schema = v4 ? "IFC4" : "IFC2X3";

    char stamp[32] = "";
    if (const std::tm* tm = std::localtime(&now)) std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%S", tm);
    std::string head = "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION(('ViewDefinition [notYetAssigned]'),'2;1');\n";
    head += "FILE_NAME(" + W::str(options.fileName.empty() ? std::string("model.ifc") : options.fileName) + ",'" + stamp + "',(''),(''),'Sophicfire','Sophicfire','');\n";
    head += std::string("FILE_SCHEMA(('") + (v4 ? "IFC4" : "IFC2X3") + "'));\nENDSEC;\nDATA;\n";
    return head + w.out + "ENDSEC;\nEND-ISO-10303-21;\n";
}

}  // namespace dn
