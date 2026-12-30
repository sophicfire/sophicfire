// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card IFC (docs/commands/ifc.md): what an IFC file's entities mean. The elements with a body, each body made the way
// the file describes it (an extruded outline, a set of polygons, a triangle mesh, a shape used many times, a shape
// with a part clipped off), put where its chain of placements says, with the openings of doors and windows taken out
// of the walls and slabs they are in; and each element's name, class, storey, type, material, colour and properties.
// Written from the IFC schema's public description (buildingSMART); no other program's code was looked at.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <unordered_map>
#include <unordered_set>

#include "core/Boolean.h"
#include "core/ExtrudeSrf.h"
#include "core/IfcExchange.h"
#include "core/IfcFile.h"
#include "core/Import.h"
#include "core/MergeFaces.h"
#include "core/Meshing.h"
#include "core/Measure.h"
#include "core/SurfaceSolidMore.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {
using ifc::Entity;
using ifc::File;
using ifc::Value;

// A body of polygons with up to this many of them comes in as a polysurface (each polygon a flat face); a larger one
// as a mesh.
constexpr size_t kBrepPolygons = 400;
const double kPi = 3.14159265358979323846;

struct Geom {
    std::unique_ptr<ON_Brep> brep;
    std::unique_ptr<ON_Mesh> mesh;
    ON_Color colour = ON_Color::UnsetColor;
    ON_BoundingBox box() const { return brep ? brep->BoundingBox() : mesh ? mesh->BoundingBox() : ON_BoundingBox(); }
};
using Geoms = std::vector<Geom>;

Geom copyOf(const Geom& g)
{
    Geom c;
    if (g.brep) c.brep = std::make_unique<ON_Brep>(*g.brep);
    if (g.mesh) c.mesh = std::make_unique<ON_Mesh>(*g.mesh);
    c.colour = g.colour;
    return c;
}
void transform(Geom& g, const ON_Xform& x)
{
    if (x.IsIdentity()) return;
    const bool mirror = x.Determinant() < 0;
    if (g.brep) {
        g.brep->Transform(x);
        if (mirror) g.brep->Flip();
    }
    if (g.mesh) {
        g.mesh->Transform(x);
        if (mirror) g.mesh->Flip();
    }
}
void append(Geoms& to, Geoms&& from)
{
    for (Geom& g : from) to.push_back(std::move(g));
}

ON_Xform frame(const ON_3dPoint& o, const ON_3dVector& x, const ON_3dVector& y, const ON_3dVector& z)
{
    ON_Xform m = ON_Xform::IdentityTransformation;
    for (int i = 0; i < 3; ++i) m.m_xform[i][0] = x[i], m.m_xform[i][1] = y[i], m.m_xform[i][2] = z[i], m.m_xform[i][3] = o[i];
    return m;
}

// "IFCWALLSTANDARDCASE" as the schema spells it. The file has only upper case; the usual classes are listed, any other
// gets its first letter after "Ifc" in upper case.
std::string className(const std::string& upper)
{
    static const char* const names[] = {
        "IfcWall", "IfcWallStandardCase", "IfcWallElementedCase", "IfcSlab", "IfcSlabStandardCase", "IfcSlabElementedCase", "IfcDoor",
        "IfcDoorStandardCase", "IfcWindow", "IfcWindowStandardCase", "IfcColumn", "IfcColumnStandardCase", "IfcBeam", "IfcBeamStandardCase",
        "IfcStair", "IfcStairFlight", "IfcRamp", "IfcRampFlight", "IfcRoof", "IfcRailing", "IfcCurtainWall", "IfcPlate", "IfcPlateStandardCase",
        "IfcMember", "IfcMemberStandardCase", "IfcCovering", "IfcFooting", "IfcPile", "IfcBuildingElementProxy", "IfcBuildingElementPart",
        "IfcFurnishingElement", "IfcFurniture", "IfcSystemFurnitureElement", "IfcSpace", "IfcSite", "IfcBuilding", "IfcBuildingStorey",
        "IfcOpeningElement", "IfcOpeningStandardCase", "IfcFlowTerminal", "IfcFlowSegment", "IfcFlowFitting", "IfcFlowController",
        "IfcFlowMovingDevice", "IfcFlowStorageDevice", "IfcFlowTreatmentDevice", "IfcEnergyConversionDevice", "IfcDistributionElement",
        "IfcDistributionControlElement", "IfcDistributionChamberElement", "IfcDistributionFlowElement", "IfcDistributionPort",
        "IfcSanitaryTerminal", "IfcLightFixture", "IfcAirTerminal", "IfcAirTerminalBox", "IfcPipeSegment", "IfcPipeFitting", "IfcDuctSegment",
        "IfcDuctFitting", "IfcCableSegment", "IfcCableCarrierSegment", "IfcCableCarrierFitting", "IfcElectricAppliance", "IfcOutlet",
        "IfcSwitchingDevice", "IfcValve", "IfcPump", "IfcFan", "IfcBoiler", "IfcTank", "IfcChimney", "IfcShadingDevice", "IfcTransportElement",
        "IfcGeographicElement", "IfcCivilElement", "IfcReinforcingBar", "IfcReinforcingMesh", "IfcTendon", "IfcMechanicalFastener",
        "IfcFastener", "IfcDiscreteAccessory", "IfcElementAssembly", "IfcVirtualElement", "IfcAnnotation", "IfcGrid", "IfcProxy",
        "IfcSpaceHeater", "IfcStackTerminal", "IfcWasteTerminal", "IfcFireSuppressionTerminal", "IfcMedicalDevice", "IfcSensor", "IfcAlarm",
        "IfcElectricDistributionBoard", "IfcUnitaryEquipment", "IfcCoil", "IfcDamper", "IfcFilter", "IfcLamp", "IfcSolarDevice", "IfcBearing",
        "IfcDeepFoundation", "IfcCaissonFoundation", "IfcExternalSpatialElement", "IfcSpatialZone", "IfcBuiltElement", "IfcCourse",
        "IfcPavement", "IfcKerb", "IfcRail", "IfcTrackElement", "IfcEarthworksCut", "IfcEarthworksFill", "IfcBridge", "IfcBridgePart",
        "IfcRoad", "IfcRoadPart", "IfcFacility", "IfcFacilityPart", "IfcProject"};
    static const std::unordered_map<std::string, std::string> byUpper = [] {
        std::unordered_map<std::string, std::string> m;
        for (const char* n : names) {
            std::string u = n;
            for (char& c : u) c = char(std::toupper(static_cast<unsigned char>(c)));
            m[u] = n;
        }
        return m;
    }();
    if (const auto it = byUpper.find(upper); it != byUpper.end()) return it->second;
    std::string s = upper;
    for (size_t i = 0; i < s.size(); ++i) s[i] = char(i == 0 || i == 3 ? std::toupper(static_cast<unsigned char>(s[i])) : std::tolower(static_cast<unsigned char>(s[i])));
    return s;
}

std::string numberText(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.12g", v);
    return buf;
}
// A property's value as text.
std::string valueText(const Value& given)
{
    const Value& v = given.plain();
    switch (v.kind) {
    case Value::Kind::String: return v.s;
    case Value::Kind::Enum: return v.s == "T" ? "true" : v.s == "F" ? "false" : v.s == "U" ? "unknown" : v.s;
    case Value::Kind::Int: return std::to_string(v.i);
    case Value::Kind::Real: return numberText(v.r);
    case Value::Kind::List: {
        std::string s;
        for (const Value& x : v.list) s += (s.empty() ? "" : ", ") + valueText(x);
        return s;
    }
    default: return {};
    }
}

// ---- polygons
ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
        n.x += (p[j].y - p[i].y) * (p[j].z + p[i].z);
        n.y += (p[j].z - p[i].z) * (p[j].x + p[i].x);
        n.z += (p[j].x - p[i].x) * (p[j].y + p[i].y);
    }
    return n;
}
// A flat polygon without holes as triangles (indices into p): ears cut off one after another.
std::vector<std::array<int, 3>> triangles(const std::vector<ON_2dPoint>& p)
{
    std::vector<std::array<int, 3>> out;
    const int n = int(p.size());
    if (n < 3) return out;
    double area = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) area += p[size_t(j)].x * p[size_t(i)].y - p[size_t(i)].x * p[size_t(j)].y;
    std::vector<int> v(size_t(n), 0);
    for (int i = 0; i < n; ++i) v[size_t(i)] = area >= 0 ? i : n - 1 - i;
    auto cross = [&](int a, int b, int c) { return (p[size_t(b)].x - p[size_t(a)].x) * (p[size_t(c)].y - p[size_t(a)].y) - (p[size_t(b)].y - p[size_t(a)].y) * (p[size_t(c)].x - p[size_t(a)].x); };
    while (v.size() > 3) {
        const int m = int(v.size());
        int ear = -1;
        double best = -1e300;
        for (int i = 0; i < m && ear < 0; ++i) {
            const int a = v[size_t((i + m - 1) % m)], b = v[size_t(i)], c = v[size_t((i + 1) % m)];
            const double k = cross(a, b, c);
            if (k > best) best = k;
            if (k <= 0) continue;
            bool inside = false;
            for (int j = 0; j < m && !inside; ++j) {
                const int q = v[size_t(j)];
                if (q == a || q == b || q == c) continue;
                inside = cross(a, b, q) >= 0 && cross(b, c, q) >= 0 && cross(c, a, q) >= 0;
            }
            if (!inside) ear = i;
        }
        if (ear < 0) {  // nothing clean to cut (a polygon that touches itself): the widest corner
            for (int i = 0; i < m; ++i)
                if (cross(v[size_t((i + m - 1) % m)], v[size_t(i)], v[size_t((i + 1) % m)]) == best) ear = i;
            if (ear < 0) ear = 0;
        }
        out.push_back({v[size_t((ear + m - 1) % m)], v[size_t(ear)], v[size_t((ear + 1) % m)]});
        v.erase(v.begin() + ear);
    }
    out.push_back({v[0], v[1], v[2]});
    return out;
}

struct Poly {
    std::vector<std::vector<ON_3dPoint>> loops;  // the outline, then the holes
};

// A mesh's points, one for each place.
struct Welder {
    ON_Mesh& m;
    double q;
    struct Key {
        long long x, y, z;
        bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct Hash {
        size_t operator()(const Key& k) const { return size_t(k.x * 73856093ll ^ k.y * 19349663ll ^ k.z * 83492791ll); }
    };
    std::unordered_map<Key, int, Hash> at;
    Welder(ON_Mesh& mesh, double quantum) : m(mesh), q(quantum) {}
    int add(const ON_3dPoint& p)
    {
        const Key k{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
        const auto it = at.find(k);
        if (it != at.end()) return it->second;
        const int i = m.m_V.Count();
        m.m_V.Append(ON_3fPoint(p));
        m.m_dV.Append(p);
        at.emplace(k, i);
        return i;
    }
    void face(int a, int b, int c, int d = -1)
    {
        if (a == b || b == c || a == c) return;
        ON_MeshFace& f = m.m_F.AppendNew();
        f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = d < 0 || d == a || d == c ? c : d;
    }
};
void finish(ON_Mesh& m)
{
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    m.Compact();
}

// ---- the file's meaning
struct Model {
    const File& f;
    IfcReadResult& out;
    double tol = 1e-3;  // the model's tolerance in the file's unit
    double angle = 1;   // radians in one of the file's plane angle units
    int depth = 0;
    std::unordered_map<long long, ON_Xform> placements;
    std::unordered_map<long long, Geoms> maps;         // a representation map's body, made once
    std::unordered_map<long long, ON_Color> styled;    // a representation item's colour
    std::unordered_map<long long, ON_Color> materialColour;

    Model(const File& file, IfcReadResult& result) : f(file), out(result) {}

    // ---- points, directions, placements
    ON_3dPoint point(const Value& ref) const
    {
        const Entity* e = f.find(ref);
        if (!e || !e->is("IFCCARTESIANPOINT")) return ON_3dPoint::Origin;
        const Value& c = e->arg(0);
        return ON_3dPoint(c.at(0).number(), c.at(1).number(), c.at(2).number());
    }
    ON_3dVector direction(const Value& ref, const ON_3dVector& fallback) const
    {
        const Entity* e = f.find(ref);
        if (!e || !e->is("IFCDIRECTION")) return fallback;
        const Value& c = e->arg(0);
        ON_3dVector v(c.at(0).number(), c.at(1).number(), c.at(2).number());
        return v.Unitize() ? v : fallback;
    }
    // IfcAxis2Placement3D, IfcAxis2Placement2D or IfcAxis1Placement as a frame.
    ON_Xform axis2(const Value& ref) const
    {
        const Entity* e = f.find(ref);
        if (!e) return ON_Xform::IdentityTransformation;
        const ON_3dPoint o = point(e->arg(0));
        ON_3dVector z = ON_3dVector::ZAxis, x = ON_3dVector::XAxis;
        if (e->is("IFCAXIS2PLACEMENT3D")) {
            z = direction(e->arg(1), ON_3dVector::ZAxis);
            x = direction(e->arg(2), ON_3dVector::XAxis);
        } else if (e->is("IFCAXIS2PLACEMENT2D")) {
            x = direction(e->arg(1), ON_3dVector::XAxis);
        } else if (e->is("IFCAXIS1PLACEMENT")) {
            z = direction(e->arg(1), ON_3dVector::ZAxis);
        } else {
            return ON_Xform::IdentityTransformation;
        }
        x = x - (x * z) * z;
        if (!x.Unitize()) {
            x = std::abs(z.x) < 0.9 ? ON_3dVector::XAxis : ON_3dVector::YAxis;
            x = x - (x * z) * z;
            x.Unitize();
        }
        return frame(o, x, ON_CrossProduct(z, x), z);
    }
    ON_Xform placement(const Value& ref, int guard = 0)
    {
        const Entity* e = f.find(ref);
        if (!e || !e->is("IFCLOCALPLACEMENT") || guard > 200) return ON_Xform::IdentityTransformation;
        if (const auto it = placements.find(e->id); it != placements.end()) return it->second;
        const ON_Xform x = placement(e->arg(0), guard + 1) * axis2(e->arg(1));
        placements[e->id] = x;
        return x;
    }
    // IfcCartesianTransformationOperator3D (and its non-uniform kind).
    ON_Xform cartesianOperator(const Value& ref) const
    {
        const Entity* e = f.find(ref);
        if (!e || e->type.rfind("IFCCARTESIANTRANSFORMATIONOPERATOR", 0) != 0) return ON_Xform::IdentityTransformation;
        const bool flat = e->type.find("2D") != std::string::npos;
        const ON_3dPoint o = point(e->arg(2));
        const double s = e->arg(3).isNull() ? 1 : e->arg(3).number(1);
        ON_3dVector z = flat ? ON_3dVector::ZAxis : direction(e->arg(4), ON_3dVector::ZAxis);
        ON_3dVector x = direction(e->arg(0), ON_3dVector::XAxis);
        x = x - (x * z) * z;
        if (!x.Unitize()) x = ON_3dVector::XAxis;
        ON_3dVector y = ON_CrossProduct(z, x);
        if (!e->arg(1).isNull() && direction(e->arg(1), y) * y < 0) y = -y;  // a mirrored operator
        double sy = s, sz = s;
        if (e->type.find("NONUNIFORM") != std::string::npos) {
            const size_t k = flat ? 4 : 5;
            sy = e->arg(k).isNull() ? s : e->arg(k).number(s);
            sz = flat ? 1 : e->arg(k + 1).isNull() ? s : e->arg(k + 1).number(s);
        }
        return frame(o, s * x, sy * y, sz * z);
    }

    // ---- units
    static double prefix(const std::string& p)
    {
        static const std::pair<const char*, double> table[] = {{"EXA", 1e18}, {"PETA", 1e15}, {"TERA", 1e12}, {"GIGA", 1e9}, {"MEGA", 1e6},
                                                               {"KILO", 1e3}, {"HECTO", 1e2}, {"DECA", 10}, {"DECI", 0.1}, {"CENTI", 0.01},
                                                               {"MILLI", 1e-3}, {"MICRO", 1e-6}, {"NANO", 1e-9}, {"PICO", 1e-12}, {"FEMTO", 1e-15},
                                                               {"ATTO", 1e-18}};
        for (const auto& t : table)
            if (p == t.first) return t.second;
        return 1;
    }
    // How many SI base units (metres, radians) one of this unit is; 0 when it is no unit of that kind.
    double unitSize(const Entity* u, const char* kind, int guard = 0) const
    {
        if (!u || guard > 4) return 0;
        if (u->is("IFCSIUNIT")) return u->arg(1).text() == kind ? prefix(u->arg(2).text()) : 0;
        if (u->type.rfind("IFCCONVERSIONBASEDUNIT", 0) == 0) {
            if (u->arg(1).text() != kind) return 0;
            const Entity* m = f.find(u->arg(3));
            if (!m || !m->is("IFCMEASUREWITHUNIT")) return 0;
            const double base = unitSize(f.find(m->arg(1)), kind, guard + 1);
            return m->arg(0).number(0) * (base > 0 ? base : 1);
        }
        return 0;
    }
    void readUnits()
    {
        double metres = 0;
        for (const Entity& e : f.entities) {
            if (!e.is("IFCUNITASSIGNMENT")) continue;
            for (const Value& r : e.arg(0).list) {
                const Entity* u = f.find(r);
                if (const double m = unitSize(u, "LENGTHUNIT"); m > 0 && metres == 0) metres = m;
                if (const double a = unitSize(u, "PLANEANGLEUNIT"); a > 0) angle = a;
            }
            break;
        }
        if (metres <= 0) {
            metres = 1;
            out.notes.push_back("The file names no length unit: its numbers are taken as meters.");
        }
        auto is = [&](double v) { return std::abs(metres - v) <= 1e-9 * v; };
        out.toUnits = 1;
        if (is(1)) out.units = ON::LengthUnitSystem::Meters;
        else if (is(1e-3)) out.units = ON::LengthUnitSystem::Millimeters;
        else if (is(1e-2)) out.units = ON::LengthUnitSystem::Centimeters;
        else if (is(0.0254)) out.units = ON::LengthUnitSystem::Inches;
        else if (is(0.3048)) out.units = ON::LengthUnitSystem::Feet;
        else out.units = ON::LengthUnitSystem::Meters, out.toUnits = metres;
    }

    // ---- curves
    std::vector<ON_3dPoint> pointList(const Value& ref) const
    {
        std::vector<ON_3dPoint> p;
        const Entity* e = f.find(ref);
        if (!e || e->type.rfind("IFCCARTESIANPOINTLIST", 0) != 0) return p;
        for (const Value& c : e->arg(0).list) p.emplace_back(c.at(0).number(), c.at(1).number(), c.at(2).number());
        return p;
    }
    static std::unique_ptr<ON_Curve> polyline(const std::vector<ON_3dPoint>& pts)
    {
        ON_Polyline pl;
        for (const ON_3dPoint& p : pts)
            if (pl.Count() == 0 || p.DistanceTo(pl[pl.Count() - 1]) > 0) pl.Append(p);
        if (pl.Count() < 2) return nullptr;
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    // Pieces in order as one curve: each piece starts where the one before ended.
    std::unique_ptr<ON_Curve> chain(std::vector<std::unique_ptr<ON_Curve>>& pieces) const
    {
        if (pieces.empty()) return nullptr;
        if (pieces.size() == 1) return std::move(pieces[0]);
        auto pc = std::make_unique<ON_PolyCurve>();
        for (auto& c : pieces) {
            if (!c) continue;
            if (pc->Count() > 0) {
                const ON_3dPoint end = pc->PointAtEnd();
                if (c->PointAtStart().DistanceTo(end) > 100 * tol) return nullptr;  // the pieces do not follow one another
                c->SetStartPoint(end);
            }
            pc->Append(c.release());
        }
        if (pc->Count() == 0) return nullptr;
        if (!pc->IsClosed() && pc->PointAtStart().DistanceTo(pc->PointAtEnd()) <= 100 * tol) pc->SetEndPoint(pc->PointAtStart());
        return pc;
    }
    // An angle or a point on a circle (a trimmed curve's end) as the circle's angle in radians.
    bool trimAngle(const Value& trim, const ON_Xform& toCircle, bool cartesianFirst, double& a) const
    {
        const Value* param = nullptr;
        const Entity* pt = nullptr;
        for (const Value& t : trim.list) {
            if (t.kind == Value::Kind::Typed || t.kind == Value::Kind::Real || t.kind == Value::Kind::Int) param = &t;
            else if (const Entity* e = f.find(t); e && e->is("IFCCARTESIANPOINT")) pt = e;
        }
        if (pt && (cartesianFirst || !param)) {
            const Value& c = pt->arg(0);
            const ON_3dPoint q = toCircle * ON_3dPoint(c.at(0).number(), c.at(1).number(), c.at(2).number());
            a = std::atan2(q.y, q.x);
            return true;
        }
        if (param) {
            a = param->number() * angle;
            return true;
        }
        return false;
    }
    std::unique_ptr<ON_Curve> curve(const Value& ref, int guard = 0) const
    {
        const Entity* e = f.find(ref);
        if (!e || guard > 20) return nullptr;
        if (e->is("IFCPOLYLINE")) {
            std::vector<ON_3dPoint> pts;
            for (const Value& p : e->arg(0).list) pts.push_back(point(p));
            return polyline(pts);
        }
        if (e->is("IFCINDEXEDPOLYCURVE")) {
            const std::vector<ON_3dPoint> p = pointList(e->arg(0));
            if (e->arg(1).isNull()) return polyline(p);
            std::vector<std::unique_ptr<ON_Curve>> pieces;
            auto at = [&](const Value& i) -> const ON_3dPoint* {
                const long long k = (long long)i.number(0) - 1;
                return k >= 0 && size_t(k) < p.size() ? &p[size_t(k)] : nullptr;
            };
            for (const Value& s : e->arg(1).list) {
                const Value& idx = s.plain();
                if (s.kind == Value::Kind::Typed && s.s == "IFCARCINDEX" && idx.size() == 3) {
                    const ON_3dPoint *a = at(idx.at(0)), *b = at(idx.at(1)), *c = at(idx.at(2));
                    if (!a || !b || !c) return nullptr;
                    const ON_Arc arc(*a, *b, *c);
                    if (arc.IsValid()) pieces.push_back(std::make_unique<ON_ArcCurve>(arc));
                    else pieces.push_back(polyline({*a, *c}));
                } else {
                    std::vector<ON_3dPoint> pts;
                    for (const Value& i : idx.list)
                        if (const ON_3dPoint* q = at(i)) pts.push_back(*q);
                    if (auto c = polyline(pts)) pieces.push_back(std::move(c));
                }
            }
            return chain(pieces);
        }
        if (e->type.rfind("IFCCOMPOSITECURVE", 0) == 0 || e->is("IFCBOUNDARYCURVE") || e->is("IFCOUTERBOUNDARYCURVE")) {
            std::vector<std::unique_ptr<ON_Curve>> pieces;
            for (const Value& s : e->arg(0).list) {
                const Entity* seg = f.find(s);
                if (!seg || !seg->is("IFCCOMPOSITECURVESEGMENT")) return nullptr;
                auto c = curve(seg->arg(2), guard + 1);
                if (!c) return nullptr;
                if (!seg->arg(1).truth(true)) c->Reverse();
                pieces.push_back(std::move(c));
            }
            return chain(pieces);
        }
        if (e->is("IFCCIRCLE") || e->is("IFCELLIPSE")) {
            const ON_Xform x = axis2(e->arg(0));
            std::unique_ptr<ON_Curve> c;
            if (e->is("IFCCIRCLE")) {
                c = std::make_unique<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, e->arg(1).number()));
            } else {
                auto n = std::make_unique<ON_NurbsCurve>();
                if (!ON_Ellipse(ON_Plane::World_xy, e->arg(1).number(), e->arg(2).number()).GetNurbForm(*n)) return nullptr;
                c = std::move(n);
            }
            if (!c->IsValid() || !c->Transform(x)) return nullptr;
            return c;
        }
        if (e->is("IFCTRIMMEDCURVE")) {
            const Entity* basis = f.find(e->arg(0));
            if (!basis) return nullptr;
            const bool sense = e->arg(3).truth(true), cartesian = e->arg(4).text() == "CARTESIAN";
            if (basis->is("IFCLINE")) {
                const ON_3dPoint o = point(basis->arg(0));
                const Entity* vec = f.find(basis->arg(1));
                const ON_3dVector d = vec ? direction(vec->arg(0), ON_3dVector::XAxis) * vec->arg(1).number(1) : ON_3dVector::XAxis;
                auto end = [&](const Value& trim, ON_3dPoint& p) {
                    const Value* param = nullptr;
                    const Entity* pt = nullptr;
                    for (const Value& t : trim.list) {
                        if (t.kind == Value::Kind::Typed || t.kind == Value::Kind::Real || t.kind == Value::Kind::Int) param = &t;
                        else if (const Entity* q = f.find(t); q && q->is("IFCCARTESIANPOINT")) pt = q;
                    }
                    if (pt && (cartesian || !param)) {
                        const Value& c = pt->arg(0);
                        p = ON_3dPoint(c.at(0).number(), c.at(1).number(), c.at(2).number());
                        return true;
                    }
                    if (!param) return false;
                    p = o + param->number() * d;
                    return true;
                };
                ON_3dPoint a, b;
                if (!end(e->arg(1), a) || !end(e->arg(2), b)) return nullptr;
                return polyline(sense ? std::vector<ON_3dPoint>{a, b} : std::vector<ON_3dPoint>{b, a});
            }
            if (basis->is("IFCCIRCLE")) {
                const ON_Xform x = axis2(basis->arg(0));
                ON_Xform back = x;
                const bool ok = back.Invert();
                double a1 = 0, a2 = 0;
                if (!ok || !trimAngle(e->arg(1), back, cartesian, a1) || !trimAngle(e->arg(2), back, cartesian, a2)) return nullptr;
                // With the circle's sense: from the first trim counter-clockwise to the second; against it: clockwise.
                double from = sense ? a1 : a2, to = sense ? a2 : a1;
                while (to <= from + 1e-12) to += 2 * kPi;
                const ON_Arc arc(ON_Circle(ON_Plane::World_xy, basis->arg(1).number()), ON_Interval(from, to));
                if (!arc.IsValid()) return nullptr;
                auto c = std::make_unique<ON_ArcCurve>(arc);
                if (!c->Transform(x)) return nullptr;
                if (!sense) c->Reverse();
                return c;
            }
            return nullptr;
        }
        if (e->is("IFCBSPLINECURVEWITHKNOTS") || e->is("IFCRATIONALBSPLINECURVEWITHKNOTS")) {
            const int degree = int(e->arg(0).number());
            const Value& cps = e->arg(1);
            std::vector<double> knots;
            for (size_t k = 0; k < e->arg(6).size(); ++k)
                for (int m = 0; m < int(e->arg(5).at(k).number(1)); ++m) knots.push_back(e->arg(6).at(k).number());
            const int n = int(cps.size());
            if (degree < 1 || n < degree + 1 || int(knots.size()) != n + degree + 1) return nullptr;
            const bool rational = e->is("IFCRATIONALBSPLINECURVEWITHKNOTS");
            auto c = std::make_unique<ON_NurbsCurve>(3, rational, degree + 1, n);
            for (int i = 0; i < n; ++i) {
                const ON_3dPoint p = point(cps.at(size_t(i)));
                const double w = rational ? e->arg(8).at(size_t(i)).number(1) : 1;
                if (rational) c->SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
                else c->SetCV(i, p);
            }
            for (int i = 0; i < c->KnotCount(); ++i) c->SetKnot(i, knots[size_t(i) + 1]);  // openNURBS leaves out the two outer knots
            return c->IsValid() ? std::move(c) : nullptr;
        }
        return nullptr;
    }

    // ---- profiles: closed curves in the XY plane, the outline first, then the holes
    static std::unique_ptr<ON_Curve> closedPolygon(const std::vector<std::array<double, 3>>& xyz)
    {
        std::vector<ON_3dPoint> p;
        for (const auto& c : xyz) p.emplace_back(c[0], c[1], c[2]);
        p.push_back(p.front());
        return polyline(p);
    }
    static std::unique_ptr<ON_Curve> rectangle(double w, double h)
    {
        return closedPolygon({{-w / 2, -h / 2, 0}, {w / 2, -h / 2, 0}, {w / 2, h / 2, 0}, {-w / 2, h / 2, 0}});
    }
    bool profile(const Value& ref, std::vector<std::unique_ptr<ON_Curve>>& loops, std::string& kind) const
    {
        const Entity* e = f.find(ref);
        if (!e) return false;
        kind = className(e->type);
        auto N = [&](size_t k) { return e->arg(k).number(0); };
        if (e->is("IFCARBITRARYCLOSEDPROFILEDEF") || e->is("IFCARBITRARYPROFILEDEFWITHVOIDS")) {
            auto outer = curve(e->arg(2));
            if (!outer) return false;
            loops.push_back(std::move(outer));
            if (e->is("IFCARBITRARYPROFILEDEFWITHVOIDS"))
                for (const Value& h : e->arg(3).list)
                    if (auto c = curve(h)) loops.push_back(std::move(c));
        } else if (e->is("IFCRECTANGLEPROFILEDEF") || e->is("IFCROUNDEDRECTANGLEPROFILEDEF")) {
            loops.push_back(rectangle(N(3), N(4)));
        } else if (e->is("IFCRECTANGLEHOLLOWPROFILEDEF")) {
            loops.push_back(rectangle(N(3), N(4)));
            if (N(3) > 2 * N(5) && N(4) > 2 * N(5)) loops.push_back(rectangle(N(3) - 2 * N(5), N(4) - 2 * N(5)));
        } else if (e->is("IFCCIRCLEPROFILEDEF") || e->is("IFCCIRCLEHOLLOWPROFILEDEF")) {
            if (N(3) <= 0) return false;
            loops.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, N(3))));
            if (e->is("IFCCIRCLEHOLLOWPROFILEDEF") && N(3) > N(4) && N(4) > 0) loops.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, N(3) - N(4))));
        } else if (e->is("IFCELLIPSEPROFILEDEF")) {
            auto n = std::make_unique<ON_NurbsCurve>();
            if (!ON_Ellipse(ON_Plane::World_xy, N(3), N(4)).GetNurbForm(*n)) return false;
            loops.push_back(std::move(n));
        } else if (e->is("IFCISHAPEPROFILEDEF")) {
            const double b = N(3) / 2, h = N(4) / 2, w = N(5) / 2, t = N(6);
            loops.push_back(closedPolygon({{-b, -h, 0}, {b, -h, 0}, {b, -h + t, 0}, {w, -h + t, 0}, {w, h - t, 0}, {b, h - t, 0}, {b, h, 0}, {-b, h, 0},
                                           {-b, h - t, 0}, {-w, h - t, 0}, {-w, -h + t, 0}, {-b, -h + t, 0}}));
        } else if (e->is("IFCLSHAPEPROFILEDEF")) {
            const double d = N(3) / 2, w = (e->arg(4).isNull() ? N(3) : N(4)) / 2, t = N(5);
            loops.push_back(closedPolygon({{-w, -d, 0}, {w, -d, 0}, {w, -d + t, 0}, {-w + t, -d + t, 0}, {-w + t, d, 0}, {-w, d, 0}}));
        } else if (e->is("IFCTSHAPEPROFILEDEF")) {
            const double d = N(3) / 2, b = N(4) / 2, w = N(5) / 2, t = N(6);
            loops.push_back(closedPolygon({{-w, -d, 0}, {w, -d, 0}, {w, d - t, 0}, {b, d - t, 0}, {b, d, 0}, {-b, d, 0}, {-b, d - t, 0}, {-w, d - t, 0}}));
        } else if (e->is("IFCUSHAPEPROFILEDEF")) {
            const double d = N(3) / 2, b = N(4) / 2, w = N(5), t = N(6);
            loops.push_back(closedPolygon({{-b, -d, 0}, {b, -d, 0}, {b, -d + t, 0}, {-b + w, -d + t, 0}, {-b + w, d - t, 0}, {b, d - t, 0}, {b, d, 0}, {-b, d, 0}}));
        } else if (e->is("IFCCSHAPEPROFILEDEF")) {
            const double d = N(3) / 2, b = N(4) / 2, t = N(5), g = N(6);
            loops.push_back(closedPolygon({{-b, -d, 0}, {b, -d, 0}, {b, -d + g, 0}, {b - t, -d + g, 0}, {b - t, -d + t, 0}, {-b + t, -d + t, 0},
                                           {-b + t, d - t, 0}, {b - t, d - t, 0}, {b - t, d - g, 0}, {b, d - g, 0}, {b, d, 0}, {-b, d, 0}}));
        } else if (e->is("IFCZSHAPEPROFILEDEF")) {
            const double d = N(3) / 2, b = N(4), w = N(5) / 2, t = N(6);
            loops.push_back(closedPolygon({{-w, -d, 0}, {b - w, -d, 0}, {b - w, -d + t, 0}, {w, -d + t, 0}, {w, d, 0}, {-b + w, d, 0}, {-b + w, d - t, 0}, {-w, d - t, 0}}));
        } else {
            return false;
        }
        for (const auto& c : loops)
            if (!c) return false;
        // A parameterized profile sits where its own placement says.
        const bool parameterized = !e->is("IFCARBITRARYCLOSEDPROFILEDEF") && !e->is("IFCARBITRARYPROFILEDEFWITHVOIDS");
        if (parameterized && !e->arg(2).isNull()) {
            const ON_Xform x = axis2(e->arg(2));
            for (auto& c : loops)
                if (!c->Transform(x)) return false;
        }
        for (const auto& c : loops)
            if (!c->IsClosed()) return false;
        return true;
    }
    std::unique_ptr<ON_Brep> profileFace(const Value& ref, std::string& kind) const
    {
        std::vector<std::unique_ptr<ON_Curve>> loops;
        if (!profile(ref, loops, kind)) return nullptr;
        std::vector<const ON_Curve*> ptrs;
        for (const auto& c : loops) ptrs.push_back(c.get());
        PlanarSurfaces ps = planarSurfaces(ptrs, ON_3dVector::ZAxis, tol);
        if (ps.breps.size() != 1) return nullptr;
        return std::move(ps.breps[0]);
    }
    static void outward(ON_Brep& b)
    {
        if (b.IsSolid() && b.SolidOrientation() < 0) b.Flip();
    }

    // ---- bodies
    Geoms solid(std::unique_ptr<ON_Brep> b) const
    {
        Geoms g;
        if (!b || !b->IsValid()) return g;
        outward(*b);
        g.emplace_back();
        g.back().brep = std::move(b);
        return g;
    }
    void skip(const std::string& what) { ++out.skipped[what]; }

    Geoms extrusion(const Entity& e)
    {
        std::string kind;
        auto face = profileFace(e.arg(0), kind);
        if (!face) {
            skip("an extrusion whose outline is " + (kind.empty() ? std::string("missing") : "an " + kind));
            return {};
        }
        const ON_3dVector d = direction(e.arg(2), ON_3dVector::ZAxis);
        const double depth = e.arg(3).number(0);
        std::string why;
        auto b = depth > 0 ? extrudeSurface(*face, depth * d, true, tol, why) : nullptr;
        if (!b) {
            skip("an extrusion that could not be made");
            return {};
        }
        if (!e.arg(1).isNull()) b->Transform(axis2(e.arg(1)));
        return solid(std::move(b));
    }
    Geoms revolved(const Entity& e)
    {
        std::vector<std::unique_ptr<ON_Curve>> loops;
        std::string kind;
        const Entity* axis = f.find(e.arg(2));
        if (!profile(e.arg(0), loops, kind) || loops.size() != 1 || !axis) {
            skip("a revolved outline with holes or of a kind not read");
            return {};
        }
        const ON_3dPoint o = point(axis->arg(0));
        const ON_3dVector d = direction(axis->arg(1), ON_3dVector::ZAxis);
        double a = e.arg(3).number(0) * angle;
        if (a <= 0 || a > 2 * kPi) a = 2 * kPi;
        std::string why;
        auto b = revolveCurve(*loops[0], ON_Line(o, o + d), a, tol, why);
        if (b && a < 2 * kPi - 1e-9) {
            CapResult c = capPlanarHoles(*b, tol);
            if (c.brep) b = std::move(c.brep);
        }
        if (!b) {
            skip("a revolved body that could not be made");
            return {};
        }
        if (!e.arg(1).isNull()) b->Transform(axis2(e.arg(1)));
        return solid(std::move(b));
    }
    Geoms primitive(const Entity& e)
    {
        std::unique_ptr<ON_Brep> b;
        if (e.is("IFCBLOCK")) {
            const double x = e.arg(1).number(), y = e.arg(2).number(), z = e.arg(3).number();
            const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                                     ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
            if (x > 0 && y > 0 && z > 0) b.reset(ON_BrepBox(c));
        } else if (e.is("IFCRIGHTCIRCULARCYLINDER")) {
            if (e.arg(1).number() > 0 && e.arg(2).number() > 0)
                b.reset(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, e.arg(2).number()), e.arg(1).number()), true, true));
        } else if (e.is("IFCSPHERE")) {
            if (e.arg(1).number() > 0) b.reset(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, e.arg(1).number())));
        }
        if (!b) {
            skip("a primitive that could not be made");
            return {};
        }
        b->Transform(axis2(e.arg(0)));
        return solid(std::move(b));
    }

    // The polygons of IfcFace entities.
    void faces(const Value& list, std::vector<Poly>& polys) const
    {
        for (const Value& fr : list.list) {
            const Entity* face = f.find(fr);
            if (!face) continue;
            Poly poly;
            for (const Value& br : face->arg(0).list) {
                const Entity* bound = f.find(br);
                const Entity* loop = bound ? f.find(bound->arg(0)) : nullptr;
                if (!loop || !loop->is("IFCPOLYLOOP")) continue;
                std::vector<ON_3dPoint> pts;
                for (const Value& p : loop->arg(0).list) pts.push_back(point(p));
                if (!bound->arg(1).truth(true)) std::reverse(pts.begin(), pts.end());
                if (pts.size() < 3) continue;
                if (bound->is("IFCFACEOUTERBOUND")) poly.loops.insert(poly.loops.begin(), std::move(pts));
                else poly.loops.push_back(std::move(pts));
            }
            if (!poly.loops.empty()) polys.push_back(std::move(poly));
        }
    }
    static void clean(std::vector<ON_3dPoint>& p, double tol)
    {
        std::vector<ON_3dPoint> q;
        for (const ON_3dPoint& x : p)
            if (q.empty() || x.DistanceTo(q.back()) > tol) q.push_back(x);
        while (q.size() > 1 && q.front().DistanceTo(q.back()) <= tol) q.pop_back();
        p = std::move(q);
    }
    // One flat face for a polygon; null when it is not flat within the tolerance, or crosses itself.
    std::unique_ptr<ON_Brep> flatFace(const Poly& poly) const
    {
        std::vector<std::unique_ptr<ON_Curve>> curves;
        ON_3dVector n = newell(poly.loops[0]);
        if (!n.Unitize()) return nullptr;
        for (const auto& loop : poly.loops) {
            std::vector<ON_3dPoint> p = loop;
            p.push_back(p.front());
            auto c = polyline(p);
            if (!c) return nullptr;
            curves.push_back(std::move(c));
        }
        std::vector<const ON_Curve*> ptrs;
        for (const auto& c : curves) ptrs.push_back(c.get());
        PlanarSurfaces ps = planarSurfaces(ptrs, n, tol);
        if (ps.breps.size() != 1 || ps.nonPlanar || ps.selfCrossing) return nullptr;
        if (const auto fn = planarNormal(*ps.breps[0], tol); fn && *fn * n < 0) ps.breps[0]->Flip();
        return std::move(ps.breps[0]);
    }
    // The polygons as polysurfaces. Polygons that share a side (the same two points) belong to one piece; each piece is
    // joined on its own, so two closed shells that only touch (a door's frame and its leaf) stay two closed shells.
    // Empty when a polygon is not flat, or they fall into more than 64 pieces (then they are a mesh).
    std::vector<std::unique_ptr<ON_Brep>> polygonBreps(std::vector<Poly>& polys) const
    {
        std::vector<Poly> kept;
        for (Poly& poly : polys) {
            for (auto& l : poly.loops) clean(l, tol);
            if (poly.loops[0].size() < 3) continue;  // a sliver: nothing
            poly.loops.erase(std::remove_if(poly.loops.begin() + 1, poly.loops.end(), [](const auto& l) { return l.size() < 3; }), poly.loops.end());
            kept.push_back(std::move(poly));
        }
        // Which polygons hang together.
        std::vector<int> group(kept.size());
        for (size_t i = 0; i < group.size(); ++i) group[i] = int(i);
        std::function<int(int)> root = [&](int i) { return group[size_t(i)] == i ? i : group[size_t(i)] = root(group[size_t(i)]); };
        {
            ON_Mesh scratch;
            Welder w(scratch, std::max(tol, 1e-9));
            std::unordered_map<unsigned long long, int> sideOf;
            for (size_t i = 0; i < kept.size(); ++i)
                for (const auto& l : kept[i].loops)
                    for (size_t k = 0; k < l.size(); ++k) {
                        const int a = w.add(l[k]), c = w.add(l[(k + 1) % l.size()]);
                        if (a == c) continue;
                        const unsigned long long key = (static_cast<unsigned long long>(static_cast<unsigned>(std::min(a, c))) << 32) | static_cast<unsigned>(std::max(a, c));
                        const auto [it, fresh] = sideOf.emplace(key, int(i));
                        if (!fresh) group[size_t(root(int(i)))] = root(it->second);
                    }
        }
        std::map<int, std::vector<size_t>> pieces;
        for (size_t i = 0; i < kept.size(); ++i) pieces[root(int(i))].push_back(i);
        if (pieces.size() > 64) return {};
        std::vector<std::unique_ptr<ON_Brep>> outBreps;
        for (const auto& [r, members] : pieces) {
            std::vector<std::unique_ptr<ON_Brep>> made;
            for (size_t i : members) {
                auto face = flatFace(kept[i]);
                if (!face) return {};
                made.push_back(std::move(face));
            }
            const size_t first = outBreps.size();
            if (made.size() < 2) {
                outBreps.push_back(std::move(made[0]));
            } else {
                std::vector<const ON_Brep*> ptrs;
                for (const auto& b : made) ptrs.push_back(b.get());
                JoinBrepsResult j = joinBreps(ptrs, tol);
                std::vector<char> used(made.size(), 0);
                for (size_t k = 0; k < j.breps.size(); ++k) {
                    for (int i : j.used[k]) used[size_t(i)] = 1;
                    outBreps.push_back(std::move(j.breps[k]));
                }
                for (size_t i = 0; i < made.size(); ++i)
                    if (!used[i]) outBreps.push_back(std::move(made[i]));
            }
            if (outBreps.size() > 64) return {};
            for (size_t k = first; k < outBreps.size(); ++k) {
                auto& b = outBreps[k];
                outward(*b);
                // Triangles and strips lying in one plane are one face again.
                if (b->m_F.Count() > 1) {
                    MergeFacesResult m = mergeCoplanarFaces(*b, tol);
                    if (m.brep && m.brep->IsValid()) b = std::move(m.brep);
                }
            }
        }
        return outBreps;
    }
    std::unique_ptr<ON_Mesh> polygonMesh(const std::vector<Poly>& polys) const
    {
        auto mesh = std::make_unique<ON_Mesh>();
        Welder w(*mesh, std::max(tol * 0.1, 1e-9));
        for (const Poly& poly : polys) {
            const auto& outer = poly.loops[0];
            if (outer.size() < 3) continue;
            if (poly.loops.size() == 1 && outer.size() <= 4) {
                // (the points made in the face's order on every system)
                const int a = w.add(outer[0]), b = w.add(outer[1]), c = w.add(outer[2]);
                w.face(a, b, c, outer.size() == 4 ? w.add(outer[3]) : -1);
                continue;
            }
            if (poly.loops.size() > 1) {  // holes: through the flat face's own mesh
                if (auto face = flatFace(poly)) {
                    MeshSettings s;
                    s.maxDeviation = tol;
                    const DisplayMesh dm = meshBrep(*face, s);
                    for (const auto& q : dm.faces) {
                        const int a = w.add(dm.vertices[size_t(q[0])]), b = w.add(dm.vertices[size_t(q[1])]), c = w.add(dm.vertices[size_t(q[2])]);
                        w.face(a, b, c, q[3] == q[2] ? -1 : w.add(dm.vertices[size_t(q[3])]));
                    }
                    continue;
                }
            }
            ON_3dVector n = newell(outer);
            if (!n.Unitize()) continue;
            const ON_Plane plane(outer[0], n);
            std::vector<ON_2dPoint> flat;
            for (const ON_3dPoint& p : outer) {
                double s = 0, t = 0;
                plane.ClosestPointTo(p, &s, &t);
                flat.emplace_back(s, t);
            }
            for (const auto& t : triangles(flat)) {
                const int a = w.add(outer[size_t(t[0])]), b = w.add(outer[size_t(t[1])]), c = w.add(outer[size_t(t[2])]);
                w.face(a, b, c);
            }
        }
        if (mesh->m_F.Count() == 0) return nullptr;
        finish(*mesh);
        return mesh;
    }
    Geoms faceted(const Entity& e)
    {
        std::vector<Poly> polys;
        if (e.is("IFCFACETEDBREP") || e.is("IFCFACETEDBREPWITHVOIDS")) {
            if (const Entity* shell = f.find(e.arg(0))) faces(shell->arg(0), polys);
        } else if (e.is("IFCFACEBASEDSURFACEMODEL") || e.is("IFCSHELLBASEDSURFACEMODEL")) {
            for (const Value& s : e.arg(0).list)
                if (const Entity* shell = f.find(s)) faces(shell->arg(0), polys);
        } else if (e.is("IFCPOLYGONALFACESET")) {
            const std::vector<ON_3dPoint> p = pointList(e.arg(0));
            const Value& pn = e.arg(3);
            auto at = [&](const Value& i, std::vector<ON_3dPoint>& to) {
                long long k = (long long)i.number(0) - 1;
                if (pn.isList() && k >= 0 && size_t(k) < pn.size()) k = (long long)pn.at(size_t(k)).number(0) - 1;
                if (k >= 0 && size_t(k) < p.size()) to.push_back(p[size_t(k)]);
            };
            for (const Value& fr : e.arg(2).list) {
                const Entity* face = f.find(fr);
                if (!face) continue;
                Poly poly;
                poly.loops.emplace_back();
                for (const Value& i : face->arg(0).list) at(i, poly.loops[0]);
                if (face->is("IFCINDEXEDPOLYGONALFACEWITHVOIDS"))
                    for (const Value& hole : face->arg(1).list) {
                        poly.loops.emplace_back();
                        for (const Value& i : hole.list) at(i, poly.loops.back());
                    }
                if (poly.loops[0].size() >= 3) polys.push_back(std::move(poly));
            }
        }
        Geoms g;
        if (polys.empty()) {
            skip("a faceted body without polygons");
            return g;
        }
        if (polys.size() <= kBrepPolygons) {
            std::vector<Poly> copy = polys;
            for (auto& b : polygonBreps(copy)) {
                if (!b || !b->IsValid()) {
                    g.clear();
                    break;
                }
                g.emplace_back();
                g.back().brep = std::move(b);
            }
            if (!g.empty()) return g;
        }
        if (auto mesh = polygonMesh(polys)) {
            g.emplace_back();
            g.back().mesh = std::move(mesh);
        } else {
            skip("a faceted body that could not be made");
        }
        return g;
    }
    Geoms triangulated(const Entity& e)
    {
        const std::vector<ON_3dPoint> p = pointList(e.arg(0));
        const Value& pn = e.arg(4);
        const bool remap = pn.isList() && pn.size() > 0 && !pn.at(0).isList();
        auto mesh = std::make_unique<ON_Mesh>();
        for (const ON_3dPoint& q : p) mesh->m_V.Append(ON_3fPoint(q)), mesh->m_dV.Append(q);
        auto at = [&](const Value& i) {
            long long k = (long long)i.number(0) - 1;
            if (remap && k >= 0 && size_t(k) < pn.size()) k = (long long)pn.at(size_t(k)).number(0) - 1;
            return k >= 0 && size_t(k) < p.size() ? int(k) : -1;
        };
        for (const Value& t : e.arg(3).list) {
            const int a = at(t.at(0)), b = at(t.at(1)), c = at(t.at(2));
            if (a < 0 || b < 0 || c < 0 || a == b || b == c || a == c) continue;
            ON_MeshFace& mf = mesh->m_F.AppendNew();
            mf.vi[0] = a, mf.vi[1] = b, mf.vi[2] = c, mf.vi[3] = c;
        }
        Geoms g;
        if (mesh->m_F.Count() == 0) {
            skip("a triangle set without triangles");
            return g;
        }
        finish(*mesh);
        g.emplace_back();
        g.back().mesh = std::move(mesh);
        return g;
    }
    Geoms mapped(const Entity& e)
    {
        const Entity* source = f.find(e.arg(0));
        if (!source || !source->is("IFCREPRESENTATIONMAP")) return {};
        auto it = maps.find(source->id);
        if (it == maps.end()) {
            Geoms made;
            if (const Entity* rep = f.find(source->arg(1))) made = representation(*rep);
            it = maps.emplace(source->id, std::move(made)).first;
        }
        const ON_Xform x = cartesianOperator(e.arg(1)) * axis2(source->arg(0));
        Geoms g;
        for (const Geom& one : it->second) {
            g.push_back(copyOf(one));
            transform(g.back(), x);
        }
        return g;
    }
    // A box that fills the half space on the side `into` of the plane through `o`, large enough for `around`.
    std::unique_ptr<ON_Brep> halfSpace(const ON_3dPoint& o, const ON_3dVector& into, const ON_BoundingBox& around) const
    {
        const double big = 4 * around.Diagonal().Length() + 1;
        ON_Plane pl(o, into);
        const ON_3dPoint c = pl.ClosestPointTo(around.Center());
        pl.origin = c;
        ON_3dPoint corner[8];
        for (int k = 0; k < 8; ++k) {
            const double sx = (k == 0 || k == 3 || k == 4 || k == 7) ? -big : big, sy = (k == 0 || k == 1 || k == 4 || k == 5) ? -big : big;
            corner[k] = c + sx * pl.xaxis + sy * pl.yaxis + (k < 4 ? 0.0 : big) * pl.zaxis;
        }
        std::unique_ptr<ON_Brep> b(ON_BrepBox(corner));
        if (b) outward(*b);
        return b;
    }
    // The solid a half space stands for, large enough to cut `around`; null when it cannot be made.
    std::unique_ptr<ON_Brep> halfSpaceSolid(const Entity& h, const ON_BoundingBox& around) const
    {
        const Entity* plane = f.find(h.arg(0));
        if (!plane || !plane->is("IFCPLANE")) return nullptr;
        const ON_Xform px = axis2(plane->arg(0));
        const ON_3dPoint o = px * ON_3dPoint::Origin;
        ON_3dVector n = px * ON_3dVector::ZAxis;
        // The flag is true when the plane's normal points away from the half space's material.
        const ON_3dVector into = h.arg(1).truth(true) ? -n : n;
        auto box = halfSpace(o, into, around);
        if (!box || !h.is("IFCPOLYGONALBOUNDEDHALFSPACE")) return box;
        // Bounded: only inside a polygon swept along its placement's Z.
        auto boundary = curve(h.arg(3));
        if (!boundary || !boundary->IsClosed()) return box;
        PlanarSurfaces ps = planarSurfaces({boundary.get()}, ON_3dVector::ZAxis, tol);
        if (ps.breps.size() != 1) return box;
        const double big = 4 * around.Diagonal().Length() + 1;
        const ON_Xform bx = axis2(h.arg(2));
        // The stretch of the placement's Z that `around` takes up.
        ON_Xform back = bx;
        const bool ok = back.Invert();
        double z0 = -big, z1 = big;
        if (ok) {
            ON_BoundingBox local;
            for (int k = 0; k < 8; ++k) local.Set(back * around.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1), true);
            z0 = local.m_min.z - 1 - 0.1 * around.Diagonal().Length(), z1 = local.m_max.z + 1 + 0.1 * around.Diagonal().Length();
        }
        ps.breps[0]->Transform(ON_Xform::TranslationTransformation(ON_3dVector(0, 0, z0)));
        std::string why;
        auto prism = extrudeSurface(*ps.breps[0], ON_3dVector(0, 0, z1 - z0), true, tol, why);
        if (!prism) return box;
        prism->Transform(bx);
        outward(*prism);
        BooleanResult r = booleanSolids(*prism, *box, BooleanOp::Intersection, tol);
        if (r.breps.size() == 1) return std::move(r.breps[0]);
        return r.breps.empty() && r.error.empty() ? nullptr : std::move(box);
    }
    Geoms boolean(const Entity& e)
    {
        const Entity* first = f.find(e.arg(1));
        const Entity* second = f.find(e.arg(2));
        Geoms a = first ? item(*first) : Geoms();
        if (a.empty() || !second) return a;
        const std::string opName = e.arg(0).text();
        const BooleanOp op = opName == "UNION" ? BooleanOp::Union : opName == "INTERSECTION" ? BooleanOp::Intersection : BooleanOp::Difference;
        const bool half = second->type.find("HALFSPACE") != std::string::npos;
        Geoms tools;
        if (!half) tools = item(*second);
        Geoms result;
        for (Geom& g : a) {
            if (!g.brep || !g.brep->IsSolid()) {
                ++out.clipsFailed;
                result.push_back(std::move(g));
                continue;
            }
            std::vector<std::unique_ptr<ON_Brep>> now;
            now.push_back(std::move(g.brep));
            bool failed = false;
            auto apply = [&](const ON_Brep& tool) {
                std::vector<std::unique_ptr<ON_Brep>> next;
                for (auto& b : now) {
                    BooleanResult r = booleanSolids(*b, tool, op, tol);
                    if (!r.error.empty()) {
                        failed = true;
                        next.push_back(std::move(b));
                    } else {
                        for (auto& x : r.breps) next.push_back(std::move(x));  // none: nothing is left of it
                    }
                }
                now = std::move(next);
            };
            if (half) {
                ON_BoundingBox bb = now[0]->BoundingBox();
                if (auto tool = halfSpaceSolid(*second, bb)) apply(*tool);
                else failed = true;
            } else {
                for (const Geom& t : tools) {
                    if (t.brep && t.brep->IsSolid()) apply(*t.brep);
                    else failed = true;
                }
            }
            if (failed) ++out.clipsFailed;
            for (auto& b : now) {
                result.emplace_back();
                result.back().brep = std::move(b);
                result.back().colour = g.colour;
            }
        }
        return result;
    }

    Geoms item(const Entity& e)
    {
        if (depth > 40) return {};
        ++depth;
        Geoms g;
        const std::string& t = e.type;
        if (t == "IFCEXTRUDEDAREASOLID") g = extrusion(e);
        else if (t == "IFCREVOLVEDAREASOLID") g = revolved(e);
        else if (t == "IFCFACETEDBREP" || t == "IFCFACETEDBREPWITHVOIDS" || t == "IFCFACEBASEDSURFACEMODEL" || t == "IFCSHELLBASEDSURFACEMODEL" || t == "IFCPOLYGONALFACESET") g = faceted(e);
        else if (t == "IFCTRIANGULATEDFACESET" || t == "IFCTRIANGULATEDIRREGULARNETWORK") g = triangulated(e);
        else if (t == "IFCMAPPEDITEM") g = mapped(e);
        else if (t == "IFCBOOLEANCLIPPINGRESULT" || t == "IFCBOOLEANRESULT") g = boolean(e);
        else if (t == "IFCCSGSOLID") {
            if (const Entity* root = f.find(e.arg(0))) g = item(*root);
        } else if (t == "IFCBLOCK" || t == "IFCRIGHTCIRCULARCYLINDER" || t == "IFCSPHERE") g = primitive(e);
        else if (t == "IFCADVANCEDBREP" || t == "IFCADVANCEDBREPWITHVOIDS") skip("an exact NURBS body (IfcAdvancedBrep)");
        else if (t == "IFCSWEPTDISKSOLID" || t == "IFCSWEPTDISKSOLIDPOLYGONAL") skip("a tube along a path (IfcSweptDiskSolid)");
        else if (t == "IFCEXTRUDEDAREASOLIDTAPERED" || t == "IFCREVOLVEDAREASOLIDTAPERED") skip("a tapered extrusion");
        else if (t == "IFCSURFACECURVESWEPTAREASOLID" || t == "IFCFIXEDREFERENCESWEPTAREASOLID" || t == "IFCSECTIONEDSOLIDHORIZONTAL") skip("an outline swept along a path");
        else if (t.find("CURVE") != std::string::npos || t == "IFCPOLYLINE" || t == "IFCGEOMETRICSET" || t == "IFCGEOMETRICCURVESET" || t == "IFCBOUNDINGBOX" || t == "IFCCARTESIANPOINT") {
            // lines and points beside a body: not a body
        } else skip("a body of the kind " + className(t));
        --depth;
        if (const auto it = styled.find(e.id); it != styled.end())
            for (Geom& one : g)
                if (one.colour == ON_Color::UnsetColor) one.colour = it->second;
        return g;
    }
    Geoms representation(const Entity& rep)
    {
        Geoms g;
        for (const Value& i : rep.arg(3).list)
            if (const Entity* e = f.find(i)) append(g, item(*e));
        return g;
    }
    // The element's body, in its own placement's coordinates; `had`: whether the file gives it one at all.
    Geoms body(const Entity& product, bool& had, long long* repId = nullptr)
    {
        had = false;
        const Entity* shape = f.find(product.arg(6));
        if (!shape || !shape->is("IFCPRODUCTDEFINITIONSHAPE")) return {};
        std::vector<const Entity*> chosen, others;
        for (const Value& r : shape->arg(2).list) {
            const Entity* rep = f.find(r);
            if (!rep || !rep->is("IFCSHAPEREPRESENTATION")) continue;
            const std::string id = rep->arg(1).text(), type = rep->arg(2).text();
            if (id == "Body" || id == "Facetation") chosen.push_back(rep);
            else if (id != "Axis" && id != "FootPrint" && id != "Box" && id != "Annotation" && id != "Profile" && id != "Clearance" && id != "CoG" &&
                     id != "Reference" && id != "Lighting" && id != "Plan" && type != "Curve2D" && type != "Curve3D" && type != "BoundingBox" &&
                     type != "GeometricCurveSet" && type != "Annotation2D" && type != "Point" && type != "PointCloud")
                others.push_back(rep);
        }
        if (chosen.empty()) chosen = others;
        Geoms g;
        for (const Entity* rep : chosen) {
            had = true;
            if (repId && !*repId) *repId = rep->id;
            append(g, representation(*rep));
        }
        return g;
    }

    // ---- colours
    bool colourOf(const Value& styles, ON_Color& c, int guard = 0) const
    {
        if (guard > 6) return false;
        auto one = [&](const Value& ref) {
            const Entity* s = f.find(ref);
            if (!s) return false;
            if (s->is("IFCPRESENTATIONSTYLEASSIGNMENT")) return colourOf(s->arg(0), c, guard + 1);
            if (s->is("IFCSURFACESTYLE")) return colourOf(s->arg(2), c, guard + 1);
            if (s->is("IFCSURFACESTYLERENDERING") || s->is("IFCSURFACESTYLESHADING")) {
                const Entity* rgb = f.find(s->arg(0));
                if (!rgb || !rgb->is("IFCCOLOURRGB")) return false;
                auto ch = [&](size_t k) { return int(std::lround(std::clamp(rgb->arg(k).number(), 0.0, 1.0) * 255)); };
                c = ON_Color(ch(1), ch(2), ch(3));
                return true;
            }
            return false;
        };
        if (styles.isList()) {
            for (const Value& s : styles.list)
                if (one(s)) return true;
            return false;
        }
        return one(styles);
    }
    // The IfcMaterial behind what an element is associated with (a layer set, a list ...: its first material).
    const Entity* material(const Value& ref, int guard = 0) const
    {
        const Entity* m = f.find(ref);
        if (!m || guard > 6) return nullptr;
        if (m->is("IFCMATERIAL")) return m;
        if (m->is("IFCMATERIALLAYERSETUSAGE") || m->is("IFCMATERIALPROFILESETUSAGE") || m->is("IFCMATERIALLAYER")) return material(m->arg(0), guard + 1);
        if (m->is("IFCMATERIALLAYERSET") || m->is("IFCMATERIALLIST")) return material(m->arg(0).at(0), guard + 1);
        if (m->is("IFCMATERIALCONSTITUENTSET") || m->is("IFCMATERIALPROFILESET")) return material(m->arg(2).at(0), guard + 1);
        if (m->is("IFCMATERIALCONSTITUENT") || m->is("IFCMATERIALPROFILE")) return material(m->arg(2), guard + 1);
        return nullptr;
    }
};

// ---- an opening through a wall, the quick way
// Most openings go straight through what they are in: the wall (or slab) and the opening are both the same outline all
// the way along one direction (the wall's thickness), and the opening reaches from one side to the other. Then what is
// left is the wall's outline seen from that direction, less the opening's, drawn out again through the thickness: two
// flat outlines cut against each other, in place of two solids (some 40 ms a cut otherwise).
struct Along {
    double lo = 0, hi = 0;
    int base = -1;  // the one face at lo
};
// Whether every face of `b` either lies square to `t` at one of its two ends along `t`, or runs along `t`.
bool sameAlong(const ON_Brep& b, const ON_3dVector& t, double tol, Along& out)
{
    if (b.m_V.Count() < 4) return false;
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i < b.m_V.Count(); ++i) {
        const double d = ON_3dVector(b.m_V[i].point) * t;
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    if (hi - lo <= 10 * tol) return false;
    int atLo = 0, atHi = 0;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) return false;
        ON_Plane pl;
        if (s->IsPlanar(&pl, tol * 0.01)) {
            const double d = std::abs(pl.zaxis * t);
            if (d < 1e-7) continue;  // it runs along t
            if (d < 1 - 1e-9) return false;
            const double level = ON_3dVector(pl.origin) * t;
            if (std::abs(level - lo) <= tol) ++atLo, out.base = fi;
            else if (std::abs(level - hi) <= tol) ++atHi;
            else return false;
            continue;
        }
        // A curved face: its normals all square to t (a round opening's wall).
        const ON_BrepLoop* outer = f.OuterLoop();
        if (!outer || !outer->m_pbox.IsValid()) return false;
        const ON_Interval u(outer->m_pbox.m_min.x, outer->m_pbox.m_max.x), v(outer->m_pbox.m_min.y, outer->m_pbox.m_max.y);
        for (int a = 0; a <= 4; ++a)
            for (int c = 0; c <= 4; ++c) {
                const ON_3dVector n = s->NormalAt(u.ParameterAt(a / 4.0), v.ParameterAt(c / 4.0));
                if (std::abs(n * t) > 1e-7) return false;
            }
    }
    out.lo = lo, out.hi = hi;
    return atLo == 1 && atHi >= 1;
}
// `a` less `b` when `b` goes straight through `a` (see above); false when it does not, or anything is in doubt (the
// caller then cuts the two solids).
bool cutThrough(const ON_Brep& a, const ON_Brep& b, double tol, std::vector<std::unique_ptr<ON_Brep>>& out)
{
    std::vector<ON_3dVector> dirs;
    for (int fi = 0; fi < b.m_F.Count() && dirs.size() < 6; ++fi) {
        const ON_Surface* s = b.m_F[fi].SurfaceOf();
        ON_Plane pl;
        if (!s || !s->IsPlanar(&pl, tol * 0.01)) continue;
        bool have = false;
        for (const ON_3dVector& d : dirs) have = have || std::abs(d * pl.zaxis) > 1 - 1e-9;
        if (!have) dirs.push_back(pl.zaxis);
    }
    for (const ON_3dVector& t : dirs) {
        Along pa, pb;
        if (!sameAlong(b, t, tol, pb) || !sameAlong(a, t, tol, pa)) continue;
        if (pb.lo > pa.lo + tol || pb.hi < pa.hi - tol) continue;  // not from side to side
        std::unique_ptr<ON_Brep> fa(a.DuplicateFace(pa.base, false)), fb(b.DuplicateFace(pb.base, false));
        if (!fa || !fb) continue;
        if (pa.lo != pb.lo) fb->Transform(ON_Xform::TranslationTransformation((pa.lo - pb.lo) * t));
        FlatRegion ra, rb;
        if (!flatRegionOfBrep(*fa, ra) || !flatRegionOfBrep(*fb, rb)) continue;
        PlanarBooleanResult left = planarBoolean({ra, rb}, PlanarOp::Difference, -t, tol);
        if (!left.why.empty()) continue;
        // Checked against the part they share: the two must add up to the wall's own outline.
        PlanarBooleanResult shared = planarBoolean({ra, rb}, PlanarOp::Intersection, -t, tol);
        const double whole = brepArea(*fa).value;
        if (!shared.why.empty() || whole <= 0) continue;
        if (std::abs(left.area + shared.area - whole) > 1e-9 * whole + tol * tol) continue;
        std::vector<std::unique_ptr<ON_Brep>> made;
        bool ok = true;
        for (const auto& piece : left.breps) {
            std::string why;
            auto solid = piece ? extrudeSurface(*piece, (pa.hi - pa.lo) * t, true, tol, why) : nullptr;
            if (!solid || !solid->IsSolid()) {
                ok = false;
                break;
            }
            if (solid->SolidOrientation() < 0) solid->Flip();
            made.push_back(std::move(solid));
        }
        if (!ok) continue;
        out = std::move(made);
        return true;
    }
    return false;
}

struct Element {
    const Entity* e = nullptr;
    Geoms geoms;
    long long rep = 0;
};

}  // namespace

IfcReadResult readIfc(const std::string& text, ON::LengthUnitSystem units, double tolerance)
{
    IfcReadResult out;
    File f;
    if (!ifc::parse(text, f, out.why)) return out;
    out.schema = f.schema;
    out.application = f.application;
    out.entities = int(f.entities.size());
    if (f.schema.rfind("IFC", 0) != 0) {
        out.why = "its schema is " + f.schema + ", not IFC (a STEP file of another kind: Import reads those as .step)";
        return out;
    }
    Model m(f, out);
    m.readUnits();
    const bool unitless = units == ON::LengthUnitSystem::None || units == ON::LengthUnitSystem::Unset;
    const double toModel = out.toUnits * (unitless ? 1.0 : unitScale(out.units, units));
    m.tol = tolerance > 0 && toModel > 0 ? tolerance / toModel : 1e-3;

    // ---- one pass over the relations
    std::unordered_map<long long, long long> container, parent;        // element -> spatial structure, part -> whole
    std::unordered_map<long long, std::vector<long long>> voids;       // element -> its openings
    std::unordered_map<long long, std::vector<long long>> psets;       // element -> property definitions
    std::unordered_map<long long, long long> typeOf, materialOf;       // element -> its type object, its material
    std::unordered_map<long long, std::string> cadLayer;               // representation or item -> presentation layer
    std::unordered_set<long long> openings;
    std::vector<const Entity*> products;
    for (const Entity& e : f.entities) {
        const std::string& t = e.type;
        if (t.rfind("IFCREL", 0) == 0) {
            if (t == "IFCRELCONTAINEDINSPATIALSTRUCTURE") {
                for (const Value& r : e.arg(4).list)
                    if (r.isRef() && e.arg(5).isRef()) container[r.i] = e.arg(5).i;
            } else if (t == "IFCRELAGGREGATES" || t == "IFCRELNESTS") {
                for (const Value& r : e.arg(5).list)
                    if (r.isRef() && e.arg(4).isRef()) parent[r.i] = e.arg(4).i;
            } else if (t == "IFCRELVOIDSELEMENT") {
                if (e.arg(4).isRef() && e.arg(5).isRef()) voids[e.arg(4).i].push_back(e.arg(5).i), openings.insert(e.arg(5).i);
            } else if (t == "IFCRELFILLSELEMENT") {
                if (e.arg(4).isRef() && e.arg(5).isRef() && !parent.count(e.arg(5).i)) parent[e.arg(5).i] = e.arg(4).i;  // a door: in its opening
            } else if (t == "IFCRELDEFINESBYPROPERTIES") {
                for (const Value& r : e.arg(4).list) {
                    if (!r.isRef()) continue;
                    if (e.arg(5).isRef()) psets[r.i].push_back(e.arg(5).i);
                    for (const Value& d : e.arg(5).list)
                        if (d.isRef()) psets[r.i].push_back(d.i);
                }
            } else if (t == "IFCRELDEFINESBYTYPE") {
                for (const Value& r : e.arg(4).list)
                    if (r.isRef() && e.arg(5).isRef()) typeOf[r.i] = e.arg(5).i;
            } else if (t == "IFCRELASSOCIATESMATERIAL") {
                for (const Value& r : e.arg(4).list)
                    if (r.isRef() && e.arg(5).isRef()) materialOf[r.i] = e.arg(5).i;
            }
            continue;
        }
        if (t == "IFCSTYLEDITEM") {
            ON_Color c;
            if (e.arg(0).isRef() && m.colourOf(e.arg(1), c)) m.styled[e.arg(0).i] = c;
        } else if (t == "IFCMATERIALDEFINITIONREPRESENTATION") {
            ON_Color c;
            bool found = false;
            for (const Value& r : e.arg(2).list) {
                const Entity* rep = f.find(r);
                if (!rep) continue;
                for (const Value& i : rep->arg(3).list)
                    if (const Entity* si = f.find(i); si && si->is("IFCSTYLEDITEM") && !found) found = m.colourOf(si->arg(1), c);
            }
            if (found && e.arg(3).isRef()) m.materialColour[e.arg(3).i] = c;
        } else if (t.rfind("IFCPRESENTATIONLAYER", 0) == 0) {
            for (const Value& r : e.arg(2).list)
                if (r.isRef()) cadLayer[r.i] = e.arg(0).text();
        } else if (t == "IFCBUILDINGSTOREY") {
            IfcStorey s;
            s.name = e.arg(2).text().empty() ? e.arg(7).text() : e.arg(2).text();
            s.elevation = e.arg(9).isNull() ? (m.placement(e.arg(5)) * ON_3dPoint::Origin).z : e.arg(9).number();
            out.storeys.push_back(std::move(s));
        }
        // An element: anything with a placement and a shape, as every IfcProduct has them in the same places.
        if (e.args.size() >= 7 && e.arg(6).isRef()) {
            const Entity* shape = f.find(e.arg(6));
            if (shape && shape->is("IFCPRODUCTDEFINITIONSHAPE")) products.push_back(&e);
        }
    }
    std::stable_sort(out.storeys.begin(), out.storeys.end(), [](const IfcStorey& a, const IfcStorey& b) { return a.elevation < b.elevation; });

    // ---- the bodies, each where its placement puts it
    auto isOpening = [&](const Entity& e) { return e.type == "IFCOPENINGELEMENT" || e.type == "IFCOPENINGSTANDARDCASE" || openings.count(e.id) > 0; };
    std::vector<Element> elements;
    std::unordered_map<long long, size_t> elementAt;
    std::unordered_map<long long, Geoms> openingBody;
    for (const Entity* e : products) {
        bool had = false;
        long long rep = 0;
        Geoms g = m.body(*e, had, &rep);
        const ON_Xform x = m.placement(e->arg(5));
        for (Geom& one : g) transform(one, x);
        if (isOpening(*e)) {
            openingBody[e->id] = std::move(g);
            continue;
        }
        if (g.empty()) {
            if (had) ++out.failed;
            else ++out.noBody;
            continue;
        }
        elementAt[e->id] = elements.size();
        elements.push_back({e, std::move(g), rep});
    }

    // ---- openings taken out of the walls and slabs they are in
    for (const auto& [host, list] : voids) {
        const auto at = elementAt.find(host);
        if (at == elementAt.end()) continue;
        Element& el = elements[at->second];
        for (long long oid : list) {
            const auto ob = openingBody.find(oid);
            if (ob == openingBody.end()) continue;
            for (const Geom& tool : ob->second) {
                if (!tool.brep || !tool.brep->IsSolid()) {
                    ++out.openingsFailed;
                    continue;
                }
                const ON_BoundingBox tb = tool.brep->BoundingBox();
                bool cut = false, failed = false;
                Geoms next;
                for (Geom& g : el.geoms) {
                    ON_BoundingBox gb = g.box();
                    if (!g.brep || !g.brep->IsSolid() || gb.IsDisjoint(tb)) {
                        if (!g.brep && !gb.IsDisjoint(tb)) failed = true;  // a mesh body: not cut
                        next.push_back(std::move(g));
                        continue;
                    }
                    BooleanResult r;
                    if (cutThrough(*g.brep, *tool.brep, m.tol, r.breps)) ++out.openingsQuick;
                    else r = booleanSolids(*g.brep, *tool.brep, BooleanOp::Difference, m.tol);
                    if (!r.error.empty()) {
                        failed = true;
                        next.push_back(std::move(g));
                        continue;
                    }
                    cut = true;
                    for (auto& b : r.breps) {
                        next.emplace_back();
                        next.back().brep = std::move(b);
                        next.back().colour = g.colour;
                    }
                }
                el.geoms = std::move(next);
                if (failed) ++out.openingsFailed;
                else if (cut) ++out.openingsCut;
            }
        }
    }

    // ---- what each element is
    auto nameOf = [&](long long id) {
        const Entity* e = f.find(id);
        if (!e) return std::string();
        std::string n = e->arg(2).text();
        if (n.empty() && e->args.size() > 7) n = e->arg(7).text();  // a storey's or a space's long name
        return n;
    };
    // The storey (or building, or site) an element is in: its own container, or that of what it is a part of.
    auto structureOf = [&](long long id) {
        for (int guard = 0; guard < 30; ++guard) {
            if (const auto c = container.find(id); c != container.end()) {
                id = c->second;
                const Entity* s = f.find(id);
                if (s && s->type != "IFCSPACE") return id;
                continue;  // in a space: the space's storey
            }
            const auto p = parent.find(id);
            if (p == parent.end()) return 0ll;
            id = p->second;
            const Entity* s = f.find(id);
            if (s && (s->type == "IFCBUILDINGSTOREY" || s->type == "IFCBUILDING" || s->type == "IFCSITE")) return id;
        }
        return 0ll;
    };
    auto addProperties = [&](long long definition, std::vector<std::pair<std::string, std::string>>& to, std::unordered_set<std::string>& have) {
        const Entity* d = f.find(definition);
        if (!d) return;
        const bool quantities = d->is("IFCELEMENTQUANTITY");
        if (!quantities && !d->is("IFCPROPERTYSET")) return;
        const std::string set = d->arg(2).text();
        for (const Value& r : d->arg(quantities ? 5 : 4).list) {
            const Entity* p = f.find(r);
            if (!p) continue;
            std::string value;
            if (quantities) value = valueText(p->arg(3));
            else if (p->is("IFCPROPERTYSINGLEVALUE") || p->is("IFCPROPERTYENUMERATEDVALUE") || p->is("IFCPROPERTYLISTVALUE")) value = valueText(p->arg(2));
            else if (p->is("IFCPROPERTYBOUNDEDVALUE")) value = valueText(p->arg(3)) + " .. " + valueText(p->arg(2));
            else continue;
            const std::string key = (set.empty() ? std::string("Properties") : set) + "." + p->arg(0).text();
            if (have.insert(key).second) to.emplace_back(key, value);
        }
    };
    // The assembly (IfcElementAssembly) an element is a part of: the nearest one at or above it, through whatever it is
    // a part of. Each is listed once, a whole before the assemblies in it.
    std::unordered_map<long long, int> assemblyAt;  // entity -> its place in out.assemblies
    std::function<int(long long, int)> assemblyOf = [&](long long id, int guard) -> int {
        for (; guard < 30; ++guard) {
            const Entity* a = f.find(id);
            if (!a) return -1;
            if (a->type == "IFCELEMENTASSEMBLY") {
                if (const auto it = assemblyAt.find(id); it != assemblyAt.end()) return it->second;
                int whole = -1;
                if (const auto p = parent.find(id); p != parent.end()) whole = assemblyOf(p->second, guard + 1);
                IfcAssembly as;
                as.guid = a->arg(0).text(), as.name = a->arg(2).text(), as.type = a->arg(4).text(), as.tag = a->arg(7).text();
                as.parent = whole;
                as.body = elementAt.count(id) > 0;
                out.assemblies.push_back(std::move(as));
                return assemblyAt[id] = int(out.assemblies.size()) - 1;
            }
            const auto p = parent.find(id);
            if (p == parent.end()) return -1;
            id = p->second;
        }
        return -1;
    };
    int number = 0;
    for (Element& el : elements) {
        const Entity& e = *el.e;
        ++number;
        ++out.products;
        IfcPiece base;
        base.product = number;
        base.cls = className(e.type);
        base.guid = e.arg(0).text();
        base.name = e.arg(2).text();
        const bool spatial = e.type == "IFCSPACE" || e.type == "IFCSITE" || e.type == "IFCBUILDING" || e.type == "IFCBUILDINGSTOREY" || e.type == "IFCSPATIALZONE";
        if (spatial) {
            if (base.name.empty()) base.name = e.arg(7).text();  // a space's long name
        } else {
            base.tag = e.arg(7).text();
        }
        base.type = e.arg(4).text();  // its object type; a type object's name comes before it
        base.assembly = assemblyOf(e.id, 0);
        if (base.assembly >= 0 && e.type != "IFCELEMENTASSEMBLY") ++out.assemblies[size_t(base.assembly)].parts;
        if (const long long s = structureOf(e.id)) {
            const Entity* se = f.find(s);
            const std::string n = nameOf(s);
            if (se && se->type == "IFCBUILDINGSTOREY") {
                base.storey = n.empty() ? std::string("Storey") : n;
                base.storeyElevation = se->arg(9).isNull() ? (m.placement(se->arg(5)) * ON_3dPoint::Origin).z : se->arg(9).number();
            }
            else base.container = n.empty() && se ? className(se->type).substr(3) : n;
        }
        std::unordered_set<std::string> have;
        if (const auto ps = psets.find(e.id); ps != psets.end())
            for (long long d : ps->second) addProperties(d, base.properties, have);
        if (const auto t = typeOf.find(e.id); t != typeOf.end())
            if (const Entity* type = f.find(t->second)) {
                if (!type->arg(2).text().empty()) base.type = type->arg(2).text();
                for (const Value& d : type->arg(5).list)
                    if (d.isRef()) addProperties(d.i, base.properties, have);
            }
        ON_Color materialColour = ON_Color::UnsetColor;
        if (const auto mo = materialOf.find(e.id); mo != materialOf.end()) {
            Value ref;
            ref.kind = Value::Kind::Ref, ref.i = mo->second;
            if (const Entity* mat = m.material(ref)) {
                base.material = mat->arg(0).text();
                if (const auto mc = m.materialColour.find(mat->id); mc != m.materialColour.end()) materialColour = mc->second;
            }
        }
        if (const auto l = cadLayer.find(el.rep); l != cadLayer.end()) base.layer = l->second;

        // What it becomes: its closed polysurfaces of one colour are one polysurface (each still a closed shell of its
        // own), its meshes of one colour one mesh, each open polysurface a piece.
        auto piece = [&](std::unique_ptr<ON_Geometry> g, ON_Color c) {
            IfcPiece p;
            p.product = base.product, p.cls = base.cls, p.name = base.name, p.guid = base.guid, p.storey = base.storey, p.container = base.container;
            p.storeyElevation = base.storeyElevation;
            p.assembly = base.assembly;
            p.type = base.type, p.tag = base.tag, p.material = base.material, p.layer = base.layer, p.properties = base.properties;
            p.colour = c != ON_Color::UnsetColor ? c : materialColour;
            p.geometry = std::move(g);
            out.pieces.push_back(std::move(p));
        };
        std::vector<std::pair<ON_Color, std::unique_ptr<ON_Brep>>> solids;
        std::vector<std::pair<ON_Color, std::unique_ptr<ON_Mesh>>> meshes;
        for (Geom& g : el.geoms) {
            if (g.brep && g.brep->IsSolid()) {
                auto it = std::find_if(solids.begin(), solids.end(), [&](const auto& s) { return s.first == g.colour; });
                if (it == solids.end()) solids.emplace_back(g.colour, std::move(g.brep));
                else it->second->Append(*g.brep);
            } else if (g.brep) {
                piece(std::move(g.brep), g.colour);
            } else if (g.mesh) {
                auto it = std::find_if(meshes.begin(), meshes.end(), [&](const auto& s) { return s.first == g.colour; });
                if (it == meshes.end()) meshes.emplace_back(g.colour, std::move(g.mesh));
                else it->second->Append(*g.mesh);
            }
        }
        for (auto& [c, b] : solids) piece(std::move(b), c);
        for (auto& [c, m] : meshes) piece(std::move(m), c);
    }
    out.ok = true;
    return out;
}

}  // namespace dn
