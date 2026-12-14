// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62E: cloners and effectors (core/Cloner.h).
#include "core/Cloner.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_map>

#include "core/Blocks.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/MeasureFields.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeValue.h"

namespace dn {

namespace {

using T = ModParamType;
namespace ms = nodes::measure;

constexpr long long kMostClones = 200000;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool fail(std::string* why, const std::string& msg)
{
    if (why) *why = msg;
    return false;
}

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", std::abs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }

std::optional<double> parseNumber(const std::string& t0)
{
    const std::string t = trim(t0);
    if (t.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<ON_3dPoint> parseTriple(const std::string& t0)
{
    std::string t = trim(t0);
    if (!t.empty() && (t.front() == '[' || t.front() == '(')) t = t.substr(1);
    if (!t.empty() && (t.back() == ']' || t.back() == ')')) t.pop_back();
    double v[3] = {0, 0, 0};
    int n = 0;
    size_t at = 0;
    while (n < 3 && at <= t.size()) {
        const size_t comma = t.find(',', at);
        const auto x = parseNumber(t.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
        if (!x) return std::nullopt;
        v[n++] = *x;
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    if (n < 2) return std::nullopt;
    return ON_3dPoint(v[0], v[1], v[2]);
}

std::optional<bool> parseBool(const std::string& t0)
{
    const std::string t = lower(trim(t0));
    if (t == "yes" || t == "true" || t == "on" || t == "1") return true;
    if (t == "no" || t == "false" || t == "off" || t == "0") return false;
    return std::nullopt;
}

// splitmix64: numbers from the seed and the clone's number, never from the order things run in (as card 44A).
inline std::uint64_t mix64(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
inline double unit(std::uint64_t seed, std::uint64_t i, std::uint64_t k)
{
    return double(mix64(mix64(mix64(seed) ^ i) + k) >> 11) * (1.0 / 9007199254740992.0);
}

constexpr unsigned M(ClonerMode m) { return 1u << unsigned(m); }
constexpr unsigned kAll = 0;

// ---- specs -------------------------------------------------------------------------------------------------------------------

const std::vector<ClonerParamSpec>& specs()
{
    using CM = ClonerMode;
    static const std::vector<ClonerParamSpec> s = {
        {"Count", T::Integer, "how many clones", "5", 1, 100, M(CM::Linear) | M(CM::Radial) | M(CM::Curve) | M(CM::Surface)},
        {"Spacing", T::Number, "the distance between neighbours", "10", 0, 100, M(CM::Linear)},
        {"Direction", T::Vector, "the direction the row goes", "1,0,0", 0, 0, M(CM::Linear)},
        {"Origin", T::Point, "the first clone (Linear, Grid, Honeycomb) or the centre (Radial)", "0,0,0", 0, 0,
         M(CM::Linear) | M(CM::Radial) | M(CM::Grid) | M(CM::Honeycomb)},
        {"CountX", T::Integer, "clones along x (Honeycomb: in a row)", "3", 1, 100, M(CM::Grid) | M(CM::Honeycomb)},
        {"CountY", T::Integer, "clones along y (Honeycomb: rows)", "3", 1, 100, M(CM::Grid) | M(CM::Honeycomb)},
        {"CountZ", T::Integer, "clones along z (Honeycomb: layers)", "1", 1, 100, M(CM::Grid) | M(CM::Honeycomb)},
        {"SpacingX", T::Number, "the step along x (Honeycomb: in a row)", "10", 0, 100, M(CM::Grid) | M(CM::Honeycomb)},
        {"SpacingY", T::Number, "the step along y (Honeycomb: between rows; 0 = SpacingX x 0.866, a true honeycomb)", "10", 0, 100,
         M(CM::Grid) | M(CM::Honeycomb)},
        {"SpacingZ", T::Number, "the step along z (Honeycomb: between layers)", "10", 0, 100, M(CM::Grid) | M(CM::Honeycomb)},
        {"Plane", T::Text, "Honeycomb: the plane of its rows, XY, XZ or YZ", "XY", 0, 0, M(CM::Honeycomb)},
        {"Radius", T::Number, "Radial: the circle's radius", "10", 0, 100, M(CM::Radial)},
        {"Angle", T::Number, "Radial: the angle swept, degrees (360: a full circle)", "360", 0, 360, M(CM::Radial)},
        {"Normal", T::Vector, "Radial: the circle's axis", "0,0,1", 0, 0, M(CM::Radial)},
        {"Curve", T::Geometry, "Curve: the curve (#id)", "None", 0, 0, M(CM::Curve)},
        {"Surface", T::Geometry, "Surface: the surface, polysurface, mesh or SubD (#id)", "None", 0, 0, M(CM::Surface)},
        {"MinSpacing", T::Number, "Surface: clones kept at least this far apart (0: none)", "0", 0, 100, M(CM::Surface)},
        {"Object", T::Geometry, "Object: the object (#id)", "None", 0, 0, M(CM::Object)},
        {"Where", T::Text, "Object: on its Points (vertices) or Faces (their middles)", "Points", 0, 0, M(CM::Object)},
        {"Align", T::Bool, "turn the clones with the layout (Radial: facing out; Curve: along it; Surface, Object: on the normal)", "Yes", 0, 0,
         M(CM::Radial) | M(CM::Curve) | M(CM::Surface) | M(CM::Object)},
        {"Variants", T::Text, "how sources are used: Turn (in turn), Random (by Seed), Field (VariantField's value) or First (all the first; effectors switch them)", "Turn", 0, 0, kAll},
        {"Seed", T::Integer, "the random seed (Variants=Random, Surface's scatter)", "1", 0, 1000, kAll},
        {"VariantField", T::Geometry, "Variants=Field: the field object (#id) whose value 0..1 picks the variant", "None", 0, 0, kAll},
    };
    return s;
}

const std::vector<ClonerParamSpec>& commonEffectorSpecs()
{
    static const std::vector<ClonerParamSpec> s = {
        {"Strength", T::Number, "how much of the effect (0..1)", "1", 0, 1},
        {"Mask", T::Geometry, "a field object (#id) scaling the effect where it is (None: everywhere)", "None"},
        {"Position", T::Vector, "a move at full value (Random: -1..1 of it on each axis)", "0,0,0"},
        {"Rotation", T::Vector, "a turn at full value, degrees about the clone's own x, y, z (Random: -1..1 of it)", "0,0,0"},
        {"ScaleFrom", T::Number, "the scale where the value is 0", "1", 0, 3},
        {"ScaleTo", T::Number, "the scale where the value is 1", "1", 0, 3},
        {"Variant", T::Integer, "switch to this variant (1-based) where value x amount reaches Threshold (0: leave)", "0", 0, 10},
        {"Hide", T::Bool, "hide the clones where value x amount reaches Threshold", "No"},
        {"Colour", T::Text, "a colour mixed in by value x amount (\"255,0,0\", \"#ff0000\", \"red\"; empty: none)", ""},
        {"Threshold", T::Number, "where Variant and Hide take effect (0..1)", "0.5", 0, 1},
    };
    return s;
}

std::vector<ClonerParamSpec> ownEffectorSpecs(EffectorKind k)
{
    switch (k) {
    case EffectorKind::Random: return {{"Seed", T::Integer, "the random seed", "1", 0, 1000}};
    case EffectorKind::Index: return {{"Reverse", T::Bool, "the ramp from the last clone to the first", "No"}};
    case EffectorKind::Field: return {{"Field", T::Geometry, "the field object (#id) giving each clone its value", "None"}};
    case EffectorKind::Aim:
        return {{"Target", T::Point, "the point the clones turn toward", "0,0,0"},
                {"Object", T::Geometry, "an object (#id) whose middle is the target instead", "None"},
                {"Axis", T::Vector, "the clone's own axis that points at the target", "0,0,1"}};
    case EffectorKind::Push:
        return {{"Distance", T::Number, "the least distance between clone centres (0: from their sizes)", "0", 0, 100},
                {"Iterations", T::Integer, "how many rounds of pushing", "8", 1, 50}};
    case EffectorKind::Snap:
        return {{"Surface", T::Geometry, "the surface, polysurface, mesh or SubD (#id) the clones snap onto", "None"},
                {"Align", T::Bool, "stand the clones on its normal", "Yes"},
                {"Offset", T::Number, "a distance off the surface along its normal", "0", -10, 10}};
    }
    return {};
}

const char* const kModeNames[] = {"Linear", "Radial", "Grid", "Honeycomb", "Curve", "Surface", "Object"};
const char* const kEffectorNames[] = {"Random", "Index", "Field", "Aim", "Push", "Snap"};

ModParam paramFrom(const ClonerParamSpec& sp)
{
    ModParam p;
    p.name = sp.name;
    p.type = sp.type;
    switch (sp.type) {
    case T::Number:
    case T::Integer: p.number = parseNumber(sp.value).value_or(0); break;
    case T::Bool: p.flag = parseBool(sp.value).value_or(false); break;
    case T::Point: p.point = parseTriple(sp.value).value_or(ON_3dPoint::Origin); break;
    case T::Vector: p.vector = ON_3dVector(parseTriple(sp.value).value_or(ON_3dPoint::Origin)); break;
    case T::Text: p.text = sp.value; break;
    default: break;
    }
    return p;
}

const ModParam* findParam(const std::vector<ModParam>& ps, const std::string& name)
{
    const std::string n = lower(name);
    for (const ModParam& p : ps)
        if (lower(p.name) == n) return &p;
    return nullptr;
}

const ClonerParamSpec* findSpec(const std::vector<ClonerParamSpec>& ss, const std::string& name)
{
    const std::string n = lower(name);
    for (const ClonerParamSpec& s : ss)
        if (lower(s.name) == n) return &s;
    return nullptr;
}

std::string uuidText(const ON_UUID& u)
{
    char buf[64];
    ON_UuidToString(u, buf);
    return buf;
}

ON_UUID uuidFrom(const std::string& s)
{
    if (s.empty()) return ON_nil_uuid;
    return ON_UuidFromString(s.c_str());
}

// A value set from text by its spec. Geometry: "#id" through `doc` (kept: the object's geometry and its uuid as text),
// "None". A field-taking name (Mask, Field, VariantField) must be a field object.
bool setValue(ModParam& p, const ClonerParamSpec& sp, const std::string& value0, const Document* doc, std::string& why)
{
    const std::string value = trim(value0);
    switch (p.type) {
    case T::Number:
    case T::Integer: {
        const auto v = parseNumber(value);
        if (!v) return why = p.name + " takes a number.", false;
        double x = p.type == T::Integer ? std::round(*v) : *v;
        if (p.type == T::Integer && sp.min >= 0 && x < 0) return why = p.name + " is 0 or more.", false;
        p.number = x;
        return true;
    }
    case T::Bool: {
        const auto b = parseBool(value);
        if (!b) return why = p.name + " takes Yes or No.", false;
        p.flag = *b;
        return true;
    }
    case T::Point: {
        const auto v = parseTriple(value);
        if (!v) return why = p.name + " takes a point (x,y,z).", false;
        p.point = *v;
        return true;
    }
    case T::Vector: {
        const auto v = parseTriple(value);
        if (!v) return why = p.name + " takes a vector (x,y,z).", false;
        p.vector = ON_3dVector(*v);
        return true;
    }
    case T::Text: p.text = value; return true;
    case T::Geometry: {
        if (value.empty() || lower(value) == "none") {
            p.geometry.reset();
            p.text.clear();
            return true;
        }
        std::string v = value;
        if (v.front() == '#') v = v.substr(1);
        const auto id = parseNumber(v);
        const Object* o = doc && id ? doc->find(ObjectId(*id)) : nullptr;
        if (!o || !o->geometry) return why = p.name + " takes an object as #id (get_scene lists them).", false;
        const std::string n = lower(p.name);
        const bool wantsField = n == "mask" || n == "field" || n == "variantfield";
        if (wantsField && !isField(*o->geometry)) return why = p.name + ": object " + std::to_string(o->id) + " is no field object (fields op=add or AddField makes one).", false;
        if (n == "curve" && !ON_Curve::Cast(o->geometry.get())) return why = "Curve: object " + std::to_string(o->id) + " is no curve.", false;
        p.geometry = o->geometry;
        p.text = uuidText(o->uuid);
        return true;
    }
    default: return why = p.name + " cannot be set this way.", false;
    }
}

std::string paramWords(const ModParam& p, const Document* doc)
{
    if (p.type == T::Geometry) {
        if (!p.geometry) return "None";
        if (doc)
            if (const Object* o = doc->findUuid(uuidFrom(p.text))) return "#" + std::to_string(o->id);
        return "(a kept copy; its object is gone)";
    }
    if (p.type == T::Point) return pointText(p.point);
    if (p.type == T::Vector) return pointText(ON_3dPoint(p.vector));
    return paramText(p);
}

Info paramInfo(const ModParam& p, const Document* doc)
{
    switch (p.type) {
    case T::Number: return Info::of(p.number);
    case T::Integer: return Info::of(int(std::lround(p.number)));
    case T::Bool: return Info::of(p.flag);
    case T::Point: return Info::of(p.point);
    case T::Vector: return Info::of(p.vector);
    case T::Text: return Info::of(p.text);
    default: return Info::of(paramWords(p, doc));
    }
}

std::shared_ptr<const FieldDef> fieldParam(const ModParam* p)
{
    return p && p->geometry ? fieldOf(*p->geometry) : nullptr;
}

ON_3dVector unitOr(ON_3dVector v, const ON_3dVector& fallback)
{
    return v.Unitize() ? v : fallback;
}

// Axes x, y, z with z along `n` and x as near world X as it can be (world Y when n is along X).
void frameOnNormal(const ON_3dVector& n0, ON_3dVector& x, ON_3dVector& y, ON_3dVector& z)
{
    z = unitOr(n0, ON_3dVector::ZAxis);
    ON_3dVector ref = std::abs(z * ON_3dVector::XAxis) > 0.95 ? ON_3dVector::YAxis : ON_3dVector::XAxis;
    x = unitOr(ref - (ref * z) * z, ON_3dVector::XAxis);
    y = ON_CrossProduct(z, x);
    y.Unitize();
}

// Axes with x along the tangent `t` and z as near world Z as it can be.
void frameOnTangent(const ON_3dVector& t0, ON_3dVector& x, ON_3dVector& y, ON_3dVector& z)
{
    x = unitOr(t0, ON_3dVector::XAxis);
    ON_3dVector up = std::abs(x * ON_3dVector::ZAxis) > 0.95 ? ON_3dVector::YAxis : ON_3dVector::ZAxis;
    z = unitOr(up - (up * x) * x, ON_3dVector::ZAxis);
    y = ON_CrossProduct(z, x);
    y.Unitize();
}

void turn(Clone& c, double radians, const ON_3dVector& axis)
{
    if (std::abs(radians) < 1e-15) return;
    ON_3dVector a = axis;
    if (!a.Unitize()) return;
    ON_Xform r;
    r.Rotation(radians, a, ON_3dPoint::Origin);
    c.x = r * c.x, c.y = r * c.y, c.z = r * c.z;
    c.x.Unitize(), c.y.Unitize(), c.z.Unitize();
}

// Degrees about the clone's own x, then y, then z.
void turnLocal(Clone& c, const ON_3dVector& deg)
{
    turn(c, deg.x * ON_PI / 180, c.x);
    turn(c, deg.y * ON_PI / 180, c.y);
    turn(c, deg.z * ON_PI / 180, c.z);
}

// Turns the clone so its own `axis` (in its frame) points along `want`, by `amount` of the angle.
void aimAxis(Clone& c, const ON_3dVector& axis, const ON_3dVector& want0, double amount)
{
    ON_3dVector have = axis.x * c.x + axis.y * c.y + axis.z * c.z;
    ON_3dVector want = want0;
    if (!have.Unitize() || !want.Unitize()) return;
    const double cosA = std::clamp(have * want, -1.0, 1.0);
    const double angle = std::acos(cosA);
    ON_3dVector about = ON_CrossProduct(have, want);
    if (!about.Unitize()) {
        if (cosA > 0) return;  // already there
        about = std::abs(have * c.x) < 0.9 ? c.x : c.y;  // opposite: any axis across it
        about = about - (about * have) * have;
        if (!about.Unitize()) return;
    }
    turn(c, angle * amount, about);
}

}  // namespace

// ---- names and specs ---------------------------------------------------------------------------------------------------------

const char* clonerModeName(ClonerMode m) { return kModeNames[int(m)]; }
const char* effectorKindName(EffectorKind k) { return kEffectorNames[int(k)]; }

std::optional<ClonerMode> clonerModeNamed(const std::string& name)
{
    const std::string n = lower(trim(name));
    for (int i = 0; i <= int(ClonerMode::Object); ++i)
        if (lower(kModeNames[i]) == n) return ClonerMode(i);
    if (n == "polar" || n == "circle" || n == "radial array") return ClonerMode::Radial;
    if (n == "array" || n == "row" || n == "line") return ClonerMode::Linear;
    if (n == "hex" || n == "hexagonal") return ClonerMode::Honeycomb;
    if (n == "alongcurve" || n == "path") return ClonerMode::Curve;
    if (n == "scatter" || n == "onsurface") return ClonerMode::Surface;
    if (n == "points" || n == "faces" || n == "onobject") return ClonerMode::Object;
    return std::nullopt;
}

std::optional<EffectorKind> effectorKindNamed(const std::string& name)
{
    const std::string n = lower(trim(name));
    for (int i = 0; i <= int(EffectorKind::Snap); ++i)
        if (lower(kEffectorNames[i]) == n) return EffectorKind(i);
    if (n == "ramp" || n == "step" || n == "byindex") return EffectorKind::Index;
    if (n == "target" || n == "lookat") return EffectorKind::Aim;
    if (n == "pushapart" || n == "apart" || n == "spread") return EffectorKind::Push;
    if (n == "surface" || n == "onsurface") return EffectorKind::Snap;
    if (n == "byfield" || n == "falloff") return EffectorKind::Field;
    return std::nullopt;
}

const std::vector<ClonerParamSpec>& clonerParamSpecs() { return specs(); }

const std::vector<ClonerParamSpec>& effectorParamSpecs(EffectorKind k)
{
    static std::map<EffectorKind, std::vector<ClonerParamSpec>> all;
    auto it = all.find(k);
    if (it != all.end()) return it->second;
    std::vector<ClonerParamSpec> s = ownEffectorSpecs(k);
    for (const auto& c : commonEffectorSpecs()) s.push_back(c);
    return all[k] = std::move(s);
}

const char* clonerModeAbout(ClonerMode m)
{
    switch (m) {
    case ClonerMode::Linear: return "Count clones in a row, Spacing apart along Direction from Origin";
    case ClonerMode::Radial: return "Count clones round a circle (Origin, Radius, Normal) over Angle degrees; Align turns them to face out";
    case ClonerMode::Grid: return "CountX x CountY x CountZ clones (1D, 2D or 3D), SpacingX / SpacingY / SpacingZ apart from Origin";
    case ClonerMode::Honeycomb: return "rows of CountX, CountY rows, every other row shifted half a step (a honeycomb), in Plane XY, XZ or YZ";
    case ClonerMode::Curve: return "Count clones evenly along a curve (Curve=#id); Align turns them along it";
    case ClonerMode::Surface: return "Count clones scattered on a surface, polysurface, mesh or SubD (Surface=#id; card 44A's scatter, by Seed)";
    case ClonerMode::Object: return "a clone on each point (vertex) or face middle of an object (Object=#id, Where=Points | Faces)";
    }
    return "";
}

const char* effectorKindAbout(EffectorKind k)
{
    switch (k) {
    case EffectorKind::Random: return "each clone gets a value at random (by Seed): random moves, turns, sizes, variants, hiding";
    case EffectorKind::Index: return "a ramp from the first clone (0) to the last (1): grows, turns or colours along the order";
    case EffectorKind::Field: return "each clone gets the field's value where it is (card 62D): 'bigger from left to right', 'open near the entrance'";
    case EffectorKind::Aim: return "turns each clone's Axis toward Target (or an object's middle)";
    case EffectorKind::Push: return "pushes clones apart where they overlap";
    case EffectorKind::Snap: return "moves each clone onto the nearest point of a surface (Align: stood on its normal)";
    }
    return "";
}

std::vector<std::string> clonerModeParamNames(ClonerMode m)
{
    std::vector<std::string> out;
    for (const auto& s : specs())
        if (s.modes == kAll || (s.modes & M(m))) out.push_back(s.name);
    return out;
}

// ---- values ----------------------------------------------------------------------------------------------------------------------

const ModParam* Effector::param(const std::string& name) const { return findParam(params, name); }
ModParam* Effector::param(const std::string& name) { return const_cast<ModParam*>(findParam(params, name)); }
double Effector::number(const std::string& name, double fallback) const
{
    const ModParam* p = param(name);
    return p ? (p->type == T::Bool ? (p->flag ? 1.0 : 0.0) : p->number) : fallback;
}
const ModParam* ClonerDef::param(const std::string& name) const { return findParam(params, name); }
ModParam* ClonerDef::param(const std::string& name) { return const_cast<ModParam*>(findParam(params, name)); }
double ClonerDef::number(const std::string& name, double fallback) const
{
    const ModParam* p = param(name);
    return p ? (p->type == T::Bool ? (p->flag ? 1.0 : 0.0) : p->number) : fallback;
}

ON_Xform Clone::xf() const
{
    ON_Xform r = ON_Xform::IdentityTransformation;
    for (int i = 0; i < 3; ++i) {
        r[i][0] = x[i] * s.x;
        r[i][1] = y[i] * s.y;
        r[i][2] = z[i] * s.z;
        r[i][3] = p[i];
    }
    return r;
}

ClonerDef defaultCloner(ClonerMode mode)
{
    ClonerDef d;
    d.mode = mode;
    for (const auto& s : specs()) d.params.push_back(paramFrom(s));
    return d;
}

Effector defaultEffector(EffectorKind k)
{
    Effector e;
    e.kind = k;
    for (const auto& s : effectorParamSpecs(k)) e.params.push_back(paramFrom(s));
    return e;
}

bool setClonerParam(ClonerDef& d, const std::string& name0, const std::string& value, const Document* doc, std::string& why)
{
    const std::string name = trim(name0);
    if (lower(name) == "mode") {
        const auto m = clonerModeNamed(value);
        if (!m) return why = "Mode is Linear, Radial, Grid, Honeycomb, Curve, Surface or Object, not \"" + value + "\".", false;
        d.mode = *m;
        return true;
    }
    const ClonerParamSpec* sp = findSpec(specs(), name);
    ModParam* p = d.param(name);
    if (!sp || !p) {
        std::string names;
        for (const auto& s : clonerModeParamNames(d.mode)) names += (names.empty() ? "" : ", ") + s;
        return why = std::string("A ") + clonerModeName(d.mode) + " cloner has no value '" + name + "' (it has Mode, " + names + ").", false;
    }
    if (!setValue(*p, *sp, value, doc, why)) return false;
    const std::string n = lower(p->name);
    if (n == "variants") {
        const std::string v = lower(p->text);
        if (v != "turn" && v != "random" && v != "field" && v != "first") return why = "Variants is Turn, Random, Field or First.", false;
        p->text = v == "turn" ? "Turn" : v == "random" ? "Random" : v == "field" ? "Field" : "First";
    }
    if (n == "plane") {
        std::string v = p->text;
        for (char& c : v) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (v != "XY" && v != "XZ" && v != "YZ") return why = "Plane is XY, XZ or YZ.", false;
        p->text = v;
    }
    if (n == "where") {
        const std::string v = lower(p->text);
        if (v != "points" && v != "faces" && v != "vertices") return why = "Where is Points or Faces.", false;
        p->text = v == "faces" ? "Faces" : "Points";
    }
    if (p->type == T::Integer && (n.rfind("count", 0) == 0) && (p->number < 1 || p->number > double(kMostClones)))
        return why = p->name + " is 1 to " + std::to_string(kMostClones) + ".", false;
    return true;
}

bool setEffectorParam(Effector& e, const std::string& name0, const std::string& value, const Document* doc, std::string& why)
{
    const std::string name = trim(name0);
    if (lower(name) == "on" || lower(name) == "enabled") {
        const auto b = parseBool(value);
        if (!b) return why = "On takes Yes or No.", false;
        e.enabled = *b;
        return true;
    }
    const auto& ss = effectorParamSpecs(e.kind);
    const ClonerParamSpec* sp = findSpec(ss, name);
    ModParam* p = e.param(name);
    if (!sp || !p) {
        std::string names;
        for (const auto& s : ss) names += (names.empty() ? "" : ", ") + std::string(s.name);
        return why = std::string("A ") + effectorKindName(e.kind) + " effector has no value '" + name + "' (it has " + names + ", On).", false;
    }
    if (!setValue(*p, *sp, value, doc, why)) return false;
    if (lower(p->name) == "colour" && !p->text.empty() && lower(p->text) != "none") {
        const auto c = nodes::readColour(p->text);
        if (!c) return why = "Colour takes \"r,g,b\", \"#rrggbb\" or a colour's name.", false;
    }
    if (lower(p->name) == "colour" && lower(p->text) == "none") p->text.clear();
    return true;
}

int effectorIndex(const ClonerDef& d, const std::string& t0)
{
    const std::string t = lower(trim(t0));
    for (size_t i = 0; i < d.effectors.size(); ++i)
        if (lower(d.effectors[i].id) == t) return int(i);
    if (auto n = parseNumber(t); n && *n >= 0 && *n < double(d.effectors.size()) && std::floor(*n) == *n) return int(*n);
    int found = -1, count = 0;
    for (size_t i = 0; i < d.effectors.size(); ++i)
        if (lower(effectorKindName(d.effectors[i].kind)) == t) found = int(i), ++count;
    return count == 1 ? found : -1;
}

// ---- laying out -------------------------------------------------------------------------------------------------------------------

namespace {

void note(std::vector<std::string>* problems, const std::string& s)
{
    if (problems && std::find(problems->begin(), problems->end(), s) == problems->end()) problems->push_back(s);
}

long long countOf(const ClonerDef& d, const char* name) { return std::clamp<long long>((long long)std::llround(d.number(name, 1)), 1, kMostClones); }

// Card 44A's Scatter on Surface, run as its node runs (the same code): points and their normals.
bool scatterOn(const std::shared_ptr<const ON_Geometry>& g, long long count, long long seed, double spacing, std::vector<ON_3dPoint>& pts,
               std::vector<ON_3dVector>& normals, std::string& error)
{
    const nodes::NodeKind* k = nodes::findKind("scatter.surface");
    if (!k || !k->run) return error = "the scatter (card 44A) is not there", false;
    nodes::Node node;
    node.kind = k->key;
    std::vector<nodes::Data> in(k->inputs.size());
    auto set = [&](const char* port, nodes::Value v) {
        const int i = k->inputIndex(port);
        if (i >= 0) in[size_t(i)] = {std::move(v)};
    };
    set("Geometry", nodes::Value::geometry(g));
    set("Count", nodes::Value::integer(count));
    set("Seed", nodes::Value::integer(seed));
    set("Spacing", nodes::Value::number(spacing));
    set("Spacing By Density", nodes::Value::boolean(true));
    std::vector<nodes::Data> out(k->outputs.size());
    std::vector<std::string> warnings;
    nodes::EvalContext ctx;
    nodes::RunArgs a{node, in, out, warnings, ctx};
    if (!k->run(a, error)) return false;
    const nodes::Value* v = out.empty() || out[0].empty() ? nullptr : &out[0][0];
    const auto* gp = v ? v->asGeometry() : nullptr;
    const auto bare = gp && *gp ? nodes::attr::bareGeometry(*gp) : nullptr;
    const auto* pc = bare ? ON_PointCloud::Cast(bare.get()) : nullptr;
    if (!pc) return error = "the scatter gave no points", false;
    for (int i = 0; i < pc->m_P.Count(); ++i) {
        pts.push_back(pc->m_P[i]);
        normals.push_back(i < pc->m_N.Count() ? ON_3dVector(pc->m_N[i]) : ON_3dVector::ZAxis);
    }
    return true;
}

std::vector<Clone> layout(const ClonerDef& d, std::vector<std::string>* problems)
{
    std::vector<Clone> out;
    auto add = [&](const ON_3dPoint& p) -> Clone& {
        Clone c;
        c.index = int(out.size());
        c.p = p;
        out.push_back(c);
        return out.back();
    };
    const bool align = d.number("Align", 1) != 0;
    const ON_3dPoint O = d.param("Origin") ? d.param("Origin")->point : ON_3dPoint::Origin;
    switch (d.mode) {
    case ClonerMode::Linear: {
        const long long n = countOf(d, "Count");
        const ON_3dVector dir = unitOr(d.param("Direction")->vector, ON_3dVector::XAxis);
        const double step = d.number("Spacing", 10);
        for (long long i = 0; i < n; ++i) add(O + double(i) * step * dir);
        break;
    }
    case ClonerMode::Radial: {
        const long long n = countOf(d, "Count");
        const ON_3dVector N = unitOr(d.param("Normal")->vector, ON_3dVector::ZAxis);
        ON_3dVector u, v, z;
        frameOnNormal(N, u, v, z);
        const double r = d.number("Radius", 10), sweep = d.number("Angle", 360);
        const bool full = std::abs(std::abs(sweep) - 360) < 1e-9 || std::abs(sweep) > 360;
        const double step = n <= 1 ? 0 : (full ? sweep / double(n) : sweep / double(n - 1));
        for (long long i = 0; i < n; ++i) {
            const double a = double(i) * step * ON_PI / 180;
            const ON_3dVector out = std::cos(a) * u + std::sin(a) * v;
            Clone& c = add(O + r * out);
            if (align) {
                c.x = out, c.z = z;
                c.y = ON_CrossProduct(c.z, c.x);
                c.y.Unitize();
            }
        }
        break;
    }
    case ClonerMode::Grid: {
        const long long nx = countOf(d, "CountX"), ny = countOf(d, "CountY"), nz = countOf(d, "CountZ");
        if (nx * ny * nz > kMostClones) {
            note(problems, "at most " + std::to_string(kMostClones) + " clones");
            break;
        }
        const double sx = d.number("SpacingX", 10), sy = d.number("SpacingY", 10), sz = d.number("SpacingZ", 10);
        for (long long k = 0; k < nz; ++k)
            for (long long j = 0; j < ny; ++j)
                for (long long i = 0; i < nx; ++i) add(O + ON_3dVector(double(i) * sx, double(j) * sy, double(k) * sz));
        break;
    }
    case ClonerMode::Honeycomb: {
        const long long nx = countOf(d, "CountX"), ny = countOf(d, "CountY"), nz = countOf(d, "CountZ");
        if (nx * ny * nz > kMostClones) {
            note(problems, "at most " + std::to_string(kMostClones) + " clones");
            break;
        }
        const double sx = d.number("SpacingX", 10), sz = d.number("SpacingZ", 10);
        double sy = d.number("SpacingY", 0);
        if (!(sy > 0)) sy = sx * std::sqrt(3.0) / 2;
        const std::string plane = d.param("Plane") ? d.param("Plane")->text : "XY";
        ON_3dVector a1 = ON_3dVector::XAxis, a2 = ON_3dVector::YAxis, a3 = ON_3dVector::ZAxis;
        if (plane == "XZ") a2 = ON_3dVector::ZAxis, a3 = ON_3dVector::YAxis;
        else if (plane == "YZ") a1 = ON_3dVector::YAxis, a2 = ON_3dVector::ZAxis, a3 = ON_3dVector::XAxis;
        for (long long k = 0; k < nz; ++k)
            for (long long j = 0; j < ny; ++j)
                for (long long i = 0; i < nx; ++i)
                    add(O + (double(i) * sx + (j % 2 ? sx / 2 : 0.0)) * a1 + double(j) * sy * a2 + double(k) * sz * a3);
        break;
    }
    case ClonerMode::Curve: {
        const ModParam* cp = d.param("Curve");
        const auto* c = cp && cp->geometry ? ON_Curve::Cast(cp->geometry.get()) : nullptr;
        if (!c) {
            note(problems, "Curve mode needs a curve (Curve=#id)");
            break;
        }
        const long long n = countOf(d, "Count");
        const double len = arcLength(*c, c->Domain().Min(), c->Domain().Max());
        const bool closed = c->IsClosed();
        std::vector<double> lengths;
        for (long long i = 0; i < n; ++i) {
            const double f = n == 1 ? 0.0 : closed ? double(i) / double(n) : double(i) / double(n - 1);
            lengths.push_back(f * len);
        }
        const std::vector<double> ts = parametersAtLengths(*c, lengths);
        for (double t : ts) {
            Clone& cl = add(c->PointAt(t));
            if (align) frameOnTangent(c->TangentAt(t), cl.x, cl.y, cl.z);
        }
        break;
    }
    case ClonerMode::Surface: {
        const ModParam* sp = d.param("Surface");
        if (!sp || !sp->geometry) {
            note(problems, "Surface mode needs a surface, polysurface, mesh or SubD (Surface=#id)");
            break;
        }
        std::vector<ON_3dPoint> pts;
        std::vector<ON_3dVector> ns;
        std::string err;
        if (!scatterOn(sp->geometry, countOf(d, "Count"), (long long)std::llround(d.number("Seed", 1)), std::max(0.0, d.number("MinSpacing", 0)), pts, ns, err)) {
            note(problems, "Surface: " + err);
            break;
        }
        for (size_t i = 0; i < pts.size(); ++i) {
            Clone& c = add(pts[i]);
            if (align) frameOnNormal(ns[i], c.x, c.y, c.z);
        }
        break;
    }
    case ClonerMode::Object: {
        const ModParam* op = d.param("Object");
        if (!op || !op->geometry) {
            note(problems, "Object mode needs an object (Object=#id)");
            break;
        }
        const bool faces = d.param("Where") && lower(d.param("Where")->text) == "faces";
        const auto g = op->geometry;
        const std::vector<ON_3dPoint> pts = nodes::attr::elementPositions(*g, faces ? nodes::attr::Domain::Face : nodes::attr::Domain::Point);
        if (pts.empty()) {
            note(problems, std::string("Object: it has no ") + (faces ? "faces" : "points"));
            break;
        }
        if ((long long)pts.size() > kMostClones) {
            note(problems, "at most " + std::to_string(kMostClones) + " clones");
            break;
        }
        std::unique_ptr<ms::RayTree> tree;
        if (align) {
            ms::TriMesh m = ms::trianglesOf(g);
            if (!m.empty()) tree = std::make_unique<ms::RayTree>(std::move(m));
        }
        for (const ON_3dPoint& p : pts) {
            Clone& c = add(p);
            if (tree) {
                int tri = -1;
                tree->closest(p, nullptr, &tri);
                if (tri >= 0) frameOnNormal(tree->triangleNormal(tri), c.x, c.y, c.z);
            }
        }
        break;
    }
    }
    return out;
}

void chooseVariants(const ClonerDef& d, std::vector<Clone>& clones, size_t n, std::vector<std::string>* problems)
{
    if (n == 0) return;
    const std::string how = d.param("Variants") ? lower(d.param("Variants")->text) : "turn";
    const auto seed = std::uint64_t((long long)std::llround(d.number("Seed", 1)));
    std::shared_ptr<const FieldDef> f;
    if (how == "field") {
        f = fieldParam(d.param("VariantField"));
        if (!f) note(problems, "Variants=Field needs a field object (VariantField=#id); taking them in turn");
    }
    for (Clone& c : clones) {
        size_t v = how == "first" ? 0 : size_t(c.index) % n;
        if (how == "random") v = std::min(n - 1, size_t(unit(seed, std::uint64_t(c.index), 7) * double(n)));
        else if (how == "field" && f) v = std::min(n - 1, size_t(fieldValue(*f, c.p) * double(n)));
        c.variant = int(v);
    }
}

// A clone's size for pushing apart: half its largest side, scaled.
// Card 77K: a clone's own box as it stands (its variant's box scaled along the clone's axes, turned with them): its
// middle, its axes and its half sizes along them.
struct CloneBox {
    ON_3dPoint c;
    ON_3dVector ax[3];
    double h[3] = {0.5, 0.5, 0.5};
};

CloneBox cloneBox(const Clone& cl, const std::vector<ON_BoundingBox>& boxes)
{
    CloneBox b;
    b.ax[0] = cl.x, b.ax[1] = cl.y, b.ax[2] = cl.z;
    b.c = cl.p;
    if (cl.variant < 0 || size_t(cl.variant) >= boxes.size() || !boxes[size_t(cl.variant)].IsValid()) return b;
    const ON_BoundingBox& bb = boxes[size_t(cl.variant)];
    const ON_3dVector d = bb.Diagonal();
    const ON_3dPoint m = bb.Center();  // about the origin (the anchor); off it when the anchor is not the middle
    b.h[0] = 0.5 * std::abs(d.x * cl.s.x), b.h[1] = 0.5 * std::abs(d.y * cl.s.y), b.h[2] = 0.5 * std::abs(d.z * cl.s.z);
    b.c = cl.p + cl.x * (m.x * cl.s.x) + cl.y * (m.y * cl.s.y) + cl.z * (m.z * cl.s.z);
    return b;
}

// How far two clone boxes overlap along the axis that parts them soonest (each box's three axes tried), and that axis
// (pointing from a to b). 0 when they do not overlap.
double boxOverlap(const CloneBox& a, const CloneBox& b, ON_3dVector& along)
{
    const ON_3dVector t = b.c - a.c;
    double best = ON_DBL_MAX;
    for (int k = 0; k < 6; ++k) {
        ON_3dVector L = k < 3 ? a.ax[k] : b.ax[k - 3];
        if (!L.Unitize()) continue;
        double ra = 0, rb = 0;
        for (int i = 0; i < 3; ++i) ra += a.h[i] * std::abs(a.ax[i] * L), rb += b.h[i] * std::abs(b.ax[i] * L);
        const double dist = t * L;
        const double over = ra + rb - std::abs(dist);
        if (over <= 1e-12) return 0;
        if (over < best) best = over, along = dist < 0 ? -L : L;
    }
    return best == ON_DBL_MAX ? 0 : best;
}

}  // namespace

void applyEffector(const Effector& e, std::vector<Clone>& clones, const std::vector<ON_BoundingBox>& boxes, std::vector<std::string>* problems)
{
    if (!e.enabled || clones.empty()) return;
    const std::string tag = e.id + " " + effectorKindName(e.kind) + ": ";
    const double strength = e.number("Strength", 1);
    const auto mask = fieldParam(e.param("Mask"));
    if (e.param("Mask") && e.param("Mask")->geometry && !mask) note(problems, tag + "Mask is no field object; not masked");
    const size_t n = clones.size();
    // Each clone's amount (Strength x the mask there) and value.
    std::vector<double> amount(n, strength), value(n, 1.0);
    if (mask)
        for (size_t i = 0; i < n; ++i) amount[i] *= fieldValue(*mask, clones[i].p);
    const auto seed = std::uint64_t((long long)std::llround(e.number("Seed", 1)));
    switch (e.kind) {
    case EffectorKind::Random:
        for (size_t i = 0; i < n; ++i) value[i] = unit(seed, std::uint64_t(clones[i].index), 100);
        break;
    case EffectorKind::Index: {
        const bool rev = e.number("Reverse", 0) != 0;
        for (size_t i = 0; i < n; ++i) {
            const double t = n > 1 ? double(i) / double(n - 1) : 0.0;
            value[i] = rev ? 1 - t : t;
        }
        break;
    }
    case EffectorKind::Field: {
        const auto f = fieldParam(e.param("Field"));
        if (!f) {
            note(problems, tag + "needs a field object (Field=#id); its value taken as 0");
            std::fill(value.begin(), value.end(), 0.0);
        } else {
            for (size_t i = 0; i < n; ++i) value[i] = fieldValue(*f, clones[i].p);
        }
        break;
    }
    case EffectorKind::Aim: {
        ON_3dPoint target = e.param("Target") ? e.param("Target")->point : ON_3dPoint::Origin;
        if (const ModParam* o = e.param("Object"); o && o->geometry) {
            const ON_BoundingBox b = o->geometry->BoundingBox();
            if (b.IsValid()) target = b.Center();
        }
        const ON_3dVector axis = unitOr(e.param("Axis") ? e.param("Axis")->vector : ON_3dVector::ZAxis, ON_3dVector::ZAxis);
        for (size_t i = 0; i < n; ++i)
            if (clones[i].visible) aimAxis(clones[i], axis, target - clones[i].p, std::clamp(amount[i], 0.0, 1.0));
        break;
    }
    case EffectorKind::Push: {
        const double dist = e.number("Distance", 0);
        const int rounds = std::clamp(int(std::lround(e.number("Iterations", 8))), 1, 50);
        // Distance given: clones kept that far apart (centre to centre). Else each clone's own box (card 77K: not a ball of
        // half its longest side, so long thin clones are not pushed too far): `r` reaches round the box for the search.
        std::vector<double> r(n);
        double big = 0;
        for (size_t i = 0; i < n; ++i) {
            if (dist > 0) r[i] = dist / 2;
            else {
                const CloneBox b = cloneBox(clones[i], boxes);
                r[i] = std::sqrt(b.h[0] * b.h[0] + b.h[1] * b.h[1] + b.h[2] * b.h[2]) + b.c.DistanceTo(clones[i].p);
            }
            big = std::max(big, r[i]);
        }
        if (!(big > 0)) break;
        const double cell = 2 * big;
        auto key = [&](const ON_3dPoint& p, long long dx, long long dy, long long dz) {
            const long long x = (long long)std::floor(p.x / cell) + dx, y = (long long)std::floor(p.y / cell) + dy, z = (long long)std::floor(p.z / cell) + dz;
            return (std::uint64_t(x & 0x1fffff) << 42) | (std::uint64_t(y & 0x1fffff) << 21) | std::uint64_t(z & 0x1fffff);
        };
        // Card 77K: each round's pushes summed and applied together at its end (no clone jumps over its neighbours, which
        // left a crowded row tangled), each clone's move held to its own smallest half size a round; a crowd takes more
        // rounds, so these go up to 400 (Iterations sets the least).
        std::vector<double> step(n);
        for (size_t i = 0; i < n; ++i) {
            const CloneBox b = cloneBox(clones[i], boxes);
            step[i] = dist > 0 ? dist / 2 : std::max(1e-9, std::min({b.h[0], b.h[1], b.h[2]}));
        }
        std::vector<ON_3dVector> move(n);
        for (int round = 0; round < std::max(rounds, 400); ++round) {
            std::unordered_map<std::uint64_t, std::vector<int>> grid;
            for (size_t i = 0; i < n; ++i)
                if (clones[i].visible) grid[key(clones[i].p, 0, 0, 0)].push_back(int(i));
            std::fill(move.begin(), move.end(), ON_3dVector::ZeroVector);
            bool any = false;
            for (size_t i = 0; i < n; ++i) {
                if (!clones[i].visible) continue;
                for (long long dx = -1; dx <= 1; ++dx)
                    for (long long dy = -1; dy <= 1; ++dy)
                        for (long long dz = -1; dz <= 1; ++dz) {
                            const auto it = grid.find(key(clones[i].p, dx, dy, dz));
                            if (it == grid.end()) continue;
                            for (int j : it->second) {
                                if (size_t(j) <= i) continue;
                                ON_3dVector d = clones[size_t(j)].p - clones[i].p;
                                const double len = d.Length(), need = r[i] + r[size_t(j)];
                                if (len >= need) continue;
                                double overlap = need - len;
                                if (dist <= 0) {
                                    // The boxes as they stand: apart along the axis that parts them soonest.
                                    ON_3dVector along;
                                    overlap = boxOverlap(cloneBox(clones[i], boxes), cloneBox(clones[size_t(j)], boxes), along);
                                    if (overlap <= 0) continue;
                                    if (len > 1e-12 || along.Length() > 0) d = along;
                                }
                                if (!d.Unitize()) {  // on top of each other: apart along a direction from their numbers
                                    const double a = unit(1, std::uint64_t(i) * 7919u + std::uint64_t(j), 3) * 2 * ON_PI;
                                    d = ON_3dVector(std::cos(a), std::sin(a), 0);
                                }
                                // Each pushed back half the overlap at once (in order: the push travels along a crowd in one round).
                                const double half = 0.5 * overlap;
                                move[i] -= half * std::clamp(amount[i], 0.0, 1.0) * d;
                                move[size_t(j)] += half * std::clamp(amount[size_t(j)], 0.0, 1.0) * d;
                                any = true;
                            }
                        }
            }
            for (size_t i = 0; i < n; ++i) {
                const double l = move[i].Length();
                clones[i].p += l > step[i] ? move[i] * (step[i] / l) : move[i];
            }
            if (!any) break;
        }
        break;
    }
    case EffectorKind::Snap: {
        const ModParam* sp = e.param("Surface");
        if (!sp || !sp->geometry) {
            note(problems, tag + "needs a surface (Surface=#id)");
            break;
        }
        ms::TriMesh m = ms::trianglesOf(sp->geometry);
        if (m.empty()) {
            note(problems, tag + "the surface has no faces to snap to");
            break;
        }
        const ms::RayTree tree(std::move(m));
        const bool align = e.number("Align", 1) != 0;
        const double off = e.number("Offset", 0);
        for (size_t i = 0; i < n; ++i) {
            Clone& c = clones[i];
            ON_3dPoint at;
            int tri = -1;
            tree.closest(c.p, &at, &tri);
            if (tri < 0) continue;
            const ON_3dVector N = tree.triangleNormal(tri);
            const double a = std::clamp(amount[i], 0.0, 1.0);
            c.p = c.p + a * ((at + off * N) - c.p);
            if (align) aimAxis(c, ON_3dVector::ZAxis, N, a);
        }
        break;
    }
    }
    // What every kind then does with its value and amount.
    const ON_3dVector pos = e.param("Position") ? e.param("Position")->vector : ON_3dVector::ZeroVector;
    const ON_3dVector rot = e.param("Rotation") ? e.param("Rotation")->vector : ON_3dVector::ZeroVector;
    const double s0 = e.number("ScaleFrom", 1), s1 = e.number("ScaleTo", 1);
    const int variant = int(std::lround(e.number("Variant", 0)));
    const bool hide = e.number("Hide", 0) != 0;
    const double threshold = e.number("Threshold", 0.5);
    std::optional<ON_Color> colour;
    if (const ModParam* cp = e.param("Colour"); cp && !cp->text.empty()) colour = nodes::readColour(cp->text);
    const size_t variants = boxes.size();
    if (variant > 0 && size_t(variant) > variants) note(problems, tag + "Variant " + std::to_string(variant) + " but there are " + std::to_string(variants) + " sources");
    const bool random = e.kind == EffectorKind::Random;
    for (size_t i = 0; i < n; ++i) {
        Clone& c = clones[i];
        const double a = amount[i], v = value[i];
        if (a == 0) continue;
        if (pos.x != 0 || pos.y != 0 || pos.z != 0) {
            if (random) {
                const ON_3dVector r(2 * unit(seed, std::uint64_t(c.index), 1) - 1, 2 * unit(seed, std::uint64_t(c.index), 2) - 1, 2 * unit(seed, std::uint64_t(c.index), 3) - 1);
                c.p += a * ON_3dVector(pos.x * r.x, pos.y * r.y, pos.z * r.z);
            } else {
                c.p += (a * v) * pos;
            }
        }
        if (rot.x != 0 || rot.y != 0 || rot.z != 0) {
            if (random) {
                const ON_3dVector r(2 * unit(seed, std::uint64_t(c.index), 4) - 1, 2 * unit(seed, std::uint64_t(c.index), 5) - 1, 2 * unit(seed, std::uint64_t(c.index), 6) - 1);
                turnLocal(c, a * ON_3dVector(rot.x * r.x, rot.y * r.y, rot.z * r.z));
            } else {
                turnLocal(c, (a * v) * rot);
            }
        }
        if (s0 != 1 || s1 != 1) {
            const double f = s0 + (s1 - s0) * v;
            const double k = 1 + a * (f - 1);
            if (k <= 1e-9) c.visible = false;  // scaled to nothing
            else c.s = k * c.s;
        }
        const double av = a * v;
        if (variant > 0 && size_t(variant) <= variants && av >= threshold) c.variant = variant - 1;
        if (hide && av >= threshold) c.visible = false;
        if (colour && av > 0) {
            const ON_Color from = c.colour == ON_Color::UnsetColor ? ON_Color(255, 255, 255) : c.colour;
            const double t = std::clamp(av, 0.0, 1.0);
            auto mixc = [&](int x, int y) { return int(std::lround(x + (y - x) * t)); };
            c.colour = ON_Color(mixc(from.Red(), colour->Red()), mixc(from.Green(), colour->Green()), mixc(from.Blue(), colour->Blue()));
        }
    }
}

std::vector<Clone> computeClones(const ClonerDef& d, const std::vector<ON_BoundingBox>& variantBoxes, std::vector<std::string>* problems)
{
    if (variantBoxes.empty()) {
        note(problems, "the cloner has no sources");
        return {};
    }
    std::vector<Clone> clones = layout(d, problems);
    chooseVariants(d, clones, variantBoxes.size(), problems);
    for (const Effector& e : d.effectors) applyEffector(e, clones, variantBoxes, problems);
    return clones;
}

ON_BoundingBox sourceBox(const ON_Geometry& g, const Document* doc)
{
    if (const auto* r = ON_InstanceRef::Cast(&g); r && doc) return blockBox(*doc, r->m_instance_definition_uuid, r->m_xform);
    return g.BoundingBox();
}

ON_3dPoint sourceAnchor(const ON_Geometry& g, const Document* doc)
{
    const ON_BoundingBox b = sourceBox(g, doc);
    return b.IsValid() ? b.Center() : ON_3dPoint::Origin;
}

// ---- the object: user data on the instance ------------------------------------------------------------------------------------------

namespace {

bool g_anyCloner = false;  // a cloner was ever made or read in this run (Document::replace's hook does nothing until then)
int g_busy = 0;            // inside setCloner (its own replace must not start it again)

class ClonerData : public ON_UserData {
    ON_OBJECT_DECLARE(ClonerData);

public:
    ClonerData()
    {
        m_userdata_uuid = ON_CLASS_ID(ClonerData);
        m_application_uuid = ON_UuidFromString("6b0a3f6e-6a5d-4d43-9c2e-2f3f5e0d6b71");  // DNURBS
        m_userdata_copycount = 1;
        g_anyCloner = true;
    }
    ClonerData(const ClonerData& o) : ON_UserData(o), def(o.def) { g_anyCloner = true; }
    ClonerData& operator=(const ClonerData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            def = o.def;
        }
        return *this;
    }
    std::shared_ptr<const ClonerDef> def;

    bool GetDescription(ON_wString& description) override
    {
        description = L"Sophicfire cloner";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override { return writeCloner(a, def ? *def : ClonerDef()); }
    bool Read(ON_BinaryArchive& a) override
    {
        auto d = readCloner(a);
        if (!d) return false;
        def = std::move(d);
        return true;
    }
    // The cloner moved, turned or scaled: its own places and directions go with it (the clones are laid out again there
    // by clonerAfterReplace).
    bool Transform(const ON_Xform& xf) override
    {
        if (!def || xf.IsIdentity()) return true;
        auto n = std::make_shared<ClonerDef>(*def);
        n->result.reset();
        const double k = xf.IsSimilarity() ? std::cbrt(std::abs(xf.Determinant())) : 1.0;
        auto moveAll = [&](std::vector<ModParam>& ps) {
            for (ModParam& p : ps) {
                const std::string nm = lower(p.name);
                if (p.type == T::Point) p.point = xf * p.point;
                else if (p.type == T::Vector && (nm == "direction" || nm == "normal")) {
                    p.vector = xf * p.vector;
                    p.vector.Unitize();
                } else if (p.type == T::Number && k != 1 &&
                           (nm.rfind("spacing", 0) == 0 || nm == "radius" || nm == "minspacing" || nm == "distance" || nm == "offset"))
                    p.number *= k;
            }
        };
        moveAll(n->params);
        for (Effector& e : n->effectors) moveAll(e.params);
        def = n;
        return true;
    }
};

ON_OBJECT_IMPLEMENT(ClonerData, ON_UserData, "8f3a1c52-62e0-4c1b-9b7e-0d2c61e5a9b3");

struct BusyScope {
    BusyScope() { ++g_busy; }
    ~BusyScope() { --g_busy; }
};

// Every geometry value that names an object given that object's geometry now (a field changed, a curve edited ...).
void refreshRefs(const Document& doc, std::vector<ModParam>& ps)
{
    for (ModParam& p : ps)
        if (p.type == T::Geometry && !p.text.empty())
            if (const Object* o = doc.findUuid(uuidFrom(p.text)); o && o->geometry) p.geometry = o->geometry;
}

bool usesUuid(const ClonerDef& d, const ON_UUID& u)
{
    if (ON_UuidIsNil(u)) return false;
    for (const ClonerSource& s : d.sources)
        if (s.object == u) return true;
    const std::string t = uuidText(u);
    auto in = [&](const std::vector<ModParam>& ps) {
        for (const ModParam& p : ps)
            if (p.type == T::Geometry && lower(p.text) == lower(t)) return true;
        return false;
    };
    if (in(d.params)) return true;
    for (const Effector& e : d.effectors)
        if (in(e.params)) return true;
    return false;
}

// A variant block's member: the source's geometry with its anchor at the origin, drawn in the clone's colour unless it has
// its own; on the cloner's layer (a source's layer turned off does not hide the clones).
BlockMember memberOf(const Object& src, int layer, const Document& doc)
{
    BlockMember m;
    m.object.layer = layer;
    m.object.name = src.name;
    m.object.color = src.color;
    m.colorByParent = src.color == ON_Color::UnsetColor;
    m.linetypeByParent = src.linetype < 0;
    m.object.linetype = src.linetype;
    const ON_3dPoint a = sourceAnchor(*src.geometry, &doc);
    std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(src.geometry->Duplicate()));
    if (g) {
        g->Transform(ON_Xform::TranslationTransformation(ON_origin - a));
        m.object.geometry = std::shared_ptr<const ON_Geometry>(g.release());
    }
    m.object.frame = transformedFrame(src.frame, ON_Xform::TranslationTransformation(ON_origin - a));
    return m;
}

ON_BoundingBox defBox(const Document& doc, const BlockDefinition& b)
{
    ON_BoundingBox box;
    for (const BlockMember& m : b.members)
        if (m.object.geometry) box.Union(sourceBox(*m.object.geometry, &doc));
    return box;
}

BlockDefinition* inTable(std::vector<BlockDefinition>& t, const ON_UUID& id)
{
    if (ON_UuidIsNil(id)) return nullptr;
    for (BlockDefinition& b : t)
        if (b.id == id) return &b;
    return nullptr;
}

bool containerTaken(const Document& doc, ObjectId self, const ON_UUID& container)
{
    for (const Object& o : doc.objects()) {
        if (o.id == self) continue;
        if (const auto* r = ON_InstanceRef::Cast(o.geometry.get()); r && r->m_instance_definition_uuid == container) return true;
    }
    return false;
}

struct Prepared {
    std::vector<BlockDefinition> table;
    std::shared_ptr<ClonerDef> def;
    std::unique_ptr<ON_InstanceRef> ref;
};

// The table with the cloner's variant blocks (made again where a source changed) and its container (the clones), and the
// instance carrying the definition. `self`: the cloner object (0: a new one); `layer` the clones' layer; `base` its name.
bool prepare(const Document& doc, ObjectId self, const ClonerDef& def0, int layer, const std::string& base, Prepared& out, std::string* why,
             std::vector<std::string>* problems)
{
    auto d = std::make_shared<ClonerDef>(def0);
    d->result.reset();
    refreshRefs(doc, d->params);
    for (Effector& e : d->effectors) refreshRefs(doc, e.params);
    out.table = doc.blocks();
    std::vector<ON_BoundingBox> boxes;
    std::vector<ClonerSource> kept;
    for (size_t k = 0; k < d->sources.size(); ++k) {
        ClonerSource s = d->sources[k];
        const Object* src = doc.findUuid(s.object);
        BlockDefinition* have = inTable(out.table, s.block);
        if (src && src->geometry && (!have || src->geometry != s.from || have->members.empty())) {
            BlockDefinition b;
            b.id = have ? have->id : ON_CreateId();
            b.name = have ? have->name : uniqueBlockName(doc, base + " variant " + std::to_string(k + 1));
            b.description = "Sophicfire cloner variant (card 62E)";
            b.members.push_back(memberOf(*src, layer, doc));
            if (have) *have = b;
            else out.table.push_back(b);
            s.block = b.id;
            s.from = src->geometry;
            have = inTable(out.table, s.block);
        }
        if (!have) {
            note(problems, "source " + std::to_string(k + 1) + " is gone and its variant block too; left out");
            continue;
        }
        ON_BoundingBox box = defBox(doc, *have);
        boxes.push_back(box);
        kept.push_back(s);
    }
    d->sources = kept;
    if (d->sources.empty()) return fail(why, "the cloner has no sources (select the objects to clone first)");
    std::vector<std::string> local;
    auto clones = std::make_shared<std::vector<Clone>>(computeClones(*d, boxes, problems ? problems : &local));
    BlockDefinition* container = inTable(out.table, d->container);
    if (!container || containerTaken(doc, self, d->container)) {
        BlockDefinition c;
        c.id = ON_CreateId();
        c.name = uniqueBlockName(doc, base);
        c.description = "Sophicfire cloner (card 62E): its clones";
        out.table.push_back(c);
        d->container = c.id;
        container = &out.table.back();
    }
    container->members.clear();
    container->members.reserve(clones->size());
    for (const Clone& c : *clones) {
        if (!c.visible || c.variant < 0 || size_t(c.variant) >= d->sources.size()) continue;
        BlockMember m;
        ON_InstanceRef r;
        r.m_instance_definition_uuid = d->sources[size_t(c.variant)].block;
        r.m_xform = c.xf();
        m.object.geometry = std::make_shared<const ON_InstanceRef>(r);
        m.object.layer = layer;
        m.object.color = c.colour;
        m.colorByParent = c.colour == ON_Color::UnsetColor;
        m.linetypeByParent = true;
        container->members.push_back(std::move(m));
    }
    d->result = clones;
    out.def = d;
    // The instance's box from the new table (blockBox reads the document's, so work it out here).
    ON_BoundingBox box;
    for (const BlockMember& m : container->members) {
        const auto* r = ON_InstanceRef::Cast(m.object.geometry.get());
        const BlockDefinition* v = r ? inTable(out.table, r->m_instance_definition_uuid) : nullptr;
        if (!v) continue;
        for (const BlockMember& vm : v->members) {
            if (!vm.object.geometry) continue;
            ON_BoundingBox b = sourceBox(*vm.object.geometry, &doc);
            if (!b.IsValid()) continue;
            b.Transform(r->m_xform);
            box.Union(b);
        }
    }
    out.ref = std::make_unique<ON_InstanceRef>();
    out.ref->m_instance_definition_uuid = d->container;
    out.ref->m_bbox = box;
    auto* ud = new ClonerData;
    ud->def = d;
    if (!out.ref->AttachUserData(ud)) delete ud;
    return true;
}

}  // namespace

std::shared_ptr<const ClonerDef> clonerOf(const ON_Geometry& g)
{
    if (!ON_InstanceRef::Cast(&g)) return nullptr;
    const auto* d = ClonerData::Cast(g.GetUserData(ON_CLASS_ID(ClonerData)));
    return d ? d->def : nullptr;
}

bool isCloner(const ON_Geometry& g) { return clonerOf(g) != nullptr; }
bool isCloner(const Object& o) { return o.geometry && isCloner(*o.geometry); }

std::shared_ptr<const std::vector<Clone>> clonesOf(const Document& doc, const Object& o)
{
    const auto d = o.geometry ? clonerOf(*o.geometry) : nullptr;
    if (!d) return nullptr;
    if (d->result) return d->result;
    std::vector<ON_BoundingBox> boxes;
    for (const ClonerSource& s : d->sources)
        if (const BlockDefinition* b = doc.block(s.block)) boxes.push_back(defBox(doc, *b));
    ClonerDef copy = *d;
    refreshRefs(doc, copy.params);
    for (Effector& e : copy.effectors) refreshRefs(doc, e.params);
    d->result = std::make_shared<const std::vector<Clone>>(computeClones(copy, boxes));
    return d->result;
}

ObjectId addCloner(Document& doc, ClonerDef def, const std::vector<ObjectId>& sources, bool hideSources, bool reference, std::string* why,
                   const std::string& name)
{
    if (sources.empty()) return fail(why, "select the objects to clone first (they are the cloner's sources)"), 0;
    def.sources.clear();
    for (ObjectId id : sources) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) return fail(why, "no object " + std::to_string(id)), 0;
        if (isCloner(*o)) return fail(why, "object " + std::to_string(id) + " is a cloner itself; clone its sources instead"), 0;
        if (isField(*o->geometry)) return fail(why, "object " + std::to_string(id) + " is a field object; it cannot be cloned"), 0;
        ObjectId use = id;
        if (reference) {
            use = addReferenceCopy(doc, id, ON_Xform::IdentityTransformation, why);
            if (!use) return 0;
        }
        const Object* u = doc.find(use);
        ClonerSource s;
        s.object = u->uuid;
        def.sources.push_back(s);
        if (hideSources || reference) doc.setState(use, true, false);
    }
    Prepared p;
    const int layer = doc.currentLayer();
    if (!prepare(doc, 0, def, layer, name.empty() ? "Cloner" : name, p, why, nullptr)) return 0;
    {
        BusyScope busy;
        doc.setBlocks(std::move(p.table));
    }
    p.ref->m_bbox = blockBox(doc, p.def->container, ON_Xform::IdentityTransformation);
    const ObjectId id = doc.add(*p.ref, layer);
    if (!id) return fail(why, "the cloner could not be added"), 0;
    if (!name.empty()) doc.setObjectName(id, name);
    return id;
}

bool setCloner(Document& doc, ObjectId id, const ClonerDef& def, std::string* why, std::vector<std::string>* problems, bool live)
{
    const Object* o = doc.find(id);
    if (!o || !isCloner(*o)) return fail(why, "object " + std::to_string(id) + " is no cloner");
    const std::string base = o->name.empty() ? "Cloner" : o->name;
    Prepared p;
    if (!prepare(doc, id, def, o->layer, base, p, why, problems)) return false;
    BusyScope busy;
    doc.setBlocks(std::move(p.table));
    p.ref->m_bbox = blockBox(doc, p.def->container, ON_Xform::IdentityTransformation);
    if (live) return doc.swapGeometry(id, std::shared_ptr<const ON_Geometry>(p.ref.release()));
    return doc.replace(id, *p.ref);
}

std::vector<ObjectId> clonersUsing(const Document& doc, ObjectId id)
{
    std::vector<ObjectId> out;
    const Object* x = doc.find(id);
    if (!x || !g_anyCloner) return out;
    for (const Object& o : doc.objects()) {
        if (o.id == id || !o.geometry) continue;
        if (const auto d = clonerOf(*o.geometry); d && usesUuid(*d, x->uuid)) out.push_back(o.id);
    }
    return out;
}

void clonerAfterReplace(Document& doc, ObjectId id)
{
    if (!g_anyCloner || g_busy) return;
    const Object* o = doc.find(id);
    if (!o || !o->geometry) return;
    if (const auto d = clonerOf(*o->geometry)) {
        const auto* r = ON_InstanceRef::Cast(o->geometry.get());
        if (r && !r->m_xform.IsIdentity()) {  // moved, turned or scaled: laid out again where it is now
            const ClonerDef def = *d;
            setCloner(doc, id, def);
        }
        return;
    }
    for (ObjectId c : clonersUsing(doc, id))
        if (const Object* co = doc.find(c); co && co->geometry)
            if (const auto d = clonerOf(*co->geometry)) {
                const ClonerDef def = *d;
                setCloner(doc, c, def);
            }
}

std::vector<ObjectId> bakeCloner(Document& doc, ObjectId id, bool asObjects, std::string* why)
{
    std::vector<ObjectId> out;
    const Object* o = doc.find(id);
    if (!o || !isCloner(*o)) return fail(why, "object " + std::to_string(id) + " is no cloner"), out;
    const auto d = clonerOf(*o->geometry);
    const auto clones = clonesOf(doc, *o);
    const Object cloner = *o;
    const int layer = cloner.layer;
    for (const Clone& c : *clones) {
        if (!c.visible || c.variant < 0 || size_t(c.variant) >= d->sources.size()) continue;
        const BlockDefinition* b = doc.block(d->sources[size_t(c.variant)].block);
        if (!b) continue;
        const ON_Xform xf = c.xf();
        const ON_Color colour = c.colour != ON_Color::UnsetColor ? c.colour : cloner.color;
        if (!asObjects) {
            const ObjectId n = addInstance(doc, b->id, xf, layer);
            if (n) {
                doc.setObjectColor(n, colour);
                out.push_back(n);
            }
            continue;
        }
        const BlockDefinition copy = *b;
        for (const BlockMember& m : copy.members) {
            if (!m.object.geometry) continue;
            std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(m.object.geometry->Duplicate()));
            if (!g || !g->Transform(xf)) continue;
            const ON_Plane frame = transformedFrame(m.object.frame, xf);
            const ObjectId n = doc.add(*g, layer, &frame);
            if (!n) continue;
            doc.copyAttributes(n, m.linetypeByParent ? cloner.linetype : m.object.linetype, m.object.name,
                               m.colorByParent ? colour : m.object.color);
            out.push_back(n);
        }
    }
    doc.remove(id);
    return out;
}

// ---- card 62C -----------------------------------------------------------------------------------------------------------------------

namespace {

// "Count" / "cloner.Count" (the cloner's) or "e1.ScaleTo"; the parameter (null with `why`), and the effector's index (-1: the cloner).
const ModParam* numberAt(const ClonerDef& d, const std::string& path, int& effector, std::string* why)
{
    effector = -1;
    std::string name = trim(path);
    const size_t dot = name.find('.');
    if (dot != std::string::npos) {
        const std::string layer = lower(name.substr(0, dot));
        name = name.substr(dot + 1);
        if (layer != "cloner") {
            effector = effectorIndex(d, layer);
            if (effector < 0) return fail(why, "the cloner has no effector '" + path.substr(0, dot) + "'"), nullptr;
        }
    }
    const ModParam* p = effector < 0 ? d.param(name) : d.effectors[size_t(effector)].param(name);
    if (!p) return fail(why, "the cloner has no value '" + path + "' (Count, SpacingX ... or e1.ScaleTo; modifiers op=list lists them)"), nullptr;
    if (p->type != T::Number && p->type != T::Integer && p->type != T::Bool) return fail(why, path + " is not a number"), nullptr;
    return p;
}

}  // namespace

std::optional<double> clonerNumber(const Object& o, const std::string& path, std::string* why)
{
    const auto d = o.geometry ? clonerOf(*o.geometry) : nullptr;
    if (!d) return fail(why, "object " + std::to_string(o.id) + " is no cloner"), std::nullopt;
    int e = -1;
    const ModParam* p = numberAt(*d, path, e, why);
    if (!p) return std::nullopt;
    return p->type == T::Bool ? (p->flag ? 1.0 : 0.0) : p->number;
}

bool setClonerNumber(Document& doc, ObjectId id, const std::string& path, double value, std::string* why)
{
    const Object* o = doc.find(id);
    const auto d0 = o && o->geometry ? clonerOf(*o->geometry) : nullptr;
    if (!d0) return fail(why, "object " + std::to_string(id) + " is no cloner");
    if (!std::isfinite(value)) return fail(why, path + ": the value is not a finite number");
    ClonerDef d = *d0;
    int e = -1;
    const ModParam* p = numberAt(d, path, e, why);
    if (!p) return false;
    const double now = p->type == T::Bool ? (p->flag ? 1.0 : 0.0) : p->number;
    const double want = p->type == T::Bool ? (value != 0 ? 1.0 : 0.0) : p->type == T::Integer ? std::round(value) : value;
    if (now == want) return true;
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.17g", want);
    const std::string text = p->type == T::Bool ? (want != 0 ? "Yes" : "No") : std::string(buf);
    std::string w;
    const bool ok = e < 0 ? setClonerParam(d, p->name, text, &doc, w) : setEffectorParam(d.effectors[size_t(e)], p->name, text, &doc, w);
    if (!ok) return fail(why, w);
    return setCloner(doc, id, d, why);
}

// ---- the file ------------------------------------------------------------------------------------------------------------------------

namespace {

bool writeText(ON_BinaryArchive& a, const std::string& s) { return a.WriteString(ON_String(s.c_str())); }
bool readText(ON_BinaryArchive& a, std::string& out)
{
    ON_String s;
    if (!a.ReadString(s)) return false;
    out = s.Array() ? s.Array() : "";
    return true;
}

bool writeParams(ON_BinaryArchive& a, const std::vector<ModParam>& ps)
{
    bool ok = a.WriteInt(int(ps.size()));
    for (const ModParam& p : ps) {
        ok = ok && writeText(a, p.name) && a.WriteInt(int(p.type)) && a.WriteDouble(p.number) && a.WriteBool(p.flag) && a.WritePoint(p.point) &&
             a.WriteVector(p.vector) && writeText(a, p.text) && a.WriteBool(p.geometry != nullptr);
        if (ok && p.geometry) ok = a.WriteObject(p.geometry.get());
    }
    return ok;
}

bool readParams(ON_BinaryArchive& a, std::vector<ModParam>& ps, const std::vector<ClonerParamSpec>& specsOf)
{
    int n = 0;
    if (!a.ReadInt(&n) || n < 0 || n > 1000) return false;
    std::vector<ModParam> read;
    for (int i = 0; i < n; ++i) {
        ModParam p;
        int type = 0;
        bool has = false;
        if (!(readText(a, p.name) && a.ReadInt(&type) && a.ReadDouble(&p.number) && a.ReadBool(&p.flag) && a.ReadPoint(p.point) && a.ReadVector(p.vector) &&
              readText(a, p.text) && a.ReadBool(&has)))
            return false;
        p.type = ModParamType(type);
        if (has) {
            ON_Object* obj = nullptr;
            if (!a.ReadObject(&obj) || !obj) return false;
            if (auto* g = ON_Geometry::Cast(obj)) p.geometry.reset(g);
            else delete obj;
        }
        read.push_back(std::move(p));
    }
    // The values of this version's specs, those read put in by name (a value a later version added stays at its default).
    for (const ClonerParamSpec& s : specsOf) {
        ModParam p = paramFrom(s);
        for (const ModParam& r : read)
            if (lower(r.name) == lower(s.name) && r.type == s.type) p = r;
        ps.push_back(std::move(p));
    }
    return true;
}

}  // namespace

bool writeCloner(ON_BinaryArchive& a, const ClonerDef& d)
{
    if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
    bool ok = writeText(a, clonerModeName(d.mode)) && writeParams(a, d.params) && a.WriteInt(int(d.sources.size()));
    for (const ClonerSource& s : d.sources) ok = ok && a.WriteUuid(s.object) && a.WriteUuid(s.block);
    ok = ok && a.WriteInt(int(d.effectors.size()));
    for (const Effector& e : d.effectors) ok = ok && writeText(a, e.id) && writeText(a, effectorKindName(e.kind)) && a.WriteBool(e.enabled) && writeParams(a, e.params);
    ok = ok && a.WriteInt(d.nextId) && a.WriteUuid(d.container);
    return a.EndWrite3dmChunk() && ok;
}

std::shared_ptr<ClonerDef> readCloner(ON_BinaryArchive& a)
{
    int major = 0, minor = 0;
    if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return nullptr;
    auto d = std::make_shared<ClonerDef>();
    std::string mode;
    bool ok = major == 1 && readText(a, mode);
    const auto m = ok ? clonerModeNamed(mode) : std::nullopt;
    ok = ok && m.has_value();
    if (ok) d->mode = *m;
    ok = ok && readParams(a, d->params, specs());
    int ns = 0;
    ok = ok && a.ReadInt(&ns) && ns >= 0 && ns < 100000;
    for (int i = 0; ok && i < ns; ++i) {
        ClonerSource s;
        ok = a.ReadUuid(s.object) && a.ReadUuid(s.block);
        d->sources.push_back(s);
    }
    int ne = 0;
    ok = ok && a.ReadInt(&ne) && ne >= 0 && ne < 10000;
    for (int i = 0; ok && i < ne; ++i) {
        Effector e;
        std::string kind;
        ok = readText(a, e.id) && readText(a, kind) && a.ReadBool(&e.enabled);
        const auto k = ok ? effectorKindNamed(kind) : std::nullopt;
        ok = ok && k.has_value();
        if (ok) e.kind = *k;
        ok = ok && readParams(a, e.params, effectorParamSpecs(e.kind));
        if (ok) d->effectors.push_back(std::move(e));
    }
    ok = ok && a.ReadInt(&d->nextId) && a.ReadUuid(d->container);
    if (!a.EndRead3dmChunk()) ok = false;
    return ok ? d : nullptr;
}

// ---- words ------------------------------------------------------------------------------------------------------------------------

Info cloneInfo(const Clone& c)
{
    Info i = Info::mapOf();
    i.set("index", Info::of(c.index));
    i.set("at", Info::of(c.p));
    if (std::abs(c.s.x - c.s.y) < 1e-9 && std::abs(c.s.y - c.s.z) < 1e-9) i.set("scale", Info::of(c.s.x));
    else i.set("scale", Info::of(c.s));
    // Its turn as an axis and an angle (from its axes; none when it is not turned).
    const double tr = std::clamp((c.x.x + c.y.y + c.z.z - 1) / 2, -1.0, 1.0);
    const double ang = std::acos(tr);
    if (ang > 1e-9) {
        ON_3dVector ax(c.y.z - c.z.y, c.z.x - c.x.z, c.x.y - c.y.x);
        if (!ax.Unitize()) {  // 180 degrees: the axis from the matrix's diagonal
            ax = ON_3dVector(std::sqrt(std::max(0.0, (c.x.x + 1) / 2)), std::sqrt(std::max(0.0, (c.y.y + 1) / 2)), std::sqrt(std::max(0.0, (c.z.z + 1) / 2)));
            ax.Unitize();
        }
        i.set("turn", Info::listOf({Info::of(ax), Info::of(ang * 180 / ON_PI)}));
    }
    i.set("variant", Info::of(c.variant + 1));
    if (!c.visible) i.set("visible", Info::of(false));
    if (c.colour != ON_Color::UnsetColor) i.set("colour", Info::of(nodes::colourText(c.colour)));
    return i;
}

std::string clonerText(const ClonerDef& d)
{
    std::string s = clonerModeName(d.mode);
    for (const std::string& n : clonerModeParamNames(d.mode))
        if (const ModParam* p = d.param(n)) s += " " + n + "=" + paramWords(*p, nullptr);
    return s;
}

std::string effectorText(const Effector& e, const Document* doc)
{
    std::string s = e.id + " " + effectorKindName(e.kind) + (e.enabled ? "" : " (off)") + ":";
    const Effector def = defaultEffector(e.kind);
    for (const ModParam& p : e.params) {
        const ModParam* d = def.param(p.name);
        const bool changed = !d || !(paramWords(*d, nullptr) == paramWords(p, nullptr));
        if (changed || lower(p.name) == "strength") s += " " + p.name + "=" + paramWords(p, doc);
    }
    return s;
}

Info effectorsInfo(const Document& doc, const Object& o)
{
    Info i = Info::mapOf();
    const auto d = o.geometry ? clonerOf(*o.geometry) : nullptr;
    if (!d) return i;
    const auto clones = clonesOf(doc, o);
    i.set("base", Info::of(std::string("cloner ") + clonerModeName(d->mode) + ", " + std::to_string(clones ? clones->size() : 0) + " clones of " +
                           std::to_string(d->sources.size()) + " source(s); its effectors are its layers (layer=\"cloner\" sets its own values)"));
    Info cl = Info::mapOf();
    for (const std::string& n : clonerModeParamNames(d->mode))
        if (const ModParam* p = d->param(n)) cl.set(n, paramInfo(*p, &doc));
    i.set("cloner", cl);
    std::vector<Info> layers;
    for (size_t k = 0; k < d->effectors.size(); ++k) {
        const Effector& e = d->effectors[k];
        Info l = Info::mapOf();
        l.set("index", Info::of(int(k)));
        l.set("id", Info::of(e.id));
        l.set("type", Info::of(effectorKindName(e.kind)));
        l.set("on", Info::of(e.enabled));
        Info ps = Info::mapOf();
        for (const ModParam& p : e.params)
            if (lower(p.name) != "mask") ps.set(p.name, paramInfo(p, &doc));
        l.set("params", ps);
        if (const ModParam* m = e.param("Mask"); m && m->geometry) l.set("mask", Info::of("field " + paramWords(*m, &doc)));
        layers.push_back(l);
    }
    i.set("layers", Info::listOf(layers));
    return i;
}

Info clonerInfo(const Document& doc, const Object& o, int listUpTo)
{
    Info i = Info::mapOf();
    const auto d = o.geometry ? clonerOf(*o.geometry) : nullptr;
    if (!d) return i;
    i.set("mode", Info::of(clonerModeName(d->mode)));
    Info vals = Info::mapOf();
    for (const std::string& n : clonerModeParamNames(d->mode))
        if (const ModParam* p = d->param(n)) vals.set(n, paramInfo(*p, &doc));
    i.set("values", vals);
    std::vector<Info> srcs;
    for (size_t k = 0; k < d->sources.size(); ++k) {
        Info s = Info::mapOf();
        s.set("variant", Info::of(int(k + 1)));
        if (const Object* so = doc.findUuid(d->sources[k].object)) s.set("object", Info::of(int(so->id)));
        else s.set("object", Info::of("gone (its last shape kept in the variant block)"));
        if (const BlockDefinition* b = doc.block(d->sources[k].block)) s.set("block", Info::of(b->name));
        srcs.push_back(s);
    }
    i.set("sources", Info::listOf(srcs));
    std::vector<Info> effs;
    for (const Effector& e : d->effectors) effs.push_back(Info::of(effectorText(e, &doc)));
    i.set("effectors", Info::listOf(effs));
    const auto clones = clonesOf(doc, o);
    const size_t n = clones ? clones->size() : 0;
    i.set("count", Info::of(int(n)));
    if (!clones) return i;
    int shown = 0;
    std::map<int, int> perVariant;
    double smin = ON_DBL_MAX, smax = -ON_DBL_MAX;
    for (const Clone& c : *clones) {
        shown += c.visible;
        ++perVariant[c.variant + 1];
        smin = std::min({smin, c.s.x, c.s.y, c.s.z});
        smax = std::max({smax, c.s.x, c.s.y, c.s.z});
    }
    i.set("shown", Info::of(shown));
    i.set("hidden", Info::of(int(n) - shown));
    Info pv = Info::mapOf();
    for (const auto& [v, k] : perVariant) pv.set(std::to_string(v), Info::of(k));
    i.set("per_variant", pv);
    if (n) i.set("scale_range", Info::listOf({Info::of(smin), Info::of(smax)}));
    std::vector<Info> list;
    if (int(n) <= listUpTo) {
        for (const Clone& c : *clones) list.push_back(cloneInfo(c));
        i.set("clones", Info::listOf(list));
    } else {
        for (size_t k = 0; k < 10; ++k) list.push_back(cloneInfo((*clones)[k]));
        std::vector<Info> last;
        for (size_t k = n - 5; k < n; ++k) last.push_back(cloneInfo((*clones)[k]));
        i.set("first_clones", Info::listOf(list));
        i.set("last_clones", Info::listOf(last));
        i.set("more", Info::of("cloners op=clones id=" + std::to_string(o.id) + " from= count= lists them all"));
    }
    i.set("how", Info::of("cloners op=set changes its own values; modifiers id=" + std::to_string(o.id) +
                          " op=add type=Random|Index|Field|Aim|Push|Snap adds an effector, op=set layer=e1 params={...} changes one; cloners op=bake"));
    return i;
}

Info clonerKindsInfo()
{
    Info i = Info::mapOf();
    auto specInfo = [](const ClonerParamSpec& s) {
        Info p = Info::mapOf();
        p.set("name", Info::of(s.name));
        p.set("type", Info::of(modParamTypeName(s.type)));
        p.set("about", Info::of(s.about));
        p.set("default", Info::of(s.value));
        if (s.min < s.max) p.set("range", Info::listOf({Info::of(s.min), Info::of(s.max)}));
        return p;
    };
    std::vector<Info> modes;
    for (int m = 0; m <= int(ClonerMode::Object); ++m) {
        Info x = Info::mapOf();
        x.set("type", Info::of(kModeNames[m]));
        x.set("about", Info::of(clonerModeAbout(ClonerMode(m))));
        std::vector<Info> ps;
        for (const auto& s : specs())
            if (s.modes == kAll || (s.modes & M(ClonerMode(m)))) ps.push_back(specInfo(s));
        x.set("params", Info::listOf(ps));
        modes.push_back(x);
    }
    i.set("modes", Info::listOf(modes));
    std::vector<Info> kinds;
    for (int k = 0; k <= int(EffectorKind::Snap); ++k) {
        Info x = Info::mapOf();
        x.set("type", Info::of(kEffectorNames[k]));
        x.set("about", Info::of(effectorKindAbout(EffectorKind(k))));
        std::vector<Info> ps;
        for (const auto& s : effectorParamSpecs(EffectorKind(k))) ps.push_back(specInfo(s));
        x.set("params", Info::listOf(ps));
        kinds.push_back(x);
    }
    i.set("effectors", Info::listOf(kinds));
    return i;
}

}  // namespace dn
