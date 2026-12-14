// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C1: masses that are an existing building and the new parts added to it (MassRoles.h). The joints' sizes come
// from the nine round-2 case notes (docs/案例笔记/手法索引.md section 19): a shadow gap of a few decimetres where a new
// upper part meets an old base, a glazed link a couple of metres wide between an old front house and a new back one, a
// frame clear of the old walls by about a metre, a proud frame round a replaced face, a ring beam under a new roof.
#include "core/arch/MassRoles.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

#include "core/Document.h"
#include "core/UrbanPlan.h"
#include "core/arch/ArchStyle.h"

namespace dn::arch::roles {

namespace urban = dn::urban;
using bld::Pt;
using bld::Ring;
using bld::Region;

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool known(const std::string& r) { return r == "existing" || r == "new" || r == "heavy" || r == "light"; }

struct JointSpec {
    const char* relation;
    const char* type;
    double size, sizeMin, sizeMax, depth;
    const char* what;
};
// The joints by relation, the first the default; sizes in metres from the cases' ranges.
const JointSpec kJoints[] = {
    {"stack", "shadow_gap", 0.45, 0.3, 0.8, 0.6, "a dark band, size high, set depth back, between the old top and the new storeys"},
    {"stack", "overhang", 0.8, 0.3, 1.5, 0, "the new storeys reach size past the old walls all round, a dark soffit under them"},
    {"stack", "setback", 2.0, 1.0, 3.0, 0, "the new storeys set size back from the old walls, a glass rail round the terrace left on the old roof"},
    {"front_back", "glass_link", 2.4, 1.5, 4.0, 0.6, "the new part pulled back size from the old, a low glazed link between them, set depth in from each end"},
    {"front_back", "gap", 0.9, 0.5, 1.5, 0, "the new part pulled back size from the old: an open gap between them"},
    {"wrap", "clear_gap", 1.2, 0.6, 2.0, 0, "the new glazed skin kept size clear of the old walls; its floors stop short of the old building"},
    {"face", "frame", 0.45, 0.3, 0.8, 0.5, "the replaced face (side) in the new manner, inside a new frame size wide standing depth out"},
    {"roof", "ring_beam", 0.5, 0.3, 0.9, 0.12, "the new style's roof on a ring beam size high in the new colour, standing depth out of the old walls"},
    {"inside", "framed_openings", 0.2, 0.12, 0.4, 0.25, "an insertion in the new colour seen through the old openings, those on side framed size wide in the new colour"},
};

const JointSpec* specOf(const std::string& relation, const std::string& type)
{
    for (const JointSpec& s : kJoints)
        if (relation == s.relation && (type.empty() || type == s.type)) return &s;
    return nullptr;
}

std::string hex(int r, int g, int b)
{
    char t[8];
    std::snprintf(t, sizeof t, "#%02x%02x%02x", std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    return t;
}

bool rgbOf(const std::string& c, int out[3])
{
    if (c.size() != 7 || c[0] != '#') return false;
    for (int i = 0; i < 3; ++i) out[i] = std::stoi(c.substr(size_t(1 + 2 * i), 2), nullptr, 16);
    return true;
}

double colourDistance(const std::string& a, const std::string& b)
{
    int x[3], y[3];
    if (!rgbOf(a, x) || !rgbOf(b, y)) return 1e9;
    return std::sqrt(double((x[0] - y[0]) * (x[0] - y[0]) + (x[1] - y[1]) * (x[1] - y[1]) + (x[2] - y[2]) * (x[2] - y[2])));
}

std::string materialHex(const Json& style, const char* key)
{
    unsigned char rgb[3];
    if (!dn::arch::style::materialColour(style, key, rgb, nullptr)) return {};
    return hex(rgb[0], rgb[1], rgb[2]);
}

void deepMerge(Json& base, const Json& over)
{
    if (!base.isObject() || !over.isObject()) {
        base = over;
        return;
    }
    for (const auto& [k, v] : over.fields) {
        Json* mine = nullptr;
        for (auto& [bk, bv] : base.fields)
            if (bk == k) mine = &bv;
        if (mine && mine->isObject() && v.isObject()) deepMerge(*mine, v);
        else base.set(k, v);
    }
}

Json layer(const Json& style, const char* name)
{
    const Json* l = style.get(name);
    return l && l->isObject() ? *l : Json::object();
}

// The words of a move's on, with "existing" taken out; `had` says whether it was there.
std::string withoutExisting(const std::string& on, bool& had)
{
    std::istringstream in(on);
    std::string w, out;
    had = false;
    while (in >> w) {
        if (lower(w) == "existing") {
            had = true;
            continue;
        }
        out += (out.empty() ? "" : " ") + w;
    }
    return out;
}

// The style's moves split: those for the existing part (on: existing, the word taken out) and the rest.
void splitMoves(const Json* style, Json& forOld, Json& forNew)
{
    forOld = Json::array(), forNew = Json::array();
    const Json* mv = style ? style->get("moves") : nullptr;
    const Json* ops = mv && mv->isObject() ? mv->get("ops") : nullptr;
    if (!ops || !ops->isArray()) return;
    for (const Json& op : ops->items) {
        bool had = false;
        const std::string rest = withoutExisting(op.str("on"), had);
        if (!had) {
            forNew.push(op);
            continue;
        }
        Json o = op;
        if (rest.empty()) {
            // on: existing alone: every facade
            Json clean = Json::object();
            for (const auto& [k, v] : o.fields)
                if (k != "on") clean.set(k, v);
            o = clean;
        } else {
            o.set("on", Json::string(rest));
        }
        forOld.push(o);
    }
}

struct Finish {
    const char* name;
    const char* wall;
    const char* wallName;
    const char* trim;
    const char* frame;
    const char* roof;
    const char* arch;  // window heads
};
const Finish kFinishes[] = {
    {"brick", "#8e4c39", "old red brick", "#b8ab94", "#3b3934", "#4d4a46", "segmental"},
    {"render", "#d7cdb9", "old lime render", "#bcae95", "#4a4540", "#6a6159", "none"},
    {"stone", "#b3a791", "old rubble stone", "#9a8f7c", "#3d3a35", "#5b5651", "round"},
    {"concrete", "#a6a39c", "weathered concrete", "#8c8983", "#3a3c3e", "#6b6a67", "none"},
};
const Finish& finishOf(const std::string& n)
{
    for (const Finish& f : kFinishes)
        if (n == f.name) return f;
    return kFinishes[0];
}

Json mat(const std::string& name, const std::string& colour)
{
    Json m = Json::object();
    m.set("name", Json::string(name));
    m.set("colour", Json::string(colour));
    return m;
}

// ---- plan geometry

ON_BoundingBox boxOf(const Region& r, double z0, double z1)
{
    ON_BoundingBox b;
    for (const Pt& p : r.outer) b.Set(ON_3dPoint(p.x, p.y, z0), true), b.Set(ON_3dPoint(p.x, p.y, z1), true);
    return b;
}

double overlap1(double a0, double a1, double b0, double b1) { return std::max(0.0, std::min(a1, b1) - std::max(a0, b0)); }
double planOverlap(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    return overlap1(a.m_min.x, a.m_max.x, b.m_min.x, b.m_max.x) * overlap1(a.m_min.y, a.m_max.y, b.m_min.y, b.m_max.y);
}
double planArea(const ON_BoundingBox& a) { return (a.m_max.x - a.m_min.x) * (a.m_max.y - a.m_min.y); }

// A ring moved out by d (in: negative), its corners mitred; empty when it folds over.
Ring offsetRing(Ring r, double d)
{
    const size_t n = r.size();
    if (n < 3) return {};
    if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
    std::vector<ON_2dVector> nrm(n);
    for (size_t i = 0; i < n; ++i) {
        const ON_2dVector e = r[(i + 1) % n] - r[i];
        const double L = e.Length();
        if (!(L > 0)) return {};
        nrm[i] = ON_2dVector(e.y / L, -e.x / L);  // outward for a counterclockwise ring
    }
    Ring out;
    for (size_t i = 0; i < n; ++i) {
        const size_t p = (i + n - 1) % n;
        const ON_2dVector a = nrm[p], b = nrm[i];
        const double c = 1 + a * b;
        if (c < 1e-6) return {};
        const ON_2dVector m = (a + b) * (d / c);
        out.push_back(r[i] + m);
    }
    const double a0 = urban::signedArea(r), a1 = urban::signedArea(out);
    if (!(a1 > 0) || (d > 0 && a1 < a0) || (d < 0 && a1 > a0)) return {};
    return out;
}

// The box ring (rectangle) of a bounding box in plan, counterclockwise.
Ring rectRing(double x0, double y0, double x1, double y1) { return {Pt(x0, y0), Pt(x1, y0), Pt(x1, y1), Pt(x0, y1)}; }

bool isRect(const Region& r, double tol)
{
    if (!r.holes.empty()) return false;
    const Ring s = urban::simplify(r.outer, tol);
    if (s.size() != 4) return false;
    for (size_t i = 0; i < 4; ++i) {
        const ON_2dVector e = s[(i + 1) % 4] - s[i];
        if (std::fabs(e.x) > tol && std::fabs(e.y) > tol) return false;
    }
    return true;
}

std::unique_ptr<ON_Brep> boxBrep(double x0, double y0, double z0, double x1, double y1, double z1)
{
    if (!(x1 > x0) || !(y1 > y0) || !(z1 > z0)) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    bld::appendBox(*b, ON_3dPoint(x0, y0, z0), ON_3dVector(x1 - x0, 0, 0), ON_3dVector(0, y1 - y0, 0), ON_3dVector(0, 0, z1 - z0));
    return b;
}

void addBox(ON_Brep& b, double x0, double y0, double z0, double x1, double y1, double z1)
{
    if (!(x1 > x0) || !(y1 > y0) || !(z1 > z0)) return;
    bld::appendBox(b, ON_3dPoint(x0, y0, z0), ON_3dVector(x1 - x0, 0, 0), ON_3dVector(0, y1 - y0, 0), ON_3dVector(0, 0, z1 - z0));
}

std::unique_ptr<ON_Brep> prismBrep(const Ring& outer, const std::vector<Ring>& holes, double z0, double z1)
{
    if (outer.size() < 3 || !(z1 > z0)) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin.z = z0;
    pl.UpdateEquation();
    if (bld::appendPrism(*b, pl, outer, holes, ON_3dVector(0, 0, z1 - z0)) == 0) return nullptr;
    return b;
}

void addPiece(bld::Building& B, bld::Part part, int storey, const std::string& kind, std::unique_ptr<ON_Brep> b)
{
    if (!b || b->m_F.Count() == 0) return;
    bld::Piece p;
    p.part = part;
    p.storey = storey;
    p.kind = kind;
    p.function = B.function;
    p.brep = std::move(b);
    B.pieces.push_back(std::move(p));
}

std::string mm(double metres)
{
    char t[24];
    std::snprintf(t, sizeof t, "%.2g", metres);
    return t;
}

std::string metres(double v)
{
    char t[24];
    std::snprintf(t, sizeof t, "%.2f", v);
    std::string s = t;
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s + " m";
}

// The existing part nearest a new mass in plan (its index), -1 none.
int nearest(const ON_BoundingBox& nb, const std::vector<Built>& existing)
{
    int best = -1;
    double bd = 1e300;
    for (size_t i = 0; i < existing.size(); ++i) {
        const ON_BoundingBox eb = boxOf(existing[i].footprint, existing[i].z0, existing[i].top);
        const double dx = std::max({0.0, eb.m_min.x - nb.m_max.x, nb.m_min.x - eb.m_max.x});
        const double dy = std::max({0.0, eb.m_min.y - nb.m_max.y, nb.m_min.y - eb.m_max.y});
        const double d = dx * dx + dy * dy - planOverlap(nb, eb);
        if (d < bd) bd = d, best = int(i);
    }
    return best;
}

bool overlapsBox(const ON_BoundingBox& a, const ON_BoundingBox& b, double eps)
{
    return a.m_min.x < b.m_max.x - eps && a.m_max.x > b.m_min.x + eps && a.m_min.y < b.m_max.y - eps && a.m_max.y > b.m_min.y + eps &&
           a.m_min.z < b.m_max.z - eps && a.m_max.z > b.m_min.z + eps;
}

bool innerPart(const bld::Piece& p)
{
    using bld::Part;
    return p.part == Part::Slab || p.part == Part::Floor || p.part == Part::Partition || p.part == Part::Core || p.part == Part::Stair ||
           p.part == Part::Unit;
}

// The side's outward direction and the footprint box's edge: side S is the box's south edge, out to -y.
struct SideLine {
    int axis = 1;      // 0: the face runs along y (E, W), 1: along x (N, S)
    double at = 0;     // the face's x (E, W) or y (N, S)
    double sign = -1;  // out: +1 or -1 along the other axis
    double lo = 0, hi = 0;
};
SideLine sideOf(const ON_BoundingBox& b, const std::string& side)
{
    SideLine s;
    if (side == "N") s.axis = 1, s.at = b.m_max.y, s.sign = 1, s.lo = b.m_min.x, s.hi = b.m_max.x;
    else if (side == "E") s.axis = 0, s.at = b.m_max.x, s.sign = 1, s.lo = b.m_min.y, s.hi = b.m_max.y;
    else if (side == "W") s.axis = 0, s.at = b.m_min.x, s.sign = -1, s.lo = b.m_min.y, s.hi = b.m_max.y;
    else s.axis = 1, s.at = b.m_min.y, s.sign = -1, s.lo = b.m_min.x, s.hi = b.m_max.x;
    return s;
}
// A box on a face: along the face from a to b, out from the face line by o0..o1 (outward positive), z0..z1.
void faceBox(ON_Brep& br, const SideLine& s, double a, double b, double o0, double o1, double z0, double z1)
{
    const double p0 = s.at + s.sign * o0, p1 = s.at + s.sign * o1;
    const double lo = std::min(p0, p1), hi = std::max(p0, p1);
    if (s.axis == 1) addBox(br, a, lo, z0, b, hi, z1);
    else addBox(br, lo, a, z0, hi, b, z1);
}

}  // namespace

std::string roleOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings)
{
    std::string role;
    for (const std::string& t0 : tags) {
        const std::string t = lower(t0);
        if (known(t)) role = t;
        else if (t.rfind("role:", 0) == 0 && known(t.substr(5))) role = t.substr(5);
    }
    for (const auto& [k, v] : userStrings)
        if (k == "Arch.Role" && !v.empty()) role = lower(v);
    return role;
}

std::string relationOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings)
{
    std::string rel;
    const auto& names = relationNames();
    for (const std::string& t0 : tags) {
        const std::string t = lower(t0);
        if (t.rfind("relation:", 0) == 0 && std::find(names.begin(), names.end(), t.substr(9)) != names.end()) rel = t.substr(9);
    }
    for (const auto& [k, v] : userStrings)
        if (k == "Arch.Relation" && std::find(names.begin(), names.end(), lower(v)) != names.end()) rel = lower(v);
    return rel;
}

std::string functionOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings)
{
    std::string fn;
    auto take = [&](const std::string& w) {
        std::string f;
        if (!w.empty() && bld::readFunction(w, f) && f != "auto") fn = f;
    };
    for (const std::string& t0 : tags) {
        const std::string t = lower(t0);
        if (t.rfind("function:", 0) == 0) take(t.substr(9));
    }
    for (const auto& [k, v] : userStrings)
        if (k == "Arch.Function") take(lower(v));
    return fn;
}

dn::nodes::MassUse useOf(const std::vector<std::string>& tags, const std::vector<std::pair<std::string, std::string>>& userStrings)
{
    dn::nodes::MassUse u;
    u.function = functionOf(tags, userStrings);
    auto put = [&](const std::string& key, const std::string& v) {
        char* end = nullptr;
        const double x = std::strtod(v.c_str(), &end);
        const bool isNum = end && end != v.c_str() && *end == 0 && std::isfinite(x) && x > 0;
        if (key == "storeys" && isNum && x < 300) u.storeys = int(std::lround(x));
        else if (key == "ground_height" && isNum && x >= 2 && x <= 30) u.groundHeight = x;
        else if (key == "storey_height" && isNum && x >= 2 && x <= 30) u.storeyHeight = x;
        else if (key == "window_ratio" && isNum && x <= 0.95) u.windowRatio = x;
        else if (key == "window") {
            std::string w;
            if (!v.empty() && bld::readWindowType(v, w) && w != "auto") u.window = w;
        }
    };
    for (const std::string& t0 : tags) {
        const std::string t = lower(t0);
        const size_t c = t.find(':');
        if (c != std::string::npos) put(t.substr(0, c), t.substr(c + 1));
    }
    static const std::pair<const char*, const char*> kText[] = {{"Arch.Storeys", "storeys"}, {"Arch.GroundHeight", "ground_height"}, {"Arch.StoreyHeight", "storey_height"},
                                                               {"Arch.Window", "window"}, {"Arch.WindowRatio", "window_ratio"}};
    for (const auto& [k, v] : userStrings)
        for (const auto& [name, key] : kText)
            if (k == name) put(key, lower(v));
    return u;
}

const std::vector<std::string>& relationNames()
{
    static const std::vector<std::string> v{"stack", "front_back", "wrap", "face", "roof", "inside"};
    return v;
}

const std::vector<std::string>& jointTypes(const std::string& relation)
{
    static std::map<std::string, std::vector<std::string>> m;
    if (m.empty())
        for (const JointSpec& s : kJoints) m[s.relation].push_back(s.type);
    static const std::vector<std::string> none;
    const auto it = m.find(relation);
    return it == m.end() ? none : it->second;
}

std::vector<std::string> allJointTypes()
{
    std::vector<std::string> v;
    for (const JointSpec& s : kJoints) v.push_back(s.type);
    return v;
}

const std::vector<std::string>& finishes()
{
    static const std::vector<std::string> v{"brick", "render", "stone", "concrete"};
    return v;
}

Joint jointFor(const std::string& relation, const Json* joint, std::vector<std::string>& notes)
{
    Joint j;
    const std::string want = joint && joint->isObject() ? lower(joint->str("type")) : std::string();
    const JointSpec* s = specOf(relation, want);
    if (!s && !want.empty()) {
        s = specOf(relation, "");
        if (s) notes.push_back("the joint " + want + " is not one of " + relation + "'s; " + s->type + " instead");
    }
    if (!s) return j;
    j.type = s->type;
    j.size = s->size, j.depth = s->depth, j.sizeMin = s->sizeMin, j.sizeMax = s->sizeMax;
    if (joint && joint->isObject()) {
        if (const Json* v = joint->get("size"); v && v->isNumber()) {
            j.size = std::clamp(v->n, s->sizeMin, s->sizeMax);
            if (std::fabs(j.size - v->n) > 1e-9) notes.push_back("the joint's size " + metres(v->n) + " kept to " + metres(j.size) + " (" + s->type + ": " + mm(s->sizeMin) + " to " + mm(s->sizeMax) + " m)");
        }
        if (const Json* v = joint->get("depth"); v && v->isNumber()) j.depth = std::clamp(v->n, 0.0, 3.0);
        if (const std::string sd = joint->str("side"); !sd.empty()) {
            std::string u = sd;
            for (char& c : u) c = char(std::toupper(static_cast<unsigned char>(c)));
            if (u == "N" || u == "E" || u == "S" || u == "W") j.side = u;
            else notes.push_back("the joint's side " + sd + " is not N, E, S or W; S used");
        }
        j.colour = joint->str("colour");
    }
    return j;
}

std::string relationsText()
{
    std::ostringstream o;
    o << "Old and new (card 74C1): a mass tagged existing (name_object add_tags=[\"existing\"], or user text Arch.Role=existing) is built in an "
         "existing manner (roles.finish brick, render, stone or concrete; or roles.existing.style a style of its own; roles.existing laid over it); "
         "the style's moves skip it unless their on says existing (\"on\": \"existing S\"). The other masses are new (roles.new laid over the style). "
         "roles.relation (or the mass's Arch.Relation, or read from where the masses stand) and roles.joint {type, size, depth, side, colour}:\n";
    std::string rel;
    for (const JointSpec& s : kJoints) {
        if (rel != s.relation) o << (rel.empty() ? "" : "\n") << "- " << s.relation << ":", rel = s.relation;
        o << " " << s.type << (rel == s.relation && s.type == jointTypes(rel).front() ? " (default)" : "") << " (size " << mm(s.size) << " m, " << mm(s.sizeMin) << "-"
          << mm(s.sizeMax) << "): " << s.what << ";";
    }
    o << "\nMeasures for checks: existing_share (the share of the facades built in the existing manner), joint_gap (the joint's size, metres; 0: none).";
    return o.str();
}

Plan plan(const Json* style, const std::vector<MassView>& masses, double unit, double tol)
{
    Plan p;
    p.unit = unit > 0 ? unit : 1;
    p.roleOf.assign(masses.size(), std::string());
    std::vector<size_t> olds, news;
    for (size_t i = 0; i < masses.size(); ++i)
        if (masses[i].role == "existing") olds.push_back(i);
    if (olds.empty()) return p;
    p.on = true;
    for (size_t i = 0; i < masses.size(); ++i) {
        p.roleOf[i] = masses[i].role == "existing" ? "existing" : "new";
        if (p.roleOf[i] == "new") news.push_back(i);
    }
    const Json* roles = style ? style->get("roles") : nullptr;
    if (roles && !roles->isObject()) roles = nullptr;
    // the relation: the style's, else said on a mass, else read from the masses
    const std::string fromStyle = roles ? lower(roles->str("relation")) : std::string();
    std::string fromMass;
    for (const MassView& m : masses)
        if (!m.relation.empty()) fromMass = m.relation;
    if (!fromStyle.empty()) p.relation = fromStyle, p.relationFrom = "the style's roles.relation";
    else if (!fromMass.empty()) p.relation = fromMass, p.relationFrom = "said on the mass (Arch.Relation)";
    else if (!news.empty()) {
        const MassView& n = masses[news.front()];
        const ON_BoundingBox nb = boxOf(n.footprint, n.z0, n.z0 + n.height);
        std::string guess;
        for (size_t o : olds) {
            const MassView& e = masses[o];
            const ON_BoundingBox eb = boxOf(e.footprint, e.z0, e.z0 + e.height);
            const double ov = planOverlap(nb, eb), slack = 0.6 * p.unit;
            if (n.z0 >= e.z0 + e.height - slack && ov > 0.3 * std::min(planArea(nb), planArea(eb))) guess = "stack";
            else if (nb.m_min.x >= eb.m_min.x - tol && nb.m_max.x <= eb.m_max.x + tol && nb.m_min.y >= eb.m_min.y - tol && nb.m_max.y <= eb.m_max.y + tol &&
                     n.z0 + n.height <= e.z0 + e.height + tol)
                guess = "inside";
            else if (ov > 0.3 * planArea(eb) && n.z0 <= e.z0 + slack && n.z0 + n.height > e.z0 + e.height - tol) guess = "wrap";
            else {
                const double dx = std::max({0.0, eb.m_min.x - nb.m_max.x, nb.m_min.x - eb.m_max.x});
                const double dy = std::max({0.0, eb.m_min.y - nb.m_max.y, nb.m_min.y - eb.m_max.y});
                if (std::max(dx, dy) < 6 * p.unit) guess = "front_back";
            }
            if (!guess.empty()) break;
        }
        p.relation = guess;
        if (!guess.empty()) p.relationFrom = "read from where the masses stand";
    }
    const auto& names = relationNames();
    if (!p.relation.empty() && std::find(names.begin(), names.end(), p.relation) == names.end()) {
        p.notes.push_back("the relation " + p.relation + " is none of stack, front_back, wrap, face, roof, inside; the old and new built side by side");
        p.relation.clear();
    }
    if (!p.relation.empty()) {
        p.joint = jointFor(p.relation, roles ? roles->get("joint") : nullptr, p.notes);
        if ((p.relation == "stack" || p.relation == "front_back" || p.relation == "wrap") && news.empty())
            p.notes.push_back("the relation " + p.relation + " needs a new mass next to the existing one (none given): the existing built alone");
    }
    p.finish = roles ? lower(roles->str("finish", "brick")) : std::string("brick");
    if (std::find(finishes().begin(), finishes().end(), p.finish) == finishes().end()) p.finish = "brick";
    p.existing = existingStyle(style, p.relation, p.finish, p.unit);
    p.fresh = newStyle(style, p.relation);
    // the colours the joints take: the old wall's, and the new parts' own (kept apart from the old)
    p.oldColour = materialHex(p.existing, "wall");
    if (p.oldColour.empty()) p.oldColour = finishOf(p.finish).wall;
    for (const char* k : {"metal", "frame", "wall", "trim"}) {
        const std::string c = materialHex(p.fresh, k);
        if (!c.empty() && colourDistance(c, p.oldColour) > 70) {
            p.newColour = c;
            break;
        }
    }
    if (p.newColour.empty()) p.newColour = colourDistance("#e8e5de", p.oldColour) > 70 ? "#e8e5de" : "#2e3134";
    // inside: the insertion is seen through dark glass, so it is light when the new colour is dark
    if (p.relation == "inside") {
        int c[3];
        if (rgbOf(p.newColour, c) && 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2] < 110) p.newColour = "#ece8df";
    }
    // one face replaced: that facade's windows and wall in the new manner
    if (p.relation == "face") {
        std::string win = lower(dn::arch::style::text(p.fresh, "composition", "window", ""));
        if (win.empty() || win == "auto" || win == "punched" || win == "none" || win == "lattice" || win.find('=') != std::string::npos) win = "curtain";
        std::string per;
        for (const char* sd : {"N", "E", "S", "W"}) per += (per.empty() ? "" : " ") + std::string(sd) + "=" + (p.joint.side == sd ? win : std::string("punched"));
        Json comp = layer(p.existing, "composition");
        comp.set("window", Json::string(per));
        p.existing.set("composition", comp);
        std::string wc = materialHex(p.fresh, "wall");
        if (wc.empty() || colourDistance(wc, p.oldColour) < 70) wc = p.newColour;
        Json mats = layer(p.existing, "materials");
        Json by = layer(mats, "wall_by_side");
        by.set(p.joint.side, mat("new " + std::string(win == "curtain" ? "glass face" : "face"), wc));
        mats.set("wall_by_side", by);
        p.existing.set("materials", mats);
    }
    if (p.joint.colour == "existing") {
        int c[3];
        if (rgbOf(p.oldColour, c)) p.joint.colour = hex((c[0] + 128) / 2, (c[1] + 128) / 2, (c[2] + 128) / 2);
    } else if (!p.joint.colour.empty() && !(p.joint.colour.size() == 7 && p.joint.colour[0] == '#')) {
        p.notes.push_back("the joint's colour " + p.joint.colour + " is neither #rrggbb nor existing; its own used");
        p.joint.colour.clear();
    }
    return p;
}

Json existingStyle(const Json* style, const std::string& relation, const std::string& finish, double /*unit*/)
{
    const Json* roles = style ? style->get("roles") : nullptr;
    const Json* own = roles && roles->isObject() ? roles->get("existing") : nullptr;
    if (own && !own->isObject()) own = nullptr;
    Json out;
    std::string why;
    const std::string base = own ? own->str("style") : std::string();
    bool ownStyle = false;
    if (!base.empty() && dn::arch::style::resolve(base, out, why)) ownStyle = true;
    else if (!dn::arch::style::resolve("neutral", out, why)) out = Json::object();
    if (!ownStyle) {
        const Finish& f = finishOf(finish);
        // the plain old building: its storeys as tall as the style's, thick walls, punched windows, no balconies
        Json prop = Json::object();
        if (style)
            if (const Json* sp = style->get("proportion"); sp && sp->isObject())
                for (const char* k : {"ground_height", "typical_height", "top_height", "slab"})
                    if (const Json* v = sp->get(k); v && v->isNumber()) prop.set(k, *v);
        prop.set("wall", Json::number(0.45));
        prop.set("window_shape", Json::number(1.7));
        out.set("proportion", prop);
        Json comp = Json::object();
        comp.set("window", Json::string("punched"));
        comp.set("window_ratio", Json::number(relation == "inside" ? 0.3 : 0.22));
        comp.set("facade", Json::string("windows"));
        comp.set("corners", Json::string("solid"));
        comp.set("slab_edge", Json::string("hidden"));
        comp.set("window_arch", Json::string(f.arch));
        comp.set("cornice", Json::number(relation == "stack" ? 0.0 : 0.2));
        comp.set("entry", Json::string("none"));
        out.set("composition", comp);
        Json el = Json::object();
        el.set("balconies", Json::string("none"));
        el.set("canopy", Json::number(0));
        out.set("elements", el);
        Json roof = Json::object();
        roof.set("type", Json::string("flat"));
        roof.set("parapet", Json::number(relation == "stack" ? 0.0 : 0.6));
        out.set("roof", roof);
        Json mats = Json::object();
        mats.set("wall", mat(f.wallName, f.wall));
        mats.set("base", mat(f.wallName, f.wall));
        mats.set("trim", mat("stone sills and copings", f.trim));
        mats.set("frame", mat("old painted frames", f.frame));
        mats.set("roof", mat("old roofing", f.roof));
        out.set("materials", mats);
    }
    // only the roof new: the style's roof on the old walls
    if (relation == "roof" && style) {
        Json roof = layer(*style, "roof");
        if (roof.str("type", "flat") == "flat") roof.set("type", Json::string("gable")), roof.set("pitch", Json::number(roof.num("pitch", 30)));
        if (roof.num("overhang", 0) < 0.6) roof.set("overhang", Json::number(0.8));
        roof.set("parapet", Json::number(0));
        out.set("roof", roof);
        Json mats = layer(out, "materials");
        std::string rc = materialHex(*style, "roof");
        if (rc.empty() || colourDistance(rc, materialHex(out, "wall")) < 40) rc = "#3f4448";
        const Json* sm = style->get("materials");
        const Json* r0 = sm && sm->isObject() ? sm->get("roof") : nullptr;
        mats.set("roof", mat(r0 && r0->isObject() && !r0->str("name").empty() ? r0->str("name") : std::string("new standing-seam metal"), rc));
        out.set("materials", mats);
    }
    // roles.existing laid over (its style named above)
    if (own) {
        Json o = *own;
        Json clean = Json::object();
        for (const auto& [k, v] : o.fields)
            if (k != "style") clean.set(k, v);
        deepMerge(out, clean);
    }
    // the moves: those that say on: existing (the existing style's own kept when it is a style of its own)
    Json forOld, forNew;
    splitMoves(style, forOld, forNew);
    Json mv = layer(out, "moves");
    Json ops = ownStyle && mv.get("ops") && mv.get("ops")->isArray() ? *mv.get("ops") : Json::array();
    for (const Json& op : forOld.items) ops.push(op);
    mv.set("ops", ops);
    out.set("moves", mv);
    // read as the building's style (apply_move finds the style by the pieces' Arch.Style)
    out.set("id", Json::string(style && !style->str("id").empty() ? style->str("id") : std::string("neutral")));
    return out;
}

Json newStyle(const Json* style, const std::string& relation)
{
    Json out = style ? *style : Json::object();
    Json forOld, forNew;
    splitMoves(style, forOld, forNew);
    if (style && style->get("moves")) {
        Json mv = layer(out, "moves");
        mv.set("ops", forNew);
        out.set("moves", mv);
    }
    if (const Json* roles = style ? style->get("roles") : nullptr; roles && roles->isObject())
        if (const Json* r = roles->get("new"); r && r->isObject()) deepMerge(out, *r);
    if (relation == "wrap") {
        Json comp = layer(out, "composition");
        const Json* rn = style && style->get("roles") ? style->get("roles")->get("new") : nullptr;
        const Json* rc = rn && rn->isObject() ? rn->get("composition") : nullptr;
        if (!(rc && rc->isObject() && rc->get("facade"))) comp.set("facade", Json::string("curtainwall"));
        out.set("composition", comp);
        // the skin keeps its clearance: no plan-changing mass operations or curved form on it
        if (const Json* ms = out.get("massing"); ms && ms->isObject()) {
            Json keep = Json::object();
            for (const auto& [k, v] : ms->fields)
                if (k != "ops" && k != "form") keep.set(k, v);
            out.set("massing", keep);
        }
    }
    return out;
}

Built builtOf(const bld::Input& in, const bld::Building& B)
{
    Built b;
    b.footprint = in.footprint;
    b.z0 = in.z0;
    b.top = in.z0 + B.height;
    b.wallTop = !B.storeys.empty() ? B.storeys.back().z + B.storeys.back().height : b.top;
    return b;
}

void adjustNew(const Plan& p, bld::Input& in, const std::vector<Built>& existing, std::vector<std::string>& notes)
{
    if (!p.on || existing.empty() || p.relation.empty()) return;
    const double m = p.unit, tol = 0.01 * m;
    const ON_BoundingBox nb = boxOf(in.footprint, in.z0, in.z0 + in.height);
    const int ei = nearest(nb, existing);
    if (ei < 0) return;
    const Built& e = existing[size_t(ei)];
    const ON_BoundingBox eb = boxOf(e.footprint, e.z0, e.top);
    const Joint& j = p.joint;
    if (p.relation == "stack") {
        const double top = in.z0 + in.height;
        double z0 = std::max(in.z0, e.top);
        if (j.type == "shadow_gap") z0 = e.top + j.size * m;
        if (top - z0 < 2.4 * m) {
            notes.push_back("old and new: the new mass is too low over the old one for its storeys; it is built from the old top");
            z0 = e.top;
        }
        if (std::fabs(z0 - in.z0) > tol) {
            in.height = top - z0;
            in.z0 = z0;
            in.storeys = 0;
        }
        if (j.type == "overhang" || j.type == "setback") {
            const double d = (j.type == "overhang" ? 1 : -1) * j.size * m;
            const Ring r = offsetRing(in.footprint.outer, d);
            if (!r.empty()) {
                in.footprint.outer = r;
                in.hints.clear();
            } else {
                notes.push_back("old and new: the new storeys could not be " + std::string(d > 0 ? "grown" : "set back") + " by " + metres(j.size) + " (the plan folds over)");
            }
        }
        return;
    }
    if (p.relation == "front_back") {
        // which side of the old one it stands on, and how far off it is now
        const double gapX = std::max(nb.m_min.x - eb.m_max.x, eb.m_min.x - nb.m_max.x);
        const double gapY = std::max(nb.m_min.y - eb.m_max.y, eb.m_min.y - nb.m_max.y);
        const bool alongX = gapX >= gapY;  // the gap runs across x: the new one east or west of the old
        const double gap = alongX ? gapX : gapY;
        const double want = j.size * m;
        if (gap >= want - tol) return;
        const double move = want - std::max(gap, 0.0);
        const bool after = alongX ? nb.m_min.x + nb.m_max.x > eb.m_min.x + eb.m_max.x : nb.m_min.y + nb.m_max.y > eb.m_min.y + eb.m_max.y;
        // the cut line: the near face moved back by `move` (from where it would touch the old one)
        const double nearFace = alongX ? (after ? std::max(nb.m_min.x, eb.m_max.x) : std::min(nb.m_max.x, eb.m_min.x))
                                       : (after ? std::max(nb.m_min.y, eb.m_max.y) : std::min(nb.m_max.y, eb.m_min.y));
        const double cut = nearFace + (after ? move : -move) + (gap < 0 ? 0 : 0);
        const Pt at = alongX ? Pt(cut, 0) : Pt(0, cut);
        const ON_2dVector dir = alongX ? ON_2dVector(0, 1) : ON_2dVector(1, 0);
        const auto parts = urban::splitByLine(in.footprint, at, dir, tol);
        const Region* keep = nullptr;
        for (const Region& r : parts) {
            const Pt c = urban::centroid(r.outer);
            const double v = alongX ? c.x : c.y;
            if ((after && v > cut) || (!after && v < cut))
                if (!keep || r.area() > keep->area()) keep = &r;
        }
        if (!keep || keep->area() < 0.3 * in.footprint.area()) {
            notes.push_back("old and new: the new part is too small to pull back " + metres(j.size) + " from the old one; it is left where it is");
            return;
        }
        in.footprint = *keep;
        notes.push_back("old and new: the new part pulled back " + metres(move / m) + " from the old one for the " + (j.type == "glass_link" ? "glass link" : "gap"));
        return;
    }
    if (p.relation == "wrap") {
        // a rectangle round the old: each side that encloses it kept the joint's size clear
        if (!isRect(in.footprint, tol)) return;
        double x0 = nb.m_min.x, y0 = nb.m_min.y, x1 = nb.m_max.x, y1 = nb.m_max.y;
        const double c = j.size * m;
        if (x0 <= eb.m_min.x + tol) x0 = std::min(x0, eb.m_min.x - c);
        if (y0 <= eb.m_min.y + tol) y0 = std::min(y0, eb.m_min.y - c);
        if (x1 >= eb.m_max.x - tol) x1 = std::max(x1, eb.m_max.x + c);
        if (y1 >= eb.m_max.y - tol) y1 = std::max(y1, eb.m_max.y + c);
        if (std::fabs(x0 - nb.m_min.x) + std::fabs(y0 - nb.m_min.y) + std::fabs(x1 - nb.m_max.x) + std::fabs(y1 - nb.m_max.y) > tol) {
            in.footprint.outer = rectRing(x0, y0, x1, y1);
            in.hints.clear();
            notes.push_back("old and new: the new skin kept " + metres(j.size) + " clear of the old walls");
        }
    }
}

void prepareExisting(const Plan& p, bld::Input& in)
{
    if (!p.on || (p.relation != "face" && p.relation != "inside")) return;
    const ON_2dVector out = p.joint.side == "N" ? ON_2dVector(0, 1) : p.joint.side == "E" ? ON_2dVector(1, 0) : p.joint.side == "W" ? ON_2dVector(-1, 0) : ON_2dVector(0, -1);
    Ring r = in.footprint.outer;
    if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
    std::string win = lower(dn::arch::style::text(p.existing, "composition", "window", ""));
    const size_t at = win.find(p.joint.side == "N" ? "n=" : p.joint.side == "E" ? "e=" : p.joint.side == "W" ? "w=" : "s=");
    std::string type = "curtain";
    if (at != std::string::npos) type = win.substr(at + 2, win.find(' ', at) == std::string::npos ? std::string::npos : win.find(' ', at) - at - 2);
    // inside: the side's old windows opened wider (punched still), so the insertion shows through them
    const double ratio = p.relation == "inside" ? 0.45 : 0.85;
    if (p.relation == "inside") type = "punched";
    for (size_t i = 0; i < r.size(); ++i) {
        const Pt a = r[i], b = r[(i + 1) % r.size()];
        ON_2dVector e = b - a;
        const double L = e.Length();
        if (!(L > 0)) continue;
        const ON_2dVector n(e.y / L, -e.x / L);  // outward
        if (n * out < 0.9) continue;
        bool merged = false;
        for (auto& h : in.hints) {
            const ON_2dVector d = h.b - h.a;
            const double ld = d.Length();
            if (!(ld > 0) || (d / ld) * (e / L) < 0.999 || std::fabs((h.a - a) * n) > 0.05 * p.unit) continue;
            if (!h.hint.party) h.hint.window = type, h.hint.windowRatio = ratio;
            merged = true;
        }
        if (!merged) {
            bld::Input::EdgeHint h;
            h.a = a, h.b = b;
            h.hint.window = type;
            h.hint.windowRatio = ratio;
            in.hints.push_back(h);
        }
    }
}

void finishExisting(const Plan& p, const bld::Input& in, bld::Building& B, const std::vector<MassView>& newMasses)
{
    if (!p.on) return;
    const double m = p.unit;
    const Built e = builtOf(in, B);
    const ON_BoundingBox eb = boxOf(in.footprint, e.z0, e.top);
    const Joint& j = p.joint;
    const std::string colour = !j.colour.empty() ? j.colour : p.newColour;
    if (p.relation == "face") {
        // the replaced face inside a proud frame: two jambs and a head, standing depth out
        const SideLine s = sideOf(eb, j.side);
        const double w = j.size * m, d = std::max(j.depth, 0.1) * m;
        auto br = std::make_unique<ON_Brep>();
        faceBox(*br, s, s.lo - w * 0.5, s.lo + w * 0.5, -0.5 * w, d, e.z0, e.wallTop + w);
        faceBox(*br, s, s.hi - w * 0.5, s.hi + w * 0.5, -0.5 * w, d, e.z0, e.wallTop + w);
        faceBox(*br, s, s.lo + w * 0.5, s.hi - w * 0.5, -0.5 * w, d, e.wallTop, e.wallTop + w);
        addPiece(B, bld::Part::Frame, int(B.storeys.size()), "joint-frame" + colour, std::move(br));
        return;
    }
    if (p.relation == "roof") {
        // the ring beam under the new roof
        const double h = j.size * m, d = std::max(j.depth, 0.02) * m;
        const Ring out = offsetRing(in.footprint.outer, d), inn = offsetRing(in.footprint.outer, -0.3 * m);
        if (!out.empty() && !inn.empty()) {
            Ring hole = inn;
            std::reverse(hole.begin(), hole.end());
            addPiece(B, bld::Part::Frame, int(B.storeys.size()), "joint-ring" + colour, prismBrep(out, {hole}, e.wallTop - h, e.wallTop));
        }
        return;
    }
    if (p.relation == "inside") {
        // the insertion: the new masses (built as plain solids by the caller), else one inset from the old walls
        ON_BoundingBox ib;
        for (const MassView& n : newMasses) ib.Union(boxOf(n.footprint, n.z0, n.z0 + n.height));
        if (!ib.IsValid()) {
            const double H = e.wallTop - e.z0;
            const double inset = std::max(1.5 * m, 0.18 * std::min(eb.m_max.x - eb.m_min.x, eb.m_max.y - eb.m_min.y));
            const Ring r = offsetRing(in.footprint.outer, -inset);
            if (!r.empty()) {
                MassView mv;
                mv.footprint.outer = r;
                mv.z0 = e.z0 + 0.3 * m;
                mv.height = std::max(2.4 * m, std::min(0.62 * H, H - 1.2 * m));
                ib = boxOf(mv.footprint, mv.z0, mv.z0 + mv.height);
                bld::Piece ins = insertion(p, mv);
                if (ins.brep) B.pieces.push_back(std::move(ins));
            }
        }
        // the old floors and inner parts through it taken away
        if (ib.IsValid())
            B.pieces.erase(std::remove_if(B.pieces.begin(), B.pieces.end(),
                                          [&](const bld::Piece& x) {
                                              if (!x.brep || !innerPart(x) || isJointKind(x.kind)) return false;
                                              const ON_BoundingBox xb = x.brep->BoundingBox();
                                              return xb.m_min.z > e.z0 + 0.05 * m && overlapsBox(xb, ib, 0.01 * m);
                                          }),
                           B.pieces.end());
        // the openings on the side framed in the new colour
        const SideLine s = sideOf(eb, j.side);
        const double w = j.size * m, d = std::max(j.depth, 0.05) * m;
        auto br = std::make_unique<ON_Brep>();
        int framed = 0;
        // the panes: a storey's glass is one piece, each pane a face flat across the side's axis near its line
        std::set<std::tuple<long long, long long, long long, long long>> panes;
        for (const bld::Piece& x : B.pieces) {
            if (x.part != bld::Part::Glass || !x.brep) continue;
            for (int fi = 0; fi < x.brep->m_F.Count(); ++fi) {
                const ON_BoundingBox fb = x.brep->m_F[fi].BoundingBox();
                const double t = s.axis == 1 ? fb.m_max.y - fb.m_min.y : fb.m_max.x - fb.m_min.x;
                const double at = s.axis == 1 ? fb.m_min.y : fb.m_min.x;
                if (t > 0.005 * m || std::fabs(at - s.at) > 1.0 * m) continue;
                const double a = s.axis == 1 ? fb.m_min.x : fb.m_min.y, b = s.axis == 1 ? fb.m_max.x : fb.m_max.y;
                if (b - a < 0.2 * m || b - a > 6 * m || fb.m_max.z - fb.m_min.z < 0.3 * m) continue;  // not a punched window's pane
                panes.insert({std::llround(a / (0.01 * m)), std::llround(b / (0.01 * m)), std::llround(fb.m_min.z / (0.01 * m)), std::llround(fb.m_max.z / (0.01 * m))});
            }
        }
        for (const auto& [ia, ib, iz0, iz1] : panes) {
            const double a = double(ia) * 0.01 * m, b = double(ib) * 0.01 * m, z0 = double(iz0) * 0.01 * m, z1 = double(iz1) * 0.01 * m;
            faceBox(*br, s, a - w, a, -0.1 * m, d, z0 - w, z1 + w);
            faceBox(*br, s, b, b + w, -0.1 * m, d, z0 - w, z1 + w);
            faceBox(*br, s, a, b, -0.1 * m, d, z1, z1 + w);
            faceBox(*br, s, a, b, -0.1 * m, d, z0 - w, z0);
            ++framed;
        }
        if (framed > 0) addPiece(B, bld::Part::Frame, 0, "joint-opening" + colour, std::move(br));
    }
}

void finishNew(const Plan& p, const bld::Input& in, bld::Building& B, const std::vector<Built>& existing)
{
    if (!p.on || existing.empty() || p.relation.empty()) return;
    const double m = p.unit;
    const ON_BoundingBox nb = boxOf(in.footprint, in.z0, in.z0 + B.height);
    const int ei = nearest(nb, existing);
    if (ei < 0) return;
    const Built& e = existing[size_t(ei)];
    const ON_BoundingBox eb = boxOf(e.footprint, e.z0, e.top);
    const Joint& j = p.joint;
    const std::string dark = !j.colour.empty() ? j.colour : std::string("#232527");
    if (p.relation == "stack") {
        if (j.type == "shadow_gap" && in.z0 > e.top + 0.01 * m) {
            // the dark band between: the new plan set in by depth (and inside the old one)
            Ring r = offsetRing(in.footprint.outer, -std::max(j.depth, 0.1) * m);
            if (r.empty()) r = offsetRing(e.footprint.outer, -std::max(j.depth, 0.1) * m);
            addPiece(B, bld::Part::Wall, 0, "joint-shadow" + dark, prismBrep(r, {}, e.top, in.z0));
        } else if (j.type == "overhang") {
            // a thin dark soffit under the part reaching past the old walls
            Ring hole = e.footprint.outer;
            if (urban::signedArea(hole) > 0) std::reverse(hole.begin(), hole.end());
            addPiece(B, bld::Part::Frame, 0, "joint-soffit" + dark, prismBrep(in.footprint.outer, {hole}, in.z0 - 0.06 * m, in.z0));
        } else if (j.type == "setback") {
            // a glass rail round the old roof's edge
            const Ring out = e.footprint.outer, inn = offsetRing(out, -0.05 * m);
            if (!inn.empty()) {
                Ring hole = inn;
                std::reverse(hole.begin(), hole.end());
                Ring o = out;
                if (urban::signedArea(o) < 0) std::reverse(o.begin(), o.end());
                addPiece(B, bld::Part::Glass, 0, "joint-rail", prismBrep(o, {hole}, e.top, e.top + 1.05 * m));
            }
        }
        return;
    }
    if (p.relation == "front_back" && j.type == "glass_link") {
        // a low glazed box across the gap, set in from the ends of the shared length
        const double gapX = std::max(nb.m_min.x - eb.m_max.x, eb.m_min.x - nb.m_max.x);
        const double gapY = std::max(nb.m_min.y - eb.m_max.y, eb.m_min.y - nb.m_max.y);
        const bool alongX = gapX >= gapY;
        const double a0 = alongX ? std::max(nb.m_min.y, eb.m_min.y) : std::max(nb.m_min.x, eb.m_min.x);
        const double a1 = alongX ? std::min(nb.m_max.y, eb.m_max.y) : std::min(nb.m_max.x, eb.m_max.x);
        const double inset = std::min(std::max(j.depth, 0.0) * m, 0.25 * (a1 - a0));
        const double s0 = a0 + inset, s1 = a1 - inset;
        const double g0 = alongX ? std::min(nb.m_min.x, eb.m_max.x) : std::min(nb.m_min.y, eb.m_max.y);
        double g1 = alongX ? std::max(nb.m_min.x, eb.m_max.x) : std::max(nb.m_min.y, eb.m_max.y);
        double lo = g0, hi = g1;
        if (alongX && nb.m_max.x < eb.m_min.x) lo = nb.m_max.x, hi = eb.m_min.x;
        if (!alongX && nb.m_max.y < eb.m_min.y) lo = nb.m_max.y, hi = eb.m_min.y;
        (void)g1;
        if (!(s1 - s0 > 1.2 * m) || !(hi - lo > 0.2 * m)) return;
        const double z0 = std::max(in.z0, e.z0);
        const double H = std::min({e.wallTop - e.z0, in.z0 + B.height - z0, std::max(3.6 * m, (B.storeys.empty() ? 3.6 * m : B.storeys.front().height) + 0.2 * m)});
        const double roof = 0.3 * m;
        auto glass = alongX ? boxBrep(lo, s0, z0, hi, s1, z0 + H - roof) : boxBrep(s0, lo, z0, s1, hi, z0 + H - roof);
        addPiece(B, bld::Part::Glass, 0, "joint-link", std::move(glass));
        auto lid = std::make_unique<ON_Brep>();
        if (alongX) addBox(*lid, lo, s0 - 0.1 * m, z0 + H - roof, hi, s1 + 0.1 * m, z0 + H);
        else addBox(*lid, s0 - 0.1 * m, lo, z0 + H - roof, s1 + 0.1 * m, hi, z0 + H);
        addPiece(B, bld::Part::Frame, 0, "joint-link" + std::string(j.colour.empty() ? "#2e3033" : j.colour), std::move(lid));
        return;
    }
    if (p.relation == "wrap") {
        // the new building's floors and inner parts where the old one stands taken away (up to the old top)
        ON_BoundingBox keepOut = eb;
        keepOut.m_max.z = e.top + 0.05 * m;
        B.pieces.erase(std::remove_if(B.pieces.begin(), B.pieces.end(),
                                      [&](const bld::Piece& x) {
                                          if (!x.brep || !innerPart(x)) return false;
                                          return overlapsBox(x.brep->BoundingBox(), keepOut, 0.01 * m);
                                      }),
                       B.pieces.end());
    }
}

bld::Piece insertion(const Plan& p, const MassView& mv)
{
    bld::Piece out;
    out.part = bld::Part::Wall;
    out.kind = "insert" + (!p.joint.colour.empty() ? p.joint.colour : p.newColour);
    out.brep = prismBrep(mv.footprint.outer, mv.footprint.holes, mv.z0, mv.z0 + mv.height);
    return out;
}

bool isJointKind(const std::string& kind) { return kind.rfind("joint", 0) == 0 || kind.rfind("insert", 0) == 0; }

namespace {
std::string textOf(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
// A brep's area by its loops' polygons (planar faces, straight edges).
double loopArea(const ON_Brep& b)
{
    double total = 0;
    for (int li = 0; li < b.m_L.Count(); ++li) {
        const ON_BrepLoop& L = b.m_L[li];
        std::vector<ON_3dPoint> pts;
        for (int k = 0; k < L.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[L.m_ti[k]];
            if (t.m_ei < 0) continue;
            const ON_BrepEdge& e = b.m_E[t.m_ei];
            const int vi = t.m_bRev3d ? e.m_vi[1] : e.m_vi[0];
            if (vi >= 0) pts.push_back(b.m_V[vi].point);
        }
        ON_3dVector n(0, 0, 0);
        for (size_t i = 0; i < pts.size(); ++i) {
            const ON_3dPoint &p = pts[i], &q = pts[(i + 1) % pts.size()];
            n.x += (p.y - q.y) * (p.z + q.z), n.y += (p.z - q.z) * (p.x + q.x), n.z += (p.x - q.x) * (p.y + q.y);
        }
        total += (L.m_type == ON_BrepLoop::inner ? -0.5 : 0.5) * n.Length();
    }
    return total;
}
}  // namespace

Json reading(const dn::Document& doc)
{
    const double m = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double m2 = m > 0 ? m * m : 1;
    Json masses = Json::array();
    struct Tally {
        int pieces = 0;
        double facade = 0;
    };
    std::map<std::string, Tally> byRole;
    std::map<std::string, int> joints;
    for (const Object& o : doc.objects()) {
        if (!o.geometry) continue;
        const std::string pieceRole = textOf(o, "Arch.Role");
        if (!pieceRole.empty() && !textOf(o, "Arch.Style").empty()) {
            // a building's piece: "Building 2 / 3F / wall"
            const std::string part = o.name.substr(o.name.rfind(" / ") == std::string::npos ? 0 : o.name.rfind(" / ") + 3);
            Tally& t = byRole[pieceRole];
            ++t.pieces;
            if (part == "wall" || part == "glass")
                if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) t.facade += loopArea(*b) / m2;
            if (pieceRole == "joint") ++joints[part];
            continue;
        }
        const std::string role = roleOf(o.tags, o.userStrings);
        if (role != "existing" && role != "new") continue;
        Json x = Json::object();
        x.set("id", Json::number(double(o.id)));
        x.set("role", Json::string(role));
        if (const std::string rel = relationOf(o.tags, o.userStrings); !rel.empty()) x.set("relation", Json::string(rel));
        if (!o.name.empty()) x.set("name", Json::string(o.name));
        masses.push(x);
    }
    if (masses.items.empty() && byRole.empty()) return Json();
    Json out = Json::object();
    out.set("masses", masses);
    Json pieces = Json::object();
    for (const auto& [r, t] : byRole) {
        Json x = Json::object();
        x.set("pieces", Json::number(t.pieces));
        x.set("wall_and_glass_m2", Json::number(std::round(t.facade * 10) / 10));
        pieces.set(r, x);
    }
    out.set("pieces", pieces);
    const double o = byRole.count("existing") ? byRole["existing"].facade : 0, n = byRole.count("new") ? byRole["new"].facade : 0;
    if (o + n > 0) out.set("existing_share", Json::number(std::round(o / (o + n) * 100) / 100));
    Json j = Json::object();
    for (const auto& [part, k] : joints) j.set(part, Json::number(k));
    out.set("joint_pieces", j);
    out.set("note", Json::string(masses.items.empty() ? std::string("pieces carry their role (user text Arch.Role)")
                                                      : std::string("existing masses are built in an existing manner; describe_style name=roles for the relations and joints")));
    return out;
}

}  // namespace dn::arch::roles
