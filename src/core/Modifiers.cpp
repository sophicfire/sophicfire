// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62A: the modifier stack (core/Modifiers.h).
#include "core/Modifiers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

#include "core/Cage.h"
#include "core/Cloner.h"  // card 62E: a cloner's numbers for 62C's links
#include "core/Conform.h"  // card BASE-A: the Conform layer
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Deform.h"
#include "core/DrawCut.h"  // card DCUT: the Boolean layer
#include "core/SdfRegion.h"  // card 54B: the SdfRegion layer
#include "core/Document.h"
#include "core/Fields.h"  // card 62D: masks
#include "core/MeshOffset.h"
#include "core/MoveFace.h"
#include "core/OffsetSrf.h"
#include "core/Smooth.h"
#include "core/SolidKernel.h"
#include "core/SubDNet.h"
#include "core/SubDRelax.h"
#include "core/SubDShape.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool fail(std::string* why, const std::string& msg)
{
    if (why) *why = msg;
    return false;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

std::optional<double> parseNumber(const std::string& t)
{
    const std::string s = trim(t);
    if (s.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<ON_3dPoint> parseTriple(const std::string& t)
{
    std::string s = trim(t);
    if (!s.empty() && (s.front() == '[' || s.front() == '(')) s = s.substr(1);
    if (!s.empty() && (s.back() == ']' || s.back() == ')')) s.pop_back();
    std::vector<double> v;
    std::stringstream ss(s);
    std::string part;
    while (std::getline(ss, part, ',')) {
        auto n = parseNumber(part);
        if (!n) return std::nullopt;
        v.push_back(*n);
    }
    if (v.size() == 2) v.push_back(0);
    if (v.size() != 3) return std::nullopt;
    return ON_3dPoint(v[0], v[1], v[2]);
}

std::optional<bool> parseBool(const std::string& t)
{
    const std::string s = lower(trim(t));
    if (s == "yes" || s == "true" || s == "on" || s == "1") return true;
    if (s == "no" || s == "false" || s == "off" || s == "0") return false;
    return std::nullopt;
}

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

ON_3dVector worldAxis(int i) { return i == 0 ? ON_3dVector::XAxis : i == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis; }

std::unique_ptr<ON_Geometry> dup(const ON_Geometry& g) { return std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(g.Duplicate())); }

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox b = g.BoundingBox();
    if (!b.IsValid()) b = ON_BoundingBox(ON_3dPoint::Origin, ON_3dPoint::Origin);
    return b;
}

// ---- the kinds ---------------------------------------------------------------------------------------------------------

using T = ModParamType;

std::vector<ModKindSpec> makeKinds()
{
    return {
        {ModKind::Bend, "Bend", "bends the object along its spine (Start to End) through Degrees toward Direction (the Bend command)", true,
         {{"Start", T::Point, "the spine's start"},
          {"End", T::Point, "the spine's end"},
          {"Degrees", T::Number, "how far the spine bends, in degrees (its whole length)", -360, 360},
          {"Direction", T::Vector, "the side it bends toward (across the spine)"},
          {"Straight", T::Bool, "past the end the shape goes on straight"},
          {"Symmetric", T::Bool, "the part before the start bends the same way"},
          {"FollowHeight", T::Bool, "the spine's end follows the shape's extent along it, so a taller base bends to its top (on by default in a reference copy's own layers)"}}},
        {ModKind::Twist, "Twist", "turns the object about the axis Start to End, Degrees in all from start to end (the Twist command)", true,
         {{"Start", T::Point, "the axis' start (no turn)"},
          {"End", T::Point, "the axis' end (turned Degrees)"},
          {"Degrees", T::Number, "the turn at the end, in degrees", -720, 720},
          {"Infinite", T::Bool, "past the ends it goes on turning"},
          {"FollowHeight", T::Bool, "the axis' end follows the shape's extent along it, so a taller base turns to its top (on by default in a reference copy's own layers)"}}},
        {ModKind::Taper, "Taper", "sizes the object across the axis Start to End from 1 at the start to Factor at the end (the Taper command)", true,
         {{"Start", T::Point, "the axis' start (size 1)"},
          {"End", T::Point, "the axis' end (size Factor)"},
          {"Factor", T::Number, "the size at the end against the start (1: none; 0.5: half)", 0.05, 3},
          {"Flat", T::Bool, "only along Direction (flat taper)"},
          {"Direction", T::Vector, "the flat taper's direction (across the axis)"},
          {"Infinite", T::Bool, "past the ends it goes on"}}},
        {ModKind::Cage, "Cage", "a box cage round the object: its points moved deform the object (CageEdit)", true,
         {{"Plane", T::Plane, "the cage's axes"},
          {"Min", T::Point, "the box's lowest corner, in the plane's coordinates"},
          {"Max", T::Point, "the box's highest corner, in the plane's coordinates"},
          {"PointsX", T::Integer, "control points along x", 2, 8},
          {"PointsY", T::Integer, "control points along y", 2, 8},
          {"PointsZ", T::Integer, "control points along z", 2, 8},
          {"Degree", T::Integer, "the cage's degree", 1, 3},
          {"Points", T::Points, "where the cage's points are now (x fastest, then y, then z); set one with Point<i>=x,y,z"}}},
        {ModKind::Flow, "Flow", "flows the object from a base curve to a target curve (Flow), or from a base surface onto a target surface (FlowAlongSrf)", true,
         {{"Base", T::Geometry, "the base curve or surface (#id takes an object's)"},
          {"Target", T::Geometry, "the target curve or surface (#id)"},
          {"Stretch", T::Bool, "curves: stretched to the target's length"},
          {"BaseFromEnd", T::Bool, "curves: the base measured from its end"},
          {"TargetFromEnd", T::Bool, "curves: the target measured from its end"},
          {"BaseCorner", T::Integer, "surfaces: the base corner put on the target corner (0..3)", 0, 3},
          {"TargetCorner", T::Integer, "surfaces: the target corner (0..3)", 0, 3},
          {"Constrain", T::Bool, "surfaces: no height along the normal"},
          {"Plane", T::Plane, "curves: the construction plane the frames start from"}}},
        {ModKind::Shell, "Shell", "thickens the object into a solid: a surface (OffsetSrf Solid=Yes), a closed polysurface hollowed (Shell), a mesh (OffsetMesh Solid=Yes), a SubD (OffsetSubD Solid=Yes)", true,
         {{"Thickness", T::Number, "the wall's thickness (a surface: negative goes the other side)", -100, 100, true},
          {"Open", T::Text, "a closed polysurface: the faces left open, by name or index (\"top\", \"top,side.east\"); empty: a hollow closed shell"}}},
        {ModKind::Mirror, "Mirror", "mirrors the object about a plane; Keep=Yes keeps the original too (symmetry), joined where they touch", true,
         {{"Axis", T::Integer, "the plane's normal along world x (0), y (1), z (2); -1: Normal", -1, 2},
          {"Origin", T::Point, "a point on the mirror plane"},
          {"Normal", T::Vector, "the plane's normal (Axis=-1)"},
          {"Keep", T::Bool, "keep the original as well (symmetry)"}}},
        {ModKind::Repeat, "Repeat", "copies in a row (Array), joined where they touch", true,
         {{"Count", T::Integer, "how many (the original counts)", 1, 100},
          {"Spacing", T::Number, "the step from one to the next", -1000, 1000, true},
          {"Axis", T::Integer, "along world x (0), y (1), z (2); -1: Direction", -1, 2},
          {"Direction", T::Vector, "the direction (Axis=-1)"}}},
        {ModKind::RadialRepeat, "RadialRepeat", "copies round an axis (ArrayPolar), joined where they touch", true,
         {{"Count", T::Integer, "how many (the original counts)", 1, 100},
          {"Center", T::Point, "a point on the axis"},
          {"Normal", T::Vector, "the axis' direction"},
          {"Angle", T::Number, "the angle filled, degrees (360: a full turn, not repeating the first)", -360, 360}}},
        {ModKind::RepeatAlongCurve, "RepeatAlongCurve", "copies along a curve (ArrayCrv), placed by the curve's start", true,
         {{"Path", T::Geometry, "the curve (#id takes an object's)"},
          {"Count", T::Integer, "how many", 2, 200},
          {"Distance", T::Number, "the step along the curve instead of Count (0: Count)", 0, 1000, true},
          {"Orient", T::Text, "Freeform, Roadlike or None"},
          {"FromEnd", T::Bool, "from the curve's end"},
          {"Plane", T::Plane, "Roadlike: the plane whose normal they turn about"}}},
        {ModKind::Smooth, "Smooth", "smooths the control points (Smooth; a SubD: SubDRelax)", true,
         {{"Factor", T::Number, "how far toward the neighbours' middle each step (0..1)", 0, 1},
          {"Steps", T::Integer, "how many times", 1, 50},
          {"FixBoundaries", T::Bool, "open edges and ends stay"}}},
        {ModKind::Fillet, "Fillet", "rounds edges named as list_edges names them (FilletEdge): \"side.north|top,side.east|top\" or indices", true,
         {{"Edges", T::Text, "the edges, comma separated (names last across edits; indices do not)"},
          {"Radius", T::Number, "the fillet's radius", 0, 100, true}}},
        {ModKind::Chamfer, "Chamfer", "chamfers edges by name (ChamferEdge)", true,
         {{"Edges", T::Text, "the edges, comma separated"}, {"Distance", T::Number, "the chamfer's distance", 0, 100, true}}},
        {ModKind::MorphBlend, "MorphBlend",
         "blends this shape toward other shapes of the same topology by weight (card 62C): a SubD's or a mesh's versions, curves or "
         "surfaces with the same control points; Weight 0 is this shape, 1 the target, exactly", true,
         {{"Target", T::Geometry, "the shape blended toward (#id takes a copy of an object's; same topology)"},
          {"Weight", T::Number, "0: this shape, 1: Target", 0, 1},
          {"Target2", T::Geometry, "a second shape (#id; optional)"},
          {"Weight2", T::Number, "Target2's share", 0, 1},
          {"Target3", T::Geometry, "a third shape (#id; optional)"},
          {"Weight3", T::Number, "Target3's share", 0, 1},
          {"Option", T::Text, "card 51C: the design option the target came from (\"Group/B\"), for the record"}}},
        {ModKind::Boolean, "Boolean",
         "card DCUT: a cutter solid taken away (Difference), added (Union) or kept where it meets (Intersection); DrawCut makes it, "
         "and the layer follows the cutter object when that changes", true,
         {{"Op", T::Text, "Difference, Union or Intersection"},
          {"Cutter", T::Text, "the cutter object (#id sets it and takes its shape; kept as its ID)"},
          {"Shape", T::Geometry, "the cutter's shape as last taken (closed solids)"},
          {"Part", T::Text, "Whole (the cutter) or Inner (Inset's plate: the cutter drawn in by the gap)"},
          {"Move", T::Vector, "the result moved by this (Inset's plate pressed in)"},
          {"Rim", T::Number, "the cut's rims rounded this much (0: not)", 0, 100, true},
          {"RimSide", T::Text, "which rims: None, Top (at the face), Bottom (the floor or the far side), Both"},
          {"RimKind", T::Text, "card DCUT-3: Fillet (the rims rounded) or Chamfer (cut flat)"},
          {"Up", T::Vector, "out of the face the cut was drawn on (which rims are Top)"},
          {"Keep", T::Bool, "card MTOOLS: only the piece nearest KeepNear kept (a Gap's panel)"},
          {"KeepNear", T::Point, "card MTOOLS: where the kept piece is (its middle when it was made)"}}},
        {ModKind::SdfRegion, "SdfRegion",
         "card 54B: an SDF object's shape worked into this one only where the mask field is above 0 (Mask=#field; none: "
         "everywhere); outside, the object stays exactly as it was. Displace moves the surface along its normal (a NURBS "
         "surface stays NURBS), Replace rebuilds it with the SDF engine (holes, handles; closed objects; a mesh), Auto picks",
         true,
         {{"Part", T::Text, "the SDF object (#id sets it and takes its shape; kept as its ID, followed when it changes)"},
          {"Shape", T::Geometry, "the SDF object as last taken"},
          {"Op", T::Text, "Union, Subtract or Intersect"},
          {"Blend", T::Number, "the smooth radius of the seam (0: sharp)", 0, 100, true},
          {"Mode", T::Text, "Auto, Displace (along the normal, the topology kept) or Replace (rebuilt where it changes)"},
          {"Resolution", T::Integer, "cells along the object's longest side: how finely the region is made", 8, 512},
          {"MaxDepth", T::Number, "how far along the normal the surface may move (0: a quarter of the object's longest side)", 0, 1000, true}}},
        {ModKind::Conform, "Conform",
         "card BASE-A: puts the object onto a guide (a base surface: a SubD, mesh, surface or polysurface), at Offset along the guide's "
         "normal, and keeps it there when the guide changes (each point bound to where it was on the guide, so details follow the base's "
         "edits and take its curvature). Panels, shut lines, lamps, openings, window bands, ribs and mullions made on a clean base",
         true,
         {{"Guide", T::Text, "the guide object (#id sets it and takes its shape; kept as its ID, followed when it changes)"},
          {"Shape", T::Geometry, "the guide as last taken"},
          {"Bound", T::Geometry, "the guide as it was when the layer was bound (Rebind=Yes binds to the guide as it is now)"},
          {"Method", T::Text, "Nearest (to the nearest point of the guide) or Direction (along Direction, both ways: ribs dropped onto a roof)"},
          {"Direction", T::Vector, "Method=Direction: the direction"},
          {"Height", T::Text, "Snap (onto the guide, at Offset) or Keep (keeps its height above the guide, plus Offset: follows only)"},
          {"Offset", T::Number, "along the guide's normal (out; negative: in): a panel's thickness, an inset", -1000, 1000, true},
          {"Amount", T::Number, "how far of the way (0..1)", 0, 1},
          {"Reach", T::Number, "points further than this from the guide stay (fading out to twice it); 0: any distance", 0, 10000, true},
          {"Falloff", T::Number, "a band this wide along the object's open border fades to no move (a patch blended into where it was); 0: none", 0, 10000, true},
          {"KeepEdges", T::Bool, "a SubD: its smooth (limit) surface put on the guide, creases kept (No: its control points moved)"}}},
    };
}

// A cage's points where its box puts them (none moved), x fastest; the box as makeCage padded it.
void resetCagePoints(Modifier& m)
{
    CageOptions o;
    o.points[0] = int(m.number("PointsX", 4)), o.points[1] = int(m.number("PointsY", 4)), o.points[2] = int(m.number("PointsZ", 4));
    o.degree[0] = o.degree[1] = o.degree[2] = int(m.number("Degree", 3));
    auto cage = makeCage(ON_BoundingBox(m.param("Min")->point, m.param("Max")->point), m.param("Plane")->plane, o);
    m.param("Points")->points.clear();
    if (!cage) return;
    const ON_NurbsCage& nc = cage->m_nurbs_cage;
    const int nx = nc.CVCount(0), ny = nc.CVCount(1), nz = nc.CVCount(2);
    std::vector<ON_3dPoint> pts(size_t(nx * ny * nz));
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j)
            for (int l = 0; l < nz; ++l) nc.GetCV(i, j, l, pts[size_t(i + nx * (j + ny * l))]);
    m.param("Points")->points = pts;
}

}  // namespace

const std::vector<ModKindSpec>& modifierKinds()
{
    static const std::vector<ModKindSpec> k = makeKinds();
    return k;
}

std::vector<const ModKindSpec*> modifierKindsForQuery(const std::string& query)
{
    std::vector<const ModKindSpec*> out;
    const std::string q = lower(query);
    std::vector<std::string> words;
    {
        std::string w;
        for (char c : q + " ") {
            if (std::isalnum(static_cast<unsigned char>(c))) w += c;
            else if (!w.empty()) words.push_back(w), w.clear();
        }
    }
    bool asks = q.find("修改器") != std::string::npos || q.find("非破坏") != std::string::npos;
    static const std::set<std::string> modWords = {"modifier", "modifiers", "stack", "live", "nondestructive", "non", "destructive",
                                                    "deformer", "deformers", "editable", "procedural"};
    static const std::set<std::string> stop = {"a", "an", "the", "of", "to", "on", "in", "and", "or", "with", "by", "it", "its",
                                               "add", "make", "object", "objects", "that", "this", "as", "for", "is", "be"};
    for (const auto& w : words) asks = asks || modWords.count(w);
    std::vector<std::pair<int, const ModKindSpec*>> scored;
    for (const auto& k : modifierKinds()) {
        if (!k.done) continue;
        const std::string name = lower(k.name), about = lower(k.about);
        int score = 0;
        for (const auto& w : words) {
            if (stop.count(w) || modWords.count(w) || w.size() < 3) continue;
            if (w == name || modifierKindNamed(w) == k.kind) score += 10;
            else if (about.find(w) != std::string::npos) score += 1;
        }
        if (score >= 10 || (asks && score > 0)) scored.push_back({score, &k});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [sc, k] : scored) out.push_back(k);
    if (asks && out.empty())
        for (const auto& k : modifierKinds())
            if (k.done) out.push_back(&k);
    return out;
}

const ModKindSpec& modifierKind(ModKind k)
{
    for (const auto& s : modifierKinds())
        if (s.kind == k) return s;
    return modifierKinds().front();
}

const char* modifierKindName(ModKind k) { return modifierKind(k).name; }

std::optional<ModKind> modifierKindNamed(const std::string& name)
{
    const std::string n = lower(trim(name));
    for (const auto& s : modifierKinds())
        if (lower(s.name) == n) return s.kind;
    static const std::map<std::string, ModKind> other = {
        {"array", ModKind::Repeat},          {"arraylinear", ModKind::Repeat},          {"linear", ModKind::Repeat},
        {"arraypolar", ModKind::RadialRepeat}, {"polar", ModKind::RadialRepeat},       {"radial", ModKind::RadialRepeat},
        {"arraycrv", ModKind::RepeatAlongCurve}, {"alongcurve", ModKind::RepeatAlongCurve}, {"symmetry", ModKind::Mirror},
        {"thicken", ModKind::Shell},         {"offsetsrf", ModKind::Shell},             {"flowalongsrf", ModKind::Flow},
        {"relax", ModKind::Smooth},          {"filletedge", ModKind::Fillet},           {"chamferedge", ModKind::Chamfer},
        {"morph", ModKind::MorphBlend},      {"blend", ModKind::MorphBlend},            {"cageedit", ModKind::Cage}};
    if (auto it = other.find(n); it != other.end()) return it->second;
    return std::nullopt;
}

const char* modParamTypeName(ModParamType t)
{
    switch (t) {
    case T::Number: return "number";
    case T::Integer: return "integer";
    case T::Bool: return "bool";
    case T::Point: return "point";
    case T::Vector: return "vector";
    case T::Text: return "text";
    case T::Points: return "points";
    case T::Geometry: return "curve or surface";
    case T::Plane: return "plane";
    }
    return "number";
}

bool ModParam::operator==(const ModParam& o) const
{
    if (name != o.name || type != o.type) return false;
    switch (type) {
    case T::Number:
    case T::Integer: return number == o.number;
    case T::Bool: return flag == o.flag;
    case T::Point: return point == o.point;
    case T::Vector: return vector == o.vector;
    case T::Text: return text == o.text;
    case T::Points: return points.size() == o.points.size() && std::equal(points.begin(), points.end(), o.points.begin());
    case T::Geometry: return geometry == o.geometry;
    case T::Plane: return plane.origin == o.plane.origin && plane.xaxis == o.plane.xaxis && plane.yaxis == o.plane.yaxis;
    }
    return false;
}

const ModParam* Modifier::param(const std::string& name) const
{
    const std::string n = lower(name);
    for (const ModParam& p : params)
        if (lower(p.name) == n) return &p;
    return nullptr;
}

ModParam* Modifier::param(const std::string& name) { return const_cast<ModParam*>(static_cast<const Modifier*>(this)->param(name)); }

double Modifier::number(const std::string& name, double fallback) const
{
    const ModParam* p = param(name);
    return p ? p->number : fallback;
}

size_t ModifierStack::sharedPrefix(const ModifierStack& a, const ModifierStack& b)
{
    if (a.base != b.base) return 0;
    size_t n = 0;
    while (n < a.layers.size() && n < b.layers.size() && a.layers[n] == b.layers[n]) ++n;
    return n;
}

// ---- making stacks and layers ------------------------------------------------------------------------------------------

std::shared_ptr<ModifierStack> stackOf(const Document& doc, const Object& o)
{
    if (o.modifiers) return std::make_shared<ModifierStack>(*o.modifiers);
    auto s = std::make_shared<ModifierStack>();
    s->base = o.geometry;
    s->baseNames = partNamesOf(o, doc.absoluteTolerance());
    return s;
}

std::shared_ptr<ModifierStack> editedCopy(const ModifierStack& s, size_t from)
{
    auto c = std::make_shared<ModifierStack>(s);
    c->cache.resize(c->layers.size());
    for (size_t i = from; i < c->cache.size(); ++i) c->cache[i] = {};
    return c;
}

bool followBaseHeight(Modifier& m, const ModifierStack& s)
{
    if (s.shareKey.empty() || (m.kind != ModKind::Bend && m.kind != ModKind::Twist)) return false;
    ModParam* f = m.param("FollowHeight");
    if (!f) return false;
    f->flag = true;
    return true;
}

Modifier defaultModifier(ModKind k, const ON_Geometry& input, const ON_Plane& cplane)
{
    Modifier m;
    m.kind = k;
    for (const ModParamSpec& spec : modifierKind(k).params) {
        ModParam p;
        p.name = spec.name;
        p.type = spec.type;
        m.params.push_back(p);
    }
    const ON_BoundingBox box = boxOf(input);
    const ON_3dPoint c = box.Center();
    const ON_3dVector size = box.Diagonal();
    const double diag = std::max(size.Length(), 1e-6);
    int longest = 0;
    for (int i = 1; i < 3; ++i)
        if (size[i] > size[longest]) longest = i;
    // The height axis when the object has height (Twist, Taper turn about it), else its longest side.
    const int up = size.z > 1e-6 * diag ? 2 : longest;
    auto setPoint = [&](const char* n, const ON_3dPoint& v) { m.param(n)->point = v; };
    auto setVec = [&](const char* n, const ON_3dVector& v) { m.param(n)->vector = v; };
    auto setNum = [&](const char* n, double v) { m.param(n)->number = v; };
    auto setFlag = [&](const char* n, bool v) { m.param(n)->flag = v; };
    auto axisEnds = [&](int axis, ON_3dPoint& a, ON_3dPoint& b) {
        a = c, b = c;
        a[axis] = box.m_min[axis];
        b[axis] = box.m_max[axis];
    };
    switch (k) {
    case ModKind::Bend: {
        ON_3dPoint a, b;
        axisEnds(longest, a, b);
        setPoint("Start", a);
        setPoint("End", b);
        setNum("Degrees", 45);
        setVec("Direction", longest == 2 ? ON_3dVector::XAxis : ON_3dVector::ZAxis);
        break;
    }
    case ModKind::Twist:
    case ModKind::Taper: {
        ON_3dPoint a, b;
        axisEnds(up, a, b);
        setPoint("Start", a);
        setPoint("End", b);
        if (k == ModKind::Twist) setNum("Degrees", 90);
        else {
            setNum("Factor", 0.5);
            ON_3dVector across = ON_CrossProduct(b - a, cplane.zaxis);
            if (across.Length() < 1e-12) across = cplane.xaxis;
            setVec("Direction", unit(across));
        }
        break;
    }
    case ModKind::Cage: {
        m.param("Plane")->plane = ON_Plane::World_xy;
        setPoint("Min", box.m_min);
        setPoint("Max", box.m_max);
        setNum("PointsX", 4), setNum("PointsY", 4), setNum("PointsZ", 4), setNum("Degree", 3);
        resetCagePoints(m);
        break;
    }
    case ModKind::Flow:
        setFlag("Stretch", false);
        m.param("Plane")->plane = cplane;
        break;
    case ModKind::Shell: setNum("Thickness", std::max(0.02 * diag, 1e-3)); break;
    case ModKind::Mirror:
        setNum("Axis", 0);
        setPoint("Origin", ON_3dPoint(box.m_min.x, c.y, c.z));
        setVec("Normal", ON_3dVector::XAxis);
        setFlag("Keep", true);
        break;
    case ModKind::Repeat:
        setNum("Count", 3);
        setNum("Axis", 0);
        setNum("Spacing", std::max(size.x, 0.1 * diag) * 1.5);
        setVec("Direction", ON_3dVector::XAxis);
        break;
    case ModKind::RadialRepeat:
        setNum("Count", 6);
        setPoint("Center", ON_3dPoint::Origin);
        setVec("Normal", cplane.zaxis);
        setNum("Angle", 360);
        break;
    case ModKind::RepeatAlongCurve:
        setNum("Count", 5);
        m.param("Orient")->text = "Freeform";
        m.param("Plane")->plane = cplane;
        break;
    case ModKind::Smooth:
        setNum("Factor", 0.5);
        setNum("Steps", 1);
        setFlag("FixBoundaries", true);
        break;
    case ModKind::Fillet:
    case ModKind::Chamfer: {
        double smallest = diag;
        for (int i = 0; i < 3; ++i)
            if (size[i] > 1e-9 * diag) smallest = std::min(smallest, size[i]);
        setNum(k == ModKind::Fillet ? "Radius" : "Distance", 0.1 * smallest);
        break;
    }
    case ModKind::MorphBlend: setNum("Weight", 0.5); break;
    case ModKind::SdfRegion:
        m.param("Op")->text = "Union";
        m.param("Mode")->text = "Auto";
        setNum("Resolution", 64);
        break;
    case ModKind::Conform:
        m.param("Method")->text = "Nearest";
        m.param("Height")->text = "Snap";
        setVec("Direction", -ON_3dVector::ZAxis);
        setNum("Amount", 1);
        setFlag("KeepEdges", true);
        break;
    case ModKind::Boolean:
        m.param("Op")->text = "Difference";
        m.param("Part")->text = "Whole";
        m.param("RimSide")->text = "None";
        m.param("RimKind")->text = "Fillet";
        m.param("Move")->vector = ON_3dVector::ZeroVector;
        break;
    }
    return m;
}

ON_3dPoint bendThrough(const ON_3dPoint& start, const ON_3dPoint& end, double degrees, const ON_3dVector& direction)
{
    const ON_3dVector a = unit(end - start);
    ON_3dVector n = direction - (direction * a) * a;
    const double length = start.DistanceTo(end);
    double theta = degrees * ON_PI / 180.0;
    if (!n.Unitize() || length <= 0 || std::abs(theta) < 1e-12) return ON_3dPoint::UnsetPoint;
    if (theta < 0) theta = -theta, n = -n;
    const double r = length / theta, half = theta / 2;
    return start + r * (1 - std::cos(half)) * n + r * std::sin(half) * a;
}

bool bendDegreesFor(const ON_3dPoint& start, const ON_3dPoint& end, const ON_3dPoint& through, double& degrees, ON_3dVector& direction)
{
    const ON_3dVector a = unit(end - start);
    const ON_3dVector toP = through - start;
    ON_3dVector n = toP - (toP * a) * a;
    const double length = start.DistanceTo(end);
    if (!n.Unitize() || length <= 0) return false;
    const double radius = (toP * toP) / (2.0 * (toP * n));  // as bendMorph works it out
    degrees = length / radius * 180.0 / ON_PI;
    direction = n;
    return true;
}

namespace {

bool setValue(ModParam* p, const ModParamSpec* spec, const std::string& value, const Document* doc, std::string& why)
{
    switch (p->type) {
    case T::Number:
    case T::Integer: {
        auto v = parseNumber(value);
        if (!v) return why = p->name + " takes a number.", false;
        if (p->type == T::Integer) v = std::round(*v);
        if (spec && spec->min < spec->max && p->type == T::Integer) v = std::clamp(*v, spec->min, spec->max);
        p->number = *v;
        return true;
    }
    case T::Bool: {
        auto v = parseBool(value);
        if (!v) return why = p->name + " takes Yes or No.", false;
        p->flag = *v;
        return true;
    }
    case T::Point:
    case T::Vector: {
        auto v = parseTriple(value);
        if (!v) return why = p->name + " takes x,y,z.", false;
        if (p->type == T::Point) p->point = *v;
        else {
            ON_3dVector d(v->x, v->y, v->z);
            if (d.Length() < 1e-12) return why = p->name + " must not be zero.", false;
            p->vector = d;
        }
        return true;
    }
    case T::Text: p->text = trim(value); return true;
    case T::Points: {
        std::vector<ON_3dPoint> pts;
        std::stringstream ss(value);
        std::string part;
        while (std::getline(ss, part, ';')) {
            if (trim(part).empty()) continue;
            auto v = parseTriple(part);
            if (!v) return why = p->name + " takes points x,y,z;x,y,z;...", false;
            pts.push_back(*v);
        }
        if (spec && std::string(spec->name) == "Points" && !p->points.empty() && pts.size() != p->points.size())
            return why = "The cage has " + std::to_string(p->points.size()) + " points; give all of them.", false;
        p->points = pts;
        return true;
    }
    case T::Geometry: {
        std::string v = trim(value);
        if (!v.empty() && v.front() == '#') v = v.substr(1);
        const auto id = parseNumber(v);
        const Object* o = doc && id ? doc->find(ObjectId(*id)) : nullptr;
        if (!o || !o->geometry) return why = p->name + " takes an object as #id (a curve or a surface).", false;
        const ON_Geometry* g = o->geometry.get();
        if (!ON_Curve::Cast(g) && !(ON_Brep::Cast(g) && ON_Brep::Cast(g)->m_F.Count() == 1) && !ON_Surface::Cast(g))
            return why = p->name + " takes a curve or a single surface.", false;
        p->geometry = o->geometry;
        return true;
    }
    case T::Plane: {
        const std::string v = lower(trim(value));
        if (v == "world" || v == "top" || v == "worldxy") {
            p->plane = ON_Plane::World_xy;
            return true;
        }
        auto o = parseTriple(value);
        if (!o) return why = p->name + " takes World or an origin x,y,z (world axes).", false;
        p->plane = ON_Plane(*o, ON_3dVector::ZAxis);
        return true;
    }
    }
    return false;
}

}  // namespace

bool setParam(Modifier& m, const std::string& rawName, const std::string& value, const Document* doc, std::string& why)
{
    const std::string name = trim(rawName);
    if (lower(name) == "mask") return setMaskParam(m, value, doc, why);  // card 62D: a field object scales the layer
    if (m.kind == ModKind::Conform && lower(name) == "rebind") {  // card BASE-A: bound to the guide as it is now
        const std::string v = lower(trim(value));
        if (v == "no" || v == "false" || v == "0") return true;
        if (!m.param("Shape")->geometry) return why = "Rebind needs the guide (Guide=#id).", false;
        m.param("Bound")->geometry = m.param("Shape")->geometry;
        return true;
    }
    if (m.kind == ModKind::Bend && lower(name) == "through") {
        const auto p = parseTriple(value);
        if (!p) return why = "Through takes a point (x,y,z).", false;
        double deg = 0;
        ON_3dVector dir;
        if (!bendDegreesFor(m.param("Start")->point, m.param("End")->point, *p, deg, dir))
            return why = "Through must be off the spine.", false;
        m.param("Degrees")->number = deg;
        m.param("Direction")->vector = dir;
        return true;
    }
    if (m.kind == ModKind::Cage && lower(name).rfind("point", 0) == 0 && name.size() > 5 && std::isdigit(static_cast<unsigned char>(name[5]))) {
        const int i = std::atoi(name.c_str() + 5);
        auto& pts = m.param("Points")->points;
        const auto p = parseTriple(value);
        if (i < 0 || i >= int(pts.size())) return why = "The cage has points 0 to " + std::to_string(int(pts.size()) - 1) + ".", false;
        if (!p) return why = name + " takes a point (x,y,z).", false;
        pts[size_t(i)] = *p;
        return true;
    }
    ModParam* p = m.param(name);
    if (!p) {
        std::string names;
        for (const ModParam& q : m.params) names += (names.empty() ? "" : ", ") + q.name;
        why = std::string(modifierKindName(m.kind)) + " has no parameter '" + name + "' (it has " + names + ").";
        return false;
    }
    const ModParamSpec* spec = nullptr;
    for (const ModParamSpec& sp : modifierKind(m.kind).params)
        if (lower(sp.name) == lower(p->name)) spec = &sp;
    if (m.kind == ModKind::Boolean && (lower(p->name) == "cutter" || lower(p->name) == "shape")) {  // card DCUT: any closed solid
        std::string v = trim(value);
        if (!v.empty() && v.front() == '#') v = v.substr(1);
        const auto id = parseNumber(v);
        const Object* o = doc && id ? doc->find(ObjectId(*id)) : nullptr;
        if (!o || !o->geometry) return why = p->name + " takes the cutter object as #id (a closed polysurface or mesh).", false;
        const ON_Brep* b = ON_Brep::Cast(o->geometry.get());
        const ON_Mesh* me = ON_Mesh::Cast(o->geometry.get());
        const ON_Extrusion* ex = ON_Extrusion::Cast(o->geometry.get());
        if (!(b && b->IsSolid()) && !(me && me->IsClosed()) && !(ex && ex->IsSolid()))
            return why = p->name + " takes a closed polysurface or a closed mesh.", false;
        if (ex) {
            ON_Brep* eb = ex->BrepForm();
            if (!eb) return why = "the extrusion could not be made a polysurface.", false;
            m.param("Shape")->geometry = std::shared_ptr<const ON_Geometry>(eb);
        } else {
            m.param("Shape")->geometry = o->geometry;
        }
        if (lower(p->name) == "cutter") {
            char buf[64];
            ON_UuidToString(o->uuid, buf);
            m.param("Cutter")->text = buf;
        }
        return true;
    }
    if (m.kind == ModKind::SdfRegion && (lower(p->name) == "part" || lower(p->name) == "shape")) {  // card 54B: an SDF object
        std::string v = trim(value);
        if (!v.empty() && v.front() == '#') v = v.substr(1);
        const auto id = parseNumber(v);
        const Object* o = doc && id ? doc->find(ObjectId(*id)) : nullptr;
        if (!o || !o->geometry || !isSdf(*o->geometry)) return why = p->name + " takes an SDF object as #id (SDFNew, SDFFromObjects).", false;
        m.param("Shape")->geometry = o->geometry;
        char buf[64];
        ON_UuidToString(o->uuid, buf);
        m.param("Part")->text = buf;
        return true;
    }
    if (m.kind == ModKind::Conform && (lower(p->name) == "guide" || lower(p->name) == "shape" || lower(p->name) == "bound")) {  // card BASE-A
        std::string v = trim(value);
        if (!v.empty() && v.front() == '#') v = v.substr(1);
        const auto id = parseNumber(v);
        const Object* o = doc && id ? doc->find(ObjectId(*id)) : nullptr;
        if (!o || !o->geometry || !(ON_SubD::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()) || ON_Brep::Cast(o->geometry.get()) ||
                                    ON_Extrusion::Cast(o->geometry.get()) || ON_Surface::Cast(o->geometry.get())))
            return why = p->name + " takes the guide object as #id (a SubD, mesh, surface or polysurface).", false;
        m.param("Shape")->geometry = o->geometry;
        if (lower(p->name) != "shape") m.param("Bound")->geometry = o->geometry;
        if (lower(p->name) == "guide") {
            char buf[64];
            ON_UuidToString(o->uuid, buf);
            m.param("Guide")->text = buf;
        }
        return true;
    }
    if (m.kind == ModKind::Conform && lower(p->name) == "method") {
        const std::string v = lower(trim(value));
        if (v != "nearest" && v != "direction") return why = "Method takes Nearest or Direction.", false;
        p->text = v == "nearest" ? "Nearest" : "Direction";
        return true;
    }
    if (m.kind == ModKind::Conform && lower(p->name) == "height") {
        const std::string v = lower(trim(value));
        if (v != "snap" && v != "keep" && v != "relief") return why = "Height takes Snap, Keep or Relief.", false;
        p->text = v == "snap" ? "Snap" : v == "keep" ? "Keep" : "Relief";
        return true;
    }
    if (m.kind == ModKind::SdfRegion && lower(p->name) == "op") {
        const auto op = sdfOpNamed(trim(value));
        if (!op || (*op != SdfOp::Union && *op != SdfOp::Subtract && *op != SdfOp::Intersect))
            return why = "Op takes Union, Subtract or Intersect.", false;
        p->text = sdfOpName(*op);
        return true;
    }
    if (m.kind == ModKind::SdfRegion && lower(p->name) == "mode") {
        const std::string v = lower(trim(value));
        if (v != "auto" && v != "displace" && v != "replace") return why = "Mode takes Auto, Displace or Replace.", false;
        p->text = v == "auto" ? "Auto" : v == "displace" ? "Displace" : "Replace";
        return true;
    }
    if (m.kind == ModKind::MorphBlend && p->type == T::Geometry) {  // card 62C: any shape (its topology is checked when applied)
        std::string v = trim(value);
        if (v.empty() || lower(v) == "none") {
            p->geometry.reset();
            return true;
        }
        if (v.front() == '#') v = v.substr(1);
        const auto id = parseNumber(v);
        const Object* o = doc && id ? doc->find(ObjectId(*id)) : nullptr;
        if (!o || !o->geometry) return why = p->name + " takes an object as #id (a shape of the same topology).", false;
        p->geometry = o->geometry;
        return true;
    }
    if (!setValue(p, spec, value, doc, why)) return false;
    // A cage's box or point counts changed: its points made again where the new box puts them.
    if (m.kind == ModKind::Cage && p->name != "Points") resetCagePoints(m);
    return true;
}

int layerIndex(const ModifierStack& s, const std::string& idOrIndex)
{
    const std::string t = lower(trim(idOrIndex));
    for (size_t i = 0; i < s.layers.size(); ++i)
        if (lower(s.layers[i].id) == t) return int(i);
    if (auto n = parseNumber(t); n && *n >= 0 && *n < double(s.layers.size()) && std::floor(*n) == *n) return int(*n);
    // A kind's name when one layer has it.
    int found = -1, count = 0;
    for (size_t i = 0; i < s.layers.size(); ++i)
        if (lower(modifierKindName(s.layers[i].kind)) == t) found = int(i), ++count;
    return count == 1 ? found : -1;
}

std::string paramPath(const Modifier& m, const std::string& param) { return m.id + "." + param; }

namespace {

// "m2.Degrees" split into the layer and the number parameter on `s`.
bool pathParts(const ModifierStack& s, const std::string& path, int& layer, const ModParam*& p, std::string* why)
{
    const size_t dot = path.find('.');
    if (dot == std::string::npos) return fail(why, "'" + path + "' is not a layer and a parameter (\"m2.Degrees\")");
    layer = layerIndex(s, path.substr(0, dot));
    if (layer < 0) return fail(why, "no layer '" + path.substr(0, dot) + "' in the stack");
    p = s.layers[size_t(layer)].param(path.substr(dot + 1));
    if (!p) return fail(why, "layer " + s.layers[size_t(layer)].id + " (" + modifierKindName(s.layers[size_t(layer)].kind) + ") has no parameter '" +
                                 path.substr(dot + 1) + "'");
    if (p->type != T::Number && p->type != T::Integer && p->type != T::Bool)
        return fail(why, s.layers[size_t(layer)].id + "." + p->name + " is a " + modParamTypeName(p->type) + ", not a number");
    return true;
}

}  // namespace

std::optional<double> stackNumber(const Object& o, const std::string& path, std::string* why)
{
    if (isCloner(o)) return clonerNumber(o, path, why);  // card 62E: "Count", "e1.ScaleTo"
    if (!o.modifiers) return fail(why, "object " + std::to_string(o.id) + " has no modifiers"), std::nullopt;
    int layer = -1;
    const ModParam* p = nullptr;
    if (!pathParts(*o.modifiers, path, layer, p, why)) return std::nullopt;
    return p->type == T::Bool ? (p->flag ? 1.0 : 0.0) : p->number;
}

bool setStackNumber(Document& doc, ObjectId id, const std::string& path, double value, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o) return fail(why, "no object " + std::to_string(id));
    if (isCloner(*o)) return setClonerNumber(doc, id, path, value, why);  // card 62E
    if (!o->modifiers) return fail(why, "object " + std::to_string(id) + " has no modifiers");
    int layer = -1;
    const ModParam* p = nullptr;
    if (!pathParts(*o->modifiers, path, layer, p, why)) return false;
    if (!std::isfinite(value)) return fail(why, path + ": the value is not a finite number");
    const double now = p->type == T::Bool ? (p->flag ? 1.0 : 0.0) : p->number;
    const double want = p->type == T::Bool ? (value != 0 ? 1.0 : 0.0) : p->type == T::Integer ? std::round(value) : value;
    if (now == want) return true;
    auto s = editedCopy(*o->modifiers, size_t(layer));
    Modifier& m = s->layers[size_t(layer)];
    std::string w;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.17g", want);
    if (!setParam(m, p->name, p->type == T::Bool ? (want != 0 ? "Yes" : "No") : std::string(buf), &doc, w)) return fail(why, w);
    return applyStack(doc, id, s, why);
}

// ---- applying one layer -------------------------------------------------------------------------------------------------

namespace {

// Card 62D: the mask of the layer being applied (applyModifier sets it), read by deformed() and copiesOf().
thread_local const FieldDef* tMask = nullptr;
struct MaskScope {
    const FieldDef* was;
    explicit MaskScope(const Modifier& m) : was(tMask) { tMask = m.enabled ? m.maskField.get() : nullptr; }
    ~MaskScope() { tMask = was; }
};

// Pieces made into one geometry: polysurfaces joined where they touch (the rest put together as one polysurface), meshes
// appended, curves joined (they must join into one), points as a point cloud.
std::unique_ptr<ON_Geometry> combine(std::vector<std::unique_ptr<ON_Geometry>> parts, double tol, std::string& why)
{
    if (parts.empty()) return why = "nothing made", nullptr;
    if (parts.size() == 1) return std::move(parts.front());
    const ON_Geometry* first = parts.front().get();
    if (ON_Brep::Cast(first) || ON_Extrusion::Cast(first)) {
        std::vector<std::unique_ptr<ON_Brep>> breps;
        for (auto& p : parts) {
            if (ON_Brep::Cast(p.get())) breps.emplace_back(static_cast<ON_Brep*>(p.release()));
            else if (auto* e = ON_Extrusion::Cast(p.get())) breps.emplace_back(e->BrepForm());
        }
        std::vector<const ON_Brep*> ptrs;
        for (auto& b : breps) ptrs.push_back(b.get());
        JoinBrepsResult j = joinBreps(ptrs, tol);
        std::vector<char> used(breps.size(), 0);
        for (const auto& u : j.used)
            for (int i : u) used[size_t(i)] = 1;
        auto out = std::make_unique<ON_Brep>();
        for (auto& b : j.breps) out->Append(*b);
        for (size_t i = 0; i < breps.size(); ++i)
            if (!used[i]) out->Append(*breps[i]);
        return out;
    }
    if (ON_Mesh::Cast(first)) {
        auto out = std::make_unique<ON_Mesh>(*ON_Mesh::Cast(first));
        for (size_t i = 1; i < parts.size(); ++i)
            if (const auto* m = ON_Mesh::Cast(parts[i].get())) out->Append(*m);
        out->ComputeVertexNormals();
        return out;
    }
    if (ON_Curve::Cast(first)) {
        std::vector<std::unique_ptr<ON_Curve>> curves;
        for (auto& p : parts) curves.emplace_back(static_cast<ON_Curve*>(p.release()));
        auto joined = joinAll(std::move(curves), tol);
        if (joined.size() == 1) return std::move(joined.front());
        return why = "the copies of a curve do not join into one curve (" + std::to_string(joined.size()) + " pieces); one object holds one curve", nullptr;
    }
    if (ON_Point::Cast(first)) {
        auto out = std::make_unique<ON_PointCloud>();
        for (auto& p : parts)
            if (const auto* pt = ON_Point::Cast(p.get())) out->AppendPoint(pt->point);
        return out;
    }
    if (ON_PointCloud::Cast(first)) {
        auto out = std::make_unique<ON_PointCloud>(*ON_PointCloud::Cast(first));
        for (size_t i = 1; i < parts.size(); ++i)
            if (const auto* pc = ON_PointCloud::Cast(parts[i].get()))
                for (int k = 0; k < pc->m_P.Count(); ++k) out->AppendPoint(pc->m_P[k]);
        return out;
    }
    return why = "copies of a " + std::string(ON_SubD::Cast(first) ? "SubD" : "this kind of object") + " cannot be made one object yet", nullptr;
}

std::unique_ptr<ON_Geometry> transformed(const ON_Geometry& g, const ON_Xform& xf)
{
    auto c = dup(g);
    if (c && !c->Transform(xf)) return nullptr;
    return c;
}

std::unique_ptr<ON_Geometry> copiesOf(const ON_Geometry& in, const std::vector<ON_Xform>& all, double tol, std::string& why)
{
    const std::vector<ON_Xform> xfs = tMask ? maskedCopies(*tMask, in, all) : all;  // card 62D: copies only where the mask is on
    if (xfs.empty()) return dup(in);
    std::vector<std::unique_ptr<ON_Geometry>> parts;
    for (const ON_Xform& xf : xfs)
        if (auto c = transformed(in, xf)) {
            // A mirror image of a solid comes out inside out: turned back, so the pieces' volumes add up.
            if (auto* b = ON_Brep::Cast(c.get()); b && xf.Determinant() < 0 && b->IsSolid() && b->SolidOrientation() != 1) b->Flip();
            parts.push_back(std::move(c));
        }
    return combine(std::move(parts), tol, why);
}

std::unique_ptr<ON_Geometry> deformed(const ON_Geometry& in, const Morph& m, double tol, std::string& why)
{
    Deformed d = deform(in, tMask ? maskedMorph(*tMask, m) : m, tol);  // card 62D: each point moved as far as the mask says
    if (!d.geometry) why = d.why.empty() ? "could not be deformed" : d.why;
    return std::move(d.geometry);
}

std::vector<std::string> splitList(const std::string& t)
{
    std::vector<std::string> out;
    std::stringstream ss(t);
    std::string part;
    while (std::getline(ss, part, ',')) {
        part = trim(part);
        if (!part.empty()) out.push_back(part);
    }
    return out;
}

// Edges (or faces) by name or index on `b`, named from the stack's base when the face count still fits.
std::vector<int> partsByName(const ON_Brep& b, const ModifierStack& s, const std::string& list, bool faces, double tol, std::string& why)
{
    std::vector<int> out;
    const auto names = partNamesFor(b, s.baseNames, std::string(), tol);
    std::vector<EdgeName> en;
    if (names && !faces) en = edgeNames(b, *names);
    for (const std::string& want : splitList(list)) {
        if (auto n = parseNumber(want); n && std::floor(*n) == *n) {
            const int i = int(*n);
            if (i < 0 || i >= (faces ? b.m_F.Count() : b.m_E.Count())) return why = (faces ? "no face " : "no edge ") + want, std::vector<int>{};
            out.push_back(i);
            continue;
        }
        int found = -1;
        const std::string w = lower(want);
        if (faces && names) {
            for (size_t i = 0; i < names->faces.size() && found < 0; ++i)
                if (lower(names->faces[i].alias) == w || lower(names->faces[i].full) == w) found = int(i);
        } else {
            for (size_t i = 0; i < en.size() && found < 0; ++i)
                if (lower(en[i].alias) == w || lower(en[i].full) == w) found = int(i);
        }
        if (found < 0) {
            why = std::string(faces ? "no face" : "no edge") + " named '" + want + "'";
            if (!faces && !en.empty()) {
                why += " (edges here: ";
                for (size_t i = 0; i < en.size() && i < 12; ++i) why += (i ? ", " : "") + en[i].alias;
                why += en.size() > 12 ? " ...)" : ")";
            }
            return {};
        }
        out.push_back(found);
    }
    return out;
}

std::unique_ptr<ON_Brep> asBrep(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return std::make_unique<ON_Brep>(*b);
    if (const auto* e = ON_Extrusion::Cast(&g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    if (const auto* s = ON_Surface::Cast(&g)) {
        auto b = std::make_unique<ON_Brep>();
        ON_Surface* srf = s->DuplicateSurface();
        if (b->Create(srf)) return b;
        delete srf;
    }
    return nullptr;
}

// Cage points as stored (x fastest) onto the cage.
std::unique_ptr<ON_MorphControl> cageOf(const Modifier& m, std::string& why)
{
    ON_BoundingBox box(m.param("Min")->point, m.param("Max")->point);
    CageOptions o;
    o.points[0] = int(m.number("PointsX", 4)), o.points[1] = int(m.number("PointsY", 4)), o.points[2] = int(m.number("PointsZ", 4));
    o.degree[0] = o.degree[1] = o.degree[2] = int(m.number("Degree", 3));
    auto cage = makeCage(box, m.param("Plane")->plane, o);
    if (!cage) return why = "the cage's box is not valid", nullptr;
    ON_NurbsCage& nc = cage->m_nurbs_cage;
    const int nx = nc.CVCount(0), ny = nc.CVCount(1), nz = nc.CVCount(2);
    const auto& pts = m.param("Points")->points;
    if (int(pts.size()) == nx * ny * nz)
        for (int i = 0; i < nx; ++i)
            for (int j = 0; j < ny; ++j)
                for (int l = 0; l < nz; ++l) nc.SetCV(i, j, l, pts[size_t(i + nx * (j + ny * l))]);
    else if (!pts.empty())
        return why = "the cage has " + std::to_string(nx * ny * nz) + " points, " + std::to_string(pts.size()) + " are given", nullptr;
    return cage;
}


// ---- card 62C: MorphBlend -----------------------------------------------------------------------------------------------

// (1 - sum w) x + sum w_i t_i: at a weight of 0 this is x and at 1 (one target) it is t, bit for bit.
double mix(double x, const std::vector<double>& t, const std::vector<double>& w)
{
    double rest = 1, sum = 0;
    for (size_t i = 0; i < t.size(); ++i) rest -= w[i], sum += w[i] * t[i];
    return rest * x + sum;
}

bool blendNurbsCurve(ON_NurbsCurve& c, const std::vector<ON_NurbsCurve>& ts, const std::vector<double>& w, std::string& why)
{
    for (const ON_NurbsCurve& t : ts)
        if (t.CVCount() != c.CVCount() || t.Order() != c.Order() || t.Dimension() != c.Dimension() || t.IsRational() != c.IsRational())
            return why = "the curves differ in control points (" + std::to_string(c.CVCount()) + " against " + std::to_string(t.CVCount()) +
                         ") or degree: MorphBlend needs the same structure", false;
    const int cvSize = c.CVSize();
    std::vector<double> tv(ts.size());
    for (int i = 0; i < c.CVCount(); ++i)
        for (int k = 0; k < cvSize; ++k) {
            for (size_t j = 0; j < ts.size(); ++j) tv[j] = ts[j].CV(i)[k];
            c.CV(i)[k] = mix(c.CV(i)[k], tv, w);
        }
    for (int i = 0; i < c.KnotCount(); ++i) {
        for (size_t j = 0; j < ts.size(); ++j) tv[j] = ts[j].Knot(i);
        c.m_knot[i] = mix(c.m_knot[i], tv, w);
    }
    return true;
}

bool blendNurbsSurface(ON_NurbsSurface& s, const std::vector<ON_NurbsSurface>& ts, const std::vector<double>& w, std::string& why)
{
    for (const ON_NurbsSurface& t : ts)
        if (t.CVCount(0) != s.CVCount(0) || t.CVCount(1) != s.CVCount(1) || t.Order(0) != s.Order(0) || t.Order(1) != s.Order(1) ||
            t.IsRational() != s.IsRational())
            return why = "the surfaces differ in control points (" + std::to_string(s.CVCount(0)) + "x" + std::to_string(s.CVCount(1)) + " against " +
                         std::to_string(t.CVCount(0)) + "x" + std::to_string(t.CVCount(1)) + ") or degree: MorphBlend needs the same structure", false;
    const int cvSize = s.CVSize();
    std::vector<double> tv(ts.size());
    for (int i = 0; i < s.CVCount(0); ++i)
        for (int j = 0; j < s.CVCount(1); ++j)
            for (int k = 0; k < cvSize; ++k) {
                for (size_t q = 0; q < ts.size(); ++q) tv[q] = ts[q].CV(i, j)[k];
                s.CV(i, j)[k] = mix(s.CV(i, j)[k], tv, w);
            }
    for (int d = 0; d < 2; ++d)
        for (int i = 0; i < s.KnotCount(d); ++i) {
            for (size_t q = 0; q < ts.size(); ++q) tv[q] = ts[q].Knot(d, i);
            s.m_knot[d][i] = mix(s.m_knot[d][i], tv, w);
        }
    return true;
}

ON_3dPoint mixPoint(const ON_3dPoint& p, const std::vector<ON_3dPoint>& t, const std::vector<double>& w)
{
    ON_3dPoint out;
    std::vector<double> tv(t.size());
    for (int k = 0; k < 3; ++k) {
        for (size_t j = 0; j < t.size(); ++j) tv[j] = t[j][k];
        out[k] = mix(p[k], tv, w);
    }
    return out;
}

std::vector<const ON_SubDVertex*> subdVertices(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

std::unique_ptr<ON_Geometry> blendShapes(const ON_Geometry& input, const std::vector<std::pair<const ON_Geometry*, double>>& targets, std::string& why)
{
    std::vector<double> w;
    for (const auto& t : targets) w.push_back(t.second);
    const std::string differ = "Target is not the same kind of shape as this one (MorphBlend blends a SubD with a SubD, a mesh with a mesh, "
                               "a curve with a curve, a surface or polysurface with one of the same structure)";
    if (const auto* sd = ON_SubD::Cast(&input)) {
        auto out = std::make_unique<ON_SubD>(*sd);
        const auto own = subdVertices(*out);
        std::vector<std::vector<const ON_SubDVertex*>> tvs;
        for (const auto& t : targets) {
            const auto* ts = ON_SubD::Cast(t.first);
            if (!ts) return why = differ, nullptr;
            tvs.push_back(subdVertices(*ts));
            if (tvs.back().size() != own.size() || ts->FaceCount() != sd->FaceCount() || ts->EdgeCount() != sd->EdgeCount())
                return why = "the SubDs differ in topology (" + std::to_string(own.size()) + " vertices against " + std::to_string(tvs.back().size()) +
                             "): MorphBlend needs versions of one SubD", nullptr;
        }
        std::vector<ON_3dPoint> next(own.size());
        for (size_t i = 0; i < own.size(); ++i) {
            std::vector<ON_3dPoint> tp;
            for (const auto& v : tvs) tp.push_back(v[i]->ControlNetPoint());
            next[i] = mixPoint(own[i]->ControlNetPoint(), tp, w);
        }
        for (size_t i = 0; i < own.size(); ++i)
            if (own[i]->ControlNetPoint() != next[i]) const_cast<ON_SubDVertex*>(own[i])->SetControlNetPoint(next[i], true);
        out->ClearEvaluationCache();
        return out;
    }
    if (const auto* mesh = ON_Mesh::Cast(&input)) {
        auto out = std::make_unique<ON_Mesh>(*mesh);
        std::vector<const ON_Mesh*> tm;
        for (const auto& t : targets) {
            const auto* x = ON_Mesh::Cast(t.first);
            if (!x) return why = differ, nullptr;
            if (x->VertexCount() != mesh->VertexCount() || x->FaceCount() != mesh->FaceCount())
                return why = "the meshes differ in topology (" + std::to_string(mesh->VertexCount()) + " vertices and " + std::to_string(mesh->FaceCount()) +
                             " faces against " + std::to_string(x->VertexCount()) + " and " + std::to_string(x->FaceCount()) +
                             "): MorphBlend needs versions of one mesh", nullptr;
            tm.push_back(x);
        }
        const bool dbl = out->HasDoublePrecisionVertices();
        for (int i = 0; i < out->VertexCount(); ++i) {
            std::vector<ON_3dPoint> tp;
            for (const ON_Mesh* x : tm) tp.push_back(x->Vertex(i));
            const ON_3dPoint p = mixPoint(mesh->Vertex(i), tp, w);
            out->m_V[i] = ON_3fPoint(p);
            if (dbl) out->m_dV[i] = p;
        }
        out->m_FN.SetCount(0);
        out->m_N.SetCount(0);
        out->ComputeFaceNormals();
        out->ComputeVertexNormals();
        return out;
    }
    if (const auto* crv = ON_Curve::Cast(&input)) {
        ON_NurbsCurve c;
        if (!crv->GetNurbForm(c)) return why = "the curve has no NURBS form", nullptr;
        std::vector<ON_NurbsCurve> ts;
        for (const auto& t : targets) {
            const auto* x = ON_Curve::Cast(t.first);
            ts.emplace_back();
            if (!x || !x->GetNurbForm(ts.back())) return why = differ, nullptr;
        }
        if (!blendNurbsCurve(c, ts, w, why)) return nullptr;
        return std::make_unique<ON_NurbsCurve>(c);
    }
    // Surfaces and polysurfaces: each face's surface, each edge's curve and each vertex blended; trims kept (the same
    // structure has the same trims in each surface's own parameters).
    std::unique_ptr<ON_Brep> b = asBrep(input);
    if (!b) return why = "MorphBlend works on SubD, meshes, curves, surfaces and polysurfaces", nullptr;
    std::vector<std::unique_ptr<ON_Brep>> tb;
    for (const auto& t : targets) {
        tb.push_back(asBrep(*t.first));
        if (!tb.back()) return why = differ, nullptr;
        const ON_Brep& x = *tb.back();
        if (x.m_S.Count() != b->m_S.Count() || x.m_F.Count() != b->m_F.Count() || x.m_C3.Count() != b->m_C3.Count() || x.m_V.Count() != b->m_V.Count())
            return why = "the polysurfaces differ in structure (" + std::to_string(b->m_F.Count()) + " faces against " + std::to_string(x.m_F.Count()) +
                         "): MorphBlend needs the same faces, edges and control points", nullptr;
    }
    for (int i = 0; i < b->m_S.Count(); ++i) {
        ON_NurbsSurface s;
        if (!b->m_S[i] || !b->m_S[i]->GetNurbForm(s)) return why = "a surface has no NURBS form", nullptr;
        std::vector<ON_NurbsSurface> ts(tb.size());
        for (size_t j = 0; j < tb.size(); ++j)
            if (!tb[j]->m_S[i] || !tb[j]->m_S[i]->GetNurbForm(ts[j])) return why = "a target surface has no NURBS form", nullptr;
        if (!blendNurbsSurface(s, ts, w, why)) return nullptr;
        delete b->m_S[i];
        b->m_S[i] = new ON_NurbsSurface(s);
        for (int f = 0; f < b->m_F.Count(); ++f)  // the faces are proxies of their surface: pointed at the new one
            if (b->m_F[f].m_si == i) b->m_F[f].SetProxySurface(b->m_S[i]);
    }
    for (int i = 0; i < b->m_C3.Count(); ++i) {
        ON_NurbsCurve c;
        if (!b->m_C3[i] || !b->m_C3[i]->GetNurbForm(c)) continue;
        std::vector<ON_NurbsCurve> ts(tb.size());
        bool ok = true;
        for (size_t j = 0; j < tb.size() && ok; ++j) ok = tb[j]->m_C3[i] && tb[j]->m_C3[i]->GetNurbForm(ts[j]);
        if (!ok || !blendNurbsCurve(c, ts, w, why)) return why = why.empty() ? "an edge curve differs" : why, nullptr;
        delete b->m_C3[i];
        b->m_C3[i] = new ON_NurbsCurve(c);
        for (int e = 0; e < b->m_E.Count(); ++e)  // the edges are proxies of their curve
            if (b->m_E[e].m_c3i == i) b->m_E[e].SetProxyCurve(b->m_C3[i], b->m_E[e].ProxyCurveDomain());
    }
    for (int i = 0; i < b->m_V.Count(); ++i) {
        std::vector<ON_3dPoint> tp;
        for (const auto& x : tb) tp.push_back(x->m_V[i].point);
        b->m_V[i].point = mixPoint(b->m_V[i].point, tp, w);
    }
    for (int i = 0; i < b->m_F.Count(); ++i) b->m_F[i].DestroyMesh(ON::any_mesh);
    b->SetTolerancesBoxesAndFlags(true);
    return b;
}

}  // namespace

std::unique_ptr<ON_Geometry> applyModifier(const Modifier& m, const ON_Geometry& input, const ModifierStack& s, double tol, bool fine,
                                           std::string& why)
{
    const ON_BoundingBox box = boxOf(input);
    const MaskScope maskScope(m);  // card 62D
    // Coarse (dragging): deformations followed within a share of the size, as the commands' previews.
    const double deformTol = fine ? tol : std::max(tol, 0.003 * box.Diagonal().Length());
    auto P = [&](const char* n) { return m.param(n)->point; };
    auto V = [&](const char* n) { return m.param(n)->vector; };
    auto B = [&](const char* n) { return m.param(n)->flag; };
    auto N = [&](const char* n) { return m.number(n); };
    // Card 77J (62B): FollowHeight moves the spine's end to the shape's extent along it (Start kept), so a base made taller
    // after the layer was set still bends or turns to its top; Degrees stay over the whole spine.
    auto spineEnd = [&]() {
        const ON_3dPoint a = P("Start"), b = P("End");
        const ModParam* follow = m.param("FollowHeight");
        if (!follow || !follow->flag || !box.IsValid()) return b;
        ON_3dVector d = b - a;
        if (!d.Unitize()) return b;
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        double far = 0;
        for (const ON_3dPoint& c : corners) far = std::max(far, (c - a) * d);
        return far > tol ? a + far * d : b;
    };
    switch (m.kind) {
    case ModKind::Bend: {
        const ON_3dPoint end = spineEnd();
        if (P("Start").DistanceTo(end) <= tol) return why = "Start and End are the same point", nullptr;
        const ON_3dPoint through = bendThrough(P("Start"), end, N("Degrees"), V("Direction"));
        if (!through.IsValid()) return dup(input);  // no bend
        return deformed(input, bendMorph(P("Start"), end, through, B("Straight"), B("Symmetric")), deformTol, why);
    }
    case ModKind::Twist: {
        const ON_3dPoint end = spineEnd();
        if (P("Start").DistanceTo(end) <= tol) return why = "Start and End are the same point", nullptr;
        return deformed(input, twistMorph(P("Start"), end, N("Degrees") * ON_PI / 180.0, B("Infinite")), deformTol, why);
    }
    case ModKind::Taper: {
        if (P("Start").DistanceTo(P("End")) <= tol) return why = "Start and End are the same point", nullptr;
        if (!(N("Factor") > 0)) return why = "Factor must be above zero", nullptr;
        return deformed(input, taperMorph(P("Start"), P("End"), 1.0, N("Factor"), B("Flat"), V("Direction"), B("Infinite")), deformTol, why);
    }
    case ModKind::Cage: {
        auto cage = cageOf(m, why);
        if (!cage) return nullptr;
        // As a box cage's captive follows it (core/Cage.cpp): world to the box's parameters, through the cage now.
        const ON_NurbsCage now = cage->m_nurbs_cage;
        const ON_Xform world0 = cage->m_nurbs_cage0;
        Morph morph = [now, world0](const ON_3dPoint& p) {
            const ON_3dPoint u = world0 * p;
            return now.PointAt(u.x, u.y, u.z);
        };
        return deformed(input, morph, 0.0, why);  // as CageEdit without Preserve: the points moved
    }
    case ModKind::Flow: {
        const ON_Geometry* base = m.param("Base")->geometry.get();
        const ON_Geometry* target = m.param("Target")->geometry.get();
        if (!base || !target) return why = "give Base and Target (curves or surfaces: Base=#id Target=#id)", nullptr;
        const ON_Curve* bc = ON_Curve::Cast(base);
        const ON_Curve* tc = ON_Curve::Cast(target);
        if (bc && tc) {
            const CurveFlow flow(*bc, B("BaseFromEnd"), *tc, B("TargetFromEnd"), B("Stretch"), m.param("Plane")->plane);
            if (!flow.ok()) return why = "these curves cannot be used: they have no length", nullptr;
            return deformed(input, flow.morph(), deformTol, why);
        }
        auto surfaceOf = [](const ON_Geometry* g, bool& flipped) -> const ON_Surface* {
            flipped = false;
            if (const auto* sf = ON_Surface::Cast(g)) return sf;
            if (const auto* b = ON_Brep::Cast(g); b && b->m_F.Count() == 1) {
                flipped = b->m_F[0].m_bRev;
                return b->m_F[0].SurfaceOf();
            }
            return nullptr;
        };
        bool bf = false, tf = false;
        const ON_Surface* bs = surfaceOf(base, bf);
        const ON_Surface* ts = surfaceOf(target, tf);
        if (!bs || !ts) return why = "Base and Target must both be curves or both single surfaces", nullptr;
        const SurfaceFlow flow(*bs, int(N("BaseCorner")), *ts, int(N("TargetCorner")), B("Constrain"), bf, tf);
        return deformed(input, flow.morph(), deformTol, why);
    }
    case ModKind::Shell: {
        const double t = N("Thickness") * (m.maskField ? maskAtCentre(*m.maskField, input) : 1.0);  // card 62D
        if (std::abs(t) <= tol) {
            if (m.maskField) return dup(input);  // masked out: not thickened
            return why = "Thickness must not be zero", nullptr;
        }
        if (const auto* mesh = ON_Mesh::Cast(&input)) {
            MeshOffsetResult r = offsetMesh(*mesh, t, true, false);
            if (r.meshes.empty()) return why = "the mesh could not be offset", nullptr;
            return std::make_unique<ON_Mesh>(r.meshes.front());
        }
        if (const auto* sd = ON_SubD::Cast(&input)) {
            std::string w;
            auto r = subdOffsetTrue(*sd, t, true, nullptr, &w);
            if (!r) return why = w.empty() ? "the SubD could not be thickened" : w, nullptr;
            return r;
        }
        auto b = asBrep(input);
        if (!b) return why = "Shell works on surfaces, polysurfaces, meshes and SubD", nullptr;
        if (b->m_F.Count() == 1) {
            auto r = offsetSolid(*b, std::min(0.0, t), std::max(0.0, t), deformTol, why);  // coarse while dragging
            return r;
        }
        if (!b->IsSolid()) return why = "an open polysurface cannot be shelled (only a single surface or a closed polysurface)", nullptr;
        std::vector<int> open;
        if (!m.param("Open")->text.empty()) {
            open = partsByName(*b, s, m.param("Open")->text, true, tol, why);
            if (open.empty()) return nullptr;
        }
        MoveFacesResult r = shellSolid(*b, open, std::abs(t), tol);
        if (!r.brep) return why = r.why.empty() ? "could not be shelled" : r.why, nullptr;
        return std::move(r.brep);
    }
    case ModKind::Mirror: {
        const int axis = int(N("Axis"));
        ON_3dVector n = axis >= 0 && axis <= 2 ? worldAxis(axis) : V("Normal");
        if (!n.Unitize()) return why = "the mirror plane's normal is zero", nullptr;
        ON_Xform xf;
        xf.Mirror(P("Origin"), n);
        std::vector<ON_Xform> xfs;
        if (B("Keep")) xfs.push_back(ON_Xform::IdentityTransformation);
        xfs.push_back(xf);
        return copiesOf(input, xfs, tol, why);
    }
    case ModKind::Repeat: {
        const int count = std::max(1, int(N("Count")));
        const int axis = int(N("Axis"));
        ON_3dVector d = axis >= 0 && axis <= 2 ? worldAxis(axis) : V("Direction");
        if (!d.Unitize()) return why = "the direction is zero", nullptr;
        std::vector<ON_Xform> xfs;
        for (int k = 0; k < count; ++k) xfs.push_back(ON_Xform::TranslationTransformation(d * (N("Spacing") * k)));
        return copiesOf(input, xfs, tol, why);
    }
    case ModKind::RadialRepeat: {
        const int count = std::max(1, int(N("Count")));
        const double fill = N("Angle");
        if (count > 1 && std::abs(fill) < 1e-9) return why = "the angle must not be zero", nullptr;
        // As ArrayPolar: a full turn does not repeat the first copy.
        const double step = count < 2 ? 0 : std::abs(std::abs(fill) - 360) < 1e-9 ? fill / count : fill / (count - 1);
        ON_3dVector axis = V("Normal");
        if (!axis.Unitize()) return why = "the axis is zero", nullptr;
        std::vector<ON_Xform> xfs;
        for (int k = 0; k < count; ++k) {
            ON_Xform r;
            r.Rotation(k * step * ON_PI / 180.0, axis, P("Center"));
            xfs.push_back(r);
        }
        return copiesOf(input, xfs, tol, why);
    }
    case ModKind::RepeatAlongCurve: {
        const ON_Curve* path = ON_Curve::Cast(m.param("Path")->geometry.get());
        if (!path) return why = "give the Path (a curve: Path=#id)", nullptr;
        const double length = arcLength(*path, path->Domain().Min(), path->Domain().Max());
        if (!(length > tol)) return why = "the path has no length", nullptr;
        const std::vector<double> at = arrayStations(length, path->IsClosed(), int(N("Count")), N("Distance"));
        if (at.empty()) return why = "fewer than two copies would fit", nullptr;
        const std::string o = lower(m.param("Orient")->text);
        const ArrayOrient orient = o == "roadlike" ? ArrayOrient::Roadlike : o == "none" ? ArrayOrient::None : ArrayOrient::Freeform;
        const std::vector<ON_Xform> xfs = arrayAlongCurve(*path, B("FromEnd"), at, orient, m.param("Plane")->plane);
        if (xfs.empty()) return why = "the path has no length", nullptr;
        return copiesOf(input, xfs, tol, why);
    }
    case ModKind::Smooth: {
        if (const auto* sd = ON_SubD::Cast(&input)) {
            SubDNet net = subdNet(*sd);
            std::vector<int> seeds(net.pts.size());
            for (size_t i = 0; i < seeds.size(); ++i) seeds[i] = int(i);
            RelaxOptions r;
            r.strength = std::clamp(N("Factor"), 0.0, 1.0);
            r.iterations = std::max(1, int(N("Steps")));
            r.rings = 0;
            r.preserveBoundary = B("FixBoundaries");
            r.tangential = false;
            relaxNet(net, seeds, r);
            auto out = subdOfNet(net, sd, &why);
            return out;
        }
        SmoothSettings st;
        st.factor = std::clamp(N("Factor"), 0.0, 1.0);
        st.steps = std::max(1, int(N("Steps")));
        st.fixBoundaries = B("FixBoundaries");
        auto out = smoothed(input, {}, st, ON_Plane::World_xy, tol);
        if (!out) why = "this object has no control points to smooth";
        return out;
    }
    case ModKind::Fillet:
    case ModKind::Chamfer: {
        auto b = asBrep(input);
        if (!b) return why = "Fillet and Chamfer work on polysurfaces", nullptr;
        const std::string list = m.param("Edges")->text;
        if (trim(list).empty()) return why = "give the Edges (names from list_edges: \"side.north|top\")", nullptr;
        std::vector<int> edges = partsByName(*b, s, list, false, tol, why);
        if (edges.empty()) return nullptr;
        if (m.maskField) {  // card 62D: only the edges the mask is on
            edges = maskedEdges(*m.maskField, *b, edges);
            if (edges.empty()) return dup(input);
        }
        const double size = N(m.kind == ModKind::Fillet ? "Radius" : "Distance");
        if (!(size > tol)) return why = "the size must be above zero", nullptr;
        EdgeRoundResult r = roundEdges(*b, edges, size, m.kind == ModKind::Chamfer, tol);
        if (!r.brep) {
            // Card 75F (F07): when OCCT tried first and failed too, say so beside our own reason.
            why = !r.why.empty() ? r.why.front() : !r.fallback.empty() ? r.fallback : "the edges could not be done";
            if (!r.why.empty() && !r.fallback.empty()) why += " (" + r.fallback + ")";
            return nullptr;
        }
        return std::move(r.brep);
    }
    case ModKind::Boolean: {  // card DCUT (core/DrawCut.h)
        const ModParam* shape = m.param("Shape");
        if (!shape || !shape->geometry) return why = "no cutter shape (Cutter=#id)", nullptr;
        const ModParam* keep = m.param("Keep");
        const ModParam* keepNear = m.param("KeepNear");
        const ON_3dPoint* near = keep && keep->flag && keepNear ? &keepNear->point : nullptr;  // card MTOOLS
        return applyCutterBoolean(input, *shape->geometry, m.param("Op")->text, V("Move"), N("Rim"),
                                  cutSideNamed(m.param("RimSide")->text).value_or(CutSide::None), V("Up"), tol, why,
                                  m.param("RimKind") && m.param("RimKind")->text == "Chamfer", near);
    }
    case ModKind::SdfRegion: {  // card 54B (core/SdfRegion.h)
        const ModParam* shape = m.param("Shape");
        if (!shape || !shape->geometry) return why = "no SDF part (Part=#id)", nullptr;
        const auto part = sdfOf(*shape->geometry);
        if (!part) return why = "the part is not an SDF object", nullptr;
        SdfRegionSettings rs;
        rs.mode = m.param("Mode")->text;
        rs.op = sdfOpNamed(m.param("Op")->text).value_or(SdfOp::Union);
        rs.blend = N("Blend");
        rs.maxDepth = N("MaxDepth");
        rs.resolution = int(N("Resolution"));
        if (!fine) rs.resolution = std::max(8, rs.resolution / 2);
        rs.tolerance = tol;
        SdfRegionResult rr = sdfRegionApply(input, *part, m.enabled ? m.maskField.get() : nullptr, rs);
        if (!rr.geometry) return why = rr.why, nullptr;
        why = rr.text();  // kept as the layer's note (evaluateStack)
        return std::move(rr.geometry);
    }
    case ModKind::Conform: {  // card BASE-A (core/Conform.h)
        const ModParam* shape = m.param("Shape");
        if (!shape || !shape->geometry) return why = "no guide (Guide=#id: the base surface)", nullptr;
        const ModParam* boundP = m.param("Bound");
        const auto now = conformGuideOf(shape->geometry);
        const auto was = boundP && boundP->geometry ? conformGuideOf(boundP->geometry) : now;
        if (!now || !was) return why = "the guide has no surface to conform to (a SubD, mesh, surface or polysurface)", nullptr;
        ConformSettings cs;
        cs.alongDirection = lower(m.param("Method")->text) == "direction";
        cs.direction = V("Direction");
        cs.keepHeight = lower(m.param("Height")->text) == "keep";
        cs.relief = lower(m.param("Height")->text) == "relief";
        cs.offset = N("Offset");
        cs.amount = N("Amount");
        cs.reach = N("Reach");
        cs.falloff = N("Falloff");
        cs.limitSurface = B("KeepEdges");
        return conformGeometry(input, *was, *now, cs, fine ? tol : deformTol, why);
    }
    case ModKind::MorphBlend: {
        std::vector<std::pair<const ON_Geometry*, double>> targets;
        static const char* const slots[3][2] = {{"Target", "Weight"}, {"Target2", "Weight2"}, {"Target3", "Weight3"}};
        for (const auto& t : slots) {
            const ModParam* g = m.param(t[0]);
            const double w = m.number(t[1]);
            if (g && g->geometry && w != 0) targets.emplace_back(g->geometry.get(), w);
        }
        if (targets.empty()) return dup(input);  // weight 0 (or no target): this shape as it is
        return blendShapes(input, targets, why);
    }
    }
    return why = "unknown modifier", nullptr;
}

// ---- the stack ----------------------------------------------------------------------------------------------------------

namespace {

// 62B: `g` placed by `xf` (a solid mirrored comes out inside out: turned back).
std::shared_ptr<const ON_Geometry> placedBy(const std::shared_ptr<const ON_Geometry>& g, const ON_Xform& xf)
{
    if (!g || xf.IsIdentity()) return g;
    auto c = transformed(*g, xf);
    if (!c) return g;
    if (auto* b = ON_Brep::Cast(c.get()); b && xf.Determinant() < 0 && b->IsSolid() && b->SolidOrientation() != 1) b->Flip();
    return std::shared_ptr<const ON_Geometry>(std::move(c));
}

size_t sharedCount(const ModifierStack& s) { return std::min(s.shared, s.layers.size()); }

// The input of layer `i` (the base for the first); a placed stack's layer `shared` takes the shared part's result placed.
std::shared_ptr<const ON_Geometry> inputOf(const ModifierStack& s, size_t i)
{
    const std::shared_ptr<const ON_Geometry> in = i == 0 ? s.base : s.cache[i - 1].geometry;
    if (!s.placed() || i != sharedCount(s)) return in;
    ModifierStack::Placed& p = s.placedCache;
    if (p.from != in || !p.geometry || !(p.xf == s.placement)) {
        p.from = in;
        p.xf = s.placement;
        p.geometry = placedBy(in, s.placement);
    }
    return p.geometry;
}

}  // namespace

std::shared_ptr<const ON_Geometry> shownBase(const ModifierStack& s) { return s.placed() ? placedBy(s.base, s.placement) : s.base; }

StackResult evaluateStack(const ModifierStack& s, double tol, bool fine)
{
    StackResult r;
    if (!s.base) return r;
    s.cache.resize(s.layers.size());
    // The first layer to work out: one with no result, or a coarse one when fine is asked.
    size_t from = s.layers.size();
    for (size_t i = 0; i < s.layers.size(); ++i)
        if (!s.cache[i].geometry || (fine && !s.cache[i].fine)) {
            from = i;
            break;
        }
    for (size_t i = from; i < s.layers.size(); ++i) {
        const std::shared_ptr<const ON_Geometry> in = inputOf(s, i);
        ModifierStack::Cached c;
        c.fine = fine;
        if (!s.layers[i].enabled) {
            c.geometry = in;
        } else {
            std::string why;
            auto g = applyModifier(s.layers[i], *in, s, tol, fine, why);
            if (g && s.layers[i].maskField && maskBlendsResult(s.layers[i].kind))  // card 62D: each point part of the way
                if (auto blended = maskBlended(*s.layers[i].maskField, *in, *g, tol)) g = std::move(blended);
            if (g && g->IsValid()) {
                c.geometry = std::shared_ptr<const ON_Geometry>(std::move(g));
                if (s.layers[i].kind == ModKind::SdfRegion) c.note = why;  // card 54B
            } else {
                c.geometry = in;
                c.problem = why.empty() ? "the result is not valid" : why;
            }
            ++r.computed;
        }
        s.cache[i] = std::move(c);
    }
    for (size_t i = 0; i < s.layers.size(); ++i)
        if (!s.cache[i].problem.empty())
            r.problems.push_back(s.layers[i].id + " " + modifierKindName(s.layers[i].kind) + ": " + s.cache[i].problem + "; passed on unchanged");
    r.geometry = s.placed() && sharedCount(s) == s.layers.size() ? inputOf(s, s.layers.size())
                 : s.layers.empty()                             ? s.base
                                                                : s.cache.back().geometry;
    return r;
}

namespace {

// 62B: how many of `after`'s first layers are shared, given which were shared in `before` (the same object's stack before
// the change; layers are known by their ids). A shared layer taken off is taken off every sharer; one moved among the
// shared ones stays shared. False with `why` when another layer would sit among the shared ones (added or moved there).
bool sharedAfter(const ModifierStack& before, const ModifierStack& after, size_t& n, std::string* why)
{
    const size_t was = sharedCount(before);
    auto wasShared = [&](const std::string& id) {
        for (size_t i = 0; i < was; ++i)
            if (before.layers[i].id == id) return true;
        return false;
    };
    size_t last = 0;
    for (size_t i = 0; i < after.layers.size(); ++i)
        if (wasShared(after.layers[i].id)) last = i + 1;
    for (size_t i = 0; i < last; ++i)
        if (!wasShared(after.layers[i].id))
            return fail(why, "layer " + after.layers[i].id + " cannot go among the layers this reference copy shares with others (the first " +
                                 std::to_string(was) + "): put it after them, or MakeUnique first");
    n = last;
    return true;
}

bool sharedPartChanged(const ModifierStack& a, const ModifierStack& b)
{
    if (a.base != b.base || a.baseNames != b.baseNames || sharedCount(a) != sharedCount(b)) return true;
    for (size_t i = 0; i < sharedCount(a); ++i)
        if (!(a.layers[i] == b.layers[i])) return true;
    return false;
}

// Another sharer's stack `t` given `src`'s base and shared layers (and their results, worked out once); its own layers and
// placement kept.
std::shared_ptr<ModifierStack> syncedStack(const ModifierStack& t, const ModifierStack& src)
{
    auto n = std::make_shared<ModifierStack>(t);
    const size_t ns = sharedCount(src);
    n->base = src.base;
    n->baseNames = src.baseNames;
    n->layers.assign(src.layers.begin(), src.layers.begin() + long(ns));
    n->layers.insert(n->layers.end(), t.layers.begin() + long(sharedCount(t)), t.layers.end());
    n->shared = ns;
    n->cache.assign(n->layers.size(), {});
    for (size_t i = 0; i < ns && i < src.cache.size(); ++i) n->cache[i] = src.cache[i];
    n->placedCache = {};
    n->nextId = std::max(t.nextId, src.nextId);
    return n;
}

void transformLayer(Modifier& m, const ON_Xform& xf, double scale);

std::string newShareKey()
{
    ON_UUID u = ON_nil_uuid;
    ON_CreateUuid(u);
    char buf[64] = {};
    ON_UuidToString(u, buf);
    return buf;
}

}  // namespace

bool applyStack(Document& doc, ObjectId id, std::shared_ptr<const ModifierStack> s, std::string* why, std::vector<std::string>* problems)
{
    const Object* o = doc.find(id);
    if (!o) return fail(why, "no object " + std::to_string(id));
    if (!s) return doc.setObjectModifiers(id, nullptr, nullptr);
    const std::shared_ptr<const ModifierStack> before = o->modifiers;
    if (before && !before->shareKey.empty() && s->shareKey == before->shareKey) {  // 62B: still a reference copy
        size_t n = 0;
        if (!sharedAfter(*before, *s, n, why)) return false;
        if (n != s->shared) {
            auto c = std::make_shared<ModifierStack>(*s);
            c->shared = n;
            s = c;
        }
    }
    StackResult r = evaluateStack(*s, doc.absoluteTolerance(), true);
    if (!r.geometry) return fail(why, "the stack has no base");
    if (problems) *problems = r.problems;
    const bool ok = doc.setObjectModifiers(id, s, s->editingBase ? shownBase(*s) : r.geometry);
    if (ok) syncSharers(doc, id, before.get());  // 62B: a change to the shared part made on every sharer
    return ok;
}

bool showLive(Document& doc, ObjectId id, const ModifierStack& s)
{
    if (s.editingBase) return false;
    StackResult r = evaluateStack(s, doc.absoluteTolerance(), false);
    if (!r.geometry) return false;
    return doc.swapGeometry(id, r.geometry);
}

bool collapseStack(Document& doc, ObjectId id, int upTo, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o || !o->modifiers) return fail(why, "object " + std::to_string(id) + " has no modifiers");
    const ModifierStack& s = *o->modifiers;
    if (upTo < 0 || upTo >= int(s.layers.size()) - 1) {
        StackResult r = evaluateStack(s, doc.absoluteTolerance(), true);
        if (!r.geometry) return fail(why, "the stack has no base");
        return doc.setObjectModifiers(id, nullptr, r.geometry);
    }
    evaluateStack(s, doc.absoluteTolerance(), true);
    auto n = std::make_shared<ModifierStack>(s);
    n->base = s.cache[size_t(upTo)].geometry;
    if (s.placed() && size_t(upTo) >= sharedCount(s)) {
        // 62B: a placed layer baked: the new base is in the model's frame, the object on its own (it shares no more).
        n->shareKey.clear();
        n->placement = ON_Xform::IdentityTransformation;
        n->shared = 0;
    } else if (s.placed()) {
        n->shared = sharedCount(s) - size_t(upTo) - 1;  // the shared layers baked into the shared base (every sharer's)
    }
    n->placedCache = {};
    n->baseNames = partNamesFor(*n->base, nullptr, "CollapseModifiers", doc.absoluteTolerance());
    n->layers.erase(n->layers.begin(), n->layers.begin() + upTo + 1);
    n->cache.erase(n->cache.begin(), n->cache.begin() + upTo + 1);
    return applyStack(doc, id, n, why);
}

bool setEditingBase(Document& doc, ObjectId id, bool on, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o || !o->modifiers) return fail(why, "object " + std::to_string(id) + " has no modifiers");
    if (o->modifiers->editingBase == on) return true;
    auto n = std::make_shared<ModifierStack>(*o->modifiers);
    n->editingBase = on;
    return applyStack(doc, id, n, why);
}

namespace {

void transformParam(ModParam& p, const ON_Xform& xf, double scale, bool length)
{
    switch (p.type) {
    case T::Point: p.point = xf * p.point; break;
    case T::Vector: {
        ON_3dVector v = xf * p.vector;
        if (v.Length() > 1e-12) p.vector = v;
        break;
    }
    case T::Points:
        for (ON_3dPoint& q : p.points) q = xf * q;
        break;
    case T::Geometry:
        if (p.geometry)
            if (auto g = transformed(*p.geometry, xf)) p.geometry = std::shared_ptr<const ON_Geometry>(std::move(g));
        break;
    case T::Plane: {
        ON_Plane pl = p.plane;
        if (pl.Transform(xf)) p.plane = pl;
        break;
    }
    case T::Number:
        if (length) p.number *= scale;
        break;
    default: break;
    }
}

std::vector<ObjectId>& baked()
{
    static std::vector<ObjectId> b;
    return b;
}

}  // namespace

namespace {

void transformLayer(Modifier& m, const ON_Xform& xf, double scale)
{
    for (ModParam& p : m.params) {
        // Card BASE-A: a Conform layer's guide stays where it is in the model (the detail moved is put on it again there).
        if (m.kind == ModKind::Conform && (p.name == "Shape" || p.name == "Bound")) continue;
        bool length = false;
        for (const ModParamSpec& spec : modifierKind(m.kind).params)
            if (spec.name == p.name) length = spec.length;
        transformParam(p, xf, scale, length);
    }
}

}  // namespace

std::shared_ptr<ModifierStack> transformedStack(const ModifierStack& s, const ON_Xform& xf)
{
    auto n = std::make_shared<ModifierStack>(s);
    const double det = xf.Determinant();
    const bool similar = xf.IsSimilarity() != 0;
    const double scale = similar ? std::cbrt(std::abs(det)) : 1.0;
    // 62B: a placed stack (a reference copy) keeps its base and shared layers where they are and moves its placement; its
    // own layers (after the shared ones) go with the object.
    const size_t from = s.placed() ? sharedCount(s) : 0;
    if (s.placed()) n->placement = xf * s.placement;
    else if (s.base)
        if (auto b = transformed(*s.base, xf)) n->base = std::shared_ptr<const ON_Geometry>(std::move(b));
    for (size_t i = from; i < n->layers.size(); ++i) transformLayer(n->layers[i], xf, scale);
    n->cache.resize(n->layers.size());
    // Card BASE-A: from the first Conform layer on, the results depend on where the object is on its guide: worked out again.
    size_t conformAt = n->layers.size();
    for (size_t i = from; i < n->layers.size() && conformAt == n->layers.size(); ++i)
        if (n->layers[i].kind == ModKind::Conform && n->layers[i].enabled) conformAt = i;
    for (size_t i = from; i < n->cache.size(); ++i) {
        auto& c = n->cache[i];
        if (!similar || !c.geometry || i >= conformAt) {
            c = {};
            continue;
        }
        if (auto g = transformed(*c.geometry, xf)) c.geometry = std::shared_ptr<const ON_Geometry>(std::move(g));
        else c = {};
    }
    if (s.placed()) {
        ModifierStack::Placed& p = n->placedCache;
        if (similar && p.geometry && p.xf == s.placement) {
            p.geometry = placedBy(p.geometry, xf);
            p.xf = n->placement;
        } else {
            p = {};
        }
    }
    return n;
}

bool stackFollowsGuide(const ModifierStack& s)
{
    for (const Modifier& m : s.layers)
        if (m.kind == ModKind::Conform && m.enabled) return true;
    return false;
}

std::shared_ptr<const ModifierStack> stackAfterReplace(const ModifierStack& s, const ON_Geometry& incoming, const ON_Xform* xf, double tol)
{
    if (!xf && !s.editingBase) return nullptr;  // an edit of the result: baked
    if (!xf) {
        // The base edited: the stack is worked out on it again when editing ends. A reference copy shows its base placed:
        // the edit goes back to the shared frame (and on to every sharer, syncSharers).
        auto n = std::make_shared<ModifierStack>(s);
        std::shared_ptr<const ON_Geometry> b(dup(incoming));
        if (s.placed()) {
            ON_Xform back = s.placement;
            if (back.Invert()) b = placedBy(b, back);
        }
        n->base = b;
        if (n->baseNames && n->base) n->baseNames = partNamesFor(*n->base, n->baseNames, std::string(), tol);
        n->cache.assign(n->layers.size(), {});
        n->placedCache = {};
        return n;
    }
    // A move, turn, mirror or scale of the whole: the base, the layers' points, directions and curves go with it (a
    // reference copy: its placement and its own layers).
    auto n = transformedStack(s, *xf);
    if (s.editingBase && !s.placed()) n->base = std::shared_ptr<const ON_Geometry>(dup(incoming));
    return n;
}

void noteBakedByEdit(ObjectId id) { baked().push_back(id); }

std::vector<ObjectId> takeBakedByEdit()
{
    std::vector<ObjectId> out;
    out.swap(baked());
    return out;
}

std::shared_ptr<const ON_Geometry> fileGeometry(const Object& o, double tol)
{
    if (!o.modifiers || !o.modifiers->editingBase) return o.geometry;
    StackResult r = evaluateStack(*o.modifiers, tol, true);
    return r.geometry ? r.geometry : o.geometry;
}

// ---- card 62B: reference copies ---------------------------------------------------------------------------------------

std::vector<ObjectId> sharersOf(const Document& doc, ObjectId id)
{
    std::vector<ObjectId> out;
    const Object* o = doc.find(id);
    if (!o || !o->modifiers || o->modifiers->shareKey.empty()) return out;
    for (const Object& x : doc.objects())
        if (x.id != id && x.modifiers && x.modifiers->shareKey == o->modifiers->shareKey) out.push_back(x.id);
    return out;
}

void syncSharers(Document& doc, ObjectId id, const ModifierStack* before)
{
    static bool busy = false;  // the sharers' own changes made here are not passed on again
    if (busy || !before || before->shareKey.empty()) return;
    const Object* o = doc.find(id);
    if (!o || !o->modifiers || o->modifiers->shareKey != before->shareKey) return;  // baked, or made unique: the others stay
    const std::shared_ptr<const ModifierStack> src = o->modifiers;
    if (!sharedPartChanged(*before, *src)) return;
    const double tol = doc.absoluteTolerance();
    evaluateStack(*src, tol, true);  // the shared layers worked out once; the sharers take their results
    busy = true;
    for (ObjectId other : sharersOf(doc, id)) {
        const Object* x = doc.find(other);
        auto n = syncedStack(*x->modifiers, *src);
        const StackResult r = evaluateStack(*n, tol, true);
        if (r.geometry) doc.setObjectModifiers(other, n, n->editingBase ? shownBase(*n) : r.geometry);
    }
    busy = false;
}

std::shared_ptr<ModifierStack> uniqueStack(const ModifierStack& s)
{
    auto n = std::make_shared<ModifierStack>(s);
    n->shareKey.clear();
    if (s.placement.IsIdentity()) {
        n->shared = 0;
        n->placedCache = {};
        return n;
    }
    // A placement that is not a similarity (a non-uniform scale) does not commute with the shared layers: kept, so the
    // shape stays as it is.
    if (!s.placement.IsSimilarity()) return n;
    const ON_Xform& P = s.placement;
    const double scale = std::cbrt(std::abs(P.Determinant()));
    n->base = placedBy(s.base, P);
    for (size_t i = 0; i < sharedCount(s); ++i) {
        transformLayer(n->layers[i], P, scale);
        if (i < n->cache.size() && n->cache[i].geometry) n->cache[i].geometry = placedBy(n->cache[i].geometry, P);
    }
    n->placement = ON_Xform::IdentityTransformation;
    n->shared = 0;
    n->placedCache = {};
    return n;
}

bool carryStack(Document& doc, ObjectId from, ObjectId to, const ON_Xform& xf, bool reference, std::string* why)
{
    const Object* f = doc.find(from);
    if (!f || !doc.find(to)) return fail(why, "no object " + std::to_string(f ? to : from));
    if (!reference) {
        if (!f->modifiers) return true;  // a plain copy of a plain object
        auto c = transformedStack(*uniqueStack(*f->modifiers), xf);
        c->editingBase = false;
        return applyStack(doc, to, c, why);
    }
    std::shared_ptr<const ModifierStack> fs = f->modifiers;
    if (!fs || fs->shareKey.empty()) {
        // The original joins a new share group: everything it has is shared (a stack placed by MakeUnique keeps its own
        // layers after the placement as its own).
        auto k = fs ? std::make_shared<ModifierStack>(*fs) : stackOf(doc, *f);
        if (!k->placed()) k->shared = k->layers.size();
        k->shareKey = newShareKey();
        doc.setObjectModifiers(from, k, nullptr);  // its shape does not change
        fs = k;
    }
    auto c = transformedStack(*fs, xf);
    c->editingBase = false;
    return applyStack(doc, to, c, why);
}

ObjectId addReferenceCopy(Document& doc, ObjectId from, const ON_Xform& xf, std::string* why)
{
    const Object* f = doc.find(from);
    if (!f || !f->geometry) {
        fail(why, "no object " + std::to_string(from));
        return 0;
    }
    const auto shape = placedBy(fileGeometry(*f, doc.absoluteTolerance()), xf);
    const ON_Plane frame = transformedFrame(f->frame, xf);
    const int layer = f->layer, linetype = f->linetype;
    const std::string name = f->name;
    const ON_Color color = f->color;
    const ObjectId c = doc.add(*shape, layer, &frame);
    if (!c) {
        fail(why, "the copy could not be added");
        return 0;
    }
    doc.copyAttributes(c, linetype, name, color);
    if (!carryStack(doc, from, c, xf, true, why)) {
        doc.remove(c);
        return 0;
    }
    return c;
}

bool makeUnique(Document& doc, ObjectId id, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o || !o->modifiers || o->modifiers->shareKey.empty()) return fail(why, "object " + std::to_string(id) + " is no reference copy");
    return applyStack(doc, id, uniqueStack(*o->modifiers), why);
}

std::string sharingText(const Document& doc, const Object& o)
{
    const std::vector<ObjectId> others = sharersOf(doc, o.id);
    if (others.empty()) return {};
    const size_t n = sharedCount(*o.modifiers);
    std::string t = "shares base";
    if (n == 1) t += " and first layer";
    else if (n > 1) t += " and first " + std::to_string(n) + " layers";
    t += others.size() == 1 ? " with object " : " with objects ";
    for (size_t i = 0; i < others.size(); ++i) t += (i ? ", " : "") + std::to_string(others[i]);
    return t;
}

// ---- the file -----------------------------------------------------------------------------------------------------------

namespace {

bool writeText(ON_BinaryArchive& a, const std::string& s) { return a.WriteString(ON_String(s.c_str())); }
bool readText(ON_BinaryArchive& a, std::string& out)
{
    ON_String s;
    if (!a.ReadString(s)) return false;
    out = s.Array() ? s.Array() : "";
    return true;
}
bool writeGeometry(ON_BinaryArchive& a, const ON_Geometry* g)
{
    if (!a.WriteBool(g != nullptr)) return false;
    return !g || a.WriteObject(g);
}
bool readGeometry(ON_BinaryArchive& a, std::shared_ptr<const ON_Geometry>& out)
{
    bool has = false;
    if (!a.ReadBool(&has)) return false;
    if (!has) return true;
    ON_Object* obj = nullptr;
    if (!a.ReadObject(&obj) || !obj) return false;
    ON_Geometry* g = ON_Geometry::Cast(obj);
    if (!g) {
        delete obj;
        return false;
    }
    out.reset(g);
    return true;
}

}  // namespace

bool writeModifierStack(ON_BinaryArchive& a, const ModifierStack& s)
{
    if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 2)) return false;
    bool ok = writeGeometry(a, s.base.get()) && a.WriteInt(s.nextId) && a.WriteInt(int(s.layers.size()));
    for (const Modifier& m : s.layers) {
        ok = ok && writeText(a, m.id) && writeText(a, modifierKindName(m.kind)) && a.WriteBool(m.enabled) && a.WriteInt(int(m.params.size()));
        for (const ModParam& p : m.params) {
            ok = ok && writeText(a, p.name) && a.WriteInt(int(p.type));
            switch (p.type) {
            case T::Number:
            case T::Integer: ok = ok && a.WriteDouble(p.number); break;
            case T::Bool: ok = ok && a.WriteBool(p.flag); break;
            case T::Point: ok = ok && a.WritePoint(p.point); break;
            case T::Vector: ok = ok && a.WriteVector(p.vector); break;
            case T::Text: ok = ok && writeText(a, p.text); break;
            case T::Points:
                ok = ok && a.WriteInt(int(p.points.size()));
                for (const ON_3dPoint& q : p.points) ok = ok && a.WritePoint(q);
                break;
            case T::Geometry: ok = ok && writeGeometry(a, p.geometry.get()); break;
            case T::Plane: ok = ok && a.WritePlane(p.plane); break;
            }
        }
    }
    // The base's faces' names (Fillet and Chamfer find their edges by them).
    ok = ok && a.WriteBool(bool(s.baseNames));
    if (s.baseNames) {
        ok = ok && a.WriteInt(int(s.baseNames->faces.size()));
        for (const FaceName& f : s.baseNames->faces) ok = ok && writeText(a, f.alias) && writeText(a, f.full);
        ok = ok && a.WriteInt(s.baseNames->holes) && a.WriteInt(s.baseNames->fillets) && a.WriteInt(s.baseNames->chamfers);
    }
    // 1.1 (card 62B): the share group, how many layers are shared, the placement. A 1.0 reader stops before it (the chunk's
    // end skips it); a 1.0 file has none (no reference copy). Every sharer keeps its own base and shared layers in the file,
    // so any of them opens alone and deleting one leaves the others whole.
    ok = ok && writeText(a, s.shareKey) && a.WriteInt(int(s.shared)) && a.WriteXform(s.placement);
    // 1.2 (card 62D): each layer's mask, the field object's uuid and the field as last taken (1.1 readers stop before it).
    for (const Modifier& m : s.layers) {
        ok = ok && a.WriteUuid(m.mask) && a.WriteBool(bool(m.maskField));
        if (m.maskField) ok = ok && writeField(a, *m.maskField);
    }
    return a.EndWrite3dmChunk() && ok;
}

std::shared_ptr<ModifierStack> readModifierStack(ON_BinaryArchive& a)
{
    int major = 0, minor = 0;
    if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return nullptr;
    auto s = std::make_shared<ModifierStack>();
    bool ok = major == 1;
    int count = 0;
    ok = ok && readGeometry(a, s->base) && a.ReadInt(&s->nextId) && a.ReadInt(&count) && count >= 0 && count < 10000;
    std::vector<int> kinds;  // card 62D
    for (int i = 0; ok && i < count; ++i) {
        Modifier m;
        std::string kind;
        int np = 0;
        ok = readText(a, m.id) && readText(a, kind) && a.ReadBool(&m.enabled) && a.ReadInt(&np) && np >= 0 && np < 1000;
        const auto k = ok ? modifierKindNamed(kind) : std::nullopt;
        if (k) m.kind = *k;
        for (int j = 0; ok && j < np; ++j) {
            ModParam p;
            int type = 0;
            ok = readText(a, p.name) && a.ReadInt(&type) && type >= 0 && type <= int(T::Plane);
            p.type = ModParamType(type);
            if (!ok) break;
            switch (p.type) {
            case T::Number:
            case T::Integer: ok = a.ReadDouble(&p.number); break;
            case T::Bool: ok = a.ReadBool(&p.flag); break;
            case T::Point: ok = a.ReadPoint(p.point); break;
            case T::Vector: ok = a.ReadVector(p.vector); break;
            case T::Text: ok = readText(a, p.text); break;
            case T::Points: {
                int n = 0;
                ok = a.ReadInt(&n) && n >= 0 && n < 100000;
                for (int q = 0; ok && q < n; ++q) {
                    ON_3dPoint pt;
                    ok = a.ReadPoint(pt);
                    p.points.push_back(pt);
                }
                break;
            }
            case T::Geometry: ok = readGeometry(a, p.geometry); break;
            case T::Plane: ok = a.ReadPlane(p.plane); break;
            }
            m.params.push_back(std::move(p));
        }
        kinds.push_back(ok && k ? int(s->layers.size()) : -1);  // card 62D: where each layer written went
        if (ok && k) s->layers.push_back(std::move(m));  // a kind this version does not know is dropped
    }
    bool hasNames = false;
    ok = ok && a.ReadBool(&hasNames);
    if (ok && hasNames) {
        auto pn = std::make_shared<PartNames>();
        int n = 0;
        ok = a.ReadInt(&n) && n >= 0 && n < 1000000;
        for (int i = 0; ok && i < n; ++i) {
            FaceName f;
            ok = readText(a, f.alias) && readText(a, f.full);
            pn->faces.push_back(std::move(f));
        }
        ok = ok && a.ReadInt(&pn->holes) && a.ReadInt(&pn->fillets) && a.ReadInt(&pn->chamfers);
        if (ok) s->baseNames = pn;
    }
    if (ok && minor >= 1) {  // card 62B
        int shared = 0;
        ok = readText(a, s->shareKey) && a.ReadInt(&shared) && shared >= 0 && a.ReadXform(s->placement);
        s->shared = size_t(std::max(shared, 0));
    }
    // Card 62D (1.2): the masks, one per layer as written (a layer of a kind this version does not know was dropped
    // above: its mask is read and left out).
    for (int i = 0; ok && minor >= 2 && i < int(kinds.size()); ++i) {
        ON_UUID mask = ON_nil_uuid;
        bool has = false;
        ok = a.ReadUuid(mask) && a.ReadBool(&has);
        std::shared_ptr<const FieldDef> f;
        if (ok && has) {
            f = readField(a);
            ok = f != nullptr;
        }
        if (ok && kinds[size_t(i)] >= 0) {
            Modifier& m = s->layers[size_t(kinds[size_t(i)])];
            m.mask = mask;
            m.maskField = f;
        }
    }
    if (!a.EndRead3dmChunk()) ok = false;
    if (!ok || !s->base) return nullptr;
    s->cache.resize(s->layers.size());
    return s;
}

// ---- words and Info -----------------------------------------------------------------------------------------------------

std::string paramText(const ModParam& p)
{
    switch (p.type) {
    case T::Number: return num(p.number);
    case T::Integer: return std::to_string(int(std::lround(p.number)));
    case T::Bool: return p.flag ? "Yes" : "No";
    case T::Point: return pointText(p.point);
    case T::Vector: return pointText(ON_3dPoint(p.vector));
    case T::Text: return p.text;
    case T::Points: return std::to_string(p.points.size()) + " points";
    case T::Geometry: {
        if (!p.geometry) return "(none)";
        if (const auto* c = ON_Curve::Cast(p.geometry.get())) return "curve, " + num(arcLength(*c, c->Domain().Min(), c->Domain().Max())) + " long";
        // Card 62F (scoring): say what the kept shape is (a MorphBlend target was read as "surface" on a SubD).
        if (ON_SubD::Cast(p.geometry.get())) return "a kept SubD";
        if (ON_Mesh::Cast(p.geometry.get())) return "a kept mesh";
        if (const auto* b = ON_Brep::Cast(p.geometry.get())) return b->m_F.Count() == 1 ? "a kept surface" : "a kept polysurface";
        return "a kept shape";
    }
    case T::Plane: return "origin " + pointText(p.plane.origin) + ", normal " + pointText(ON_3dPoint(p.plane.zaxis));
    }
    return {};
}

namespace {

Info paramInfo(const ModParam& p)
{
    switch (p.type) {
    case T::Number: return Info::of(p.number);
    case T::Integer: return Info::of(int(std::lround(p.number)));
    case T::Bool: return Info::of(p.flag);
    case T::Point: return Info::of(p.point);
    case T::Vector: return Info::of(p.vector);
    case T::Text: return Info::of(p.text);
    case T::Points: {
        std::vector<Info> pts;
        for (const ON_3dPoint& q : p.points) pts.push_back(Info::of(q));
        return Info::listOf(std::move(pts));
    }
    case T::Geometry:
    case T::Plane: return Info::of(paramText(p));
    }
    return Info();
}

std::string kindWord(const ON_Geometry* g)
{
    if (!g) return "none";
    if (ON_Curve::Cast(g)) return "curve";
    if (const auto* b = ON_Brep::Cast(g)) return b->m_F.Count() == 1 ? "surface" : b->IsSolid() ? "closed polysurface" : "polysurface";
    if (ON_Extrusion::Cast(g)) return "extrusion";
    if (ON_SubD::Cast(g)) return "SubD";
    if (ON_Mesh::Cast(g)) return "mesh";
    return "other";
}

}  // namespace

Info modifiersInfo(const Object& o, const Document* doc)
{
    Info r = Info::mapOf();
    if (!o.modifiers) {
        r.set("layers", Info::listOf({}));
        r.set("how", Info::of("No modifiers. modifiers op=add id= type= params={...} adds one (op=types lists them)."));
        return r;
    }
    const ModifierStack& s = *o.modifiers;
    r.set("base", Info::of(kindWord(s.base.get())));
    r.set("editing_base", Info::of(s.editingBase));
    // Card 62B: a reference copy, the others that share its base and first layers.
    const std::vector<ObjectId> others = doc ? sharersOf(*doc, o.id) : std::vector<ObjectId>{};
    const size_t shared = s.shareKey.empty() ? 0 : sharedCount(s);
    if (!others.empty()) {
        r.set("sharing", Info::of(sharingText(*doc, o)));
        std::vector<Info> ids;
        for (ObjectId x : others) ids.push_back(Info::of(int(x)));
        r.set("shared_with", Info::listOf(std::move(ids)));
        r.set("shared_layers", Info::of(int(shared)));
        r.set("sharing_how", Info::of("A reference copy: a change to the base (op=edit_base) or to a shared layer is made on every object "
                                      "that shares it; layers after the shared ones are this object's own (op=add puts one there). "
                                      "MakeUnique (run_command) ends the sharing; SelReferences selects them all."));
    }
    std::vector<Info> layers;
    for (size_t i = 0; i < s.layers.size(); ++i) {
        const Modifier& m = s.layers[i];
        Info l = Info::mapOf();
        l.set("id", Info::of(m.id));
        l.set("index", Info::of(int(i)));
        l.set("type", Info::of(modifierKindName(m.kind)));
        l.set("on", Info::of(m.enabled));
        if (i < shared && !others.empty()) l.set("shared", Info::of(true));
        Info ps = Info::mapOf();
        for (const ModParam& p : m.params) ps.set(p.name, paramInfo(p));
        l.set("params", ps);
        if (i < s.cache.size() && !s.cache[i].problem.empty()) l.set("problem", Info::of(s.cache[i].problem));
        if (i < s.cache.size() && !s.cache[i].note.empty()) l.set("result", Info::of(s.cache[i].note));  // card 54B
        if (m.maskField) {  // card 62D
            l.set("mask", Info::of(maskText(m, doc)));
            if (doc)
                if (const Object* f = doc->findUuid(m.mask)) l.set("mask_field", Info::of(int(f->id)));
            l.set("mask_means", Info::of(modifierMaskMeaning(m.kind)));
        }
        if (!modifierKind(m.kind).done) l.set("note", Info::of("not done yet: passes its input on"));
        layers.push_back(std::move(l));
    }
    r.set("layers", Info::listOf(std::move(layers)));
    r.set("how", Info::of("Applied in order to the base, the first layer first. Change a value: modifiers op=set id= layer=<id> params={\"Degrees\": 60} "
                          "(the stack works out again from that layer); op=toggle, op=move to=, op=remove, op=collapse layer= (that layer and "
                          "those before it baked into the base; no layer: the whole stack baked). Edit the base: op=edit_base on=true, change it "
                          "with commands, op=edit_base on=false."));
    return r;
}

Info modifierKindsInfo()
{
    std::vector<Info> kinds;
    for (const ModKindSpec& k : modifierKinds()) {
        Info e = Info::mapOf();
        e.set("type", Info::of(k.name));
        e.set("about", Info::of(k.about));
        if (!k.done) e.set("done", Info::of(false));
        std::vector<Info> ps;
        for (const ModParamSpec& p : k.params) {
            Info q = Info::mapOf();
            q.set("name", Info::of(p.name));
            q.set("type", Info::of(modParamTypeName(p.type)));
            q.set("about", Info::of(p.about));
            if (p.min < p.max) q.set("range", Info::listOf({Info::of(p.min), Info::of(p.max)}));
            ps.push_back(std::move(q));
        }
        e.set("params", Info::listOf(std::move(ps)));
        kinds.push_back(std::move(e));
    }
    return Info::listOf(std::move(kinds));
}

// ---- card MOD-EDGES: a layer's edges (or faces) picked on the shape it works on ---------------------------------------

int modParamParts(ModKind k, const std::string& param)
{
    const std::string n = lower(trim(param));
    if ((k == ModKind::Fillet || k == ModKind::Chamfer) && n == "edges") return 1;
    if (k == ModKind::Shell && n == "open") return 2;
    return 0;
}

std::shared_ptr<const ON_Geometry> layerInput(const ModifierStack& s, size_t layer, double tol, bool shown)
{
    if (!s.base) return nullptr;
    layer = std::min(layer, s.layers.size());
    evaluateStack(s, tol, true);
    std::shared_ptr<const ON_Geometry> in = inputOf(s, layer);
    // 62B: a shared layer works in the shared frame; in the model it is where the placement puts it.
    if (shown && s.placed() && layer < sharedCount(s)) in = placedBy(in, s.placement);
    return in;
}

std::vector<std::string> layerPartNames(const ModifierStack& s, size_t layer, const std::vector<int>& parts, bool faces, double tol)
{
    std::vector<std::string> out;
    const auto in = layerInput(s, layer, tol, false);
    const auto b = in ? asBrep(*in) : nullptr;
    if (!b) return out;
    const auto names = partNamesFor(*b, s.baseNames, std::string(), tol);
    std::vector<std::pair<std::string, std::string>> named;  // (alias, full) by index
    if (names && faces)
        for (const FaceName& f : names->faces) named.emplace_back(f.alias, f.full);
    else if (names)
        for (const EdgeName& e : edgeNames(*b, *names)) named.emplace_back(e.alias, e.full);
    const int count = faces ? b->m_F.Count() : b->m_E.Count();
    for (int i : parts) {
        if (i < 0 || i >= count) continue;
        if (size_t(i) >= named.size() || named[size_t(i)].first.empty()) {
            out.push_back(std::to_string(i));  // no names (too many faces): the index
            continue;
        }
        // The short name when no other part is so called (partsByName takes the first match), else the long one.
        const std::string& alias = named[size_t(i)].first;
        bool unique = true;
        for (size_t k = 0; k < named.size() && unique; ++k)
            if (k != size_t(i) && lower(named[k].first) == lower(alias)) unique = false;
        out.push_back(unique || named[size_t(i)].second.empty() ? alias : named[size_t(i)].second);
    }
    return out;
}

std::vector<int> layerPartIndices(const ModifierStack& s, size_t layer, const std::string& list, bool faces, double tol, std::string& why)
{
    const auto in = layerInput(s, layer, tol, false);
    const auto b = in ? asBrep(*in) : nullptr;
    if (!b) return why = "the layer's input is no polysurface", std::vector<int>{};
    if (trim(list).empty()) return {};
    return partsByName(*b, s, list, faces, tol, why);
}

bool setLayerParts(Document& doc, ObjectId id, size_t layer, const std::string& param, const std::vector<int>& parts, std::string* why)
{
    const Object* o = doc.find(id);
    if (!o || !o->modifiers) return fail(why, "object " + std::to_string(id) + " has no modifiers");
    if (layer >= o->modifiers->layers.size()) return fail(why, "no layer " + std::to_string(layer));
    const int kind = modParamParts(o->modifiers->layers[layer].kind, param);
    if (!kind || !o->modifiers->layers[layer].param(param)) return fail(why, param + " names no edges or faces");
    std::string text;
    for (const std::string& n : layerPartNames(*o->modifiers, layer, parts, kind == 2, doc.absoluteTolerance())) text += (text.empty() ? "" : ",") + n;
    if (o->modifiers->layers[layer].param(param)->text == text) return true;  // unchanged
    auto s = editedCopy(*o->modifiers, layer);
    s->layers[layer].param(param)->text = text;
    return applyStack(doc, id, s, why);
}

std::string pickedEdgeNames(const Document& doc, const ModifierStack& s, ObjectId id)
{
    std::vector<int> mine;
    for (const auto& [obj, e] : doc.edgeParts())
        if (obj == id && std::find(mine.begin(), mine.end(), e) == mine.end()) mine.push_back(e);
    std::string text;
    if (mine.empty()) return text;
    for (const std::string& n : layerPartNames(s, s.layers.size(), mine, false, doc.absoluteTolerance())) text += (text.empty() ? "" : ",") + n;
    return text;
}

bool layerNeedsParts(const Modifier& m)
{
    if (m.kind != ModKind::Fillet && m.kind != ModKind::Chamfer) return false;
    const ModParam* p = m.param("Edges");
    return !p || trim(p->text).empty();
}

}  // namespace dn
