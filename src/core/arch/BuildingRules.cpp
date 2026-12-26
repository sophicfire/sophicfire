// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45C: a building by rule from a mass (BuildingRules.h). See docs/commands/procedural_architecture.md, 45C.
//
// Our own rules, written from how buildings are commonly drawn (floor-to-floor heights, structural bays, window-to-wall
// ratios, sill and parapet heights) and from the public descriptions of rule-based building tools; no code from them.
#include "core/SolidOrientation.h"
#include "core/arch/BuildingRules.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <array>
#include <tuple>
#include <map>
#include <set>
#include <sstream>

#include "core/arch/BelowGrade.h"  // card 74C8
#include "core/arch/BuildingForm.h"  // card 59C
#include "core/arch/BuildingShape.h"  // card 65F
#include "core/DynamicSymmetry.h"   // card 48D: a curtain wall divided by an armature
#include "core/StructureQuick.h"     // card 59F: 52D's panel flatness rule
#include "core/arch/BuildingUnits.h"
#include "core/arch/CurtainWall.h"   // card 59F
#include "core/arch/Floors.h"        // card 59C: 51A's cut
#include "core/arch/ComponentBuild.h"
#include "core/arch/MassForm.h"
#include "core/arch/MassOps.h"
#include "core/arch/Roof.h"
#include "core/arch/StraightSkeleton.h"
#include "core/arch/StyleKit.h"
#include "core/arch/StyleParts.h"
#include "core/arch/StylePlace.h"
#include "core/arch/StyleModern.h"

namespace dn::arch::building {

namespace urban = dn::urban;
namespace skel = dn::arch::skel;
namespace roof = dn::arch::roof;

const char* partName(Part p)
{
    switch (p) {
    case Part::Slab: return "slab";
    case Part::Wall: return "wall";
    case Part::Glass: return "glass";
    case Part::Frame: return "frame";
    case Part::Balcony: return "balcony";
    case Part::Canopy: return "canopy";
    case Part::Roof: return "roof";
    case Part::Core: return "core";
    case Part::Floor: return "floor";
    case Part::Partition: return "partition";
    case Part::Stair: return "stair";
    case Part::Unit: return "unit";
    case Part::Site: return "site";
    }
    return "";
}

const char* siteMaterial(const std::string& kind)
{
    if (const char* k = dn::arch::belowgrade::materialOf(kind)) return k;  // card 74C8: the ground, below it, the covers
    if (kind == "site_water") return "water";
    if (kind == "site_path" || kind == "site_floor" || kind == "site_steps" || kind == "site_coping") return "paving";
    if (kind == "site_post" || kind == "site_names") return "metal";
    return "stone";  // site_wall, site_ring, site_pool, site_name_wall, site_pier, site_eave
}

ON_Color siteColour(const std::string& kind)
{
    if (ON_Color c; dn::arch::belowgrade::colourOf(kind, c)) return c;  // card 74C8
    if (kind == "site_water") return ON_Color(86, 124, 146, 70);
    if (kind == "site_name_wall") return ON_Color(74, 72, 70);
    if (kind == "site_names") return ON_Color(52, 48, 44);
    if (kind == "site_post") return ON_Color(38, 38, 40);
    const std::string key = siteMaterial(kind);
    if (key == "paving") return ON_Color(204, 199, 189);
    return ON_Color(170, 164, 154);
}

double bearing(const ON_2dVector& n)
{
    double b = std::atan2(n.x, n.y) * 180 / ON_PI;
    if (b < 0) b += 360;
    if (b >= 360 - 1e-9) b = 0;
    return b;
}

const char* compass(double b)
{
    static const char* const names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return names[int(std::floor(std::fmod(b + 22.5 + 360, 360) / 45)) % 8];
}

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

double len(const ON_2dVector& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

}  // namespace

bool readFunction(const std::string& text, std::string& out)
{
    const std::string w = lower(text);
    static const std::map<std::string, std::string> words = {
        {"auto", "auto"},          {"", "auto"},
        {"residential", "residential"}, {"homes", "residential"}, {"housing", "residential"}, {"res", "residential"}, {"住宅", "residential"},
        {"office", "office"},      {"offices", "office"},      {"off", "office"},          {"办公", "office"},
        {"retail", "retail"},      {"shops", "retail"},        {"com", "retail"},          {"commercial", "retail"}, {"商业", "retail"},
        {"mixed", "mixed"},        {"mixed-use", "mixed"},     {"mixed use", "mixed"},     {"商住", "mixed"},
        {"mixed-office", "mixed-office"}, {"retail+office", "mixed-office"}, {"商办", "mixed-office"},
        // Card 59F: public and cultural buildings (a museum, a library, a theatre, a civic hall)
        {"public", "public"},      {"cultural", "public"},     {"culture", "public"},      {"civic", "public"},      {"museum", "public"},
        {"library", "public"},     {"theatre", "public"},      {"theater", "public"},      {"pub", "public"},        {"公共", "public"},
        {"文化", "public"},         {"博物馆", "public"}};
    const auto it = words.find(w);
    if (it == words.end()) return false;
    out = it->second;
    return true;
}

bool readWindowType(const std::string& text, std::string& out)
{
    const std::string w = lower(text);
    static const std::map<std::string, std::string> words = {
        {"auto", "auto"},       {"", "auto"},           {"punched", "punched"},   {"window", "punched"}, {"french", "french"},
        {"door", "french"},     {"curtain", "curtain"}, {"curtain wall", "curtain"}, {"glazed", "curtain"},
        {"ribbon", "ribbon"},   {"band", "ribbon"},     {"shopfront", "shopfront"}, {"shop", "shopfront"}, {"none", "none"},
        {"blank", "none"},      {"open", "open"},       {"开敞", "open"},  // card 74C4: no enclosure on that side
        {"lattice", "lattice"}, {"格扇", "lattice"}};  // card 49A: tall openings of small panes (Chinese and Japanese screens)
    const auto it = words.find(w);
    if (it == words.end()) return false;
    out = it->second;
    return true;
}

namespace {

// ---- geometry helpers
//
// Solids are built straight into the brep (planar faces, line edges, no validity pass and no trimming by
// intersection): a district has hundreds of thousands of faces, and ON_Brep's own face list grows one at a time
// unless room is made first (grow).

ON_3dPoint P3(const Pt& p, double z) { return ON_3dPoint(p.x, p.y, z); }

template <class A>
void roomFor(A& a, int more)
{
    const int want = a.Count() + more;
    if (a.Capacity() < want) a.Reserve(size_t(std::max(want, a.Capacity() * 2)));
}

void grow(ON_Brep& B, int faces, int edges, int verts, int trims)
{
    roomFor(B.m_F, faces), roomFor(B.m_S, faces), roomFor(B.m_L, faces + 8);
    roomFor(B.m_E, edges), roomFor(B.m_C3, edges), roomFor(B.m_V, verts);
    roomFor(B.m_T, trims), roomFor(B.m_C2, trims);
}

int newEdge(ON_Brep& B, int va, int vb)
{
    const int c3 = B.AddEdgeCurve(new ON_LineCurve(B.m_V[va].point, B.m_V[vb].point));
    return B.NewEdge(B.m_V[va], B.m_V[vb], c3, nullptr, 0.0).m_edge_index;
}

void newTrim(ON_Brep& B, int ei, bool rev, ON_BrepLoop& loop, const ON_2dPoint& a, const ON_2dPoint& b, ON_Surface::ISO iso)
{
    const int c2 = B.AddTrimCurve(new ON_LineCurve(a, b));
    ON_BrepTrim& tr = B.NewTrim(B.m_E[ei], rev, loop, c2);
    tr.m_tolerance[0] = tr.m_tolerance[1] = 0.0;
    tr.m_iso = iso;
    tr.m_type = ON_BrepTrim::mated;
}

// A four-sided face p0 p1 p2 p3 (counterclockwise seen from outside) on edges e[k] from corner k to k + 1, each used
// backwards when rev[k].
void quadFace(ON_Brep& B, const int v[4], const int e[4], const bool rev[4])
{
    const int si = B.AddSurface(ON_NurbsSurfaceQuadrilateral(B.m_V[v[0]].point, B.m_V[v[1]].point, B.m_V[v[2]].point, B.m_V[v[3]].point));
    const ON_Interval s = B.m_S[si]->Domain(0), t = B.m_S[si]->Domain(1);
    const ON_2dPoint c[4] = {ON_2dPoint(s[0], t[0]), ON_2dPoint(s[1], t[0]), ON_2dPoint(s[1], t[1]), ON_2dPoint(s[0], t[1])};
    ON_BrepFace& face = B.NewFace(si);
    ON_BrepLoop& loop = B.NewLoop(ON_BrepLoop::outer, face);
    loop.m_pbox = ON_BoundingBox(ON_3dPoint(s[0], t[0], 0), ON_3dPoint(s[1], t[1], 0));
    static const ON_Surface::ISO iso[4] = {ON_Surface::S_iso, ON_Surface::E_iso, ON_Surface::N_iso, ON_Surface::W_iso};
    for (int k = 0; k < 4; ++k) newTrim(B, e[k], rev[k], loop, c[k], c[(k + 1) % 4], iso[k]);
}

// Planar four-sided faces into a brep: `pts` the corners, `quads` four corner indices each, counterclockwise seen from
// outside. Edges two faces share are one edge (mated); an edge of one face only is a boundary.
void appendQuads(ON_Brep& B, const std::vector<ON_3dPoint>& pts, const std::vector<std::array<int, 4>>& quads)
{
    grow(B, int(quads.size()), int(quads.size() * 4), int(pts.size()), int(quads.size() * 4));
    const int v0 = B.m_V.Count();
    for (const ON_3dPoint& p : pts) B.NewVertex(p, 0.0);
    std::map<std::pair<int, int>, int> edgeOf;
    const int t0 = B.m_T.Count();
    for (const auto& q : quads) {
        int v[4], e[4];
        bool rev[4];
        for (int k = 0; k < 4; ++k) {
            const int a = v0 + q[size_t(k)], b = v0 + q[size_t((k + 1) % 4)];
            v[k] = a;
            const auto key = std::make_pair(std::min(a, b), std::max(a, b));
            auto it = edgeOf.find(key);
            if (it == edgeOf.end()) it = edgeOf.emplace(key, newEdge(B, key.first, key.second)).first;
            e[k] = it->second;
            rev[k] = B.m_E[e[k]].m_vi[0] != a;
        }
        quadFace(B, v, e, rev);
    }
    for (int ti = t0; ti < B.m_T.Count(); ++ti) {
        ON_BrepTrim& tr = B.m_T[ti];
        if (B.m_E[tr.m_ei].m_ti.Count() != 2) tr.m_type = ON_BrepTrim::boundary;
    }
}

// A box from a corner and three edge vectors (any lengths), into a brep.
void appendBoxImpl(ON_Brep& B, const ON_3dPoint& o, ON_3dVector u, ON_3dVector v, ON_3dVector w)
{
    if (ON_CrossProduct(u, v) * w < 0) std::swap(u, v);
    // Bottom 0-3 counterclockwise seen from +w, top 4-7 above them.
    const std::vector<ON_3dPoint> c = {o, o + u, o + u + v, o + v, o + w, o + u + w, o + u + v + w, o + v + w};
    appendQuads(B, c, {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}});
}

// A polygon with holes in plane `pl` (2D coordinates in it) pushed along `dir`: a closed solid of planar faces, into a
// brep. The number of faces added (0 when the polygon is not one).
int appendPrismImpl(ON_Brep& B, ON_Plane pl, std::vector<Pt> outer, std::vector<Ring> holes, ON_3dVector dir)
{
    if (outer.size() < 3 || !(dir.Length() > 0)) return 0;
    if (dir * pl.zaxis < 0) pl.origin = pl.origin + dir, dir = -dir, pl.UpdateEquation();
    if (urban::signedArea(outer) < 0) std::reverse(outer.begin(), outer.end());
    std::vector<Ring> loops{outer};
    for (Ring& h : holes) {
        if (h.size() < 3) continue;
        if (urban::signedArea(h) > 0) std::reverse(h.begin(), h.end());
        loops.push_back(h);
    }
    int n = 0;
    for (const Ring& l : loops) n += int(l.size());
    grow(B, n + 2, 3 * n, 2 * n, 6 * n);
    // Corners below and above, edges round the foot, round the top and up each corner.
    std::vector<std::vector<int>> vb(loops.size()), vt(loops.size()), eb(loops.size()), et(loops.size()), ev(loops.size());
    for (size_t L = 0; L < loops.size(); ++L)
        for (const Pt& p : loops[L]) {
            const ON_3dPoint q = pl.PointAt(p.x, p.y);
            vb[L].push_back(B.NewVertex(q, 0.0).m_vertex_index);
            vt[L].push_back(B.NewVertex(q + dir, 0.0).m_vertex_index);
        }
    for (size_t L = 0; L < loops.size(); ++L) {
        const size_t k = loops[L].size();
        for (size_t i = 0; i < k; ++i) {
            eb[L].push_back(newEdge(B, vb[L][i], vb[L][(i + 1) % k]));
            et[L].push_back(newEdge(B, vt[L][i], vt[L][(i + 1) % k]));
            ev[L].push_back(newEdge(B, vb[L][i], vt[L][i]));
        }
    }
    // Foot and top: the plane, trimmed by the loops (counterclockwise outer, clockwise holes in its parameters).
    ON_BoundingBox pb;
    for (const Pt& p : outer) pb.Set(ON_3dPoint(p.x, p.y, 0), true);
    const double pad = 0;  // the plane just round the face (so its box is the face's)
    for (int side = 0; side < 2; ++side) {
        ON_Plane sp = pl;
        if (side == 1) sp.origin = pl.origin + dir, sp.UpdateEquation();
        auto* ps = new ON_PlaneSurface(sp);
        ps->SetExtents(0, ON_Interval(pb.m_min.x - pad, pb.m_max.x + pad), true);
        ps->SetExtents(1, ON_Interval(pb.m_min.y - pad, pb.m_max.y + pad), true);
        const int si = B.AddSurface(ps);
        ON_BrepFace& face = B.NewFace(si);
        face.m_bRev = side == 0;  // the foot looks away from dir
        for (size_t L = 0; L < loops.size(); ++L) {
            ON_BrepLoop& loop = B.NewLoop(L == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, face);
            ON_BoundingBox lb;
            const Ring& r = loops[L];
            for (size_t i = 0; i < r.size(); ++i) {
                const ON_2dPoint a(r[i].x, r[i].y), b(r[(i + 1) % r.size()].x, r[(i + 1) % r.size()].y);
                newTrim(B, side == 0 ? eb[L][i] : et[L][i], false, loop, a, b, ON_Surface::not_iso);
                lb.Set(ON_3dPoint(a.x, a.y, 0), true);
            }
            loop.m_pbox = lb;
        }
        B.SetTrimIsoFlags(face);
    }
    // The sides: foot edge, up the far corner, top edge backwards, down the near corner.
    for (size_t L = 0; L < loops.size(); ++L) {
        const size_t k = loops[L].size();
        for (size_t i = 0; i < k; ++i) {
            const size_t j = (i + 1) % k;
            const int v[4] = {vb[L][i], vb[L][j], vt[L][j], vt[L][i]};
            const int e[4] = {eb[L][i], ev[L][j], et[L][i], ev[L][i]};
            const bool rev[4] = {false, false, true, true};
            quadFace(B, v, e, rev);
        }
    }
    return n + 2;
}


ON_Brep* prism(const ON_Plane& pl, std::vector<Pt> outer, std::vector<Ring> holes, const ON_3dVector& dir)
{
    ON_Brep* b = ON_Brep::New();
    if (appendPrismImpl(*b, pl, std::move(outer), std::move(holes), dir) == 0) {
        delete b;
        return nullptr;
    }
    return b;
}

// A level region extruded from z by h.
ON_Brep* slabOf(const Region& g, double z, double h)
{
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin = ON_3dPoint(0, 0, z);
    pl.UpdateEquation();
    return prism(pl, g.outer, g.holes, ON_3dVector(0, 0, h));
}

// Pieces gathered into one brep, each face described.
struct Acc {
    std::unique_ptr<ON_Brep> b;
    std::vector<FaceInfo> faces;
    double area = 0;
    ON_Brep& brep()
    {
        if (!b) b.reset(ON_Brep::New());
        return *b;
    }
    void add(ON_Brep* x, const FaceInfo& fi)
    {
        if (!x) return;
        faces.insert(faces.end(), size_t(x->m_F.Count()), fi);
        grow(brep(), x->m_F.Count(), x->m_E.Count(), x->m_V.Count(), x->m_T.Count());
        b->Append(*x);
        delete x;
    }
    void addPrism(const ON_Plane& pl, std::vector<Pt> outer, std::vector<Ring> holes, const ON_3dVector& dir, const FaceInfo& fi)
    {
        const int n = appendPrismImpl(brep(), pl, std::move(outer), std::move(holes), dir);
        faces.insert(faces.end(), size_t(n), fi);
    }
    void addBox(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w, const FaceInfo& fi)
    {
        appendBoxImpl(brep(), o, u, v, w);
        faces.insert(faces.end(), 6, fi);
    }
    void addPane(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const FaceInfo& fi)
    {
        if (!(u.Length() > 0) || !(v.Length() > 0)) return;
        appendQuads(brep(), {o, o + u, o + u + v, o + v}, {{0, 1, 2, 3}});
        faces.push_back(fi);
    }
    bool empty() const { return !b || b->m_F.Count() == 0; }
};

// Faces of a brep described by their normals (roofs, slabs).
std::vector<FaceInfo> describeByNormals(const ON_Brep& b)
{
    std::vector<FaceInfo> out;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        FaceInfo fi;
        const ON_BrepFace& f = b.m_F[i];
        ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        if (f.m_bRev) n = -n;
        if (std::fabs(n.z) < 0.3 && (n.x != 0 || n.y != 0)) fi.orientation = bearing(ON_2dVector(n.x, n.y));
        out.push_back(fi);
    }
    return out;
}

// ---- the rules resolved for one building, in model units

struct Resolved {
    double m = 1;  // model units per metre
    std::string ground, upper;
    int n = 1;
    double hg = 0, ht = 0, htop = 0, slab = 0, wall = 0, sill = 0, bay = 0, wwr = 0;
    double coreShare = 0, coreSpacing = 0, balconyDepth = 0, canopyDepth = 0, setbackDepth = 0, parapet = 0;
    int setbackFrom = -1;  // first storey stepped back (-1: none)
    double arcadeSetback = 0;  // a front colonnade under storeys (骑楼): the ground storeys set back this far behind it
    bool detailed = true;
    // Card 49A: the style's facade composition (all off without one).
    bool symmetry = false, align = false;
    std::string ends = "none", corners = "auto";
    double windowShape = 0, pier = 0;
    std::string windowArch;  // card 74G: punched windows', French windows' and doors' heads ("": square)
    // Card 73C: the balconies' and decks' rails (solid, bars, lattice) and a lattice's cells.
    std::string rail = "solid";
    double railCell = 0.18;
    bool slabHidden = false;  // card 73D: the slabs inside the walls, the walls each storey's whole height
    // Card 49B: the style's components (null: none listed).
    const styled::Set* sty = nullptr;
    // Card 49D: the style's modern components (screens, shading, a second skin, floor bands, roof trusses).
    const styled::Modern* mod = nullptr;
    // Card 50A: each window word's frame, from its component type (facade-punched ...), in model units.
    std::map<std::string, dn::component::FacadeKit> kits;
    const dn::component::FacadeKit& kit(const std::string& word) const
    {
        static const dn::component::FacadeKit none;
        auto it = kits.find(word);
        return it == kits.end() ? none : it->second;
    }
    // Card 50C: window types given by name: id -> the layout word placing them (their frames are in kits).
    std::map<std::string, std::string> layouts;
    bool components = false;  // Rules::windowComponents
};

// Card 49A: the bays of a facade of length L: the nearest equal division, odd with symmetry (a middle bay).
int bayCount(const Resolved& r, double L)
{
    int nb = std::max(1, int(std::lround(L / r.bay)));
    if (r.symmetry && nb % 2 == 0) {
        const double want = L / r.bay;
        nb = nb - 1 >= 1 && std::fabs(want - (nb - 1)) <= std::fabs(want - (nb + 1)) ? nb - 1 : nb + 1;
    }
    return nb;
}

double typicalFor(const std::string& f) { return f == "office" ? 4.0 : f == "retail" || f == "public" ? 4.5 : 3.0; }
double groundFor(const std::string& f) { return f == "retail" ? 5.0 : f == "office" ? 4.8 : f == "public" ? 5.4 : 3.6; }
double bayFor(const std::string& f) { return f == "office" || f == "public" ? 8.4 : f == "retail" ? 7.2 : 3.6; }
double wwrFor(const std::string& f) { return f == "office" || f == "public" ? 0.6 : f == "retail" ? 0.75 : 0.35; }
const char* roleFor(const std::string& f) { return f == "office" ? "off" : f == "retail" ? "com" : f == "public" ? "pub" : "res"; }

// The window type a facade of this storey gets, before the per-bay choice (balcony bays turn French).
struct SideRule {
    std::map<std::string, std::string> bySide;  // "S" -> "french"
    std::string all = "auto";
    bool ok = true;
};

// Card 50C: a window word, or (`more`) the name of a window type.
using WindowWord = std::function<bool(const std::string&, std::string&)>;

SideRule readSideRule(const std::string& text, const WindowWord& more = {})
{
    SideRule r;
    std::string t = text;
    for (char& c : t)
        if (c == ',' || c == ';') c = ' ';
    auto isWord = [&](const std::string& w, std::string& out) { return readWindowType(w, out) || (more && more(w, out)); };
    if (t.find('=') == std::string::npos) {
        r.ok = isWord(text, r.all);
        return r;
    }
    size_t at = 0;
    while (at < t.size()) {
        while (at < t.size() && t[at] == ' ') ++at;
        size_t end = t.find(' ', at);
        if (end == std::string::npos) end = t.size();
        const std::string word = t.substr(at, end - at);
        at = end;
        if (word.empty()) continue;
        const size_t eq = word.find('=');
        if (eq == std::string::npos) {
            r.ok = false;
            continue;
        }
        std::string side = word.substr(0, eq), type;
        for (char& c : side) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (!isWord(word.substr(eq + 1), type)) {
            r.ok = false;
            continue;
        }
        if (side == "*" || side == "ALL") r.all = type;
        else r.bySide[side] = type;
    }
    return r;
}

std::string sideType(const SideRule& r, double b)
{
    if (!r.bySide.empty()) {
        const std::string c8 = compass(b);
        if (auto it = r.bySide.find(c8); it != r.bySide.end()) return it->second;
        static const char* const c4[] = {"N", "E", "S", "W"};
        const std::string k4 = c4[int(std::floor(std::fmod(b + 45 + 360, 360) / 90)) % 4];
        if (auto it = r.bySide.find(k4); it != r.bySide.end()) return it->second;
    }
    return r.all;
}

// ---- a facade: one edge of a storey's plan

struct Opening {
    double u0, u1, v0, v1;  // along the edge from its start; up from the wall's foot
    std::string type;
    std::string kitKey;     // card 50C: the window type it was given by name (its frame), "" the word's own
    int bay = 0;
    double transom = -1;    // height of a transom bar (from the wall's foot), -1 none
    double paneWidth = 1.2;
    // Card 74G: an arched head (round, segmental, pointed; "" square): the arch springs at `spring` and rises to v1.
    std::string arch;
    double spring = 0;
};

// Card 74G: the arch of an opening as points (u along, v up) from its right springer over the top to its left one; the
// opening's own head when it is arched. Each kind's rise against the opening's width W: round 0.5, segmental 0.22,
// pointed (equilateral) 0.87, ogee 0.75 (an S-curve each side to a point), tudor 0.3 (four-centred: tight arcs at the
// springers, flat ones to a low point), horseshoe 0.87 (a circle wider than the jambs). A head taller than half the
// opening is lowered: pointed and ogee to that height when it is still half the width, else round, else segmental.
double archRise(const std::string& arch, double W)
{
    if (arch == "pointed" || arch == "horseshoe") return 0.866 * W;
    if (arch == "ogee") return 0.75 * W;
    if (arch == "round") return 0.5 * W;
    if (arch == "tudor") return 0.3 * W;
    return 0.22 * W;  // segmental
}
void fitArch(Opening& op)
{
    const double W = op.u1 - op.u0, H = op.v1 - op.v0;
    if (op.arch.empty() || op.arch == "none" || !(W > 0) || !(H > W * 0.2)) {
        op.arch.clear();
        return;
    }
    double rise = archRise(op.arch, W);
    const double most = 0.5 * H;
    if (rise > most) {
        if ((op.arch == "pointed" || op.arch == "ogee") && most >= 0.5 * W) rise = most;
        else if (op.arch == "tudor" || op.arch == "segmental") rise = most;
        else op.arch = most >= 0.5 * W ? "round" : "segmental", rise = std::min(archRise(op.arch, W), most);
    }
    op.spring = op.v1 - rise;
}
std::vector<Pt> archPoints(const std::string& arch, double u0, double u1, double spring, double top, int segs)
{
    std::vector<Pt> out;
    const double W = u1 - u0, c = (u0 + u1) / 2, f = top - spring;
    if (!(W > 0) || !(f > 0)) return {Pt(u1, spring), Pt(u0, spring)};
    // A half arch (the right one, from the springer to the crown) mirrored for the left.
    auto mirrored = [&](const std::vector<Pt>& right) {
        std::vector<Pt> all = right;
        for (int i = int(right.size()) - 2; i >= 0; --i) all.push_back(Pt(2 * c - right[size_t(i)].x, right[size_t(i)].y));
        return all;
    };
    if (arch == "ogee" && f > 0.2 * W) {
        // Two quarter circles of radius W/4 each side (convex from the springer, concave to the point), stretched to the rise.
        const double r = W / 4, k = f / (W / 2);
        std::vector<Pt> right;
        for (int i = 0; i <= segs; ++i) {
            const double t = 0.5 * ON_PI * i / segs;
            right.push_back(Pt(u1 - r + r * std::cos(t), spring + k * r * std::sin(t)));
        }
        for (int i = 1; i <= segs; ++i) {
            const double t = -0.5 * ON_PI - 0.5 * ON_PI * i / segs;
            right.push_back(Pt(u1 - r + r * std::cos(t), spring + k * (2 * r + r * std::sin(t))));
        }
        right.back() = Pt(c, top);
        return mirrored(right);
    }
    if (arch == "tudor" && f < 0.5 * W) {
        // Four-centred: a tight arc (radius W/6) turning 60 degrees at each springer, then a straight flank to a low point.
        const double r = W / 6;
        std::vector<Pt> right;
        const double k = std::min(1.0, f / (r * std::sin(ON_PI / 3) + 1e-12) * 0.5);
        for (int i = 0; i <= segs / 2 + 1; ++i) {
            const double t = (ON_PI / 3) * i / (segs / 2 + 1);
            right.push_back(Pt(u1 - r + r * std::cos(t), spring + k * r * std::sin(t)));
        }
        right.push_back(Pt(c, top));
        return mirrored(right);
    }
    if (arch == "horseshoe") {
        // A circle through both springers wider than the opening: its centre above them, the arc turning past the jambs.
        const double R = W / (2 * std::cos(ON_PI / 6)), cy = top - R;
        const double a0 = std::atan2(spring - cy, W / 2);  // below the centre: negative
        const int n = 2 * segs + 2;
        for (int i = 0; i <= n; ++i) {
            const double t = a0 + (ON_PI - 2 * a0) * i / n;
            out.push_back(Pt(c + R * std::cos(t), cy + R * std::sin(t)));
        }
        out.front() = Pt(u1, spring), out.back() = Pt(u0, spring);
        return out;
    }
    if ((arch == "pointed" || arch == "ogee") && f >= 0.5 * W - 1e-9) {
        // Two arcs on the springing line, each centred toward the other side: R = (W^2/4 + f^2) / W.
        const double R = (W * W / 4 + f * f) / W;
        const double a1 = std::atan2(f, c - (u1 - R));  // the right arc (centre u1 - R) from 0 to a1
        for (int i = 0; i <= segs; ++i) {
            const double t = a1 * i / segs;
            out.push_back(Pt(u1 - R + R * std::cos(t), spring + R * std::sin(t)));
        }
        for (int i = segs - 1; i >= 0; --i) {
            const double t = a1 * i / segs;
            out.push_back(Pt(u0 + R - R * std::cos(t), spring + R * std::sin(t)));
        }
        return out;
    }
    // Round or segmental: one arc through both springers and the crown.
    const double R = (W * W / 4 + f * f) / (2 * f), cy = top - R;
    const double a0 = std::atan2(spring - cy, W / 2);
    const int n = 2 * segs;
    for (int i = 0; i <= n; ++i) {
        const double t = a0 + (ON_PI - 2 * a0) * i / n;
        out.push_back(Pt(c + R * std::cos(t), cy + R * std::sin(t)));
    }
    out.front() = Pt(u1, spring), out.back() = Pt(u0, spring);
    return out;
}
// The opening's outline, counterclockwise from its foot's left corner (a rectangle, or with its arched head).
// `hole`: a square one as the walls always cut it (clockwise from the foot's left corner), so plain walls are as before.
Ring openingRing(const Opening& op, int segs = 6, bool hole = false)
{
    if (op.arch.empty() && hole) return {Pt(op.u0, op.v0), Pt(op.u0, op.v1), Pt(op.u1, op.v1), Pt(op.u1, op.v0)};
    if (op.arch.empty()) return {Pt(op.u0, op.v0), Pt(op.u1, op.v0), Pt(op.u1, op.v1), Pt(op.u0, op.v1)};
    Ring r{Pt(op.u0, op.v0), Pt(op.u1, op.v0)};
    const std::vector<Pt> a = archPoints(op.arch, op.u0, op.u1, op.spring, op.v1, segs);
    r.insert(r.end(), a.begin(), a.end());
    return r;
}

struct Ctx {
    const Resolved& r;
    const Rules& rules;
    double tol;
    Building& out;
};

void addPiece(Building& B, Part part, int storey, const std::string& fn, const std::string& kind, Acc&& a)
{
    if (a.empty()) return;
    Piece p;
    p.part = part;
    p.storey = storey;
    p.function = fn;
    p.kind = kind;
    p.faces = std::move(a.faces);
    p.brep = std::move(a.b);
    p.area = a.area;
    // Card 49B: the brep's arrays grew by doubling (grow): the unused room given back, the geometry as it is.
    if (ON_Brep* b = p.brep.get())
        b->m_V.Shrink(), b->m_E.Shrink(), b->m_F.Shrink(), b->m_L.Shrink(), b->m_T.Shrink(), b->m_S.Shrink(), b->m_C2.Shrink(), b->m_C3.Shrink();
    B.pieces.push_back(std::move(p));
}

// Card 73B: a storey's walls, the facades a style gives their own material (Rules::wallSides: N E S W by the faces'
// outward bearing) split off as pieces "wall-N" ... so each takes its own; the rest one piece of `kind`.
void addWallPieces(Building& B, int storey, const std::string& fn, const std::string& kind, Acc&& a, const std::set<std::string>& sides)
{
    if (a.empty()) return;
    if (sides.empty() || kind != "wall" || !a.b || size_t(a.b->m_F.Count()) != a.faces.size()) {
        addPiece(B, Part::Wall, storey, fn, kind, std::move(a));
        return;
    }
    std::map<std::string, std::vector<int>> by;
    for (int f = 0; f < a.b->m_F.Count(); ++f) {
        const double o = a.faces[size_t(f)].orientation;
        std::string side;
        if (o >= 0) side = std::string(1, "NESW"[int(std::lround(std::fmod(o + 360.0, 360.0) / 90.0)) % 4]);
        by[sides.count(side) ? side : std::string()].push_back(f);
    }
    if (by.size() == 1 && by.begin()->first.empty()) {
        addPiece(B, Part::Wall, storey, fn, kind, std::move(a));
        return;
    }
    for (const auto& [side, fs] : by) {
        Acc part;
        part.b.reset(a.b->SubBrep(int(fs.size()), fs.data()));
        if (!part.b) continue;
        for (int f : fs) part.faces.push_back(a.faces[size_t(f)]);
        addPiece(B, Part::Wall, storey, fn, side.empty() ? kind : kind + "-" + side, std::move(part));
    }
}

// Card 49B: a kit of style components as pieces of storey i: each material group one piece, its part and kind by the
// group (columns, trim, stone, bracket sets, timber on Walls; tiles on the Roof; frames and metal on Frames; glass and
// paper on Glass; plants on Balconies). The kit is emptied.
void addKit(Building& B, kit::Kit& k, int storey, const std::string& fn, const char* kindAll = nullptr, Part partAll = Part::Wall)
{
    struct Map {
        Part part;
        const char* kind;
    };
    auto mapOf = [](const std::string& g) -> Map {
        if (g == "column") return {Part::Wall, "column"};
        if (g == "trim") return {Part::Wall, "trim"};
        if (g == "stone") return {Part::Wall, "stone"};
        if (g == "bracket") return {Part::Wall, "bracket"};
        if (g == "timber") return {Part::Wall, "timber"};
        if (g == "brick") return {Part::Wall, "brick"};
        if (g == "plaster" || g == "concrete") return {Part::Wall, "wall"};
        if (g == "tile" || g == "roof") return {Part::Roof, "tiles"};
        if (g == "dome") return {Part::Roof, "dome"};  // card 74G
        if (g == "frame") return {Part::Frame, "frame"};
        if (g == "metal" || g == "hole") return {Part::Frame, "metal"};
        if (g == "glass" || g == "paper" || g == "membrane") return {Part::Glass, "glass"};
        if (g == "plant") return {Part::Balcony, "plant"};
        return {Part::Wall, "trim"};
    };
    std::set<std::string> groups;
    for (const auto& [g, v] : k.solids()) groups.insert(g);
    for (const auto& [g, v] : k.breps()) groups.insert(g);
    for (const std::string& g : groups) {
        std::unique_ptr<ON_Brep> b = kit::groupBrep(k, g);
        auto it = k.breps().find(g);
        if (it != k.breps().end())
            for (auto& x : it->second) {
                if (!b) b = std::make_unique<ON_Brep>();
                grow(*b, x->m_F.Count(), x->m_E.Count(), x->m_V.Count(), x->m_T.Count());
                b->Append(*x);
            }
        if (!b || b->m_F.Count() == 0) continue;
        kit::markFacets(*b);
        const Map mp = kindAll ? Map{partAll, kindAll} : mapOf(g);
        Acc a;
        a.faces = describeByNormals(*b);
        a.b = std::move(b);
        addPiece(B, mp.part, storey, fn, mp.kind, std::move(a));
    }
    k.clear();
}

// The parts of segment [a, b] of line `ring` edge not covered by the edges of `upper` lying on the same line.
std::vector<std::pair<double, double>> uncovered(const Pt& a, const Pt& b, const Region& upper, double eps)
{
    const ON_2dVector d = b - a;
    const double L = len(d);
    std::vector<std::pair<double, double>> cov;
    if (!(L > eps)) return {};
    const ON_2dVector u = d / L;
    auto onLine = [&](const Pt& p) { return std::fabs((p - a).x * u.y - (p - a).y * u.x) <= eps; };
    auto edges = [&](const Ring& r) {
        for (size_t i = 0; i < r.size(); ++i) {
            const Pt& p = r[i];
            const Pt& q = r[(i + 1) % r.size()];
            if (!onLine(p) || !onLine(q)) continue;
            double s0 = (p - a) * u, s1 = (q - a) * u;
            if (s0 > s1) std::swap(s0, s1);
            s0 = std::max(s0, 0.0), s1 = std::min(s1, L);
            if (s1 > s0 + eps) cov.push_back({s0, s1});
        }
    };
    edges(upper.outer);
    for (const Ring& h : upper.holes) edges(h);
    std::sort(cov.begin(), cov.end());
    std::vector<std::pair<double, double>> out;
    double at = 0;
    for (const auto& c : cov) {
        if (c.first > at + eps) out.push_back({at, c.first});
        at = std::max(at, c.second);
    }
    if (L > at + eps) out.push_back({at, L});
    return out;
}

// The opening rectangles of one facade (edge of length L on a storey of height h).
std::vector<Opening> openingsFor(const Resolved& r, const std::string& type, const std::string& fn, double L, double h, int storey, bool balconyFacade,
                                 const std::vector<int>& balconyBays, double wwr, bool entrance, int& bays, bool convexA = false, bool convexB = false,
                                 const std::string& kitKey = {})
{
    std::vector<Opening> out;
    // Card 50C: a window type given by name: its own frame where its layout's openings go.
    auto key = [&](const std::string& t) { return !kitKey.empty() && t == type ? kitKey : t; };
    const double m = r.m, hw = h - r.slab;
    double cm = r.wall + 0.45 * m;  // corner pier
    bays = 0;
    if (type == "none" || L < 2 * cm + 0.6 * m || hw < 1.5 * m) return out;
    const int nb = bayCount(r, L);
    const double bw = L / nb;
    // Card 49A: solid corners and pilasters widen the corner pier; corner windows run to a convex corner.
    if (r.corners == "solid") cm = std::max(cm, 0.3 * bw + r.wall);
    if (r.pier > 0) cm = std::max(cm, r.pier + 0.15 * m);
    const bool cornerWin = r.corners == "window";
    auto clampU = [&](Opening& o) {
        const double lo = cornerWin && convexA && o.u0 < cm ? 0.0 : cm, hi = cornerWin && convexB && o.u1 > L - cm ? L : L - cm;
        o.u0 = std::max(o.u0, lo), o.u1 = std::min(o.u1, hi);
        return o.u1 - o.u0 > 0.5 * m && o.v1 - o.v0 > 0.5 * m;
    };
    auto isBalcony = [&](int j) { return balconyFacade && std::find(balconyBays.begin(), balconyBays.end(), j) != balconyBays.end(); };
    if (type == "ribbon") {
        Opening o;
        const double hopen = std::clamp(wwr * h, 1.0 * m, hw - 0.6 * m);
        o.v1 = hw - 0.4 * m, o.v0 = o.v1 - hopen, o.u0 = cornerWin && convexA ? -1.0 : 0, o.u1 = cornerWin && convexB ? L + 1 : L, o.type = "ribbon", o.kitKey = key("ribbon") == "ribbon" ? std::string() : kitKey, o.bay = -1, o.paneWidth = r.kit(key("ribbon")).paneWidth;
        if (clampU(o)) out.push_back(o), bays = nb;
        return out;
    }
    if (type == "shopfront") {
        // Shopfronts span two bays of the floors above when those are narrow (the middle one alone when the count is odd:
        // the entrance); a fascia band over them.
        std::vector<std::pair<int, int>> groups;  // first bay, bays
        if (r.bay < 5.0 * m && nb >= 2) {
            int j = 0;
            const bool odd = nb % 2 == 1;
            while (j < nb) {
                if (odd && j == nb / 2) {
                    groups.push_back({j, 1});
                    ++j;
                } else if (j + 1 < nb && !(odd && j + 1 == nb / 2)) {
                    groups.push_back({j, 2});
                    j += 2;
                } else {
                    groups.push_back({j, 1});
                    ++j;
                }
            }
        } else {
            for (int j = 0; j < nb; ++j) groups.push_back({j, 1});
        }
        for (const auto& [j, k] : groups) {
            Opening o;
            o.u0 = j * bw + 0.3 * m, o.u1 = (j + k) * bw - 0.3 * m;
            o.v0 = 0, o.v1 = hw - 0.75 * m;
            if (o.v1 - o.v0 > 3.6 * m) o.transom = 2.8 * m;
            o.type = "shopfront", o.bay = j, o.paneWidth = r.kit(key("shopfront")).paneWidth;
            if (key("shopfront") != "shopfront") o.kitKey = kitKey;
            if (clampU(o)) out.push_back(o), ++bays;
        }
        return out;
    }
    for (int j = 0; j < nb; ++j) {
        const double mid = (j + 0.5) * bw;
        std::string t = type;
        if (t == "punched" && isBalcony(j)) t = "french";
        if (entrance && j == nb / 2) t = "door";
        // Card 49A: stronger ends: the end bays without windows.
        if (r.ends == "solid" && nb >= 3 && (j == 0 || j == nb - 1) && t != "door") continue;
        Opening o;
        o.type = t, o.bay = j;
        if (key(t) != t) o.kitKey = kitKey;
        const std::string kt = key(t);  // card 50C: whose frame
        if (t == "lattice") {
            // Tall openings of small panes between the columns (a screen of lattice doors and windows).
            const double top = hw - 0.3 * m;
            const double w = std::clamp(wwr > 0.5 ? 0.78 * bw : 0.62 * bw, 0.9 * m, bw - 0.6 * m);
            o.v0 = storey == 0 ? 0 : std::min(r.sill, 0.6 * m), o.v1 = top, o.u0 = mid - w / 2, o.u1 = mid + w / 2;
            o.paneWidth = r.n > 4 ? r.kit(kt).paneWidthTall : r.kit(kt).paneWidth;  // coarser on tall buildings (a lighter model, the same reading from afar)
            if (top - o.v0 > 2.0 * m) o.transom = 0.72 * (top - o.v0);
        } else if (t == "curtain") {
            const double w = bw - 0.5 * m;
            const double hopen = std::min(std::clamp(wwr * bw * h / std::max(w, 0.1 * m), 1.2 * m, hw - 0.3 * m), hw - 0.25 * m);
            o.v1 = hw - 0.25 * m, o.v0 = o.v1 - hopen;
            if (storey == 0) o.v0 = 0, o.transom = o.v1 > 3.4 * m ? 2.8 * m : -1;  // a glazed ground floor to the slab
            o.u0 = mid - w / 2, o.u1 = mid + w / 2, o.paneWidth = r.kit(kt).paneWidth;
        } else if (t == "french" || t == "door") {
            const double top = hw - 0.35 * m;
            // Card 73B: as wide as the window ratio asks, up to the bay less its piers (it was held to half the bay, so
            // a ratio over about 0.45 made no difference).
            double w = std::max(wwr * bw * h / std::max(top, 0.1 * m), 0.9 * m);
            if (t == "door") w = std::clamp(0.6 * bw, 1.8 * m, 3.0 * m);
            w = std::min(w, bw - 0.9 * m);
            o.v0 = 0, o.v1 = top, o.u0 = mid - w / 2, o.u1 = mid + w / 2, o.paneWidth = r.kit(kt).paneWidth;
            if (t == "door" && top > 3.0 * m) o.transom = 2.4 * m;
        } else {  // punched
            const double sill = storey == 0 && fn == "residential" ? std::min(r.sill, 1.2 * m) : r.sill;
            // Card 49A: a window shape (classical tall windows) takes the whole height up to the lintel.
            const double hwin = r.windowShape > 0 ? hw - sill - 0.35 * m : std::min(1.6 * m * (h / (3.0 * m)), hw - sill - 0.35 * m);
            if (hwin < 0.6 * m) continue;
            // Card 49A: aligned windows take their width from the typical storey (the same on every storey); a window
            // shape (height over width) sets the width from the height.
            const double hr = r.align ? r.ht : h;
            const double hwr = r.align ? std::max(0.6 * m, r.windowShape > 0 ? hr - r.slab - r.sill - 0.35 * m : std::min(1.6 * m * (hr / (3.0 * m)), hr - r.slab - r.sill - 0.35 * m)) : hwin;
            double w = std::min({wwr * bw * hr / hwr, 0.62 * bw, bw - 0.9 * m});
            if (r.windowShape > 0) w = std::min(hwr / r.windowShape, std::min(0.8 * bw, bw - 0.9 * m));
            w = std::max(w, 0.6 * m);
            o.v0 = sill, o.v1 = sill + hwin, o.u0 = mid - w / 2, o.u1 = mid + w / 2, o.paneWidth = r.kit(kt).paneWidth;
        }
        if (cornerWin && t == "punched") {
            if (j == 0 && convexA) o.u0 = -1;
            if (j == nb - 1 && convexB) o.u1 = L + 1;
        }
        if (clampU(o)) {
            // Card 74G: the style's arched heads (not on windows run round a corner).
            if (!r.windowArch.empty() && (t == "punched" || t == "french" || t == "door" || t == "lattice") && o.u0 > 0 && o.u1 < L) o.arch = r.windowArch, fitArch(o);
            out.push_back(o), ++bays;
        }
    }
    return out;
}

// The wall panel of one facade with its openings cut, the frames, the glass, balconies and the canopy.
struct FacadeOut {
    Acc wall, glass, frame, balcony, canopy;
    // Card 50C: windows as components (Rules::windowComponents): each one's frame and glass, and where it stands.
    struct Comp {
        Acc acc;
        Piece::Component c;
    };
    std::vector<Comp> comps;
    kit::Kit parts;    // card 49B: style components (window surrounds)
    std::string head;  // card 49B: the surrounds' head on this storey (none, cornice, alternate; empty: no surrounds)
};

// Card 46E: at an acute outer corner (inside angle under 90 degrees) a wall pushed straight in from its face pokes out
// past the next wall's face. There the wall stops short by `t / tan(angle / 2)` and a triangle in plan closes the corner
// on the mitre line. The trims at the start (corner at point k) and end (corner at k + 1) of edge k of `ring`; 0 at
// right, obtuse and inside corners (those walls are as before).
std::pair<double, double> acuteTrims(const Ring& ring, size_t k, double t)
{
    const size_t n = ring.size();
    if (n < 3) return {0, 0};
    auto dirOf = [&](size_t i) {
        ON_2dVector d = ring[(i + 1) % n] - ring[i];
        const double l = len(d);
        return l > 0 ? d / l : ON_2dVector(0, 0);
    };
    const double L = len(ring[(k + 1) % n] - ring[k]);
    auto trim = [&](const ON_2dVector& u1, const ON_2dVector& u2) {
        // The turn from u1 to u2 (left turns are outer corners: material on the left of both kinds of ring).
        const double turn = std::atan2(u1.x * u2.y - u1.y * u2.x, u1 * u2);
        const double inside = ON_PI - turn;
        if (!(turn > 0) || inside >= ON_PI / 2 - 1e-3 || inside < 1e-3) return 0.0;
        const double c = t / std::tan(inside / 2);
        return c < 0.45 * L ? c : 0.0;  // a needle of a corner: left as it was
    };
    const ON_2dVector u = dirOf(k);
    return {trim(dirOf((k + n - 1) % n), u), trim(u, dirOf((k + 1) % n))};
}

// The corner triangles of a trimmed wall (in plan, from z0 up by h), for a wall from a to b pushed in by t.
void addMitres(Acc& acc, const Pt& a, const Pt& b, double z0, double h, double t, double trim0, double trim1, const FaceInfo& fi)
{
    const ON_2dVector d = b - a;
    const double L = len(d);
    if (!(L > 0)) return;
    const ON_2dVector u = d / L;
    const ON_3dVector U(u.x, u.y, 0), In(-u.y, u.x, 0);  // along, into the building
    const ON_Plane pl(P3(a, z0), U, In);
    if (trim0 > 0) acc.addPrism(pl, {Pt(0, 0), Pt(trim0, 0), Pt(trim0, t)}, {}, ON_3dVector(0, 0, h), fi);
    if (trim1 > 0) acc.addPrism(pl, {Pt(L - trim1, 0), Pt(L, 0), Pt(L - trim1, t)}, {}, ON_3dVector(0, 0, h), fi);
}

// Card 73C: a rail from p to q (level, at z), h high, of `type`: solid (a balustrade `t` thick), bars (posts about
// 1.2 m apart, a handrail and a foot rail) or lattice (slats crossing at 45 degrees, `cell` apart, between the rails).
// It stands on the line's left side seen from p toward q when `inward` is the left (the rail's thickness goes in).
void railAlong(Acc& acc, const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dVector& inward, double h, const std::string& type, double cell, double m,
               const FaceInfo& fi)
{
    ON_3dVector U = q - p;
    const double L = U.Length();
    if (!(L > 0.05 * m) || !(h > 0)) return;
    U = U / L;
    ON_3dVector In = inward;
    In.z = 0;
    if (!In.Unitize()) return;
    const ON_3dVector Z(0, 0, 1);
    if (type == "solid" || type.empty()) {
        const double t = 0.06 * m;
        acc.addBox(p, U * L, In * t, Z * h, fi);
        return;
    }
    const double bar = 0.05 * m;
    acc.addBox(p + Z * (h - bar), U * L, In * bar, Z * bar, fi);  // handrail
    acc.addBox(p + Z * (0.08 * m), U * L, In * bar, Z * bar, fi);  // foot rail
    if (type == "bars") {
        const int k = std::max(1, int(std::ceil(L / (1.2 * m) - 1e-9)));
        for (int i = 0; i <= k; ++i) {
            const double s = std::clamp(L * i / k - bar / 2, 0.0, L - bar);
            acc.addBox(p + U * s, U * bar, In * bar, Z * (h - bar), fi);
        }
        acc.addBox(p + Z * (0.5 * h), U * L, In * bar, Z * (0.6 * bar), fi);  // a middle rail (no balusters: a light model)
        return;
    }
    // lattice: two sets of slats at 45 degrees, each clipped to the band between the rails
    const double z0 = 0.08 * m + bar, z1 = h - bar, H = z1 - z0, w = std::min(0.04 * m, 0.3 * cell), t = 0.025 * m;
    if (!(H > 0.1 * m)) return;
    const ON_Plane pl(p + Z * z0, U, Z);
    auto clip = [&](std::vector<Pt> poly) {
        // Sutherland-Hodgman against 0 <= x <= L, 0 <= y <= H
        auto cut = [&](std::vector<Pt> in, int axis, double v, bool keepBelow) {
            std::vector<Pt> out;
            for (size_t i = 0; i < in.size(); ++i) {
                const Pt a = in[i], b = in[(i + 1) % in.size()];
                const double av = axis == 0 ? a.x : a.y, bv = axis == 0 ? b.x : b.y;
                const bool ain = keepBelow ? av <= v : av >= v, bin = keepBelow ? bv <= v : bv >= v;
                if (ain) out.push_back(a);
                if (ain != bin) {
                    const double f = (v - av) / (bv - av);
                    out.push_back(Pt(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f));
                }
            }
            return out;
        };
        poly = cut(poly, 0, 0, false);
        if (poly.size() >= 3) poly = cut(poly, 0, L, true);
        if (poly.size() >= 3) poly = cut(poly, 1, 0, false);
        if (poly.size() >= 3) poly = cut(poly, 1, H, true);
        // corners the cuts gave twice, and points on a straight run, out (a valid face)
        const double e = 1e-4 * m;
        std::vector<Pt> out;
        for (const Pt& q : poly)
            if (out.empty() || len(q - out.back()) > e) out.push_back(q);
        while (out.size() > 1 && len(out.front() - out.back()) <= e) out.pop_back();
        for (bool again = true; again && out.size() >= 3;) {
            again = false;
            for (size_t i = 0; i < out.size() && out.size() >= 3; ++i) {
                const Pt a = out[(i + out.size() - 1) % out.size()], b = out[i], c = out[(i + 1) % out.size()];
                const ON_2dVector u = b - a, v = c - b;
                if (std::fabs(u.x * v.y - u.y * v.x) <= e * (len(u) + len(v))) {
                    out.erase(out.begin() + long(i));
                    again = true;
                    break;
                }
            }
        }
        return out;
    };
    for (int dir = 0; dir < 2; ++dir)
        for (double s = -H; s < L; s += cell) {
            std::vector<Pt> poly = dir == 0 ? std::vector<Pt>{Pt(s, 0), Pt(s + w, 0), Pt(s + w + H, H), Pt(s + H, H)}
                                            : std::vector<Pt>{Pt(s + H, 0), Pt(s + H + w, 0), Pt(s + w, H), Pt(s, H)};
            poly = clip(poly);
            if (poly.size() >= 3 && std::fabs(urban::signedArea(poly)) > 1e-6 * m * m) {
                ON_Plane pd = pl;  // the second set just behind the first
                if (dir == 1) pd.origin = pd.origin + In * t, pd.UpdateEquation();
                acc.addPrism(pd, poly, {}, In * t, fi);
            }
        }
}

void buildFacade(const Resolved& r, const Pt& a, const Pt& b, double zb, double hw, const std::vector<Opening>& ops, const FaceInfo& base,
                 const std::vector<int>& balconyBays, int nb, double canopyFrom, double canopyTo, double canopyZ, FacadeOut& o, double trim0 = 0,
                 double trim1 = 0, double proj = 0, double pierA = 0, double pierB = 0, const std::vector<Pt>* outline = nullptr)
{
    const double m = r.m;
    const ON_2dVector d2 = b - a;
    const double L = len(d2);
    if (!(L > 1e-9)) return;
    const ON_2dVector u2 = d2 / L;
    const ON_3dVector U(u2.x, u2.y, 0), N(u2.y, -u2.x, 0), Z(0, 0, 1);  // along, out, up
    // Card 49A: a projecting base stands `proj` out of the plan line (thicker, running past the corners by as much).
    if (trim0 > 0 || trim1 > 0) proj = 0;
    const ON_3dPoint A = P3(a, zb) + N * proj;
    const double wallT = r.wall + proj;
    auto at = [&](double u, double v, double in) { return A + U * u + Z * v - N * in; };

    // The wall: openings standing on the wall's foot are notches in its outline, the rest holes; card 49A: an opening
    // reaching an end of the wall (a corner window, never on the wall's foot) is a notch in that side; one running end
    // to end (a ribbon round the corners) leaves a strip below and one above.
    if (outline) {
        // Card 59C: the wall's outline given (u along, v up from the wall's foot; a band below the foot for the slab's edge,
        // the ends following the mass): every opening a hole in it.
        std::vector<Ring> holes;
        for (const Opening& op : ops) holes.push_back(openingRing(op, 6, true));
        o.wall.addPrism(ON_Plane(A, U, Z), *outline, holes, -N * wallT, base);
    } else {
        const double x0 = trim0 - proj, x1 = L - trim1 + proj;
        std::vector<Opening> sorted = ops;
        std::sort(sorted.begin(), sorted.end(), [](const Opening& x, const Opening& y) { return x.u0 < y.u0; });
        const double eu = 1e-6 * std::max(1.0, L);
        const Opening* whole = nullptr;
        for (const Opening& op : sorted)
            if (op.v0 > 1e-9 && op.u0 <= trim0 + eu && op.u1 >= L - trim1 - eu) whole = &op;
        if (whole) {
            o.wall.addBox(A + U * x0, U * (x1 - x0), Z * whole->v0, -N * wallT, base);
            if (hw > whole->v1 + 1e-9) o.wall.addBox(A + U * x0 + Z * whole->v1, U * (x1 - x0), Z * (hw - whole->v1), -N * wallT, base);
        } else {
            std::vector<Pt> outer{Pt(x0, 0)};
            std::vector<Ring> holes;
            std::vector<Pt> leftNotch, rightNotch;
            for (const Opening& op : sorted) {
                if (op.v0 <= 1e-9) {
                    if (!op.arch.empty()) {
                        // Card 74G: an arched door: up the left jamb, over the arch, down the right jamb.
                        std::vector<Pt> a = archPoints(op.arch, op.u0, op.u1, op.spring, op.v1, 6);
                        std::reverse(a.begin(), a.end());
                        outer.push_back(Pt(op.u0, 0));
                        outer.insert(outer.end(), a.begin(), a.end());
                        outer.push_back(Pt(op.u1, 0));
                    } else {
                        outer.push_back(Pt(op.u0, 0)), outer.push_back(Pt(op.u0, op.v1)), outer.push_back(Pt(op.u1, op.v1)), outer.push_back(Pt(op.u1, 0));
                    }
                } else if (op.u0 <= trim0 + eu) {
                    leftNotch = {Pt(x0, op.v1), Pt(op.u1, op.v1), Pt(op.u1, op.v0), Pt(x0, op.v0)};
                } else if (op.u1 >= L - trim1 - eu) {
                    rightNotch = {Pt(x1, op.v0), Pt(op.u0, op.v0), Pt(op.u0, op.v1), Pt(x1, op.v1)};
                } else {
                    holes.push_back(openingRing(op, 6, true));
                }
            }
            outer.push_back(Pt(x1, 0));
            outer.insert(outer.end(), rightNotch.begin(), rightNotch.end());
            outer.push_back(Pt(x1, hw)), outer.push_back(Pt(x0, hw));
            outer.insert(outer.end(), leftNotch.begin(), leftNotch.end());
            if (ops.empty()) o.wall.addBox(A + U * x0, U * (proj > 0 ? x1 - x0 : L - trim0 - trim1), Z * hw, -N * wallT, base);
            else o.wall.addPrism(ON_Plane(A, U, Z), outer, holes, -N * wallT, base);  // the plane's normal U x Z = -N: into the building
        }
        addMitres(o.wall, a, b, zb, hw, r.wall, trim0, trim1, base);
        // Card 49A: pilasters at the facade's ends (stronger ends).
        const double pd = 0.2 * m;
        // Card 49B: a style with pilasters stands giant ones there instead (StylePlace pilaster, after the storeys).
        const bool giant = r.sty && r.sty->pilaster && r.sty->full && r.detailed;
        if (pierA > 0 && !giant) o.wall.addBox(A, U * pierA, Z * hw, N * pd, base);
        if (pierB > 0 && !giant) o.wall.addBox(A + U * (L - pierB), U * pierB, Z * hw, N * pd, base);
    }
    // Frames and glass in each opening, set back into the reveal.
    for (const Opening& op : ops) {
        // Card 49B: a surround round a window (the style's window-surround or arched window), in full detail.
        // (card 74G: not round an arched opening: its square surround hid the arch)
        if (r.sty && r.detailed && !o.head.empty() && op.arch.empty() && (op.type == "punched" || op.type == "french") && op.u0 > 0 && op.u1 < L) {
            const std::string head = o.head == "alternate" ? (op.bay % 2 == 0 ? "triangular" : "segmental") : o.head;
            styled::surround(o.parts, *r.sty, A, U, N, op.u0, op.u1, op.v0, op.v1, head);
        }
        // Card 50A: the frame from the window type (facade-punched: reveal 120, frame 80 deep and 70 wide, mullions 60).
        const dn::component::FacadeKit& kit = r.kit(op.kitKey.empty() ? op.type : op.kitKey);
        const double reveal = kit.reveal + proj;
        // Card 50C: a window as a component: its own frame and glass, and where it stands on the plan line.
        FacadeOut::Comp* comp = nullptr;
        if (r.components && r.detailed) {
            o.comps.emplace_back();
            comp = &o.comps.back();
            comp->c.type = op.kitKey.empty() ? dn::component::facadeTypeFor(op.type) : op.kitKey;
            comp->c.frame = ON_Plane(P3(a, zb) + U * ((op.u0 + op.u1) / 2) + Z * op.v0, U, Z);
            comp->c.w = op.u1 - op.u0, comp->c.h = op.v1 - op.v0, comp->c.wall = wallT;
        }
        Acc& glassTo = comp ? comp->acc : o.glass;
        Acc& frameTo = comp ? comp->acc : o.frame;
        const double fd = kit.frameDepth, fw = kit.frameWidth, mw = kit.mullion;
        FaceInfo fi = base;
        fi.bay = op.bay;
        const double W = op.u1 - op.u0, H = op.v1 - op.v0;
        // Card 74G: an arched opening's glass above its springing: a thin plate of the arch's shape.
        const bool arched = !op.arch.empty();
        const double vtop = arched ? op.spring : op.v1;
        auto archGlass = [&](Acc& to, double u0, double u1, double spring, double top, double in) {
            const std::vector<Pt> a = archPoints(op.arch, u0, u1, spring, top, 6);
            if (a.size() >= 3 && top > spring) to.addPrism(ON_Plane(at(0, 0, in), U, Z), a, {}, -N * (0.01 * m), fi);
        };
        if (!r.detailed) {
            // Simple: one pane filling the opening, no frame (whole districts stay light).
            o.glass.addPane(at(op.u0, op.v0, reveal), U * W, Z * (vtop - op.v0), fi);
            if (arched) archGlass(o.glass, op.u0, op.u1, op.spring, op.v1, reveal);
            continue;
        }
        // The frame is one solid: the opening's rectangle with a hole for each pane, set into the reveal.
        std::vector<Ring> paneHoles;
        // The panes: columns of about paneWidth (a ribbon's bay lines fall on mullions), a transom when asked.
        int k = std::max(1, int(std::lround((W - 2 * fw) / op.paneWidth)));
        if (op.type == "ribbon") k = std::max(1, int(std::lround((W - 2 * fw) / op.paneWidth)));
        const double pw = (W - 2 * fw - (k - 1) * mw) / k;
        if (pw < 0.15 * m) k = 1;
        const double pw1 = (W - 2 * fw - (k - 1) * mw) / k;
        std::vector<std::pair<double, double>> rows;  // pane rows (v0, v1)
        if (op.type == "lattice") {
            // Card 49A: a lattice screen: square-ish small panes in rows too, a solid panel below the transom.
            const double top = arched ? vtop - mw / 2 : op.v1 - fw, low = op.transom > 0 ? op.v0 + op.transom * 0.32 : op.v0 + fw;
            const int nr = std::max(1, int(std::lround((top - low) / std::max(op.paneWidth * 1.4, 0.2 * m))));
            const double rh = (top - low - (nr - 1) * mw) / nr;
            for (int q = 0; q < nr; ++q) rows.push_back({low + q * (rh + mw), low + q * (rh + mw) + rh});
        } else if (op.transom > 0 && op.transom < (vtop - op.v0) - 0.4 * m) {
            const double t0 = op.v0 + op.transom;
            rows = {{op.v0 + fw, t0}, {t0 + mw, arched ? vtop - mw / 2 : op.v1 - fw}};
        } else {
            rows = {{op.v0 + fw, arched ? vtop - mw / 2 : op.v1 - fw}};
        }
        for (int i = 0; i < k; ++i) {
            const double p0 = op.u0 + fw + i * (pw1 + mw);
            for (const auto& [v0, v1] : rows) {
                FaceInfo gi = fi;
                if (op.type == "ribbon") gi.bay = std::clamp(int((p0 + pw1 / 2) / (L / std::max(1, nb))), 0, nb - 1);
                glassTo.addPane(at(p0, v0, reveal + fd / 2), U * pw1, Z * (v1 - v0), gi);
                paneHoles.push_back({Pt(p0, v0), Pt(p0, v1), Pt(p0 + pw1, v1), Pt(p0 + pw1, v0)});
            }
        }
        const ON_Plane fp(at(0, 0, reveal), U, Z);
        if (arched && op.v1 - fw > vtop + mw / 2 + 0.05 * m && W > 2 * fw + 0.1 * m) {
            // Card 74G: the arch's own pane over a bar at the springing.
            paneHoles.push_back(archPoints(op.arch, op.u0 + fw, op.u1 - fw, vtop + mw / 2, op.v1 - fw, 6));
            archGlass(glassTo, op.u0 + fw, op.u1 - fw, vtop + mw / 2, op.v1 - fw, reveal + fd / 2);
        }
        frameTo.addPrism(fp, openingRing(op), paneHoles, -N * fd, fi);
    }
    // Balconies: a slab out from the floor, a solid balustrade along its edges.
    if (!balconyBays.empty() && nb > 0) {
        const double bw = L / nb, depth = r.balconyDepth, th = 0.18 * m, rail = 1.1 * m, rt = 0.06 * m;
        for (int j : balconyBays) {
            FaceInfo fi = base;
            fi.bay = j;
            double u0 = j * bw + 0.15 * m, u1 = (j + 1) * bw - 0.15 * m;
            u0 = std::max(u0, 0.0), u1 = std::min(u1, L);
            if (u1 - u0 < 1.2 * m) continue;
            const ON_3dPoint base0 = at(u0, -th, 0);
            o.balcony.addBox(base0, U * (u1 - u0), N * depth, Z * th, fi);
            // The balustrade round three sides: one U-shaped solid; card 73C: or bars or a lattice on each side.
            const double lb = u1 - u0;
            if (r.rail == "solid" || r.rail.empty()) {
                const ON_Plane bp(at(u0, 0, 0), U, N);
                o.balcony.addPrism(bp, {Pt(0, 0), Pt(0, depth), Pt(lb, depth), Pt(lb, 0), Pt(lb - rt, 0), Pt(lb - rt, depth - rt), Pt(rt, depth - rt), Pt(rt, 0)}, {}, Z * rail, fi);
            } else {
                const ON_3dPoint p0 = at(u0, 0, 0), p1 = at(u0, 0, -depth), p2 = at(u1, 0, -depth), p3 = at(u1, 0, 0);
                railAlong(o.balcony, p0, p1, U, rail, r.rail, r.railCell, m, fi);
                railAlong(o.balcony, p1, p2, -N, rail, r.rail, r.railCell, m, fi);
                railAlong(o.balcony, p3, p2, -U, rail, r.rail, r.railCell, m, fi);
            }
        }
    }
    // A canopy over the shopfronts or the entrance.
    if (canopyTo > canopyFrom + 0.5 * m && r.canopyDepth > 0) {
        FaceInfo fi = base;
        o.canopy.addBox(A + U * canopyFrom + Z * (canopyZ - zb), U * (canopyTo - canopyFrom), N * r.canopyDepth, Z * (0.22 * m), fi);
    }
}

// ---- card 59C: facades on the mass's own surface (core/arch/BuildingForm.h)

// Card 59C2: a flat pane sagging more than this (metres) from the surface over it follows the surface instead.
constexpr double kFollowSag = 0.05;
// Card 59C2: a curved facade's spans break every this much of its turn (the same places for all its pieces).
constexpr double kSpanTurn = 12.0 * ON_PI / 180;

// A piece's breps moved onto the true surface.
void morphAcc(Acc& a, const form::MorphMap& mm)
{
    if (a.b) form::morph(*a.b, mm);
}

// One accumulator's breps and face notes appended to another's.
void mergeAcc(Acc& to, Acc& from)
{
    if (!from.b || from.b->m_F.Count() == 0) return;
    grow(to.brep(), from.b->m_F.Count(), from.b->m_E.Count(), from.b->m_V.Count(), from.b->m_T.Count());
    to.b->Append(*from.b);
    to.faces.insert(to.faces.end(), from.faces.begin(), from.faces.end());
    to.faces.resize(size_t(to.b->m_F.Count()));
    to.area += from.area;
    from.b.reset();
    from.faces.clear();
}

// Spans along u where a facade curves: about 8 degrees of turn each.
double stepFor(const form::Facade& f)
{
    if (!f.curved) return 0;
    return f.L / std::max(1.0, std::ceil(f.turn / (8.0 * ON_PI / 180)));
}

// A plane wall's ends along its line at height z (between the heights it was cut at).
std::pair<double, double> extentAt(const form::Facade& f, double z)
{
    if (f.extent.empty()) return {0, f.L};
    if (f.extent.size() == 1 || f.zs.size() < 2) return f.extent[0];
    size_t k = 0;
    while (k + 2 < f.zs.size() && z > f.zs[k + 1]) ++k;
    const double dz = f.zs[k + 1] - f.zs[k];
    const double t = dz > 0 ? (z - f.zs[k]) / dz : 0;
    return {f.extent[k].first + (f.extent[k + 1].first - f.extent[k].first) * t, f.extent[k].second + (f.extent[k + 1].second - f.extent[k].second) * t};
}

// Card 59C2: a morphed facade's outline in (u, v): its length from v0 to v1; a facade wrapped all the way round has its
// foot and head split at the middle (an edge running all the way round would end where it starts).
std::vector<Pt> bandOutline(const form::Facade& f, double v0, double v1)
{
    if (f.closed) return {Pt(0, v0), Pt(0.5 * f.L, v0), Pt(f.L, v0), Pt(f.L, v1), Pt(0.5 * f.L, v1), Pt(0, v1)};
    return {Pt(0, v0), Pt(f.L, v0), Pt(f.L, v1), Pt(0, v1)};
}

// ---- card 59F: curtain walls (core/arch/CurtainWall.h)

// Faces of a curtain wall into a piece's accumulator, each described (its bearing, its column as the bay, the facade).
void addQuads(Acc& a, const curtain::Quads& q, int facade)
{
    if (q.empty()) return;
    appendQuads(a.brep(), q.pts, q.quads);
    for (size_t j = 0; j < q.quads.size(); ++j) {
        FaceInfo fi;
        fi.orientation = q.bearing[j];
        fi.bay = q.bay[j];
        fi.facade = facade;
        a.faces.push_back(fi);
    }
    a.faces.resize(size_t(a.b->m_F.Count()));
    a.area += q.area;
}

// A facade's surface for the curtain wall: the true surface (a plane wall's ends following the mass: u a share of its
// width at each height), its length at the foot.
struct CwSurf {
    curtain::SurfaceAt at;
    curtain::NormalAt normal;
    double L = 0;
    bool closed = false, straight = false;
};

CwSurf cwStraight(const Pt& a, const Pt& b)
{
    CwSurf s;
    const ON_2dVector d = b - a;
    s.L = len(d);
    const ON_2dVector u = s.L > 0 ? d / s.L : ON_2dVector(1, 0);
    const ON_3dVector N(u.y, -u.x, 0);
    s.at = [a, u](double t, double z) { return ON_3dPoint(a.x + u.x * t, a.y + u.y * t, z); };
    s.normal = [N](double, double) { return N; };
    s.straight = true;
    return s;
}

std::pair<double, double> extentAt(const form::Facade& f, double z);

CwSurf cwSurface(const form::Facade& f, double zFoot)
{
    if (f.kind == form::Facade::Kind::Upright && !f.curved) return cwStraight(f.a, Pt(f.a.x + f.d.x * f.L, f.a.y + f.d.y * f.L));
    CwSurf s;
    const form::Facade* F = &f;
    if (f.kind == form::Facade::Kind::Plane) {
        const auto e = extentAt(f, zFoot);
        const double L0 = e.second - e.first > 1e-9 ? e.second - e.first : f.L;
        const ON_3dVector N(f.d.y, -f.d.x, 0);
        s.L = L0;
        s.at = [F, L0](double u, double z) {
            const auto ez = extentAt(*F, z);
            const double w = ez.first + (u / L0) * (ez.second - ez.first);
            return ON_3dPoint(F->a.x + F->d.x * w, F->a.y + F->d.y * w, z);
        };
        s.normal = [N](double, double) { return N; };
        s.straight = true;
        return s;
    }
    s.L = f.L;
    s.closed = f.closed;
    s.at = [F](double u, double z) { return F->at(u, z); };
    s.normal = [F](double u, double z) { return F->normal(u, z); };
    return s;
}

// The u on the surface's foot nearest p (level distance into `dist`), sampled about every 25 cm.
double projectU(const CwSurf& s, const ON_3dPoint& p, double z, double m, double& dist)
{
    dist = 1e300;
    if (!(s.L > 0)) return 0;
    const int n = std::clamp(int(std::ceil(s.L / (0.25 * m))), 8, 4000);
    double best = 0;
    ON_3dPoint prev = s.at(0, z);
    for (int j = 1; j <= n; ++j) {
        const double ua = s.L * (j - 1) / n, ub = s.L * j / n;
        const ON_3dPoint q = s.at(ub, z);
        const ON_2dVector seg(q.x - prev.x, q.y - prev.y), w(p.x - prev.x, p.y - prev.y);
        const double sl = seg * seg;
        const double t = sl > 0 ? std::clamp((w * seg) / sl, 0.0, 1.0) : 0;
        const ON_2dVector off = w - seg * t;
        const double dd = std::sqrt(off * off);
        if (dd < dist) dist = dd, best = ua + (ub - ua) * t;
        prev = q;
    }
    return best;
}

// A curtain wall's rows in a storey from z0, h high: the slab line, the spandrel's top, mid-storey; the ground storey
// glazed down to the floor with a transom at door height.
void cwRows(int i, double z0, double h, double slab, double m, std::vector<double>& rows, std::vector<char>& sp)
{
    rows.clear(), sp.clear();
    const double z1 = z0 + h;
    if (i == 0) {
        rows.push_back(z0), sp.push_back(0);
        if (h >= 3.8 * m) rows.push_back(z0 + slab + 2.8 * m), sp.push_back(0);
        rows.push_back(z1);
        return;
    }
    const double top = z0 + std::min(slab + 0.6 * m, 0.4 * h);
    rows.push_back(z0), sp.push_back(1);
    rows.push_back(top), sp.push_back(0);
    if (z1 - top > 2.4 * m) rows.push_back(0.5 * (top + z1)), sp.push_back(0);
    rows.push_back(z1);
}

struct CwLines {
    std::vector<double> u0, u1;  // each mullion line's u at the storey's foot and head
    std::vector<char> strong;    // card 48D: the armature's lines (primary mullions)
    bool on = false;
};

// Card 48D (core/DynamicSymmetry.h): a facade L long and H high divided by a dynamic symmetry armature: its upright lines
// (the picked ones when Pick names some) as shares of the width, and the first picked point's share (where the entrance
// goes; -1 none). The frame is the facade itself (Root auto) or a root rectangle as wide as it.
struct DynLines {
    std::vector<double> fr;
    double focus = -1;
    std::string why, name;
};
DynLines dynamicLines(double L, double H, const Rules::Curtain& c)
{
    namespace dy = dn::proportion::dynamic;
    DynLines d;
    dy::Spec sp;
    sp.armature = c.armature.empty() ? std::string("basic") : c.armature;
    const std::string root = lower(c.root);
    if (root.empty() || root == "auto") sp.width = L, sp.height = H;
    else sp.root = c.root, sp.width = L;
    sp.pick = c.pick;
    std::string why;
    const auto set = dy::build(sp, "curtain_wall", &why);
    if (!set) {
        d.why = why;
        return d;
    }
    const double W = set->W > 0 ? set->W : 1;
    for (const auto& l : set->lines) {
        if (l.group == "frame" || l.extra || std::fabs(l.a.x - l.b.x) > 1e-9 * W) continue;
        if (!c.pick.empty() && !set->isPicked(l.name)) continue;
        const double f = l.a.x / W;
        if (f > 0.01 && f < 0.99) d.fr.push_back(f);
    }
    std::sort(d.fr.begin(), d.fr.end());
    std::vector<double> u;
    for (double f : d.fr)
        if (u.empty() || f - u.back() > 0.005) u.push_back(f);
    d.fr = std::move(u);
    if (!c.pick.empty())
        for (const std::string& n : set->picked)
            if (const auto* p = set->point(n)) {
                d.focus = std::clamp(p->p.x / W, 0.0, 1.0);
                break;
            }
    d.name = set->rootName + " " + set->spec.armature;
    return d;
}

// The armature's lines (shares of L) as primary mullions, each span between them divided near the module.
std::vector<double> divideAt(double L, double module, const std::vector<double>& fr, bool closed, std::vector<char>& strong)
{
    std::vector<double> prim{0};
    for (double f : fr) prim.push_back(f * L);
    prim.push_back(L);
    std::vector<double> u;
    strong.clear();
    for (size_t i = 0; i + 1 < prim.size(); ++i) {
        const double span = prim[i + 1] - prim[i];
        if (!(span > 0)) continue;
        const int n = std::max(1, int(std::lround(span / module)));
        for (int j = 0; j < n; ++j) u.push_back(prim[i] + j * span / n), strong.push_back(j == 0 && i > 0 ? 1 : 0);
    }
    if (!closed) u.push_back(L), strong.push_back(0);
    return u;
}

// Card 59F: the mullion lines of every storey's facades on a mass (bands[i], facades in ring order): equal arc lengths
// about `module` apart on the first storey; each storey above carries on from the heads of the one below (the same
// number of lines, spaced equally from the first again) while their spacing stays within reach of the module, else
// starts again. Curvature: each line slants up the storey along the principal curvature direction nearest upright (its
// head then where the next storey's line starts: the lines follow the curvature lines up the building).
std::vector<std::vector<CwLines>> cwPlan(const std::vector<form::Band>& bands, const std::vector<Storey>& st, double module, bool curvature, double m,
                                         const Rules::Curtain* dynamic = nullptr, double buildingHeight = 0)
{
    std::vector<std::vector<CwLines>> out(bands.size());
    std::vector<ON_3dPoint> tops;
    auto spacingOk = [&](const std::vector<double>& us, double L, bool closed) {
        if (us.size() < (closed ? 3u : 2u)) return false;
        double lo = 1e300, hi = 0;
        for (size_t k = 0; k + 1 < us.size(); ++k) lo = std::min(lo, us[k + 1] - us[k]), hi = std::max(hi, us[k + 1] - us[k]);
        if (closed) {
            const double g = us.front() + L - us.back();
            lo = std::min(lo, g), hi = std::max(hi, g);
        }
        return lo >= 0.5 * module && hi <= 1.6 * module;
    };
    for (size_t i = 0; i < bands.size() && i < st.size(); ++i) {
        const double z0 = st[i].z, z1 = z0 + st[i].height;
        std::vector<ON_3dPoint> next;
        for (const form::RingBand& rb : bands[i].rings)
            for (const form::Facade& f : rb.facades) {
                CwLines Ls;
                if (f.roofLike) {
                    out[i].push_back(Ls);
                    continue;
                }
                const CwSurf s = cwSurface(f, z0);
                if (!(s.L > 0.3 * m)) {
                    out[i].push_back(Ls);
                    continue;
                }
                if (dynamic) {
                    // Card 48D: each storey's facade divided by the armature on its own length (the lines stay at the same
                    // shares as the facade narrows or widens), straight up.
                    const DynLines dl = dynamicLines(s.L, buildingHeight > 0 ? buildingHeight : s.L, *dynamic);
                    Ls.u0 = divideAt(s.L, module, dl.fr, s.closed, Ls.strong), Ls.u1 = Ls.u0, Ls.on = true;
                    out[i].push_back(std::move(Ls));
                    continue;
                }
                std::vector<double> carried;
                for (const ON_3dPoint& p : tops) {
                    double d = 0;
                    const double u = projectU(s, p, z0, m, d);
                    if (d < 0.6 * m && (s.closed || (u > 0.3 * module && u < s.L - 0.3 * module))) carried.push_back(u);
                }
                std::sort(carried.begin(), carried.end());
                std::vector<double> c1;
                for (double u : carried)
                    if (c1.empty() || u - c1.back() > 0.2 * module) c1.push_back(u);
                if (s.closed && c1.size() > 1 && c1.front() + s.L - c1.back() < 0.2 * module) c1.pop_back();
                std::vector<double> u0;
                if (s.closed) {
                    // Wrapped: the same number of lines, equally spaced from where the first came up.
                    if (c1.size() >= 3) {
                        u0 = curtain::divide(s.L, s.L / double(c1.size()), true, c1.front());
                        std::sort(u0.begin(), u0.end());
                        if (!spacingOk(u0, s.L, true)) u0.clear();
                    }
                    if (u0.empty()) u0 = curtain::divide(s.L, module, true, 0);
                } else {
                    // Between corners: the lines as they came up (curvature) or equally spaced (storey), as many.
                    if (!c1.empty()) {
                        std::vector<double> c2{0};
                        c2.insert(c2.end(), c1.begin(), c1.end());
                        c2.push_back(s.L);
                        u0 = curvature ? c2 : curtain::divide(s.L, s.L / double(c2.size() - 1), false);
                        if (curvature && !spacingOk(u0, s.L, false)) u0 = curtain::divide(s.L, s.L / double(c2.size() - 1), false);
                        if (!spacingOk(u0, s.L, false)) u0.clear();
                    }
                    if (u0.empty()) u0 = curtain::divide(s.L, module, false);
                }
                std::vector<double> u1 = u0;
                if (curvature && f.kind == form::Facade::Kind::Morph && u0.size() >= 2) {
                    // Each line's slant along the principal direction nearest upright, smoothed with its neighbours
                    // (the numbers from a cut surface are noisy); a wrapped facade turns all its lines by the middle
                    // slant (a helix round it: the lines stay equally spaced and carry on storey to storey).
                    const double H = z1 - z0, zm = 0.5 * (z0 + z1);
                    const size_t K = u0.size();
                    std::vector<double> sl(K, 0);
                    for (size_t k = 0; k < K; ++k)
                        if (s.closed || (k > 0 && k + 1 < K)) sl[k] = curtain::principalSlope(s.at, s.normal, u0[k], zm, 0.5 * module, 0.5 * H);
                    if (s.closed) {
                        std::vector<double> sorted = sl;
                        std::nth_element(sorted.begin(), sorted.begin() + long(K / 2), sorted.end());
                        for (size_t k = 0; k < K; ++k) u1[k] = u0[k] + sorted[K / 2] * H;
                    } else {
                        for (size_t k = 1; k + 1 < K; ++k) {
                            double sum = 0;
                            int cnt = 0;
                            for (size_t j = (k > 2 ? k - 2 : 1); j <= std::min(K - 2, k + 2); ++j) sum += sl[j], ++cnt;
                            u1[k] = std::clamp(u0[k] + (cnt ? sum / cnt : 0) * H, 0.05 * module, s.L - 0.05 * module);
                        }
                        bool ordered = true;
                        for (size_t k = 0; k + 1 < K; ++k) ordered = ordered && u1[k + 1] - u1[k] > 0.5 * module;
                        if (!ordered) u1 = u0;
                    }
                }
                for (size_t k = 0; k < u1.size(); ++k) {
                    double u = u1[k];
                    if (s.closed && s.L > 0) u = std::fmod(std::fmod(u, s.L) + s.L, s.L);
                    next.push_back(s.at(u, z1));
                }
                Ls.u0 = std::move(u0), Ls.u1 = std::move(u1), Ls.on = true;
                out[i].push_back(std::move(Ls));
            }
        tops = std::move(next);
    }
    return out;
}

// A plane wall's outline in (u, v up from zb), its ends following the mass.
std::vector<Pt> planeOutline(const form::Facade& f, double zb, double hw)
{
    std::vector<double> vs{0};
    for (double zk : f.zs)
        if (zk - zb > 1e-6 && zk - zb < hw - 1e-6) vs.push_back(zk - zb);
    vs.push_back(hw);
    std::vector<Pt> out{Pt(extentAt(f, zb).first, 0)};
    for (double v : vs) out.push_back(Pt(extentAt(f, zb + v).second, v));
    for (size_t k = vs.size(); k-- > 1;) out.push_back(Pt(extentAt(f, zb + vs[k]).first, vs[k]));
    std::vector<Pt> clean;
    for (const Pt& p : out)
        if (clean.empty() || len(p - clean.back()) > 1e-9) clean.push_back(p);
    if (clean.size() > 1 && len(clean.front() - clean.back()) < 1e-9) clean.pop_back();
    return clean;
}

// Railings on a plane wall's top where a walkable sloping roof runs along it (the wall's end rising with the roof at
// 1:12 or less); the gentlest such slope into roofSlope.
void wallRails(Acc& rails, const form::Facade& f, double zb, double hw, double m, double& roofSlope)
{
    if (f.zs.size() < 2) return;
    const ON_3dVector Uv(f.d.x, f.d.y, 0), Nv(f.d.y, -f.d.x, 0);
    const ON_Plane rp(ON_3dPoint(f.a.x, f.a.y, zb), Uv, ON_3dVector(0, 0, 1));
    for (int side = 0; side < 2; ++side) {
        // The end's moves between the cut heights; railed when its gentlest move is walkable.
        double gent = -1;
        for (size_t k = 0; k + 1 < f.zs.size(); ++k) {
            const double e0 = side ? f.extent[k].second : f.extent[k].first, e1 = side ? f.extent[k + 1].second : f.extent[k + 1].first;
            const double run = std::fabs(e1 - e0), rise = f.zs[k + 1] - f.zs[k];
            if (run > 0.05 * m && (gent < 0 || rise / run < gent)) gent = rise / run;
        }
        if (gent < 0 || gent > 1.0 / 12 * 1.05) continue;
        if (roofSlope < 0 || gent < roofSlope) roofSlope = gent;
        for (size_t k = 0; k + 1 < f.zs.size(); ++k) {
            const double e0 = side ? f.extent[k].second : f.extent[k].first, e1 = side ? f.extent[k + 1].second : f.extent[k + 1].first;
            if (!(std::fabs(e1 - e0) > 0.05 * m)) continue;
            const double v0 = std::max(0.0, f.zs[k] - zb), v1 = std::min(hw, f.zs[k + 1] - zb);
            if (!(v1 > v0)) continue;
            const auto a0 = extentAt(f, zb + v0), a1 = extentAt(f, zb + v1);
            const double u0 = side ? a0.second : a0.first, u1 = side ? a1.second : a1.first;
            std::vector<Pt> rail{Pt(u0, v0), Pt(u1, v1), Pt(u1, v1 + 1.1 * m), Pt(u0, v0 + 1.1 * m)};
            if (urban::signedArea(rail) < 0) std::reverse(rail.begin(), rail.end());
            FaceInfo ri;
            ri.orientation = f.bearing;
            rails.addPrism(rp, rail, {}, -Nv * (0.08 * m), ri);
        }
    }
}

// Card 59C2: the mass's own sloping roofs made face by face when they are planar (a ramp, a shed, a pyramid): each whole
// face thickened inward by the slab, so a sloping roof is one surface, not bands with lines between them (the storeys'
// bands then leave their roof-like facades out); railings along a walkable roof's sloping edges where a wall meets it.
// Unless roofsOnly, every face above ztop too (the gable walls over the top storey, a flat top), its part above ztop
// thickened inward by the wall (or the slab). False (nothing made) when a mass is not a polysurface, or a sloping roof
// (or, unless roofsOnly, a face above ztop) is not planar or faces down: the roof is then built in bands as before.
bool directTop(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, double ztop, double e, double slab, double wall, double m, double tol, bool roofsOnly,
               Acc& skin, Acc& rails, double& roofSlope)
{
    if (masses.empty()) return false;
    std::vector<std::unique_ptr<ON_Brep>> own;
    std::vector<const ON_Brep*> breps;
    for (const auto& g : masses) {
        const ON_Brep* b = g ? ON_Brep::Cast(g.get()) : nullptr;
        if (!b && g)
            if (const ON_Extrusion* x = ON_Extrusion::Cast(g.get())) {
                own.emplace_back(x->BrepForm());
                b = own.back().get();
            }
        if (!b || !b->IsSolid()) return false;
        breps.push_back(b);
    }
    struct Face {
        ON_Plane pl;
        std::vector<std::vector<ON_3dPoint>> loops;  // outer first, above ztop
        bool roof = false;
        double slope = 0;
        std::vector<std::pair<ON_3dPoint, ON_3dPoint>> railEdges;
    };
    std::vector<Face> faces;
    auto planeOf = [&](const ON_BrepFace& f, ON_Plane& pl) {
        const ON_Surface* srf = f.SurfaceOf();
        if (!srf || !srf->IsPlanar(&pl, std::max(tol, 1e-4 * m))) return false;
        if (f.m_bRev) pl.Flip();
        return true;
    };
    // A closed polygon cut to z >= ztop (one half-space: concave polygons stay whole).
    auto clip = [&](const std::vector<ON_3dPoint>& poly, double ztop) {
        std::vector<ON_3dPoint> out;
        const size_t n = poly.size();
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint& a = poly[i];
            const ON_3dPoint& b = poly[(i + 1) % n];
            const bool ia = a.z >= ztop, ib = b.z >= ztop;
            if (ia) out.push_back(a);
            if (ia != ib) {
                const double t = (ztop - a.z) / (b.z - a.z);
                out.push_back(ON_3dPoint(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, ztop));
            }
        }
        std::vector<ON_3dPoint> clean;
        for (const ON_3dPoint& q : out)
            if (clean.empty() || clean.back().DistanceTo(q) > 1e-6 * m) clean.push_back(q);
        if (clean.size() > 1 && clean.front().DistanceTo(clean.back()) < 1e-6 * m) clean.pop_back();
        return clean;
    };
    for (const ON_Brep* b : breps)
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& f = b->m_F[fi];
            const ON_BoundingBox bb = f.BoundingBox();
            ON_3dVector Nm = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
            if (f.m_bRev) Nm = -Nm;
            const bool sloping = Nm.z > 0.6 && Nm.z < 0.99999;  // a sloping roof (anywhere): made whole
            const bool above = bb.m_max.z > ztop + e;
            if (!sloping && (roofsOnly || !above)) continue;
            Face F;
            if (!planeOf(f, F.pl)) return false;
            const ON_3dVector N = F.pl.zaxis;
            if (N.z < -0.6) return false;  // an overhang's underside above the top storey
            F.roof = N.z > 0.6;
            F.slope = F.roof ? std::sqrt(std::max(0.0, 1 - N.z * N.z)) / N.z : 0;
            const double cut = sloping ? -1e300 : ztop;  // a sloping roof whole; the rest above ztop
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* lp = f.Loop(li);
                if (!lp) continue;
                std::vector<ON_3dPoint> poly;
                for (int ti = 0; ti < lp->TrimCount(); ++ti) {
                    const ON_BrepTrim* t = lp->Trim(ti);
                    if (!t) continue;
                    const ON_Interval d = t->Domain();
                    const int k = t->IsLinear() ? 1 : 24;
                    for (int q = 0; q < k; ++q) {
                        const ON_3dPoint uv = t->PointAt(d.ParameterAt(double(q) / k));
                        poly.push_back(f.PointAt(uv.x, uv.y));
                    }
                    // A walkable roof's sloping edge where it meets a wall: a railing.
                    if (F.roof && li == 0 && t->Edge()) {
                        const ON_BrepEdge* ed = t->Edge();
                        bool wallNext = false;
                        double wallLow = 1e300;  // card 59G: how far the wall next to it falls
                        for (int et = 0; et < ed->TrimCount(); ++et) {
                            const ON_BrepTrim* o = ed->Trim(et);
                            if (!o || o == t || !o->Face() || o->Face() == &f) continue;
                            ON_Plane op;
                            if (planeOf(*o->Face(), op) && std::fabs(op.zaxis.z) < 0.6) {
                                wallNext = true;
                                ON_BoundingBox wb;  // card 59G: the wall's own box (by its edges: its plane's reaches past them)
                                const ON_BrepLoop* wl = o->Face()->OuterLoop();
                                for (int wt = 0; wl && wt < wl->TrimCount(); ++wt)
                                    if (const ON_BrepTrim* x = wl->Trim(wt); x && x->Edge()) x->Edge()->GetTightBoundingBox(wb, wb.IsValid());
                                if (!wb.IsValid()) wb = o->Face()->BoundingBox();
                                const ON_BoundingBox eb = ed->BoundingBox();
                                if (wb.m_max.z <= eb.m_max.z + 0.05 * m) wallLow = std::min(wallLow, wb.m_min.z);
                            }
                        }
                        if (wallNext) {
                            ON_3dPoint p0 = f.PointAt(t->PointAtStart().x, t->PointAtStart().y), p1 = f.PointAt(t->PointAtEnd().x, t->PointAtEnd().y);
                            if (p0.z < cut && p1.z < cut) continue;
                            if (p0.z < cut || p1.z < cut) {
                                ON_3dPoint& lo = p0.z < cut ? p0 : p1;
                                const ON_3dPoint& hi = p0.z < cut ? p1 : p0;
                                const double s = (cut - lo.z) / (hi.z - lo.z);
                                lo = lo + (hi - lo) * s;
                            }
                            // Card 59G: the level ends too where the wall under them falls half a metre or more (the
                            // high end over the ground, the low end standing over it): the whole open edge railed.
                            if (std::fabs(p1.z - p0.z) > 0.05 * m || std::min(p0.z, p1.z) - wallLow > 0.5 * m) F.railEdges.push_back({p0, p1});
                        }
                    }
                }
                std::vector<ON_3dPoint> c = clip(poly, cut);
                if (c.size() >= 3) F.loops.push_back(std::move(c));
                else if (li == 0) break;
            }
            if (!F.loops.empty()) faces.push_back(std::move(F));
        }
    if (faces.empty()) return false;
    double big = -1;
    for (const Face& F : faces) {
        std::vector<Pt> outer;
        std::vector<Ring> holes;
        for (size_t l = 0; l < F.loops.size(); ++l) {
            Ring r2;
            for (const ON_3dPoint& q : F.loops[l]) {
                double x = 0, y = 0;
                F.pl.ClosestPointTo(q, &x, &y);
                r2.push_back(Pt(x, y));
            }
            if (l == 0) outer = std::move(r2);
            else holes.push_back(std::move(r2));
        }
        if (std::fabs(urban::signedArea(outer)) < 1e-4 * m * m) continue;
        FaceInfo fi;
        if (!F.roof) fi.orientation = bearing(ON_2dVector(F.pl.zaxis.x, F.pl.zaxis.y));
        skin.addPrism(F.pl, outer, holes, -F.pl.zaxis * (F.roof ? slab : wall), fi);
        // The gentlest sloping roof of some size (not a sliver's).
        if (F.roof && F.slope > 0.005) {
            ON_BoundingBox fb;
            for (const ON_3dPoint& q : F.loops[0]) fb.Set(q, fb.IsValid());
            if (fb.Diagonal().Length() >= 6 * m && (big < 0 || F.slope < big)) big = F.slope;
        }
    }
    if (big > 0 && (roofSlope < 0 || big < roofSlope)) roofSlope = big;
    for (const Face& F : faces) {
        if (!F.roof || !(F.slope > 0.005) || F.slope > 1.0 / 12 * 1.05) continue;
        ON_3dPoint mid(0, 0, 0);
        for (const ON_3dPoint& q : F.loops[0]) mid = mid + q;
        mid = mid / double(F.loops[0].size());
        for (const auto& [p0, p1] : F.railEdges) {
            ON_3dVector h(p1.x - p0.x, p1.y - p0.y, 0);
            const double lh = h.Length();
            if (!(lh > 0.3 * m)) continue;
            h = h / lh;
            ON_3dVector in(-h.y, h.x, 0);
            if ((mid - p0) * in < 0) in = -in;
            const ON_Plane rp(p0, h, ON_3dVector(0, 0, 1));
            const double dz = p1.z - p0.z;
            const std::vector<Pt> rail{Pt(0, 0), Pt(lh, dz), Pt(lh, dz + 1.1 * m), Pt(0, 1.1 * m)};
            FaceInfo ri;
            ri.orientation = bearing(ON_2dVector(-in.x, -in.y));
            rails.addPrism(rp, rail, {}, in * (0.08 * m), ri);
        }
    }
    return true;
}

// Plans: the largest region of a list.
bool largest(const std::vector<Region>& rs, Region& out)
{
    if (rs.empty()) return false;
    out = *std::max_element(rs.begin(), rs.end(), [](const Region& x, const Region& y) { return x.area() < y.area(); });
    return out.outer.size() >= 3;
}

// Each ring's edges as one list (outer then holes).
struct Edge {
    Pt a, b;
    int ring = 0, index = 0;
};
std::vector<Edge> edgesOf(const Region& g)
{
    std::vector<Edge> e;
    auto add = [&](const Ring& r, int ring) {
        for (size_t i = 0; i < r.size(); ++i) e.push_back({r[i], r[(i + 1) % r.size()], ring, int(i)});
    };
    add(g.outer, 0);
    for (size_t h = 0; h < g.holes.size(); ++h) add(g.holes[h], int(h + 1));
    return e;
}

Region tidy(const Region& g, double tol)
{
    Region out;
    out.outer = urban::simplify(g.outer, tol);
    if (urban::signedArea(out.outer) < 0) std::reverse(out.outer.begin(), out.outer.end());
    for (const Ring& h : g.holes) {
        Ring s = urban::simplify(h, tol);
        if (s.size() < 3) continue;
        if (urban::signedArea(s) > 0) std::reverse(s.begin(), s.end());
        out.holes.push_back(s);
    }
    return out;
}

// ---- cores

struct CoreBox {
    Pt c;
    ON_2dVector dir;  // along
    double l = 0, w = 0;
    Ring ring() const
    {
        const ON_2dVector n(-dir.y, dir.x);
        return {c - dir * (l / 2) - n * (w / 2), c + dir * (l / 2) - n * (w / 2), c + dir * (l / 2) + n * (w / 2), c - dir * (l / 2) + n * (w / 2)};
    }
};

double distToRegion(const Region& g, const Pt& p)
{
    double d = urban::distToRing(g.outer, p);
    for (const Ring& h : g.holes) d = std::min(d, urban::distToRing(h, p));
    return d;
}

bool fits(const Region& g, const CoreBox& c, double margin)
{
    const Ring r = c.ring();
    for (const Pt& p : r)
        if (!g.contains(p) || distToRegion(g, p) < margin) return false;
    // No ring corner of the plan inside the box (a box across a notch).
    auto inside = [&](const Pt& q) { return urban::inRing(r, q); };
    for (const Pt& q : g.outer)
        if (inside(q)) return false;
    for (const Ring& h : g.holes)
        for (const Pt& q : h)
            if (inside(q)) return false;
    return true;
}

std::vector<CoreBox> placeCores(const Region& plan, double typicalArea, const Resolved& r, int storeys, std::vector<std::string>& warn)
{
    const double m = r.m;
    std::vector<CoreBox> cores;
    double share = r.coreShare;
    if (!(share > 0)) share = (r.upper == "office" ? 0.12 : 0.08) + 0.004 * storeys;
    share = std::clamp(share, 0.02, 0.4);
    const double minArea = (storeys >= 5 ? 36.0 : 24.0) * m * m;  // a stair with a lift; a stair alone below five storeys
    const double margin = r.wall + 1.2 * m;
    // The plan's middle lines.
    std::vector<skel::Loop> loops{{plan.outer, {}}};
    for (const Ring& h : plan.holes) loops.push_back({h, {}});
    std::string why;
    auto ax = skel::medialAxis(loops, false, 0, &why);
    // The cores stand at even steps along the middle lines one after another, so the lines are put in an order of their
    // own: the skeleton gives them in the order its events fell, and events at one time (a symmetric plan's branches)
    // fall in an order rounding decides, one way in metres and another in millimetres. Each line runs from its lower
    // end (x, then y), the longest first, then by where they start; lengths and places compared to a millionth of a metre.
    {
        const double eps = 1e-6 * m;
        auto before = [&](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x - eps || (a.x <= b.x + eps && a.y < b.y - eps); };
        auto lineLength = [](const skel::AxisLine& l) {
            double t = 0;
            for (size_t i = 1; i < l.pts.size(); ++i) t += len(l.pts[i] - l.pts[i - 1]);
            return t;
        };
        for (auto& l : ax)
            if (l.pts.size() >= 2 && before(l.pts.back(), l.pts.front())) {
                std::reverse(l.pts.begin(), l.pts.end());
                std::reverse(l.width.begin(), l.width.end());
            }
        std::stable_sort(ax.begin(), ax.end(), [&](const skel::AxisLine& a, const skel::AxisLine& b) {
            if (a.pts.empty() || b.pts.empty()) return !a.pts.empty() && b.pts.empty();
            const double la = lineLength(a), lb = lineLength(b);
            if (std::fabs(la - lb) > eps) return la > lb;
            if (before(a.pts.front(), b.pts.front())) return true;
            if (before(b.pts.front(), a.pts.front())) return false;
            return before(a.pts.back(), b.pts.back());
        });
    }
    double total = 0;
    for (const auto& l : ax)
        for (size_t i = 1; i < l.pts.size(); ++i) total += len(l.pts[i] - l.pts[i - 1]);
    // The box's extent across the plan.
    const urban::Obb ob = urban::orientedBox(plan.outer);
    const double planW = ob.hv * 2, planL = ob.hu * 2;
    if (plan.holes.empty() && total < std::max(0.5 * r.coreSpacing, 6 * m)) {
        // Compact plans: one core in the middle, square-ish, at most 45% of the plan's width.
        const double a = std::max(minArea, share * typicalArea);
        CoreBox c;
        c.c = ob.c;
        c.dir = ob.u;
        c.w = std::min(std::sqrt(a), 0.45 * planW);
        c.l = std::min(a / c.w, 0.5 * planL);
        for (int i = 0; i < 8 && !fits(plan, c, margin); ++i) c.l *= 0.88, c.w *= 0.9;
        if (fits(plan, c, margin)) cores.push_back(c);
        else warn.push_back("no room for a core in the middle of the plan");
        return cores;
    }
    const int n = std::max(1, int(std::ceil(total / r.coreSpacing)));
    const double each = std::max(minArea, share * typicalArea / n);
    const double step = total / n;
    double next = step / 2, run = 0;
    for (const auto& l : ax) {
        for (size_t i = 1; i < l.pts.size(); ++i) {
            const ON_2dVector d = l.pts[i] - l.pts[i - 1];
            const double sl = len(d);
            while (sl > 0 && next <= run + sl && int(cores.size()) < n) {
                const double t = (next - run) / sl;
                CoreBox c;
                c.c = l.pts[i - 1] + d * t;
                c.dir = d / sl;
                const double width = l.width.size() == l.pts.size() ? l.width[i - 1] * (1 - t) + l.width[i] * t : planW;
                c.w = std::clamp(0.5 * width, 5.0 * m, 9.0 * m);
                c.w = std::min(c.w, std::max(width - 2 * margin, 3.0 * m));
                c.l = std::clamp(each / c.w, 4.0 * m, 24.0 * m);
                for (int k = 0; k < 8 && !fits(plan, c, margin); ++k) c.l *= 0.88, c.w *= 0.94;
                if (fits(plan, c, margin)) cores.push_back(c);
                next += step;
            }
            run += sl;
        }
    }
    if (cores.empty()) warn.push_back("no room for a core along the plan's middle line");
    return cores;
}

// ---- 46E: stairs in the cores, inner walls

// A flight's side profile from (u0, 0): k risers of `rise`, k - 1 goings of `g`, a sloping soffit `t` under the nosings.
std::vector<Pt> flightProfile(double u0, int k, double rise, double g, double t)
{
    std::vector<Pt> p{Pt(u0, 0)};
    for (int j = 0; j < k; ++j) {
        p.push_back(Pt(u0 + j * g, (j + 1) * rise));
        if (j < k - 1) p.push_back(Pt(u0 + (j + 1) * g, (j + 1) * rise));
    }
    p.push_back(Pt(u0 + (k - 1) * g, k * rise - t));
    p.push_back(Pt(u0 + g, 0));
    return p;
}

// A dog-leg stair (two flights and a half landing) at one end of a core, from zb up h; a wall across the core behind it
// when the rest is long enough for lifts. False when the core is too small for one.
bool addStair(Acc& a, Acc& walls, const CoreBox& c, double zb, double h, double m)
{
    const double t = 0.25 * m;
    ON_2dVector u = c.dir, v(-c.dir.y, c.dir.x);
    double L = c.l - 2 * t, W = c.w - 2 * t;
    if (W > L) std::swap(L, W), u = ON_2dVector(-c.dir.y, c.dir.x), v = -c.dir;
    int risers = std::max(6, int(std::ceil(h / (0.175 * m) - 1e-9)));
    if (risers % 2) ++risers;
    const int k = risers / 2;
    const double rise = h / risers;
    double g = 0.26 * m, landing = 1.2 * m;
    const double fw = std::min(1.2 * m, (W - 0.1 * m) / 2);
    if (fw < 0.8 * m) return false;
    if ((k - 1) * g + 2 * landing > L) {
        g = std::max(0.22 * m, (L - 2 * landing) / (k - 1));
        if ((k - 1) * g + 2 * landing > L) landing = (L - (k - 1) * g) / 2;
        if (landing < 0.9 * m) return false;
    }
    const Pt O = c.c - u * (L / 2) - v * (W / 2);
    const ON_3dVector U(u.x, u.y, 0), V(v.x, v.y, 0), Z(0, 0, 1);
    const double run = (k - 1) * g;
    FaceInfo fi;
    // Up from the floor's landing along u, back down the other side from the half landing.
    a.addPrism(ON_Plane(P3(O, zb), U, Z), flightProfile(landing, k, rise, g, 0.18 * m), {}, V * fw, fi);
    const Pt O2 = O + u * (landing + run) + v * (fw + 0.1 * m);
    a.addPrism(ON_Plane(P3(O2, zb + k * rise), -U, Z), flightProfile(0, k, rise, g, 0.18 * m), {}, V * fw, fi);
    a.addBox(P3(O + u * (landing + run), zb + k * rise - 0.2 * m), U * landing, V * (2 * fw + 0.1 * m), Z * (0.2 * m), fi);
    const double used = 2 * landing + run;
    if (L - used > 1.8 * m) walls.addBox(P3(O + u * used, zb), U * (0.2 * m), V * W, Z * h, fi);
    return true;
}

// ---- card 49A: what a style adds round the 45C building

// Storey i in the base of a three-part facade: the first baseStoreys (never all of them), or those under baseHeight.
bool isBaseStorey(const Rules::Composition& c, const std::vector<Storey>& st, int i, double zGround, double m)
{
    const int n = int(st.size());
    if (i < 0 || i >= n || n < 2) return false;
    if (c.baseStoreys > 0) return i < std::min(c.baseStoreys, n - 1);
    if (c.baseHeight > 0) return i == 0 || (i < n - 1 && st[size_t(i)].z + st[size_t(i)].height <= zGround + c.baseHeight * m + 0.05 * m);
    return false;
}

// A round column (a 16-sided prism) from z up h.
void addColumn(Acc& a, const Pt& c, double z, double h, double d, const FaceInfo& fi)
{
    std::vector<Pt> ring;
    for (int k = 0; k < 16; ++k) {
        const double t = 2 * ON_PI * k / 16;
        ring.push_back(Pt(c.x + 0.5 * d * std::cos(t), c.y + 0.5 * d * std::sin(t)));
    }
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin = ON_3dPoint(0, 0, z);
    pl.UpdateEquation();
    a.addPrism(pl, ring, {}, ON_3dVector(0, 0, h), fi);
}

// A beam along a to b (plan), `w` wide centred on the line, from z up h.
void addBeam(Acc& a, const Pt& p, const Pt& q, double z, double h, double w, double ext, const FaceInfo& fi)
{
    const ON_2dVector d = q - p;
    const double l = len(d);
    if (!(l > 0)) return;
    const ON_2dVector u = d / l, n(-u.y, u.x);
    const Pt s = p - u * ext - n * (w / 2);
    a.addBox(P3(s, z), ON_3dVector(u.x, u.y, 0) * (l + 2 * ext), ON_3dVector(n.x, n.y, 0) * w, ON_3dVector(0, 0, h), fi);
}

// The string course over the base, the columns of an open storey (pilotis), colonnades and porticoes.
void styleExtras(Building& B, const Rules& rules, const Resolved& r, const Storey& s, int i, int n, bool topOfBase, const MassPlan& mp, int entranceEdge, double eps)
{
    const double m = r.m;
    kit::Kit K;  // card 49B: the style's components
    if (topOfBase && rules.comp.stringCourse) {
        Acc a;
        const double proj = std::clamp(rules.comp.baseProjection, 0.0, 1.0) * m + 0.15 * m, zc = s.z + s.height, h = 0.35 * m;
        for (const Edge& e : edgesOf(s.plan)) {
            const ON_2dVector d = e.b - e.a;
            const double l = len(d);
            if (!(l > eps)) continue;
            const ON_2dVector u = d / l;
            const ON_3dVector U(u.x, u.y, 0), N(u.y, -u.x, 0);
            FaceInfo fi;
            fi.orientation = bearing(ON_2dVector(N.x, N.y));
            a.addBox(P3(e.a, zc) + N * proj - U * proj, U * (l + 2 * proj), ON_3dVector(0, 0, h), -N * (proj + 0.25 * m), fi);
        }
        addPiece(B, Part::Wall, i, s.function, "string", std::move(a));
    }
    if (mp.isOpen(i) && n > mp.open) {
        // Pilotis: columns on the full footprint's outline at the bays, set in a little; the storey's glass line is further in.
        Acc a;
        const double cs = mp.columnSize, zb = s.z + r.slab, h = s.height - r.slab;
        auto ring = [&](const Ring& rg) {
            for (size_t k = 0; k < rg.size(); ++k) {
                const Pt& p = rg[k];
                const Pt& q = rg[(k + 1) % rg.size()];
                const ON_2dVector d = q - p;
                const double l = len(d);
                if (!(l > eps)) continue;
                const ON_2dVector u = d / l, in(-u.y, u.x);
                const int nb = bayCount(r, l);
                for (int j = 0; j < nb; ++j) {
                    const double t = j == 0 ? cs : j * l / nb;
                    // Card 49B: the style's post (pilotis) when it lists one.
                    if (r.sty && r.sty->post) styled::post(K, *r.sty, p + u * t + in * cs, zb, h, cs);
                    else addColumn(a, p + u * t + in * cs, zb, h, cs, FaceInfo{});
                }
            }
        };
        ring(mp.base.outer);
        addPiece(B, Part::Wall, i, s.function, "column", std::move(a));
        addKit(B, K, i, s.function);
    }
    const std::string col = lower(rules.colonnade);
    if (i == 0 && !col.empty() && col != "none") {
        const int k = std::clamp(rules.colonnadeStoreys, 1, std::max(1, n));
        double h = 0;
        for (int j = 0; j < k && j < n; ++j) h += B.storeys[size_t(j)].height;
        const double depth = std::clamp(rules.colonnadeDepth, 0.5, 8.0) * m, cs = std::clamp(rules.columnSize, 0.2, 2.0) * m;
        const double zb = s.z + r.slab, colH = h - r.slab - 0.55 * m;
        Acc cols, beams, floor;
        const Ring& g = mp.base.outer;
        const size_t nr = g.size();
        // Card 74G: with the style's arched heads, the columns carry arches (an arcade: a wall band over them with an
        // arch between each two) instead of a flat beam. False when the storey is too low for them (then the beam).
        auto arcade = [&](const Pt& a0, const Pt& a1, int bays, double z, double top, double thick) {
            if (r.windowArch.empty() || bays < 1) return false;
            const ON_2dVector d = a1 - a0;
            const double l = len(d);
            if (!(l > eps)) return false;
            const ON_2dVector u = d / l;
            const double bw = l / bays, W = bw - cs, band = 0.35 * m;
            if (!(W > 0.6 * m)) return false;
            // The arch as high as the style's kind asks, lowered (to a segmental arch at the least) to keep the springing
            // 2.4 m or more over the walk.
            Opening probe;
            probe.arch = r.windowArch;
            const double H = top - band - z;
            double rise = std::min(archRise(probe.arch, W), H - 2.4 * m);  // the columns still read as columns (2.4 m and up)
            if (rise < 0.15 * W) return false;
            if (rise < archRise(probe.arch, W) - 1e-9 && (probe.arch == "round" || probe.arch == "horseshoe" || rise < 0.5 * W)) probe.arch = "segmental";
            const double crown = top - band, spring = crown - rise;
            std::vector<Pt> outline{Pt(0, spring)};
            for (int j = 0; j < bays; ++j) {
                const double u0 = j * bw + cs / 2, u1 = (j + 1) * bw - cs / 2;
                std::vector<Pt> a = archPoints(probe.arch, u0, u1, spring, crown, 6);
                std::reverse(a.begin(), a.end());  // left springer over to the right one
                outline.insert(outline.end(), a.begin(), a.end());
            }
            outline.push_back(Pt(l, spring)), outline.push_back(Pt(l, top)), outline.push_back(Pt(0, top));
            const ON_2dVector nrm(u.y, -u.x);
            ON_Plane pl(P3(a0 - nrm * (thick / 2), 0), ON_3dVector(u.x, u.y, 0), ON_3dVector(0, 0, 1));
            beams.addPrism(pl, outline, {}, ON_3dVector(nrm.x, nrm.y, 0) * thick, FaceInfo{});
            for (int j = 0; j <= bays; ++j) addColumn(cols, a0 + d * (double(j) / bays), z, spring - z, cs, FaceInfo{});
            return true;
        };
        auto colonnadeAlong = [&](size_t e, double from, double to, int bays) {
            // Columns `depth` out of edge e from `from` to `to` (along it), `bays` spans; a beam over them.
            const Pt& p = g[e];
            const Pt& q = g[(e + 1) % nr];
            const ON_2dVector d = q - p;
            const double l = len(d);
            if (!(l > eps) || bays < 1) return;
            const ON_2dVector u = d / l, out(u.y, -u.x);
            // Under storeys (r.arcadeSetback): the columns on the building line, their faces flush with the walls above.
            const bool under = r.arcadeSetback > 0 && col == "front";
            const double off = under ? -cs * 0.5 : depth;
            const Pt a0 = p + u * from + out * off, a1 = p + u * to + out * off;
            // Card 49B: a portico of the style's order (its entablature round three sides, a pediment over a portico or a
            // short front); the 49A columns and beam otherwise.
            const bool styledPortico = !under && r.sty && r.sty->order &&
                                       styled::portico(K, *r.sty, p, q, from, to, depth, zb, h - r.slab, col == "entrance" || to - from < 20 * m);
            if (!styledPortico && !arcade(a0, a1, bays, zb, zb + colH + 0.55 * m, cs * 1.1)) {
                for (int j = 0; j <= bays; ++j) addColumn(cols, a0 + (a1 - a0) * (double(j) / bays), zb, colH, cs, FaceInfo{});
                addBeam(beams, a0, a1, zb + colH, 0.55 * m, cs * 1.1, cs * 0.6, FaceInfo{});
            }
            // The floor under it (from the wall line out past the columns) and a roof slab over a portico.
            ON_Plane pl(P3(p + u * from, s.z), ON_3dVector(u.x, u.y, 0), ON_3dVector(out.x, out.y, 0));
            const double ext = cs * 0.6, w = to - from;
            if (under) floor.addPrism(pl, {Pt(0, -depth), Pt(w, -depth), Pt(w, 0), Pt(0, 0)}, {}, ON_3dVector(0, 0, r.slab), FaceInfo{});
            else floor.addPrism(pl, {Pt(-ext, 0), Pt(w + ext, 0), Pt(w + ext, depth + ext), Pt(-ext, depth + ext)}, {}, ON_3dVector(0, 0, r.slab), FaceInfo{});
            if (col == "entrance" && !styledPortico) {
                ON_Plane top(P3(p + u * from, zb + colH + 0.55 * m), ON_3dVector(u.x, u.y, 0), ON_3dVector(out.x, out.y, 0));
                beams.addPrism(top, {Pt(-ext, 0), Pt(w + ext, 0), Pt(w + ext, depth + ext), Pt(-ext, depth + ext)}, {}, ON_3dVector(0, 0, 0.3 * m), FaceInfo{});
            }
        };
        if (col == "court") {
            // Card 65C: a gallery round each court (a cloister walk, a peristyle, a veranda facing the court): columns on
            // the court's outline shrunk by the depth, a beam over them, the walk's floor, and a lean-to roof from the
            // wall down to the columns, low enough to pass under a one-storey roof's eaves.
            const double pitchG = std::clamp(rules.pitch * 0.6, 10.0, 25.0);
            const double rise = depth * std::tan(pitchG * ON_PI / 180);
            const double colG = std::max(2.4 * m, std::min(colH, B.storeys[0].height - r.slab - 0.55 * m - rise - 0.3 * m));
            for (const Ring& hole : mp.base.holes) {
                Ring court(hole.rbegin(), hole.rend());  // counterclockwise
                if (urban::signedArea(court) < 0) std::reverse(court.begin(), court.end());
                Region inner;
                if (!offsetRegion(Region{court, {}}, -depth, inner) || inner.outer.size() < 3 || inner.area() < 4 * m * m) continue;
                const Ring& o = inner.outer;
                for (size_t e = 0; e < o.size(); ++e) {
                    const Pt& p = o[e];
                    const Pt& q = o[(e + 1) % o.size()];
                    const double l = len(q - p);
                    if (!(l > eps)) continue;
                    const int nb = std::max(1, bayCount(r, l));
                    if (arcade(p, q, nb, zb, zb + colG + 0.45 * m, cs * 1.1)) continue;  // card 74G: a cloister of arches
                    for (int j = 0; j < nb; ++j) addColumn(cols, p + (q - p) * (double(j) / nb), zb, colG, cs, FaceInfo{});
                    addBeam(beams, p, q, zb + colG, 0.45 * m, cs * 1.1, cs * 0.55, FaceInfo{});
                }
                Region walk;
                if (offsetRegion(Region{court, {}}, -(depth + cs * 0.6), walk) && walk.outer.size() >= 3) {
                    Ring h = walk.outer;
                    std::reverse(h.begin(), h.end());
                    ON_Plane pl = ON_Plane::World_xy;
                    pl.origin = ON_3dPoint(0, 0, s.z);
                    pl.UpdateEquation();
                    floor.addPrism(pl, court, {h}, ON_3dVector(0, 0, r.slab), FaceInfo{});
                }
                Region eave;
                if (offsetRegion(Region{court, {}}, -(depth + std::max(0.4 * m, cs)), eave) && eave.outer.size() >= 3) {
                    Acc c;
                    Ring eh = eave.outer;
                    std::reverse(eh.begin(), eh.end());
                    roof::Params rp;
                    rp.type = roof::Type::Gable;
                    rp.autoGables = false;
                    rp.pitch = pitchG;
                    rp.fascia = 0.15 * m;
                    rp.wallTop = zb + colG + 0.45 * m;
                    for (size_t e = 0; e < court.size(); ++e) rp.gableEdges.push_back(int(e));  // against the wall: upright
                    roof::Result rr = roof::build({court, eh}, rp, std::max(1e-6 * m, eps));
                    if (rr.ok && rr.solid) {
                        c.faces = describeByNormals(*rr.solid);
                        c.b = std::move(rr.solid);
                    } else if (ON_Brep* br = slabOf(Region{court, {eh}}, zb + colG + 0.45 * m, 0.25 * m)) {
                        c.faces = describeByNormals(*br);
                        c.b.reset(br);
                    }
                    addPiece(B, Part::Canopy, 0, s.function, "gallery", std::move(c));
                }
            }
        } else if (col == "all") {
            // Round the ground storey: columns on the outline grown by the depth, at its corners and bays; a beam ring.
            Region grown;
            if (offsetRegion(Region{g, {}}, depth, grown)) {
                const Ring& o = grown.outer;
                std::vector<Pt> at;  // the columns' places
                for (size_t e = 0; e < o.size(); ++e) {
                    const Pt& p = o[e];
                    const Pt& q = o[(e + 1) % o.size()];
                    const double l = len(q - p);
                    if (!(l > eps)) continue;
                    const int nb = bayCount(r, std::max(l - 2 * depth, r.bay));
                    for (int j = 0; j < nb; ++j) at.push_back(p + (q - p) * (double(j) / nb));
                }
                // Card 49B: a Chinese gallery (eave columns, beams, que-ti, bracket sets) or a peristyle of the order.
                styled::Gallery gal;
                bool styledRing = false;
                if (r.sty && r.sty->chinese()) gal = styled::gallery(K, *r.sty, o, at, zb, h - r.slab, rules.columnSize), styledRing = gal.ok;
                else if (r.sty && r.sty->order) styledRing = styled::peristyle(K, *r.sty, o, at, zb, h - r.slab);
                if (!styledRing)
                    for (size_t e = 0; e < o.size(); ++e) {
                        const Pt& p = o[e];
                        const Pt& q = o[(e + 1) % o.size()];
                        if (!(len(q - p) > eps)) continue;
                        addBeam(beams, p, q, zb + colH, 0.55 * m, cs * 1.1, cs * 0.55, FaceInfo{});
                    }
                if (!styledRing)
                    for (const Pt& c : at) addColumn(cols, c, zb, colH, cs, FaceInfo{});
                Region fl;
                if (offsetRegion(Region{g, {}}, depth + cs * 0.6, fl)) {
                    ON_Plane pl = ON_Plane::World_xy;
                    pl.origin = ON_3dPoint(0, 0, s.z);
                    pl.UpdateEquation();
                    floor.addPrism(pl, fl.outer, {}, ON_3dVector(0, 0, r.slab), FaceInfo{});
                }
                // Storeys above the colonnade: a skirt roof over it (the walls above stand back from its edge).
                Region skirt;
                const double eaveOut = gal.ok ? std::max(0.5 * m, 0.3 * depth) : 0;
                if (n > k && offsetRegion(Region{g, {}}, gal.ok ? depth + gal.reach + eaveOut : depth + cs * 0.6 + 0.6 * m, skirt)) {
                    Acc c;
                    Ring hole = g;
                    std::reverse(hole.begin(), hole.end());
                    // A lean-to ring: its outer edges slope up to the wall (the wall's edges stand upright).
                    roof::Params rp;
                    rp.type = roof::Type::Gable;
                    rp.autoGables = false;
                    rp.pitch = std::clamp(rules.pitch * 0.75, 15.0, 35.0);
                    rp.fascia = 0.15 * m;
                    rp.wallTop = zb + colH + 0.25 * m;
                    // Card 49B: on the bracket sets: the roof passes over the eave purlin just above it.
                    if (gal.ok) rp.fascia = std::max(0.15 * m, 12 * gal.fen), rp.wallTop = gal.top + rp.fascia - eaveOut * std::tan(rp.pitch * ON_PI / 180);
                    if (gal.ok) styled::cornerLift(*r.sty, rp, gal.fen);
                    for (size_t e = 0; e < hole.size(); ++e) rp.gableEdges.push_back(int(skirt.outer.size() + e));
                    roof::Result rr = roof::build({skirt.outer, hole}, rp, std::max(1e-6 * m, eps));
                    if (gal.ok && rr.ok) styled::roofDress(K, *r.sty, rr, gal.fen, rp.pitch, rp.fascia, true);
                    if (rr.ok && rr.solid) {
                        c.faces = describeByNormals(*rr.solid);
                        c.b = std::move(rr.solid);
                    } else if (ON_Brep* br = slabOf(Region{skirt.outer, {hole}}, zb + colH + 0.55 * m, 0.3 * m)) {
                        c.faces = describeByNormals(*br);
                        c.b.reset(br);
                    }
                    addPiece(B, Part::Canopy, 0, s.function, "skirt", std::move(c));
                }
            }
        } else if (entranceEdge >= 0 && size_t(entranceEdge) < nr) {
            const double l = len(g[(size_t(entranceEdge) + 1) % nr] - g[size_t(entranceEdge)]);
            const int nb = bayCount(r, l);
            const double bw = l / nb;
            if (col == "front") {
                colonnadeAlong(size_t(entranceEdge), 0, l, nb);
            } else {  // entrance: a portico over the middle bays (three when there are five or more)
                const int span = nb >= 5 ? 3 : 1, j0 = nb / 2 - span / 2;
                colonnadeAlong(size_t(entranceEdge), j0 * bw, (j0 + span) * bw, span);
            }
        }
        addPiece(B, Part::Wall, 0, s.function, "column", std::move(cols));
        addPiece(B, Part::Wall, 0, s.function, "beam", std::move(beams));
        addPiece(B, Part::Slab, 0, s.function, "terrace", std::move(floor));
        addKit(B, K, 0, s.function);
    }
}

// The cornice round the roof (three-part facades) and the plinth under the building.
// Card 73C: "W=2.2 S=1.0" (metres by facade: N E S W, by the facade's outward bearing) or one number for all; `dflt`
// where none is said. The value for an outward bearing; false when the text is not that.
bool readBySide(const std::string& text, double dflt, std::map<char, double>& out, double& all)
{
    out.clear();
    all = dflt;
    std::istringstream ss(text);
    for (std::string item; ss >> item;) {
        const size_t eq = item.find('=');
        char* end = nullptr;
        const std::string v = eq == std::string::npos ? item : item.substr(eq + 1);
        const double x = std::strtod(v.c_str(), &end);
        if (!end || end == v.c_str() || !std::isfinite(x)) return false;
        if (eq == std::string::npos) {
            all = x;
            continue;
        }
        std::string k = item.substr(0, eq);
        for (char& c : k) c = char(std::toupper(static_cast<unsigned char>(c)));
        if (k == "ALL") all = x;
        else if (k.size() == 1 && std::string("NESW").find(k[0]) != std::string::npos) out[k[0]] = x;
        else return false;
    }
    return true;
}
char sideOfBearing(double brg) { return "NESW"[int(std::lround(std::fmod(brg + 360.0, 360.0) / 90.0)) % 4]; }

// A counterclockwise ring grown edge by edge: each edge moved out by its side's distance, the corners where the moved
// lines meet.
Ring growBySide(const Ring& ring, const std::map<char, double>& by, double all, double m)
{
    const size_t n = ring.size();
    if (n < 3) return ring;
    std::vector<Pt> pa(n);
    std::vector<ON_2dVector> du(n);
    for (size_t k = 0; k < n; ++k) {
        const Pt a = ring[k], b = ring[(k + 1) % n];
        ON_2dVector d = b - a;
        const double L = len(d);
        d = L > 0 ? d / L : ON_2dVector(1, 0);
        const ON_2dVector out(d.y, -d.x);
        const auto it = by.find(sideOfBearing(bearing(out)));
        const double dist = (it != by.end() ? it->second : all) * m;
        pa[k] = a + out * dist, du[k] = d;
    }
    Ring g(n);
    for (size_t k = 0; k < n; ++k) {
        const size_t j = (k + n - 1) % n;  // the line before
        const double den = du[j].x * du[k].y - du[j].y * du[k].x;
        if (std::fabs(den) < 1e-9) {
            g[k] = pa[k];
            continue;
        }
        const ON_2dVector w = pa[k] - pa[j];
        const double t = (w.x * du[k].y - w.y * du[k].x) / den;
        g[k] = pa[j] + du[j] * t;
    }
    return g;
}

// Card 73C: the roof carried further on the sides roof.cover names than its overhang: each gable pushed out along
// itself, each eave's edge carried on down its slope (lengthened at the ends by its neighbours' extra reach), so the
// slopes continue as planes over a veranda.
void coverRoof(Acc& a, const roof::Result& rr, const std::vector<std::vector<ON_2dPoint>>& loops, const std::string& cover, const roof::Params& p, double m, Building& B)
{
    std::map<char, double> by;
    double all = -1;
    if (!readBySide(cover, -1, by, all) || by.empty()) {
        B.warnings.push_back("roof cover is metres from the walls by facade, like \"W=2.4 S=1.0\" (not \"" + cover + "\"): not used");
        return;
    }
    // The plan edges (through all loops in order) and each one's extra reach past the overhang.
    std::vector<double> extra;
    std::vector<ON_2dVector> outOf;
    for (const auto& l : loops)
        for (size_t k = 0; k < l.size(); ++k) {
            ON_2dVector d = l[(k + 1) % l.size()] - l[k];
            const double L = d.Length();
            d = L > 0 ? d / L : ON_2dVector(1, 0);
            const ON_2dVector out(d.y, -d.x);
            const auto it = by.find(sideOfBearing(bearing(out)));
            const double want = it != by.end() ? it->second * m : (all >= 0 ? all * m : p.overhang);
            extra.push_back(std::clamp(want - p.overhang, 0.0, 8.0 * m));
            outOf.push_back(out);
        }
    const double tp = std::tan(std::clamp(p.pitch, 1.0, 85.0) * ON_PI / 180);
    int made = 0;
    auto planeOf = [](const std::vector<ON_3dPoint>& pts, ON_Plane& pl, std::vector<Pt>& two) {
        if (pts.size() < 3) return false;
        ON_3dVector x(0, 0, 0);
        for (size_t i = 1; i < pts.size() && !(x.Length() > 1e-9); ++i) x = ON_3dVector(pts[i].x - pts[0].x, pts[i].y - pts[0].y, 0);
        if (!x.Unitize()) return false;
        pl = ON_Plane(pts[0], x, ON_3dVector::ZAxis);
        two.clear();
        for (const auto& q : pts) two.push_back(Pt((q - pts[0]) * x, q.z - pts[0].z));
        return true;
    };
    for (const roof::Face& f : rr.faces) {
        if (f.edge < 0 || size_t(f.edge) >= extra.size() || !(extra[size_t(f.edge)] > 0.01 * m)) continue;
        const double e = extra[size_t(f.edge)];
        const ON_2dVector out = outOf[size_t(f.edge)];
        ON_Plane pl;
        std::vector<Pt> two;
        if (!planeOf(f.outer, pl, two)) continue;
        const bool gableSide = std::find(rr.gableEdges.begin(), rr.gableEdges.end(), f.edge) != rr.gableEdges.end();
        if (f.kind == roof::FaceKind::Gable || (gableSide && f.kind == roof::FaceKind::Fascia)) {  // a gable end (and the strip under it) straight out
            a.addPrism(pl, two, {}, ON_3dVector(out.x, out.y, 0) * e, FaceInfo{});
            ++made;
        } else if (f.kind == roof::FaceKind::Fascia) {
            // lengthened along the eave by the neighbouring edges' extra reach
            const size_t ne = extra.size();
            const double ePrev = extra[(size_t(f.edge) + ne - 1) % ne], eNext = extra[(size_t(f.edge) + 1) % ne];
            double lo = 1e300, hi = -1e300;
            for (const Pt& q : two) lo = std::min(lo, q.x), hi = std::max(hi, q.x);
            // which end is the previous edge's: the plane's x runs along the face as its loop does (either way)
            const ON_2dVector along(pl.xaxis.x, pl.xaxis.y), d(-out.y, out.x);
            const bool forward = along * d > 0;
            const double extLo = forward ? ePrev : eNext, extHi = forward ? eNext : ePrev;
            for (Pt& q : two) {
                if (std::fabs(q.x - lo) < 1e-6 * m) q.x -= extLo;
                else if (std::fabs(q.x - hi) < 1e-6 * m) q.x += extHi;
            }
            a.addPrism(pl, two, {}, ON_3dVector(out.x * e, out.y * e, -tp * e), FaceInfo{});
            ++made;
        }
    }
    if (made) B.notes.push_back("the roof carried further on " + std::to_string(made) + " sides (roof cover " + cover + ")");
}

// Card 73C: the building on short posts: a deck (the base grown by Rules::deck) its floor's thickness under the
// ground storey, posts at the bays under it, a rail round the deck where it reaches out, steps up at the entrance.
void postsAndDeck(Building& B, const Rules& rules, const Resolved& r, double z0, double postH, const MassPlan& mp, int entranceEdge)
{
    const double m = r.m;
    const std::string fn = B.storeys.front().function;
    std::map<char, double> by;
    double all = 0.3;
    if (!readBySide(rules.deck, 0.3, by, all)) {
        B.warnings.push_back("deck is metres past the walls, or by facade like \"W=2.2 S=1.0\" (not \"" + rules.deck + "\"): 0.3 m used");
        by.clear(), all = 0.3;
    }
    for (auto& [k, v] : by) v = std::clamp(v, 0.0, 6.0);
    all = std::clamp(all, 0.0, 6.0);
    const Ring& base = mp.base.outer;
    const Ring deck = growBySide(base, by, all, m);
    const double deckT = std::min(0.2 * m, 0.5 * postH), top = z0 + postH;
    Acc d;
    if (ON_Brep* br = slabOf(Region{deck, {}}, top - deckT, deckT)) {
        d.faces = describeByNormals(*br);
        d.b.reset(br);
    }
    addPiece(B, Part::Slab, 0, fn, "deck", std::move(d));
    // Posts: on a grid of about a bay over the deck's box, those inside the deck (and its corners).
    const urban::Obb bx = urban::orientedBox(deck);
    const double col = std::clamp(rules.columnSize > 0 ? rules.columnSize : 0.2, 0.08, 1.0) * m, spacing = std::clamp(r.bay, 2.0 * m, 6.0 * m);
    const int nu = std::max(1, int(std::lround(2 * bx.hu / spacing))), nv = std::max(1, int(std::lround(2 * bx.hv / spacing)));
    const ON_2dVector v(-bx.u.y, bx.u.x);
    Acc posts;
    int count = 0;
    for (int i = 0; i <= nu; ++i)
        for (int j = 0; j <= nv; ++j) {
            const double a = -bx.hu + col / 2 + (2 * bx.hu - col) * i / nu, b = -bx.hv + col / 2 + (2 * bx.hv - col) * j / nv;
            const Pt c = bx.c + bx.u * a + v * b;
            if (!urban::inRing(deck, c)) continue;
            const ON_3dPoint o(c.x - bx.u.x * col / 2 - v.x * col / 2, c.y - bx.u.y * col / 2 - v.y * col / 2, z0);
            posts.addBox(o, ON_3dVector(bx.u.x, bx.u.y, 0) * col, ON_3dVector(v.x, v.y, 0) * col, ON_3dVector(0, 0, postH - deckT), FaceInfo{});
            ++count;
        }
    addPiece(B, Part::Wall, 0, fn, "column", std::move(posts));
    // The rail round the deck's edges that stand out from the walls, a gap and steps at the entrance.
    Acc rail, steps;
    const size_t n = deck.size();
    const double railH = 1.0 * m;
    for (size_t k = 0; k < n && n == base.size(); ++k) {
        const Pt a = deck[k], b = deck[(k + 1) % n];
        const ON_2dVector dv = b - a;
        const double L = len(dv);
        if (!(L > 0.3 * m)) continue;
        const ON_2dVector u = dv / L, out(u.y, -u.x);
        const double reach = (a - base[k]) * out;
        if (reach < 0.5 * m) continue;
        const ON_3dVector In(-out.x, -out.y, 0);
        auto railTo = [&](double s0, double s1) {
            if (s1 - s0 < 0.2 * m) return;
            railAlong(rail, ON_3dPoint(a.x + u.x * s0, a.y + u.y * s0, top), ON_3dPoint(a.x + u.x * s1, a.y + u.y * s1, top), In, railH, r.rail, r.railCell, m, FaceInfo{});
        };
        if (int(k) == entranceEdge && postH > 0.25 * m) {
            const double w = std::min(1.6 * m, 0.4 * L), s0 = L / 2 - w / 2;
            railTo(0, s0), railTo(s0 + w, L);
            const int k2 = std::max(1, int(std::ceil(postH / (0.18 * m) - 1e-9)));
            const double rise = postH / k2, run = 0.3 * m;
            for (int q = 1; q < k2 + 1; ++q) {  // from the deck's edge down and out
                const double zt = top - q * rise;
                const ON_3dPoint o(a.x + u.x * s0 + out.x * (q - 1) * run, a.y + u.y * s0 + out.y * (q - 1) * run, z0);
                steps.addBox(o, ON_3dVector(u.x, u.y, 0) * w, ON_3dVector(out.x, out.y, 0) * run, ON_3dVector(0, 0, std::max(zt - z0, 0.02 * m)), FaceInfo{});
            }
        } else {
            railTo(0, L);
        }
    }
    addPiece(B, Part::Balcony, 0, fn, "rail", std::move(rail));
    addPiece(B, Part::Slab, 0, fn, "steps", std::move(steps));
    B.notes.push_back("on " + std::to_string(count) + " posts " + std::to_string(int(std::lround(postH / m * 100))) + " cm high under a deck");
}

// Card 74G: a barrel vault or a butterfly roof over a plan that is about a rectangle (its oriented box): the roof's
// section (a segmental arch `t` thick, or two slopes falling to a valley in the middle) carried along the long side
// `overhang` past the ends and the sides; the ends under it closed by tympana standing on the walls. The section's rise:
// the barrel's from `pitch` (the arch's slope at its springing, degrees), the butterfly's slopes at `pitch`. False, with
// why, when the plan is far from a rectangle (it is the oriented box's less than 85 %).
bool vaultRoof(Acc& roofOut, Acc& ends, const Region& plan, const std::string& kind, double z, double pitch, double overhang, double t, double wall, double m,
               double& top, std::string& why)
{
    const urban::Obb ob = urban::orientedBox(plan.outer);
    if (!(ob.hv > 0.5 * m) || !(ob.hu > 0.5 * m)) return why = "the plan is too small", false;
    if (plan.area() < 0.85 * 4 * ob.hu * ob.hv) return why = "the plan is not near a rectangle (a " + kind + " roof runs over one)", false;
    // Along the short side when the plan is long; a square plan: along u.
    const ON_2dVector u = ob.u, v(-ob.u.y, ob.u.x);
    const double L = ob.hu + overhang, w = ob.hv + overhang;  // half lengths of the roof
    const double tanP = std::tan(std::clamp(pitch, 3.0, 60.0) * ON_PI / 180);
    std::vector<Pt> sec;  // the section (across v, up), counterclockwise
    std::vector<Pt> under;  // what the ends close under the roof (across, up from z): above the wall top
    if (kind == "barrel") {
        // A segmental arch through the walls' lines at z: rise f with the arch's slope at the springing = pitch.
        const double half = ob.hv, f = half * std::tan(std::clamp(pitch, 10.0, 80.0) * ON_PI / 360);
        const double R = (half * half + f * f) / (2 * f), cy = f - R;
        const double a0 = std::asin(std::clamp(half / R, -1.0, 1.0));
        const int n = 16;
        // The outer arc carried down past the walls by the overhang (on the same circle), the inner one t under it.
        const double reach = std::asin(std::clamp(w / (R + t), -1.0, 1.0));
        std::vector<Pt> outerArc, innerArc;
        for (int i = 0; i <= n; ++i) {
            const double a = -reach + 2 * reach * i / n;
            outerArc.push_back(Pt((R + t) * std::sin(a), cy + (R + t) * std::cos(a)));
        }
        for (int i = n; i >= 0; --i) {
            const double a = -reach + 2 * reach * i / n;
            innerArc.push_back(Pt(R * std::sin(a), cy + R * std::cos(a)));
        }
        // Counterclockwise: the inner arc from the right (+v) to the left under, then the outer back over the top.
        for (const Pt& q : innerArc) sec.push_back(q);
        for (int i = 0; i <= n; ++i) sec.push_back(outerArc[size_t(i)]);
        for (int i = 0; i <= n; ++i) {
            const double a = -a0 + 2 * a0 * i / n;
            under.push_back(Pt(R * std::sin(a), cy + R * std::cos(a)));
        }
        top = z + f + t;
    } else {
        // Butterfly: from the valley in the middle (at z + t) the two slopes rise to the sides.
        const double edge = w * tanP;
        sec = {Pt(-w, edge), Pt(0, 0), Pt(w, edge), Pt(w, edge + t), Pt(0, t), Pt(-w, edge + t)};
        std::reverse(sec.begin(), sec.end());
        if (urban::signedArea(sec) < 0) std::reverse(sec.begin(), sec.end());
        under = {Pt(ob.hv, ob.hv * tanP), Pt(0, 0), Pt(-ob.hv, ob.hv * tanP)};
        top = z + edge + t;
    }
    if (urban::signedArea(sec) < 0) std::reverse(sec.begin(), sec.end());
    // The section's plane: across (v) and up, at the far end; carried along u over the roof's length.
    const ON_3dPoint o(ob.c.x - u.x * L, ob.c.y - u.y * L, z);
    const ON_Plane pl(o, ON_3dVector(v.x, v.y, 0), ON_3dVector(0, 0, 1));
    roofOut.addPrism(pl, sec, {}, ON_3dVector(u.x, u.y, 0) * (2 * L), FaceInfo{});
    // The tympana: the end walls carried up under the roof (the region between the wall top and the roof's underside).
    if (under.size() >= 3) {
        std::vector<Pt> ring = under;
        if (kind == "barrel") ring.push_back(ring.front());  // closed by the chord at z
        ring.erase(std::unique(ring.begin(), ring.end(), [](const Pt& a, const Pt& b) { return (a - b).Length() < 1e-9; }), ring.end());
        if (ring.size() >= 2 && (ring.front() - ring.back()).Length() < 1e-9) ring.pop_back();
        if (kind == "butterfly") {
            // Two triangles: from each side's top down to the valley and along the wall top.
            for (int side = -1; side <= 1; side += 2) {
                const std::vector<Pt> tri = {Pt(0, 0), Pt(side * ob.hv, 0), Pt(side * ob.hv, ob.hv * tanP)};
                for (int e = -1; e <= 1; e += 2) {
                    const ON_3dPoint eo(ob.c.x + u.x * e * ob.hu, ob.c.y + u.y * e * ob.hu, z);
                    ends.addPrism(ON_Plane(eo, ON_3dVector(v.x, v.y, 0), ON_3dVector(0, 0, 1)), tri, {}, ON_3dVector(u.x, u.y, 0) * (-e * wall), FaceInfo{});
                }
            }
        } else {
            for (int e = -1; e <= 1; e += 2) {
                const ON_3dPoint eo(ob.c.x + u.x * e * ob.hu, ob.c.y + u.y * e * ob.hu, z);
                ends.addPrism(ON_Plane(eo, ON_3dVector(v.x, v.y, 0), ON_3dVector(0, 0, 1)), ring, {}, ON_3dVector(u.x, u.y, 0) * (-e * wall), FaceInfo{});
            }
        }
    }
    return true;
}

void styleRoofAndPlinth(Building& B, const Rules& rules, const Resolved& r, double z0, double plinthH, double ztop, bool flat, const MassPlan& mp, double eps,
                        int entranceEdge)
{
    if (mp.posts && plinthH > 0) {  // card 73C
        postsAndDeck(B, rules, r, z0, plinthH, mp, entranceEdge);
        plinthH = 0;
    }
    const double m = r.m;
    (void)eps;
    const Storey& last = B.storeys.back();
    const int n = int(B.storeys.size());
    kit::Kit K;  // card 49B
    const styled::Set* S = r.sty;
    if (rules.comp.cornice > 0 && S && (S->cornice || S->entablature)) {
        // Card 49B: a moulded cornice (the order's cornice profile) instead of the slab.
        const double c = std::clamp(rules.comp.cornice, 0.05, 3.0) * m;
        double proj = c;
        if (!flat) proj = std::min(c, std::max(0.1 * m, (rules.overhang >= 0 ? rules.overhang : 0.5) * m - 0.15 * m));
        const double h = std::clamp(rules.comp.corniceHeight, 0.1, 3.0) * m;
        styled::corniceRing(K, *S, last.plan, flat ? ztop + r.slab : ztop, h, proj, r.wall);
        addKit(B, K, n, last.function, "cornice", Part::Roof);
    } else if (rules.comp.cornice > 0) {
        double c = std::clamp(rules.comp.cornice, 0.05, 3.0) * m;
        const double h = std::clamp(rules.comp.corniceHeight, 0.1, 3.0) * m;
        if (!flat) c = std::min(c, std::max(0.1 * m, (rules.overhang >= 0 ? rules.overhang : 0.5) * m - 0.15 * m));
        Region g;
        if (offsetRegion(last.plan, c, g)) {
            // Card 49C: a ring round the roof's edge, not a slab over the roof (whose top it shared: the two flickered).
            if (flat) {
                g.holes = {Ring(last.plan.outer.rbegin(), last.plan.outer.rend())};
            }
            const double top = flat ? ztop + r.slab : ztop;
            Acc a;
            if (ON_Brep* br = slabOf(g, top - h, h)) {
                a.faces = describeByNormals(*br);
                a.b.reset(br);
            }
            addPiece(B, Part::Roof, n, last.function, "cornice", std::move(a));
        }
    }
    if (plinthH > 0) {
        double margin = std::clamp(rules.plinthMargin, 0.0, 10.0) * m;
        const std::string col = lower(rules.colonnade);
        if (col == "all") margin = std::max(margin, std::clamp(rules.colonnadeDepth, 0.5, 8.0) * m + 0.8 * m);
        Region g = mp.base;
        g.holes.clear();
        Region grown;
        if (margin > 0 && offsetRegion(g, margin, grown)) g = grown;
        for (const Ring& h : mp.base.holes) {
            // A courtyard keeps its own plinth edge (the margin into the court).
            Region hr{Ring(h.rbegin(), h.rend()), {}}, in;
            if (offsetRegion(hr, -margin, in) && in.outer.size() >= 3) g.holes.push_back(Ring(in.outer.rbegin(), in.outer.rend()));
        }
        Acc a;
        if (ON_Brep* br = slabOf(g, z0, plinthH)) {
            a.faces = describeByNormals(*br);
            a.b.reset(br);
        }
        addPiece(B, Part::Slab, 0, B.storeys.front().function, "plinth", std::move(a));
        // Card 49B: the platform's base course and coping, steps in front of the entrance.
        if (S && (S->platform || S->order)) {
            Pt sa, sb, at;
            bool steps = false;
            double width = 0;
            const Ring& b0 = mp.base.outer;
            if (entranceEdge >= 0 && size_t(entranceEdge) < b0.size()) {
                sa = b0[size_t(entranceEdge)], sb = b0[(size_t(entranceEdge) + 1) % b0.size()];
                const ON_2dVector d = sb - sa;
                const double L = len(d);
                if (L > 0) {
                    const ON_2dVector u = d / L, out(u.y, -u.x);
                    at = sa + d * 0.5 + out * margin;
                    sa = sa + out * margin, sb = sb + out * margin;
                    const int nb = bayCount(r, L);
                    width = std::min(L * 0.8, (col == "entrance" && nb >= 5 ? 3.0 : 1.2) * L / nb);
                    steps = true;
                }
            }
            styled::platform(K, *S, g, z0, plinthH, steps, sa, sb, at, width);
            addKit(B, K, 0, B.storeys.front().function);
        }
    }
    // Card 49B: quoins up the convex corners above the base, and giant pilasters at the facades' ends.
    if (S && (S->quoins || (S->pilaster && r.pier > 0)) && r.detailed && S->full) {
        int firstBody = 0;
        while (firstBody < n - 1 && isBaseStorey(rules.comp, B.storeys, firstBody, z0 + plinthH, m)) ++firstBody;
        const Storey& fb = B.storeys[size_t(firstBody)];
        const Ring& ring = fb.plan.outer;
        const size_t nr = ring.size();
        for (size_t k = 0; k < nr; ++k) {
            const Pt& c = ring[k];
            const ON_2dVector uIn = c - ring[(k + nr - 1) % nr], uOut = ring[(k + 1) % nr] - c;
            const double li = len(uIn), lo = len(uOut);
            if (!(li > eps) || !(lo > eps)) continue;
            const bool convex = uIn.x * uOut.y - uIn.y * uOut.x > 0;
            const bool square = std::abs((uIn.x * uOut.x + uIn.y * uOut.y) / (li * lo)) < 0.2;
            if (!convex) continue;
            // up to the last storey that still has this corner
            double z1 = fb.z + fb.height;
            for (int j = firstBody + 1; j < n; ++j) {
                bool has = false;
                for (const Pt& q : B.storeys[size_t(j)].plan.outer) has = has || len(q - c) < 0.01 * m;
                if (!has) break;
                z1 = B.storeys[size_t(j)].z + B.storeys[size_t(j)].height;
            }
            const double zb0 = fb.z + r.slab * 0;
            if (S->quoins && square) styled::quoins(K, *S, c, uIn / li, zb0, z1);
            if (S->pilaster && r.pier > 0) {
                const ON_2dVector ui = uIn / li, uo = uOut / lo;
                styled::pilaster(K, *S, P3(c, 0), ON_3dVector(ui.x, ui.y, 0), ON_3dVector(ui.y, -ui.x, 0), -r.pier / 2, zb0, z1, r.pier);
                styled::pilaster(K, *S, P3(c, 0), ON_3dVector(uo.x, uo.y, 0), ON_3dVector(uo.y, -uo.x, 0), r.pier / 2, zb0, z1, r.pier);
            }
        }
        addKit(B, K, firstBody, fb.function);
    }
}

}  // namespace

namespace {
Building buildRules(const Input& in, const Rules& rules, double tol);
}  // namespace

Ring archedOpening(const std::string& arch, double u0, double u1, double v0, double v1, int segs)
{
    Opening o;
    o.u0 = u0, o.u1 = u1, o.v0 = v0, o.v1 = v1, o.arch = arch == "none" ? std::string() : arch;
    fitArch(o);
    return openingRing(o, segs);
}

namespace {
Building buildUnchecked(const Input& in, const Rules& rules, double docTol);
}

// 2026-12-23: every closed piece faces outward. All 222 styles built on one slab and checked: the Gothic styles' gable
// walls (pointed windows cut through them) came out closed but inside out (a negative volume: Booleans, weight and
// printing go wrong on such a solid). Whatever made a piece, a style's move included, it is turned here.
Building build(const Input& in, const Rules& rules, double docTol)
{
    Building B = buildUnchecked(in, rules, docTol);
    // (OpenNURBS on its own cannot tell: its SolidOrientation() answers "unknown" for a solid nobody marked, so a test
    // for "inward" on it never fires. The signed volume tells.)
    // Roughly: which way a piece faces is all that is asked (see orientSolidOutward).
    for (Piece& p : B.pieces)
        if (ON_Brep* b = p.brep.get()) orientSolidOutward(*b, true);
    return B;
}

namespace {
Building buildUnchecked(const Input& in, const Rules& rules, double docTol)
{
    // Card 77L: the rules' own tolerance, 1 mm whatever the model's unit and tolerance: a millimetre model's 0.001 mm and
    // a metre model's 0.001 m cut the mass at other heights and kept other points of its sections, so the same sentence
    // gave another core (69 pieces against 70). The solids are exact to the document's tolerance either way.
    const double tol = 1e-3 * (rules.unit > 0 ? rules.unit : 1);
    (void)docTol;
    // Card 65F: the building's own moves (BuildingShape.h): their words checked, the ones that are other rules laid in
    // first, split levels built as two halves.
    if (!rules.shapeReady && shape::any(rules)) {
        if (const std::string why = shape::check(rules); !why.empty()) {
            Building bad;
            bad.why = why;
            return bad;
        }
        Rules r2 = shape::prepared(rules);
        r2.shapeReady = true;
        if (shape::wantsSplit(r2)) return shape::buildSplit(in, r2, tol);
        return build(in, r2, tol);
    }
    if (!rules.moves) return buildRules(in, rules, tol);
    // Card 65B: the style's moves run round the making (StyleMoves.h); the building inside is made without them.
    Rules plain = rules;
    plain.moves = nullptr;
    return rules.moves(in, plain, tol, [tol](const Input& i, const Rules& r) {
        if (!r.moves) return buildRules(i, r, tol);
        Rules q = r;
        q.moves = nullptr;
        return buildRules(i, q, tol);
    });
}
}  // namespace

int appendPrism(ON_Brep& b, const ON_Plane& pl, std::vector<Pt> outer, std::vector<Ring> holes, const ON_3dVector& dir)
{
    return appendPrismImpl(b, pl, std::move(outer), std::move(holes), dir);
}

void appendBox(ON_Brep& b, const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w) { appendBoxImpl(b, o, u, v, w); }

std::vector<FaceInfo> facesByNormals(const ON_Brep& b) { return describeByNormals(b); }

void appendQuad(ON_Brep& b, const ON_3dPoint& p0, const ON_3dPoint& p1, const ON_3dPoint& p2, const ON_3dPoint& p3) { appendQuads(b, {p0, p1, p2, p3}, {{0, 1, 2, 3}}); }

namespace {

Building buildRules(const Input& in, const Rules& rules, double tol)
{
    Building B;
    Resolved r;
    const double m = r.m = rules.unit > 0 ? rules.unit : 1;
    // Card 50A: the window types' frames (millimetres / 1000 * model units per metre: the very numbers used before).
    for (const char* word : {"punched", "french", "door", "curtain", "ribbon", "shopfront", "lattice"}) {
        const std::string id = dn::component::facadeTypeFor(word);
        dn::component::TypePtr t = rules.types ? rules.types(id) : nullptr;
        if (!t) t = dn::component::library(id);
        std::string why;
        if (!t || !dn::component::facadeKit(*t, [m](double v) { return v / 1000 * m; }, r.kits[word], &why)) {
            B.why = "The window type " + id + " cannot be used" + (why.empty() ? std::string() : ": " + why);
            return B;
        }
    }
    r.components = rules.windowComponents;
    // Card 50C: a window type given by name (its id, a document's own, a 49B alias): its layout word and its frame.
    const WindowWord byName = [&r, &rules, m](const std::string& name, std::string& out) {
        dn::component::TypePtr t = rules.types ? rules.types(name) : nullptr;
        if (!t) {
            const std::string id = dn::component::typeIdFor(nullptr, name);
            if (!id.empty()) t = dn::component::library(id);
        }
        if (!t || t->builder != "facade.opening") return false;
        dn::component::FacadeKit k;
        if (!dn::component::facadeKit(*t, [m](double v) { return v / 1000 * m; }, k)) return false;
        const std::string lay = k.layout == "door" ? "french" : k.layout;
        static const std::set<std::string> words{"punched", "french", "curtain", "ribbon", "shopfront", "lattice"};
        if (!words.count(lay)) return false;
        r.kits[t->id] = k;
        r.layouts[t->id] = lay;
        out = t->id;
        return true;
    };
    auto windowWord = [&byName](const std::string& text, std::string& out) { return readWindowType(text, out) || byName(text, out); };
    // The function: the rule, else the mass's own, else from 45B's footprint type.
    std::string fn = "auto";
    if (!readFunction(rules.function, fn)) {
        B.why = "Function must be residential, office, retail, mixed, mixed-office or public (not \"" + rules.function + "\")";
        return B;
    }
    if (fn == "auto" && !in.function.empty()) {
        std::string f2;
        if (readFunction(in.function, f2)) fn = f2;
    }
    if (fn == "auto") fn = in.type.empty() || in.type == "point" ? "residential" : "mixed";
    B.function = fn;
    r.upper = fn == "mixed" ? "residential" : fn == "mixed-office" ? "office" : fn;
    r.ground = fn == "mixed" || fn == "mixed-office" ? "retail" : fn;
    // Heights.
    r.slab = std::max(0.0, rules.slab) * m;
    r.ht = (rules.typicalHeight > 0 ? rules.typicalHeight : typicalFor(r.upper)) * m;
    r.hg = (rules.groundHeight > 0 ? rules.groundHeight : std::max(groundFor(r.ground), r.ht / m)) * m;
    r.htop = (rules.topHeight > 0 ? rules.topHeight : r.ht / m) * m;
    // Card 74K: the programme's storey heights said on the mass win (a chapel's one tall storey in a style of houses)
    if (in.storeyHeight > 0) r.ht = r.htop = in.storeyHeight * m;
    if (in.groundHeight > 0) r.hg = in.groundHeight * m;
    if (r.ht < r.slab + 1.8 * m || r.hg < r.slab + 1.8 * m || r.htop < r.slab + 1.8 * m) {
        B.why = "a storey must be at least 1.8 m clear above its slab";
        return B;
    }
    int n = rules.storeys;
    if (n <= 0) n = in.storeys;
    // Card 73C: short posts take their height off the mass's before the storeys are counted.
    const double postLift = lower(rules.grounding) == "pilotis" && rules.postHeight > 0 ? std::clamp(rules.postHeight, 0.3, 2.2) * m : 0;
    if (n <= 0 && in.height > 0) n = std::max(1, 1 + int(std::lround((in.height - postLift - r.hg - r.htop) / r.ht)) + 1);
    if (n <= 0) n = 6;
    if (n > 300) {
        B.why = "at most 300 storeys";
        return B;
    }
    r.n = n;
    r.wall = std::max(0.1, rules.wall) * m;
    r.sill = std::max(0.0, rules.sill) * m;
    r.bay = (rules.bayWidth > 0 ? std::max(rules.bayWidth, 1.2) : bayFor(r.upper)) * m;
    r.wwr = rules.windowRatio > 0 ? std::clamp(rules.windowRatio, 0.05, 0.95) : in.windowRatio > 0 ? std::clamp(in.windowRatio, 0.05, 0.95) : wwrFor(r.upper);  // card 74K: the mass's
    r.coreShare = rules.coreShare;
    r.coreSpacing = std::max(12.0, rules.coreSpacing) * m;
    r.balconyDepth = std::clamp(rules.balconyDepth, 0.0, 4.0) * m;
    r.slabHidden = lower(rules.slabEdge) == "hidden";
    r.rail = lower(rules.balconyRail).empty() ? std::string("solid") : lower(rules.balconyRail);
    r.railCell = std::clamp(rules.railCell > 0 ? rules.railCell : 0.18, 0.08, 0.6) * m;
    r.canopyDepth = std::clamp(rules.canopyDepth, 0.0, 8.0) * m;
    r.setbackDepth = std::max(0.0, rules.setbackDepth) * m;
    r.parapet = std::max(0.0, rules.parapet) * m;
    r.detailed = lower(rules.detail) != "simple";
    // Card 49B: the components the style lists (its elements.list), found once for the building.
    styled::Set sty;
    if (!rules.elements.empty()) {
        sty = styled::resolve(rules.elements, rules.types, m, r.detailed && rules.elementsFull);
        // light: tall or large buildings (over four storeys, or more than 100 m round)
        sty.light = n > 4 || [&] {
            double per = 0;
            for (size_t k = 0; k < in.footprint.outer.size(); ++k) per += len(in.footprint.outer[(k + 1) % in.footprint.outer.size()] - in.footprint.outer[k]);
            return per > 100 * m;
        }();
        if (sty.any()) r.sty = &sty;
    }
    // Card 49D: the modern components among them (StyleModern).
    styled::Modern mod;
    if (!rules.elements.empty()) {
        mod = styled::resolveModern(rules.elements, rules.types, m, r.detailed && rules.elementsFull);
        mod.light = sty.light;
        if (mod.any()) r.mod = &mod;
    }
    // Card 49A: the style's composition.
    {
        const Rules::Composition& c = rules.comp;
        r.symmetry = c.symmetry, r.align = c.verticalAlign, r.windowShape = std::clamp(c.windowShape, 0.0, 6.0);
        r.windowArch = lower(c.windowArch) == "none" ? std::string() : lower(c.windowArch);
        static const std::set<std::string> arches{"round", "segmental", "pointed", "ogee", "tudor", "horseshoe"};
        if (!r.windowArch.empty() && !arches.count(r.windowArch)) {
            B.why = "Window Arch must be none, round, segmental, pointed, ogee, tudor or horseshoe (not \"" + c.windowArch + "\")";
            return B;
        }
        r.ends = lower(c.ends.empty() ? "none" : c.ends), r.corners = lower(c.corners.empty() ? "auto" : c.corners);
        if (r.ends != "none" && r.ends != "solid" && r.ends != "piers") {
            B.why = "Ends must be none, solid or piers (not \"" + c.ends + "\")";
            return B;
        }
        if (r.corners != "auto" && r.corners != "window" && r.corners != "solid") {
            B.why = "Corners must be auto, window or solid (not \"" + c.corners + "\")";
            return B;
        }
        r.pier = r.ends == "piers" ? std::clamp(0.2 * r.bay, 0.5 * m, 1.2 * m) : 0;
    }
    if (rules.setbackAbove > 0 && rules.setbackAbove < n) r.setbackFrom = rules.setbackAbove;
    else if (rules.setbackAbove < 0 && n + rules.setbackAbove >= 1) r.setbackFrom = n + rules.setbackAbove;
    SideRule sideRule = readSideRule(rules.window, byName);
    if (!sideRule.ok) {
        B.why = "Window must be auto, punched, french, curtain, ribbon, shopfront or none, a facade window type (facade-curtain, a document's own "
                "copy of one ...), or per side like \"S=french N=punched\" (not \"" + rules.window + "\")";
        return B;
    }
    if (rules.window == "auto" || lower(rules.window).empty()) {
        std::string w;
        if (!in.window.empty() && windowWord(in.window, w)) sideRule.all = w;
    }
    std::string roofType = lower(in.roof.empty() || lower(rules.roof) != "flat" ? rules.roof : in.roof);
    // Card 74G: a style's house roof on a tower: a gable, half-hip or shed over nine storeys or more reads as a house
    // set on a block; a hip (a cap) instead, the shed a flat roof.
    if (rules.roofByStyle && n >= 9 && (roofType == "gable" || roofType == "half-hip" || roofType == "shed")) {
        B.notes.push_back("a tall building (" + std::to_string(n) + " storeys): the style's " + roofType + " roof is made " +
                          (roofType == "shed" ? "a flat roof" : "a hip roof") + " (a house's roof on a tower reads wrong)");
        roofType = roofType == "shed" ? "flat" : "hip";
    }
    roof::Type rt = roof::Type::Hip;
    const bool flat = roofType.empty() || roofType == "flat";
    // Card 74G: a barrel vault or a butterfly roof (over a plan near a rectangle).
    const std::string vault = roofType == "barrel" || roofType == "vault" ? std::string("barrel") : roofType == "butterfly" ? std::string("butterfly") : std::string();
    if (!flat && vault.empty() && !roof::typeFromName(roofType, rt)) {
        B.why = "Roof must be flat, hip, gable, shed, hip-and-gable, half-hip, flat-top, mansard, barrel or butterfly (not \"" + roofType + "\")";
        return B;
    }
    const std::string unitsRule = lower(rules.units), accessRule = lower(rules.access);
    if (!unitsRule.empty() && unitsRule != "auto" && unitsRule != "on" && unitsRule != "off") {
        B.why = "Unit Plans must be auto, on or off (not \"" + rules.units + "\")";
        return B;
    }
    if (!accessRule.empty() && accessRule != "auto" && accessRule != "point" && accessRule != "double" && accessRule != "single") {
        B.why = "Access must be auto, point, double or single (not \"" + rules.access + "\")";
        return B;
    }
    const std::string balc = lower(rules.balconies);
    if (balc != "auto" && balc != "all" && balc != "alternate" && balc != "staggered" && balc != "none" && !balc.empty()) {
        B.why = "Balconies must be auto, all, alternate, staggered or none (not \"" + rules.balconies + "\")";
        return B;
    }
    // Card 59F: the facade and its curtain wall.
    std::string facadeRule = lower(rules.facade);
    facadeRule.erase(std::remove_if(facadeRule.begin(), facadeRule.end(), [](char c) { return c == ' ' || c == '-' || c == '_'; }), facadeRule.end());
    if (facadeRule.empty()) facadeRule = "auto";
    if (facadeRule == "curtain" || facadeRule == "cw" || facadeRule == "幕墙") facadeRule = "curtainwall";
    if (facadeRule == "window" || facadeRule == "开窗") facadeRule = "windows";
    if (facadeRule != "auto" && facadeRule != "curtainwall" && facadeRule != "windows") {
        B.why = "Facade must be auto, curtainwall or windows (not \"" + rules.facade + "\")";
        return B;
    }
    const std::string cwSystem = lower(rules.curtain.system.empty() ? std::string("unitized") : rules.curtain.system);
    if (cwSystem != "unitized" && cwSystem != "unitised" && cwSystem != "stick") {
        B.why = "the curtain wall's system must be unitized or stick (not \"" + rules.curtain.system + "\")";
        return B;
    }
    const std::string cwGrid = lower(rules.curtain.grid.empty() ? std::string("auto") : rules.curtain.grid);
    if (cwGrid != "auto" && cwGrid != "storey" && cwGrid != "curvature") {
        B.why = "the curtain wall's grid must be auto, storey or curvature (not \"" + rules.curtain.grid + "\")";
        return B;
    }
    const std::string cwDivision = lower(rules.curtain.division.empty() ? std::string("module") : rules.curtain.division);
    if (cwDivision != "module" && cwDivision != "dynamic") {
        B.why = "the curtain wall's division must be module or dynamic (not \"" + rules.curtain.division + "\")";
        return B;
    }
    if (cwDivision == "dynamic") {
        const DynLines probe = dynamicLines(30 * m, 60 * m, rules.curtain);
        if (!probe.why.empty()) {
            B.why = "the curtain wall's dynamic division: " + probe.why;
            return B;
        }
    }
    if (!std::isfinite(rules.curtain.module) || rules.curtain.module < 0.6 || rules.curtain.module > 6 || !std::isfinite(rules.curtain.fins) || rules.curtain.fins < 0 ||
        rules.curtain.fins > 2) {
        B.why = "the curtain wall's module is 0.6 to 6 m and its fins 0 to 2 m";
        return B;
    }
    if (!std::isfinite(rules.curtain.mullion) || rules.curtain.mullion < 0 || rules.curtain.mullion > 0.6 || rules.curtain.mullion > 0.5 * rules.curtain.module) {
        B.why = "the curtain wall's mullions are 0 (the system's own) to 0.6 m wide, and under half the module";
        return B;
    }

    // ---- storeys and their plans
    const double eps = std::max(tol, 1e-6 * m) * 10;
    Region base = tidy(in.footprint, std::max(tol, 0.01 * m));
    if (base.outer.size() < 3 || !(base.area() > 1.0 * m * m)) {
        B.why = "the footprint is too small (under 1 m²) or not a closed outline";
        return B;
    }
    // Card 49A: mass operations before the rules (MassOps.cpp): a courtyard cut into a solid block; the plinth lifts it.
    const MassPlan mp = massPlan(rules, base, m, eps, B.warnings);
    if (!mp.why.empty()) {
        B.why = mp.why;
        return B;
    }
    base = mp.base;
    // Card 73C: short posts lift the building as a plinth does (on posts and a deck, not a solid base).
    const double plinthH = mp.plinth ? std::clamp(rules.plinthHeight, 0.0, 3.0) * m : mp.posts ? std::clamp(rules.postHeight, 0.3, 2.2) * m : 0;
    // Card 59A: a style's twist, lean, taper ... make the true form (MassForm.h) over the plan and storeys; each storey's
    // plan is its section at mid-storey (upright storeys of the leaning or twisted form until 59C builds on the form).
    std::function<bool(double, Region&)> planAt = in.planAt;
    const bool hasForm = !rules.form.kind.empty() && rules.form.kind != "none";  // card 59D: a style's massing.form
    std::shared_ptr<dn::arch::mass::Form> madeForm;
    std::shared_ptr<dn::arch::mass::Form> formHold;  // card 59C: the style's form, built on as the mass
    if ((!mp.forms.empty() || hasForm) && !in.planAt) {
        dn::arch::mass::Request fr;
        fr.plan = base;
        fr.z0 = in.z0 + plinthH;
        fr.m = m, fr.tol = std::max(tol, 1e-6 * m);
        fr.levels.push_back(0);
        for (int i = 0; i < n; ++i) fr.levels.push_back(fr.levels.back() + (i == 0 ? r.hg : i == n - 1 ? r.htop : r.ht));
        fr.ops = mp.forms;
        fr.form = rules.form;
        auto form = std::make_shared<dn::arch::mass::Form>(dn::arch::mass::makeForm(fr));
        madeForm = form;
        if (!form->ok) {
            B.why = "the mass operations cannot be made: " + form->why;
            return B;
        }
        planAt = [form](double z, Region& out) { return form->planAt(z, out); };
        formHold = form;
        for (const std::string& note : form->notes)
            if (note.rfind("twist eased", 0) == 0) B.warnings.push_back(note);  // card 75C: a style's twist fitted to a low mass
    }
    // Card 59C: on the mass itself (the node's or BuildingFromMass's mass, or the style's 59A form): the walls are its own
    // surface per storey, the roof its own top. Upright storeys as before when asked (Walls upright), and for the 49A
    // operations, setbacks and the plinth (they change upright storeys' plans).
    const std::string wallsRule = lower(rules.walls.empty() ? std::string("true") : rules.walls);
    if (wallsRule != "true" && wallsRule != "upright") {
        B.why = "Walls must be true or upright (not \"" + rules.walls + "\")";
        return B;
    }
    const std::string panelsRule = lower(rules.panels.empty() ? std::string("flat") : rules.panels);
    if (panelsRule != "flat" && panelsRule != "follow") {
        B.why = "Panels must be flat or follow (not \"" + rules.panels + "\")";
        return B;
    }
    std::vector<std::shared_ptr<const ON_Geometry>> massHold = in.masses;
    if (massHold.empty() && formHold)
        for (const auto& p : formHold->pieces)
            if (p.brep && p.cut) massHold.push_back(std::shared_ptr<const ON_Geometry>(formHold, p.brep.get()));  // card 59D: not its skins
    const bool onForm = wallsRule == "true" && !massHold.empty() && mp.ops.empty() && mp.open == 0 && !mp.plinth && !mp.posts && r.setbackFrom <= 0;
    if (wallsRule == "true" && !massHold.empty() && !onForm)
        B.warnings.push_back("the mass is built in upright storeys: setbacks, pilotis, a plinth and the 49A mass operations work on upright storeys");
    // What is cut: fine closed meshes of the masses (a SubD's surface), each height cut once.
    std::vector<std::shared_ptr<const ON_Geometry>> cutHold;
    if (onForm)
        for (const auto& g : massHold)
            if (g) {
                auto c = form::cutMesh(*g, m);
                cutHold.push_back(c ? c : g);
            }
    std::vector<const ON_Geometry*> raw;
    for (const auto& g : cutHold) raw.push_back(g.get());
    B.onMass = onForm;
    // Card 59C: a mass with level steps in it (a pixel block's cells, stacked boxes, terraces) sets the storeys to its
    // steps when the heights are not given: storeys cutting across a step would make walls lean from one cell to the next.
    if (onForm && rules.groundHeight <= 0 && rules.typicalHeight <= 0) {
        std::set<long long> steps;
        double lo = 1e300, hi = -1e300;
        const double q = 0.01 * m;
        for (const ON_Geometry* g : raw)
            if (const ON_Mesh* me = ON_Mesh::Cast(g)) {
                const ON_BoundingBox bb = me->BoundingBox();
                lo = std::min(lo, bb.m_min.z), hi = std::max(hi, bb.m_max.z);
                for (int fi = 0; fi < me->FaceCount(); ++fi) {
                    const ON_MeshFace& f = me->m_F[fi];
                    const ON_3dPoint a = me->Vertex(f.vi[0]), b = me->Vertex(f.vi[1]), c = me->Vertex(f.vi[2]);
                    if (std::fabs(a.z - b.z) < 1e-6 * m && std::fabs(a.z - c.z) < 1e-6 * m) steps.insert(std::llround(a.z / q));
                }
            }
        std::vector<double> zs;
        for (long long k : steps)
            if (k * q > lo + 1.0 * m && k * q < hi - 1.0 * m) zs.push_back(double(k) * q);
        if (!zs.empty() && zs.size() < 200) {
            std::vector<double> gaps;
            for (size_t k = 1; k < zs.size(); ++k) gaps.push_back(zs[k] - zs[k - 1]);
            gaps.push_back(hi - zs.back());
            std::sort(gaps.begin(), gaps.end());
            const double first = zs.front() - lo, typ = gaps[gaps.size() / 2];
            if (first >= r.slab + 2.0 * m && typ >= r.slab + 2.0 * m && first <= 8 * m && typ <= 8 * m) {
                r.hg = first, r.ht = r.htop = typ;
                if (rules.storeys <= 0) n = r.n = std::clamp(1 + int(std::lround((hi - lo - first) / typ)), 1, 300);
                B.warnings.push_back("the storeys follow the mass's steps (" + std::to_string(int(std::lround(first / m * 100))) + " cm ground storey, " +
                                     std::to_string(int(std::lround(typ / m * 100))) + " cm above)");
            }
        }
    }
    std::map<double, std::vector<Region>> cutCache;
    const form::SectionFn secAt = [&raw, &cutCache, tol](double zc) {
        auto it = cutCache.find(zc);
        if (it == cutCache.end()) it = cutCache.emplace(zc, form::sections(raw, zc, tol)).first;
        return it->second;
    };
    // Region sums, differences and meets of two lists of regions (card 59C's slabs and cores).
    auto combine = [eps](const std::vector<Region>& A, const std::vector<Region>& Bv, int op) {
        // op 0: in both, 1: in either, 2: in A only
        auto inAny = [](const std::vector<Region>& rs, const Pt& p) {
            for (const Region& g : rs)
                if (g.contains(p)) return true;
            return false;
        };
        std::vector<urban::Seg> segs;
        for (const Region& g : A) urban::addSegments(g, segs);
        for (const Region& g : Bv) urban::addSegments(g, segs);
        if (segs.empty()) return std::vector<Region>{};
        return urban::regionWhere(segs, eps, [&](const Pt& p) {
            const bool a = inAny(A, p), b = inAny(Bv, p);
            return op == 0 ? a && b : op == 1 ? a || b : a && !b;
        });
    };
    const double eLevel = std::max(tol * 10, 1e-4 * m);  // just inside a height (sections at an exact level miss a face there)
    shape::Plans sp;  // card 65F: what the moves did to the storeys' plans (filled once the storeys are made)
    auto hintFor = [&](const Pt& a, const Pt& b) -> FacadeHint {
        if (const FacadeHint* g = sp.hintOn(a, b, 0.05 * m)) return *g;  // card 65F: a double-height lobby's glass
        if (in.hints.empty()) return {};
        const ON_2dVector d = b - a;
        const double l = len(d);
        if (!(l > 0)) return {};
        const ON_2dVector nrm(d.y / l, -d.x / l);
        const Pt mid = (a + b) * 0.5;
        double best = 1e300;
        FacadeHint h;
        for (const Input::EdgeHint& e : in.hints) {
            const ON_2dVector de = e.b - e.a;
            const double le = len(de);
            if (!(le > 0)) continue;
            const ON_2dVector ne(de.y / le, -de.x / le);
            if (ne * nrm < 0.999) continue;
            const double off = std::fabs((mid - e.a) * ne);
            const double along = (mid - e.a) * (de / le);
            if (along < -l / 2 || along > le + l / 2) continue;
            if (off < best && off <= r.setbackDepth + 0.5 * m) best = off, h = e.hint;
        }
        return h;
    };
    // Setback edges: all, the facing side, or named sides.
    std::vector<double> setDist;
    {
        const auto es = edgesOf(base);
        const std::string sides = lower(rules.setbackSides);
        for (const Edge& e : es) {
            const ON_2dVector d = e.b - e.a;
            const double l = len(d);
            const ON_2dVector nrm = l > 0 ? ON_2dVector(d.y / l, -d.x / l) : ON_2dVector(0, 0);
            bool on = sides.empty() || sides == "all";
            if (sides == "front" || sides == "street") {
                const FacadeHint h = hintFor(e.a, e.b);
                on = h.front >= 0 ? h.front == 1 : len(in.facing) > 0 ? nrm * (in.facing / len(in.facing)) > 0.7 : false;
            }
            else if (!on) {
                const double bb = bearing(nrm);
                std::string up = sides;
                for (char& c : up) c = char(std::toupper(static_cast<unsigned char>(c)));
                for (char& c : up)
                    if (c == ',' || c == ';') c = ' ';
                std::string word;
                std::istringstream is(up);
                const std::string c8 = compass(bb);
                static const char* const c4[] = {"N", "E", "S", "W"};
                const std::string k4 = c4[int(std::floor(std::fmod(bb + 45 + 360, 360) / 90)) % 4];
                while (is >> word)
                    if (word == c8 || word == k4) on = true;
            }
            setDist.push_back(on ? r.setbackDepth : 0.0);
        }
    }
    Region stepped = base;
    bool haveStep = false;
    if (r.setbackFrom > 0 && r.setbackDepth > 0) {
        bool ok = false;
        auto parts = urban::skeletonSetback(base, setDist, nullptr, ok);
        if (!ok) parts = urban::setbackRegion(base, setDist, eps);
        if (largest(parts, stepped)) {
            stepped = tidy(stepped, std::max(tol, 0.01 * m));
            haveStep = true;
        } else {
            B.warnings.push_back("nothing is left of the plan after the setback; no setback made");
        }
    }
    double z = in.z0 + plinthH;
    std::vector<form::Band> bands;  // card 59C: each storey's band of the mass
    double massTop = in.z0 + in.height;
    if (onForm) {
        ON_BoundingBox mb;
        for (const ON_Geometry* g : raw) mb.Union(form::cutBox(*g));
        if (mb.IsValid()) massTop = mb.m_max.z, z = std::max(z, mb.m_min.z);  // the cut surface's own foot
        floors::CutSettings cs;
        cs.cut = 1.2 * m, cs.headroom = 2.2 * m, cs.thickness = r.slab, cs.unit = m;
        for (int i = 0; i < n; ++i) {
            Storey s;
            s.index = i;
            s.z = z;
            s.height = i == 0 ? r.hg : i == n - 1 ? r.htop : r.ht;
            s.function = i == 0 ? r.ground : r.upper;
            // A storey where the mass gives a usable floor and reaches its ceiling (what is left above is the roof).
            if (z + s.height > massTop + 0.02 * m) break;
            const floors::FloorCut fc = floors::cutFloor(raw, z + r.slab, z + s.height + r.slab, cs, tol);
            double area = 0, low = 0;
            for (const auto& p : fc.pieces) area += p.area, low += p.lowArea;
            if (area < 10 * m * m || (i > 0 && area - low < 4 * m * m)) break;
            form::Band bd = form::band(secAt, z, z + s.height, tol, m);
            Region plan;
            if (!largest(bd.foot, plan)) break;
            s.plan = tidy(plan, std::max(tol, 0.01 * m));
            s.area = area, s.lowArea = low;
            for (const std::string& w : bd.notes) B.warnings.push_back(w);
            bands.push_back(std::move(bd));
            B.storeys.push_back(s);
            z += s.height;
        }
    } else
    for (int i = 0; i < n; ++i) {
        Storey s;
        s.index = i;
        s.z = z;
        s.height = i == 0 ? r.hg : i == n - 1 ? r.htop : r.ht;
        s.function = i == 0 ? r.ground : r.upper;
        s.plan = haveStep && i >= r.setbackFrom ? stepped : base;
        if (planAt) {
            Region cut;
            if (planAt(z + s.height * 0.5, cut) && cut.outer.size() >= 3) {
                cut = tidy(cut, std::max(tol, 0.01 * m));
                if (haveStep && i >= r.setbackFrom) {
                    bool ok = false;
                    // The same setback distances do not apply to a different plan: a uniform setback for those.
                    auto parts = urban::skeletonSetback(cut, std::vector<double>(edgesOf(cut).size(), r.setbackDepth), nullptr, ok);
                    Region st;
                    if (ok && largest(parts, st)) cut = tidy(st, std::max(tol, 0.01 * m));
                }
                s.plan = cut;
            } else if (i > 0) {
                break;  // the mass ends below this storey
            }
        }
        mp.storeyPlan(i, n, s.plan);  // card 49A: pilotis, cantilever, carve, stagger
        s.area = s.plan.area();
        B.storeys.push_back(s);
        z += s.height;
    }
    n = r.n = int(B.storeys.size());
    if (n == 0) {
        B.why = "no storey fits in the mass";
        return B;
    }
    // Card 65F: the moves on the storeys' plans (BuildingShape.h): the ground storey set in, the top storeys reaching out,
    // the entrance recessed, an atrium. Not on a mass built on its own surface.
    if (!onForm && shape::any(rules)) {
        const auto entranceScore = [&](const Region& g0, size_t i) -> double {
            const Pt& a0 = g0.outer[i];
            const Pt& b0 = g0.outer[(i + 1) % g0.outer.size()];
            const ON_2dVector d = b0 - a0;
            const double l = len(d);
            if (l < 3 * m) return -1e300;
            const ON_2dVector nrm(d.y / l, -d.x / l);
            const ON_2dVector want = len(in.facing) > 0 ? in.facing / len(in.facing) : ON_2dVector(0, -1);
            const FacadeHint h = hintFor(a0, b0);
            if (h.party || h.front == 0) return -1e300;
            return l * (1.5 + nrm * want) + (h.front == 1 ? 1e6 : 0);
        };
        sp = shape::plans(rules, B.storeys, m, eps, entranceScore, B.notes);
    }
    const double ztop = z;  // top of the top storey (roof slab's underside)

    // ---- cores, on the smallest plan (so they run through every storey)
    // Card 49A: not on a pilotis storey's glass line (a thin plan under a ring): the cores may stand free under the building.
    const bool skipOpen = mp.open > 0 && int(B.storeys.size()) > mp.open;
    size_t smallest = skipOpen ? size_t(mp.open) : 0;
    for (size_t i = 0; i < B.storeys.size(); ++i)
        if (!(skipOpen && mp.isOpen(int(i))) && B.storeys[i].area < B.storeys[smallest].area) smallest = i;
    Region coreOn = B.storeys[smallest].plan;
    if (onForm && B.storeys.size() > 1) {
        // Card 59C: on a twisted or leaning mass the cores stand where every storey is.
        // (the storeys of at least 40 % of the largest's area: a dome's or a blob's small top storeys have no core)
        double most = 0;
        for (const Storey& st : B.storeys) most = std::max(most, st.area);
        std::vector<Region> common;
        for (const Storey& st : B.storeys) {
            if (st.area < 0.4 * most) continue;
            // Card 59F: what the storey has at its foot and at its head (a tapering mass is smaller at the head: a core
            // standing on the foot's plan pokes out of the sloping wall under the next slab).
            // (the storey's tidied plan and its head's largest section, tidied the same way: the same in metres and
            // millimetres)
            std::vector<Region> whole{st.plan};
            Region headPlan;
            if (largest(secAt(st.z + st.height - 0.05 * m), headPlan)) {
                auto both = combine({st.plan}, {tidy(headPlan, std::max(tol, 0.01 * m))}, 0);
                Region b1;
                if (largest(both, b1) && b1.area() > 0.25 * st.area) whole = {tidy(b1, std::max(tol, 0.01 * m))};
            }
            common = common.empty() ? whole : combine(common, whole, 0);
            if (common.empty()) break;
        }
        Region best;
        if (largest(common, best) && best.area() > 0.1 * most) coreOn = tidy(best, std::max(tol, 0.01 * m));
        else B.warnings.push_back("the storeys have little plan in common; the cores stand on the smallest one and may run out of others");
    }
    const Region& corePlan = coreOn;
    double typArea = B.storeys[std::min<size_t>(1, B.storeys.size() - 1)].area;
    std::vector<CoreBox> cores = placeCores(corePlan, typArea, r, n, B.warnings);
    // Card 74C4: a one-storey hall open on every side (a market shed, a park pavilion) has no core: a solid box in the
    // middle of an open hall reads as its walls.
    if (n == 1 && !cores.empty() && B.storeys.front().plan.outer.size() >= 3) {
        const Ring& ring = B.storeys.front().plan.outer;
        bool allOpen = true;
        for (size_t k = 0; k < ring.size() && allOpen; ++k) {
            const ON_2dVector d = ring[(k + 1) % ring.size()] - ring[k];
            const double l = len(d);
            if (l > eps) allOpen = sideType(sideRule, bearing(ON_2dVector(d.y / l, -d.x / l))) == "open";
        }
        if (allOpen) cores.clear();
    }
    B.cores = int(cores.size());
    std::vector<Ring> coreRings;
    for (const CoreBox& c : cores) {
        Ring cr = c.ring();
        std::reverse(cr.begin(), cr.end());  // clockwise: a hole in the slabs
        coreRings.push_back(cr);
    }
    // Card 59F: on a mass, the storeys each core is in: the longest run of storeys it fits inside at their foot and at
    // their head with room for the facade (a tapering mass's upper storeys get too small: there it stops; a form narrow
    // at its foot has its cores start higher).
    std::vector<std::vector<char>> coreIn(B.storeys.size(), std::vector<char>(cores.size(), 1));
    if (onForm) {
        const double room = 0.3 * m;
        std::vector<std::vector<char>> fitsAt(B.storeys.size(), std::vector<char>(cores.size(), 0));
        for (size_t i = 0; i < B.storeys.size(); ++i) {
            const Storey& st = B.storeys[i];
            const auto foot = secAt(st.z + 0.05 * m), head = secAt(st.z + st.height - 0.05 * m);  // 5 cm in: the same cut in metres and millimetres
            auto fitsIn = [&](const std::vector<Region>& rs, const CoreBox& c) {
                for (const Region& g : rs)
                    if (fits(g, c, room)) return true;
                return false;
            };
            for (size_t c = 0; c < cores.size(); ++c) fitsAt[i][c] = fitsIn(foot, cores[c]) && fitsIn(head, cores[c]);
        }
        const size_t ns = B.storeys.size();
        for (size_t c = 0; c < cores.size(); ++c) {
            size_t bestFrom = 0, bestLen = 0;
            for (size_t i = 0; i < ns;) {
                if (!fitsAt[i][c]) {
                    ++i;
                    continue;
                }
                size_t j = i;
                while (j < ns && fitsAt[j][c]) ++j;
                if (j - i > bestLen) bestFrom = i, bestLen = j - i;
                i = j;
            }
            for (size_t i = 0; i < ns; ++i) coreIn[i][c] = i >= bestFrom && i < bestFrom + bestLen;
            if (bestLen == 0) B.warnings.push_back("a core fits in no storey; it is left out");
            else if (bestFrom > 0) B.warnings.push_back("a core starts on storey " + std::to_string(bestFrom + 1) + " (the storeys below are too small for it)");
            if (bestLen > 0 && bestFrom + bestLen < ns)
                B.warnings.push_back("a core stops under storey " + std::to_string(bestFrom + bestLen + 1) + " (the storeys above are too small for it)");
        }
    }
    const bool overrun = flat && n >= 8;  // a lift and stair penthouse on high-rise roofs only (mid-rise: a roof hatch)
    const double overrunH = 2.8 * m;

    // ---- 46E: units on the homes' storeys (in full detail unless asked), stairs in the cores
    const bool wantUnits = unitsRule == "on" || ((unitsRule.empty() || unitsRule == "auto") && r.detailed);
    const bool wantStairs = unitsRule != "off" && (r.detailed || unitsRule == "on");
    units::Params up;
    up.m = m, up.wall = r.wall, up.bay = r.bay, up.type = in.type, up.access = accessRule.empty() ? "auto" : accessRule;
    up.corridor = std::clamp(rules.corridor > 0 ? rules.corridor : 1.6, 0.9, 4.0) * m;
    up.unitArea = (rules.unitArea > 0 ? std::clamp(rules.unitArea, 25.0, 400.0) : 85.0) * m * m;
    up.minDouble = 15 * m;
    std::vector<units::Core> ucores;
    for (const CoreBox& c : cores) ucores.push_back({c.c, c.dir, c.l, c.w});
    units::Layout layoutCache;
    const Region* cachedPlan = nullptr;
    auto samePlan = [](const Region& x, const Region& y) {
        if (x.outer.size() != y.outer.size() || x.holes.size() != y.holes.size()) return false;
        for (size_t i = 0; i < x.outer.size(); ++i)
            if (x.outer[i].x != y.outer[i].x || x.outer[i].y != y.outer[i].y) return false;
        for (size_t h = 0; h < x.holes.size(); ++h) {
            if (x.holes[h].size() != y.holes[h].size()) return false;
            for (size_t i = 0; i < x.holes[h].size(); ++i)
                if (x.holes[h][i].x != y.holes[h][i].x || x.holes[h][i].y != y.holes[h][i].y) return false;
        }
        return true;
    };

    // ---- facade hints per base edge
    // The entrance: the middle of the longest outer facade facing the street (or, without one, facing most south).
    int entranceEdge = -1;
    {
        const Region& g0 = B.storeys[0].plan;
        double bestScore = -1e300;
        for (size_t i = 0; i < g0.outer.size(); ++i) {
            const ON_2dVector d = g0.outer[(i + 1) % g0.outer.size()] - g0.outer[i];
            const double l = len(d);
            if (l < 6 * m) continue;
            const ON_2dVector nrm(d.y / l, -d.x / l);
            const ON_2dVector want = len(in.facing) > 0 ? in.facing / len(in.facing) : ON_2dVector(0, -1);
            const FacadeHint h = hintFor(g0.outer[i], g0.outer[(i + 1) % g0.outer.size()]);
            if (h.party || h.front == 0) continue;
            const double score = l * (1.5 + nrm * want) + (h.front == 1 ? 1e6 : 0);
            if (score > bestScore) bestScore = score, entranceEdge = int(i);
        }
    }
    if (sp.entrance >= 0) entranceEdge = sp.entrance;  // card 65F: the recessed entrance's back wall
    // A front colonnade with storeys over it (an arcade, 骑楼): the floors above run out to the columns, so the walk is
    // under the building. The colonnade's storeys are set back on the entrance side by its depth, the columns stand on
    // the building line (the user saw qilou columns 3 m out in front of the shops with nothing over them). Only when the
    // style says so (elements.colonnade_under): a portico or a porch still stands out in front.
    if (rules.colonnadeUnder && lower(rules.colonnade) == "front" && entranceEdge >= 0 && size_t(entranceEdge) < B.storeys[0].plan.outer.size()) {
        const int k = std::clamp(rules.colonnadeStoreys, 1, std::max(1, n));
        const double depth = std::clamp(rules.colonnadeDepth, 0.5, 8.0) * m;
        if (n > k) {
            const Region g0 = B.storeys[0].plan;
            size_t nd = g0.outer.size();
            for (const Ring& h : g0.holes) nd += h.size();
            std::vector<double> dist(nd, 0.0);
            dist[size_t(entranceEdge)] = depth;
            const Region in0 = shrunkBySides(g0, dist, eps);
            // Only when the plan keeps its edges (the columns' line is the entrance edge) and enough is left.
            if (in0.outer.size() == g0.outer.size() && in0.area() > 0.4 * g0.area() && in0.area() < g0.area() - 1e-6 * m * m) {
                for (int i = 0; i < k && i < n; ++i) {
                    Storey& s = B.storeys[size_t(i)];
                    if (i > 0 && !samePlan(s.plan, g0)) continue;
                    s.plan = in0;
                    s.area = s.plan.area();
                }
                r.arcadeSetback = depth;
            }
        }
    }
    // Card 59C: on a mass, the entrance's facade (counted round storey 0's band): the longest wall-like outer one facing
    // the street (or most south).
    int entranceFacade = -1;
    if (onForm && !bands.empty()) {
        int fi = 0;
        double bestScore = -1e300;
        for (const form::RingBand& rb : bands[0].rings)
            for (const form::Facade& f : rb.facades) {
                const int me = fi++;
                if (rb.hole || f.roofLike || f.L < 6 * m) continue;
                const Pt b2(f.a.x + f.d.x * f.L, f.a.y + f.d.y * f.L);
                const FacadeHint h = hintFor(f.a, b2);
                if (h.party || h.front == 0) continue;
                const ON_2dVector nrm(f.d.y, -f.d.x);
                const ON_2dVector want = len(in.facing) > 0 ? in.facing / len(in.facing) : ON_2dVector(0, -1);
                const double score = f.L * (1.5 + nrm * want) + (h.front == 1 ? 1e6 : 0) + (f.kind == form::Facade::Kind::Morph ? -1e5 : 0);
                if (score > bestScore) bestScore = score, entranceFacade = me;
            }
    }

    // Card 59C2: a mass that is not upright boxes (twisted, leaning, curved) gets calm defaults: ribbon windows on the
    // homes, the same on every side, no balconies unless asked for.
    bool calm = false;
    for (const form::Band& bd : bands)
        for (const form::RingBand& rb : bd.rings)
            for (const form::Facade& f : rb.facades) calm = calm || f.kind != form::Facade::Kind::Upright || f.curved;
    // Card 59G: a curtain wall by default only where a wall itself slopes, twists or curves; upright plane walls whose
    // tops follow a sloped roof (a ramp house's sides) or a pixel block's steps keep windows (scoring 59G: a two-storey
    // ramp house and pixel housing came out all glass).
    bool bent = false;
    for (const form::Band& bd : bands)
        for (const form::RingBand& rb : bd.rings)
            for (const form::Facade& f : rb.facades) bent = bent || (f.kind == form::Facade::Kind::Morph && !f.roofLike) || f.curved;

    // ---- card 59F: the facade: a curtain wall, or windows as before
    bool cwOn = false;
    if (facadeRule == "curtainwall") {
        cwOn = true, B.facadeWhy = "asked for";
    } else if (facadeRule == "auto") {
        const std::string wr = lower(rules.window);
        const bool asked = !(wr.empty() || wr == "auto") || !in.window.empty();
        const double H = ztop - B.storeys.front().z;
        if (!asked) {
            char hb[48];
            std::snprintf(hb, sizeof hb, "%.0f m high", H / m);
            if (n >= 10) cwOn = true, B.facadeWhy = std::to_string(n) + " storeys";
            else if (H >= 30 * m - 1e-6 * m) cwOn = true, B.facadeWhy = hb;
            else if (r.upper == "office") cwOn = true, B.facadeWhy = "offices";
            else if (r.upper == "public" || r.ground == "public") cwOn = true, B.facadeWhy = "a public building";
            else if (bent) cwOn = true, B.facadeWhy = "the mass is not an upright box";
        }
    }
    B.facade = cwOn ? "curtainwall" : "windows";
    curtain::Params cwP;
    cwP.m = m, cwP.module = rules.curtain.module, cwP.stick = cwSystem == "stick", cwP.fins = rules.curtain.fins, cwP.mullion = rules.curtain.mullion;
    cwP.doubleSkin = rules.curtain.doubleSkin, cwP.planarize = rules.curtain.planarize, cwP.detailed = r.detailed;
    if (cwP.doubleSkin)
        if (dn::component::TypePtr t = dn::component::library("double-skin")) {  // 49B's double skin: its gap
            double mod = 100, gap = 8;
            for (const auto& p : t->params) {
                if (p.key == "module") mod = p.def;
                if (p.key == "gap") gap = p.def;
            }
            cwP.skinGap = std::clamp(gap * mod / 1000, 0.3, 3.0);
        }
    const dn::structure::Flatness cwFlat = cwOn ? dn::structure::flatness() : dn::structure::Flatness{};
    const double cwModule = cwP.module * m;
    B.curtain.module = cwOn ? cwModule : 0;
    // The roof's parapet as the curtain wall's top band (a flat roof the mass does not rise above).
    const bool cwParapet = cwOn && flat && r.parapet > 0 && !(onForm && massTop - ztop > std::max(1.5 * r.slab, 0.3 * m));
    auto cwHere = [&](const FacadeHint& h, const std::string& fn) { return cwOn && h.window.empty() && !h.party && !(fn == "retail" && facadeRule == "auto"); };
    // A curved facade's points put on the mass's true section at their height (its band's points are a chord polygon of
    // about a metre and a half: up to 25 cm inside a twisted tower's rounded corners, where the slab's edge would stand
    // out of the glass). Each height's section rings once.
    std::map<double, std::vector<std::pair<Pt, Pt>>> segsAt;
    auto onSection = [&](const ON_3dPoint& p) {
        auto it = segsAt.find(p.z);
        if (it == segsAt.end()) {
            std::vector<std::pair<Pt, Pt>> sg;
            for (const Region& g : secAt(p.z)) {
                auto ring = [&](const Ring& r) {
                    for (size_t k = 0; k < r.size(); ++k) sg.push_back({r[k], r[(k + 1) % r.size()]});
                };
                ring(g.outer);
                for (const Ring& h : g.holes) ring(h);
            }
            it = segsAt.emplace(p.z, std::move(sg)).first;
        }
        double best = 0.5 * m * 0.5 * m;  // farther than half a metre: left as it is
        Pt q(p.x, p.y), to = q;
        for (const auto& [a0, b0] : it->second) {
            const ON_2dVector d = b0 - a0, w = q - a0;
            const double dd = d * d;
            const double t = dd > 0 ? std::clamp((w * d) / dd, 0.0, 1.0) : 0;
            const ON_2dVector off = w - d * t;
            const double e = off * off;
            if (e < best) best = e, to = a0 + d * t;
        }
        return ON_3dPoint(to.x, to.y, p.z);
    };
    auto cwBand = [&](const CwSurf& s, const CwLines& Ls, int i, bool parapet) {
        curtain::Band b;
        b.at = s.at, b.normal = s.normal, b.L = s.L, b.closed = s.closed, b.straight = s.straight;
        if (onForm && !s.straight && !parapet) {
            const curtain::SurfaceAt coarse = s.at;
            b.at = [coarse, &onSection](double u, double z) { return onSection(coarse(u, z)); };
        }
        const Storey& st = B.storeys[size_t(i)];
        if (parapet) {
            const double zt = st.z + st.height;
            b.rows = {zt, zt + r.slab + r.parapet};
            b.spandrel = {1};
            b.u0 = Ls.u1, b.u1 = Ls.u1, b.head = true;
            b.strong = Ls.strong;
        } else {
            cwRows(i, st.z, st.height, r.slab, m, b.rows, b.spandrel);
            b.u0 = Ls.u0, b.u1 = Ls.u1, b.head = i == n - 1 && !cwParapet;
            b.strong = Ls.strong;
        }
        return b;
    };
    // On a mass: the mullion lines over all the storeys; the curvature grid where more of its panels are flat.
    std::vector<std::vector<CwLines>> cwLines;
    if (cwOn && onForm) {
        bool anyMorph = false;
        for (const form::Band& bd : bands)
            for (const form::RingBand& rb : bd.rings)
                for (const form::Facade& f : rb.facades) anyMorph = anyMorph || (f.kind == form::Facade::Kind::Morph && !f.roofLike);
        // The share of the panels that are not flat (the grid with fewer of them wins: more lines would add flat ones).
        auto notFlat = [&](const std::vector<std::vector<CwLines>>& P) {
            int kinds[3] = {0, 0, 0};
            for (size_t i = 0; i < bands.size() && i < P.size(); ++i) {
                size_t fi = 0;
                for (const form::RingBand& rb : bands[i].rings)
                    for (const form::Facade& f : rb.facades) {
                        const size_t me = fi++;
                        if (me >= P[i].size() || !P[i][me].on) continue;
                        curtain::measure(cwBand(cwSurface(f, B.storeys[i].z), P[i][me], int(i), false), cwP, cwFlat, kinds);
                    }
            }
            const int all = kinds[0] + kinds[1] + kinds[2];
            return all > 0 ? double(kinds[1] + kinds[2]) / all : 0.0;
        };
        const double bh = ztop - B.storeys.front().z;
        cwLines = cwPlan(bands, B.storeys, cwModule, false, m, cwDivision == "dynamic" ? &rules.curtain : nullptr, bh);
        B.curtain.grid = "storey";
        if (cwDivision != "dynamic" && (cwGrid == "curvature" || (cwGrid == "auto" && anyMorph))) {
            auto cv = cwPlan(bands, B.storeys, cwModule, true, m);
            if (cwGrid == "curvature" || notFlat(cv) < notFlat(cwLines) - 0.01) cwLines = std::move(cv), B.curtain.grid = "curvature";
        }
    } else if (cwOn) {
        B.curtain.grid = "storey";
    }
    B.curtain.division = !cwOn ? std::string() : cwDivision == "dynamic" ? "dynamic " + dynamicLines(30 * m, 60 * m, rules.curtain).name : std::string("module");
    // Card 59C2: planar sloping roofs (and, over the top storey, every planar face) made whole from the mass's own faces.
    Acc directSkin, directRails;
    bool directAll = false, directRoof = false;
    if (onForm) {
        const bool capTop = massTop - ztop > std::max(1.5 * r.slab, 0.3 * m);
        double slope = B.roofSlope;
        if (capTop) directAll = directTop(massHold, ztop, eLevel, r.slab, r.wall, m, tol, false, directSkin, directRails, slope);
        if (!directAll) {
            directSkin = Acc{}, directRails = Acc{}, slope = B.roofSlope;
            directRoof = directTop(massHold, ztop, eLevel, r.slab, r.wall, m, tol, true, directSkin, directRails, slope);
        }
        directRoof = directRoof || directAll;
        if (directRoof) B.roofSlope = slope;
        if (directRoof && !directAll) {
            // The sloping roofs within the storeys (a top storey under a ramp): with the storeys' roof pieces.
            addPiece(B, Part::Roof, int(B.storeys.size()) - 1, B.storeys.back().function, "roof", std::move(directSkin));
            addPiece(B, Part::Roof, int(B.storeys.size()) - 1, B.storeys.back().function, "railing", std::move(directRails));
        }
    }

    std::vector<Region> innerPlans(B.storeys.size());  // card 59C2: the units' plans on a mass (kept: the layout cache points at them)

    // ---- per storey: slab, walls and windows, balconies, canopy, core, floor volume
    for (const Storey& s : B.storeys) {
        const int i = s.index;
        // Slab: under this storey, as large as the storey below (a terrace where it steps back).
        if (onForm) {
            // Card 59C: the mass's section where the slab is (inside the surface at its foot and at its top), and the
            // terrace where the storey below reaches further.
            std::vector<Region> own = combine(secAt(s.z + eLevel), secAt(s.z + r.slab - eLevel), 0);
            if (i > 0) {
                std::vector<Region> big;
                for (const Region& g : combine(secAt(s.z - eLevel), secAt(s.z + eLevel), 2))
                    if (g.area() > 1 * m * m) {
                        // a terrace, not the sliver between two cuts of a sloping wall: at least 0.6 m wide on average
                        double per = 0;
                        for (size_t k = 0; k < g.outer.size(); ++k) per += len(g.outer[(k + 1) % g.outer.size()] - g.outer[k]);
                        if (per > 0 && 2 * g.area() / per > 0.6 * m) big.push_back(g);
                    }
                if (!big.empty()) own = combine(own, big, 1);
            }
            Acc a;
            for (Region sl : own) {
                if (sl.area() < 0.5 * m * m) continue;
                for (size_t ci = 0; ci < coreRings.size(); ++ci) {
                    const Ring& c = coreRings[ci];
                    if (!coreIn[size_t(i)][ci]) continue;  // card 59F: no hole where the core has stopped
                    bool inside = true;
                    for (const Pt& p : c) inside = inside && sl.contains(p);
                    if (inside) sl.holes.push_back(c);
                }
                if (ON_Brep* br = slabOf(sl, s.z, r.slab)) {
                    const auto fs = describeByNormals(*br);
                    const size_t before = a.faces.size();
                    a.add(br, FaceInfo{});
                    for (size_t f = 0; f < fs.size() && before + f < a.faces.size(); ++f) a.faces[before + f] = fs[f];
                }
                a.area += sl.area();
            }
            addPiece(B, Part::Slab, i, s.function, "floor", std::move(a));
        } else {
            // 65F: not over an atrium. Card 74D: larger by more than rounding (a storey slid along, as big as the one
            // below, kept the slab of the one below for some shifts: the cantilever had no floor)
            Region sl = i > 0 && B.storeys[size_t(i - 1)].area > s.area * (1 + 1e-6) + 1e-9 * m * m && !sp.voidAt(i) ? B.storeys[size_t(i - 1)].plan : s.plan;
            for (const Ring& c : coreRings) {
                // Card 49A: on an open storey the core may stand outside the glass line: no hole where it is not inside.
                bool inside = true;
                if (mp.isOpen(i))
                    for (const Pt& p : c) inside = inside && sl.contains(p);
                if (inside) sl.holes.push_back(c);
            }
            // Card 73D: the slab stopped inside the walls (hidden slab edges).
            if (r.slabHidden && !mp.isOpen(i)) {
                Region in2;
                if (offsetRegion(sl, -r.wall, in2) && in2.outer.size() >= 3) sl = in2;
            }
            Acc a;
            ON_Brep* br = slabOf(sl, s.z, r.slab);
            if (br) {
                const auto fi = describeByNormals(*br);
                a.b.reset(br);
                a.faces = fi;
            }
            a.area = sl.area();
            addPiece(B, Part::Slab, i, s.function, "floor", std::move(a));
        }
        // Card 59C: on a mass, parapets only round real terraces (the storey below reaching out at least 0.6 m where a
        // step is: a pixel block's taken-out cell), on the terrace's edges along the outline below; a mass that narrows
        // smoothly (a blob, a taper) has none.
        if (onForm && i > 0 && r.parapet > 0) {
            Acc a;
            const auto below = secAt(s.z - eLevel);
            for (const Region& g : combine(below, secAt(s.z + eLevel), 2)) {
                double per = 0;
                for (size_t k = 0; k < g.outer.size(); ++k) per += len(g.outer[(k + 1) % g.outer.size()] - g.outer[k]);
                if (!(g.area() > 1 * m * m) || !(per > 0) || 2 * g.area() / per <= 0.6 * m) continue;
                for (const Edge& e : edgesOf(g)) {
                    const ON_2dVector d = e.b - e.a;
                    const double l = len(d);
                    if (!(l > 0.3 * m)) continue;
                    const Pt mid = (e.a + e.b) * 0.5;
                    double onBelow = 1e300;
                    for (const Region& bg : below) {
                        onBelow = std::min(onBelow, urban::distToRing(bg.outer, mid));
                        for (const Ring& h : bg.holes) onBelow = std::min(onBelow, urban::distToRing(h, mid));
                    }
                    if (onBelow > 0.02 * m) continue;  // an edge against the storey above: no parapet
                    const ON_2dVector u = d / l;
                    const ON_3dVector U(u.x, u.y, 0), N(u.y, -u.x, 0);
                    FaceInfo fi;
                    fi.orientation = bearing(ON_2dVector(N.x, N.y));
                    a.addBox(P3(e.a, s.z + r.slab), U * l, ON_3dVector(0, 0, r.parapet), -N * (0.25 * m), fi);
                }
            }
            addPiece(B, Part::Roof, i, s.function, "parapet", std::move(a));
        } else if (i > 0 && B.storeys[size_t(i - 1)].area > s.area + eps && r.parapet > 0 && !sp.voidAt(i)) {
            Acc a;
            for (const Edge& e : edgesOf(B.storeys[size_t(i - 1)].plan)) {
                const ON_2dVector d = e.b - e.a;
                const double l = len(d);
                if (!(l > eps)) continue;
                const ON_2dVector u = d / l;
                const ON_3dVector U(u.x, u.y, 0), N(u.y, -u.x, 0);
                FaceInfo fi;
                fi.orientation = bearing(ON_2dVector(N.x, N.y));
                for (const auto& [s0, s1] : uncovered(e.a, e.b, s.plan, eps * 10)) {
                    if (s1 - s0 < 0.3 * m) continue;
                    a.addBox(P3(e.a + u * s0, s.z + r.slab), U * (s1 - s0), ON_3dVector(0, 0, r.parapet), -N * (0.25 * m), fi);
                }
            }
            addPiece(B, Part::Roof, i, s.function, "parapet", std::move(a));
        }
        // Facades.
        const double zb = s.z + r.slab, hw = s.height - r.slab;
        // Card 49A: which part of a three-part facade this storey is in.
        const bool inBase = isBaseStorey(rules.comp, B.storeys, i, in.z0 + plinthH, m), inAttic = rules.comp.atticStoreys > 0 && i >= n - rules.comp.atticStoreys && !inBase && i > 0;
        const bool openStorey = mp.isOpen(i);
        const double proj = inBase ? std::clamp(rules.comp.baseProjection, 0.0, 1.0) * m : 0;
        const bool top = i == n - 1;
        const double wallH = hw;  // walls to the next slab (the roof slab sits on the top storey's walls)
        FacadeOut fo;
        // Card 74C4: open sides (Window open, per side or all): no wall, glass or frame on that facade; columns at its
        // bays carry the floor above and the roof (one at the corner it starts from when the facade before it is open
        // too: an open facade's other end is the next one's), a rail on the upper storeys. The slabs stay.
        Acc openCols, openRails;
        auto openSide = [&](const Pt& a, const Pt& b) {
            const ON_2dVector d = b - a;
            const double l = len(d);
            if (!(l > eps)) return false;
            const FacadeHint h = hintFor(a, b);
            if (h.party) return false;
            std::string t = h.window.empty() ? sideType(sideRule, bearing(ON_2dVector(d.y / l, -d.x / l))) : h.window;
            if (!h.window.empty() && !windowWord(h.window, t)) t = "auto";
            return t == "open";
        };
        auto openFacade = [&](const Pt& a, const Pt& b, bool fromCorner, int fidx) {
            const ON_2dVector d = b - a;
            const double L = len(d);
            const ON_2dVector u = d / L, inw(-d.y / L, d.x / L);
            const ON_3dVector U(u.x, u.y, 0), In(inw.x, inw.y, 0);
            const double c = std::min(std::max(0.3 * m, r.wall), 0.25 * L);
            FaceInfo fi;
            fi.orientation = bearing(-inw), fi.facade = fidx;
            const int nb = bayCount(r, L);
            for (int j = fromCorner ? 0 : 1; j < nb; ++j) {
                const double s0 = std::clamp(L * j / nb - 0.5 * c, 0.0, L - c);
                openCols.addBox(P3(a + u * s0, zb), U * c, In * c, ON_3dVector(0, 0, wallH), fi);
            }
            if (i > 0)  // a rail at the slab's edge, between the columns
                for (const double z : {1.0 * m, 0.45 * m}) openRails.addBox(P3(a + inw * (0.05 * m), zb + z), U * L, In * (0.05 * m), ON_3dVector(0, 0, 0.05 * m), fi);
        };
        // Card 49B: window surrounds on the body's storeys: pediments (alternately triangular and segmental) over the
        // first one's windows, a cornice over those above, a plain band on the top storey; none on the base or attic.
        if (r.sty && r.sty->full && r.sty->surround && !inBase && !inAttic && !openStorey) {
            const bool firstBody = i > 0 && isBaseStorey(rules.comp, B.storeys, i - 1, in.z0 + plinthH, m);
            fo.head = top && n > 1 ? "none" : firstBody ? "alternate" : "cornice";
        }
        // Card 59F: this storey's curtain wall: the glass by panel kind, spandrels, mullions and transoms, fins, the double
        // skin; the facades it is on (the record batch 53 can make an object of).
        Acc cwGlass[3], cwSpan, cwFrame, cwFins, cwSkin, cwSkinFrame, cwWalk;
        std::string cwFacades;
        auto cwBuildBand = [&](const curtain::Band& band, int fidx, bool parapet) {
            curtain::Out o;
            curtain::build(band, cwP, cwFlat, o);
            for (int k = 0; k < 3; ++k) addQuads(cwGlass[k], o.glass[k], fidx);
            addQuads(cwSpan, o.spandrel, fidx), addQuads(cwFrame, o.frame, fidx), addQuads(cwFins, o.fins, fidx);
            addQuads(cwSkin, o.skin, fidx), addQuads(cwSkinFrame, o.skinFrame, fidx), addQuads(cwWalk, o.walkway, fidx);
            Building::CurtainInfo& C = B.curtain;
            C.flat += o.kinds[0], C.coldBent += o.kinds[1], C.curved += o.kinds[2], C.panels += o.kinds[0] + o.kinds[1] + o.kinds[2];
            C.vision += o.vision, C.spandrels += o.spandrels, C.glassArea += o.glassArea, C.spandrelArea += o.spandrelArea;
            C.maxWarp = std::max(C.maxWarp, o.maxWarp), C.maxWarpShare = std::max(C.maxWarpShare, o.maxWarpShare), C.planarMove = std::max(C.planarMove, o.planarMove);
            if (parapet) return;
            B.bays += o.columns;
            ++C.facades;
            char e[160];
            std::snprintf(e, sizeof e, "%s{\"facade\": %d, \"mode\": \"facade\", \"s_mm\": 0, \"length_mm\": %.0f, \"z_mm\": %.0f, \"height_mm\": %.0f, \"columns\": %d}",
                          cwFacades.empty() ? "" : ", ", fidx, band.L / m * 1000, (band.rows.front() - in.z0) / m * 1000, (band.rows.back() - band.rows.front()) / m * 1000, o.columns);
            cwFacades += e;
        };
        // The entrance under a curtain wall: a canopy over the middle of its facade at the ground storey's transom.
        auto cwCanopy = [&](const Pt& a, const Pt& b, int fidx, double at = 0.5) {
            const ON_2dVector d = b - a;
            const double L = len(d);
            if (!(r.canopyDepth > 0) || L < 4 * m || s.height < 3.8 * m) return;
            const ON_2dVector u = d / L;
            const ON_3dVector U(u.x, u.y, 0), N(u.y, -u.x, 0);
            const double w = std::min(6.0 * m, 0.4 * L);
            FaceInfo fi;
            fi.orientation = bearing(ON_2dVector(N.x, N.y)), fi.facade = fidx;
            const double c = std::clamp(at * L, 0.5 * w, L - 0.5 * w);
            fo.canopy.addBox(P3(a + u * (c - 0.5 * w), s.z + r.slab + 2.85 * m) + N * (0.12 * m), U * w, N * r.canopyDepth, ON_3dVector(0, 0, 0.22 * m), fi);
        };
        int facade = 0;
        auto doRing = [&](const Ring& ring, bool outerRing) {
            for (size_t k = 0; k < ring.size(); ++k, ++facade) {
                const Pt& a = ring[k];
                const Pt& b = ring[(k + 1) % ring.size()];
                const ON_2dVector d = b - a;
                const double L = len(d);
                if (!(L > eps)) continue;
                const ON_2dVector nrm(d.y / L, -d.x / L);
                const double brg = bearing(nrm);
                const FacadeHint hint = hintFor(a, b);
                FaceInfo base0;
                base0.orientation = brg;
                base0.facade = facade;
                if (openSide(a, b)) {  // card 74C4
                    const size_t kp = (k + ring.size() - 1) % ring.size();
                    openFacade(a, b, openSide(ring[kp], ring[k]), facade);
                    continue;
                }
                // Card 59F: a curtain wall on this facade (mullions from its corners, equal bays about the module).
                if (cwHere(hint, s.function)) {
                    const CwSurf cs = cwStraight(a, b);
                    CwLines Ls;
                    double focus = 0.5;
                    if (cwDivision == "dynamic") {  // card 48D: the armature's upright lines, the entrance at a picked point
                        const DynLines dl = dynamicLines(L, ztop - B.storeys.front().z, rules.curtain);
                        Ls.u0 = divideAt(L, cwModule, dl.fr, false, Ls.strong);
                        if (dl.focus >= 0) focus = dl.focus;
                    } else {
                        Ls.u0 = curtain::divide(L, cwModule, false);
                    }
                    Ls.u1 = Ls.u0, Ls.on = true;
                    cwBuildBand(cwBand(cs, Ls, i, false), facade, false);
                    if (top && cwParapet) cwBuildBand(cwBand(cs, Ls, i, true), facade, true);
                    if (i == 0 && outerRing && int(k) == entranceEdge) cwCanopy(a, b, facade, focus);
                    continue;
                }
                // Window type: the facade's own, the side rule, else by function and orientation.
                std::string type = hint.window.empty() ? sideType(sideRule, brg) : hint.window;
                if (!hint.window.empty() && !windowWord(hint.window, type)) type = "auto";
                if (hint.party) type = "none";
                const bool southish = brg > 95 && brg < 265;
                const bool wasAuto = type == "auto";
                if (type == "auto") {
                    if (s.function == "retail") type = "shopfront";
                    else if (s.function == "office" || s.function == "public") type = "curtain";
                    else type = i == 0 && outerRing ? "curtain" : "punched";  // homes: a glazed lobby floor, punched windows above
                }
                // Card 49A: the base's and the attic's own windows (shops keep their shopfronts); open storeys are glass.
                if (!hint.party && hint.window.empty() && s.function != "retail") {
                    std::string w;
                    if (inBase && !rules.comp.baseWindow.empty() && windowWord(rules.comp.baseWindow, w) && w != "auto") type = w;
                    else if (inAttic && !rules.comp.atticWindow.empty() && windowWord(rules.comp.atticWindow, w) && w != "auto") type = w;
                }
                if (openStorey && !hint.party) type = "curtain";
                (void)wasAuto;
                // Card 50C: a type given by name is placed by its layout word, framed by itself.
                std::string kitKey;
                if (auto lt = r.layouts.find(type); lt != r.layouts.end()) kitKey = type, type = lt->second;
                const double wwr = hint.windowRatio > 0 ? std::clamp(hint.windowRatio, 0.05, 0.95) : (s.function == r.upper ? r.wwr : wwrFor(s.function)) * (s.function == "residential" && !southish && type == "punched" && hint.windowRatio <= 0 ? 0.8 : 1.0);
                // Balconies: homes above the ground floor.
                bool balconies = false;
                if (s.function == "residential" && i > 0 && r.balconyDepth > 0 && type != "curtain" && type != "ribbon" && type != "none" && type != "lattice" && !hint.party && !inBase) {
                    if (hint.balcony == 1) balconies = true;
                    else if (hint.balcony != 0) balconies = balc == "all" || balc == "alternate" || balc == "staggered" || ((balc == "auto" || balc.empty()) && southish);
                }
                const int nb = bayCount(r, L);
                std::vector<int> bb;
                if (balconies && L >= 4.0 * m) {
                    for (int j = 0; j < nb; ++j) {
                        bool on = balc == "all" ? true : balc == "staggered" ? (j + i) % 2 == 1 : (nb <= 2 ? j == 0 : j % 2 == 1);
                        if (hint.balcony == 1 && balc == "none") on = j % 2 == 1 || nb == 1;
                        if (on) bb.push_back(j);
                    }
                }
                const bool entrance = i == 0 && outerRing && int(k) == entranceEdge && s.function != "retail" && type != "none";
                int bays = 0;
                // Card 49A: convex corners at the facade's ends (corner windows, pilasters).
                const size_t nr = ring.size();
                auto convexAt = [&](size_t at) {
                    const ON_2dVector u1 = ring[at] - ring[(at + nr - 1) % nr], u2 = ring[(at + 1) % nr] - ring[at];
                    return u1.x * u2.y - u1.y * u2.x > 0;
                };
                const bool cvA = convexAt(k), cvB = convexAt((k + 1) % nr);
                std::vector<Opening> ops = openingsFor(r, type, s.function, L, s.height, i, !bb.empty(), bb, wwr, entrance, bays, cvA, cvB, kitKey);
                // Acute corners (46E): the wall stops on the mitre; openings kept clear of it.
                const auto [trim0, trim1] = acuteTrims(ring, k, r.wall);
                if (trim0 > 0 || trim1 > 0) {
                    std::vector<Opening> kept;
                    for (Opening o : ops) {
                        o.u0 = std::max(o.u0, trim0 + 0.1 * m), o.u1 = std::min(o.u1, L - trim1 - 0.1 * m);
                        if (o.u1 - o.u0 >= 0.4 * m) kept.push_back(o);
                    }
                    ops = std::move(kept);
                }
                B.bays += bays;
                // The canopy: along the shopfronts of outer facades, over the entrance elsewhere.
                double c0 = 0, c1 = 0, cz = 0;
                if (i == 0 && outerRing && r.canopyDepth > 0) {
                    if (type == "shopfront" && !ops.empty() && hint.front != 0) {
                        c0 = ops.front().u0 - 0.3 * m, c1 = ops.back().u1 + 0.3 * m;
                        double head = 0;
                        for (const Opening& o : ops) head = std::max(head, o.v1);
                        cz = zb + head + 0.1 * m;
                    } else if (entrance) {
                        for (const Opening& o : ops)
                            if (o.type == "door") c0 = o.u0 - 0.6 * m, c1 = o.u1 + 0.6 * m, cz = zb + o.v1 + 0.15 * m;
                    }
                }
                const double pierA = r.pier > 0 && !inBase && cvA && outerRing ? r.pier : 0, pierB = r.pier > 0 && !inBase && cvB && outerRing ? r.pier : 0;
                if (r.slabHidden) {
                    // Card 73D: the wall down over the slab's edge (no floor line on a rendered wall), the openings where
                    // they were.
                    for (Opening& o : ops) {
                        o.v0 += r.slab, o.v1 += r.slab;
                        if (o.transom > 0) o.transom += r.slab;
                    }
                    buildFacade(r, a, b, s.z, wallH + r.slab, ops, base0, bb, nb, c0, c1, cz, fo, trim0, trim1, proj, pierA, pierB);
                } else {
                    buildFacade(r, a, b, zb, wallH, ops, base0, bb, nb, c0, c1, cz, fo, trim0, trim1, proj, pierA, pierB);
                }
                // Card 49D: the style's modern components on outer facades (not on open storeys or the base).
                if (r.mod && outerRing && !openStorey && !inBase && !hint.party) {
                    double door = -1;
                    if (entrance)
                        for (const Opening& o : ops)
                            if (o.type == "door") door = (o.u0 + o.u1) / 2;
                    styled::facadeDress(fo.parts, *r.mod, a, b, zb, wallH, r.slab, i, n, brg, L / std::max(1, nb), door);
                }
                (void)top;
            }
        };
        // Card 59C: one facade of the storey's band of the mass: upright and straight as before; a plane wall with its
        // ends following the mass; else built on a straight line of its length and moved onto the true surface.
        Acc roofSkin, rails;
        auto doFacade = [&](const form::Facade& f, const form::RingBand& rb, size_t k) {
            const int fidx = facade++;
            const double L = f.L;
            const Pt a = f.a, b(f.a.x + f.d.x * L, f.a.y + f.d.y * L);
            const Pt bChord = f.curved ? Pt(f.pts[0].back().x, f.pts[0].back().y) : b;
            const double brg = f.bearing;
            const bool outerRing = !rb.hole;
            const bool straightUp = f.kind == form::Facade::Kind::Upright && !f.curved;
            const bool planeWall = f.kind == form::Facade::Kind::Plane;
            if (!straightUp) ++B.formFacades;
            FaceInfo base0;
            base0.orientation = brg;
            base0.facade = fidx;
            const form::MorphMap wallMap{&f, f.roofLike, {}, stepFor(f), form::spanBreaks(f, kSpanTurn, 2 * stepFor(f))};
            if (f.roofLike && directRoof) return;  // card 59C2: made whole from the mass's face
            if (f.roofLike) {
                // A sloping roof passing through the storey's band: the mass's surface, no openings.
                FacadeOut ro;
                const std::vector<Pt> outline = bandOutline(f, -r.slab, hw);
                FaceInfo fi;
                fi.facade = fidx;
                buildFacade(r, a, b, zb, hw, {}, fi, {}, 0, 0, 0, 0, ro, 0, 0, 0, 0, 0, &outline);
                morphAcc(ro.wall, wallMap);
                mergeAcc(roofSkin, ro.wall);
                const double rise = form::gentlest(f);
                if (rise > 0 && f.L >= 6 * m && (B.roofSlope < 0 || rise < B.roofSlope)) B.roofSlope = rise;  // not the small rings round a dome's top
                return;
            }
            const FacadeHint hint = hintFor(a, bChord);
            if (openSide(a, bChord)) {  // card 74C4: columns along the chord
                const size_t nf = rb.facades.size();
                const form::Facade& fp = rb.facades[(k + nf - 1) % nf];
                openFacade(a, bChord, nf > 1 && openSide(fp.a, Pt(fp.a.x + fp.d.x * fp.L, fp.a.y + fp.d.y * fp.L)), fidx);
                return;
            }
            // Card 59F: a curtain wall on the true surface, its mullion lines carried up from the storey below.
            if (cwHere(hint, s.function) && size_t(i) < cwLines.size() && size_t(fidx) < cwLines[size_t(i)].size() && cwLines[size_t(i)][size_t(fidx)].on) {
                const CwSurf cs = cwSurface(f, s.z);
                const CwLines& Ls = cwLines[size_t(i)][size_t(fidx)];
                cwBuildBand(cwBand(cs, Ls, i, false), fidx, false);
                if (top && cwParapet) cwBuildBand(cwBand(cs, Ls, i, true), fidx, true);
                if (i == 0 && outerRing && fidx == entranceFacade && straightUp) cwCanopy(a, b, fidx);
                return;
            }
            std::string type = hint.window.empty() ? sideType(sideRule, brg) : hint.window;
            if (!hint.window.empty() && !windowWord(hint.window, type)) type = "auto";
            if (hint.party) type = "none";
            const bool southish = brg > 95 && brg < 265;
            if (type == "auto") {
                if (s.function == "retail") type = "shopfront";
                else if (s.function == "office" || s.function == "public") type = "curtain";
                else type = i == 0 && outerRing ? "curtain" : calm ? "ribbon" : "punched";  // card 59C2: calm on a curved mass
            }
            if (!hint.party && hint.window.empty() && s.function != "retail") {
                std::string w;
                if (inBase && !rules.comp.baseWindow.empty() && windowWord(rules.comp.baseWindow, w) && w != "auto") type = w;
                else if (inAttic && !rules.comp.atticWindow.empty() && windowWord(rules.comp.atticWindow, w) && w != "auto") type = w;
            }
            std::string kitKey;
            if (auto lt = r.layouts.find(type); lt != r.layouts.end()) kitKey = type, type = lt->second;
            const double wwr = hint.windowRatio > 0 ? std::clamp(hint.windowRatio, 0.05, 0.95) : (s.function == r.upper ? r.wwr : wwrFor(s.function)) * (s.function == "residential" && !southish && !calm && type == "punched" && hint.windowRatio <= 0 ? 0.8 : 1.0);
            // Balconies on walls no more than gently sloped (they stay level, out from the wall's foot); card 59C2: on a
            // curved mass only when asked for (Balconies all, alternate or staggered, or a facade's own).
            bool balconies = false;
            if (s.function == "residential" && i > 0 && r.balconyDepth > 0 && type != "curtain" && type != "ribbon" && type != "none" && type != "lattice" && !hint.party && !inBase &&
                f.slope > 75.0 * ON_PI / 180 && !(calm && (balc == "auto" || balc.empty()) && hint.balcony != 1)) {
                if (hint.balcony == 1) balconies = true;
                else if (hint.balcony != 0) balconies = balc == "all" || balc == "alternate" || balc == "staggered" || ((balc == "auto" || balc.empty()) && southish);
            }
            const int nb = bayCount(r, L);
            std::vector<int> bb;
            if (balconies && L >= 4.0 * m)
                for (int j = 0; j < nb; ++j) {
                    bool on = balc == "all" ? true : balc == "staggered" ? (j + i) % 2 == 1 : (nb <= 2 ? j == 0 : j % 2 == 1);
                    if (hint.balcony == 1 && balc == "none") on = j % 2 == 1 || nb == 1;
                    if (on) bb.push_back(j);
                }
            const bool entrance = i == 0 && outerRing && fidx == entranceFacade && s.function != "retail" && type != "none";
            int bays = 0;
            const Ring& cr = rb.corners;
            const size_t nr = cr.size();
            auto convexAt = [&](size_t at) {
                if (nr < 3) return false;
                const ON_2dVector u1 = cr[at] - cr[(at + nr - 1) % nr], u2 = cr[(at + 1) % nr] - cr[at];
                return u1.x * u2.y - u1.y * u2.x > 0 && std::fabs(std::atan2(u1.x * u2.y - u1.y * u2.x, u1 * u2)) > 20.0 * ON_PI / 180;
            };
            const bool cvA = straightUp && convexAt(k), cvB = straightUp && nr > 0 && convexAt((k + 1) % nr);
            std::vector<Opening> ops = openingsFor(r, type, s.function, L, s.height, i, !bb.empty(), bb, wwr, entrance, bays, cvA, cvB, kitKey);
            double trim0 = 0, trim1 = 0;
            if (straightUp && nr >= 3) std::tie(trim0, trim1) = acuteTrims(cr, k, r.wall);
            if (!straightUp) {
                // Openings inside the outline: clear of its ends (no corner windows, no ribbon round a corner).
                std::vector<Opening> kept;
                for (Opening o : ops) {
                    double lo = 0.15 * m, hi = L - 0.15 * m;
                    if (planeWall)
                        for (double v : {o.v0, o.v1, 0.5 * (o.v0 + o.v1)}) {
                            const auto e = extentAt(f, zb + v);
                            lo = std::max(lo, e.first + 0.3 * m), hi = std::min(hi, e.second - 0.3 * m);
                        }
                    o.u0 = std::max(o.u0, lo), o.u1 = std::min(o.u1, hi);
                    if (o.u1 - o.u0 >= 0.6 * m) kept.push_back(o);
                }
                ops = std::move(kept);
            } else if (trim0 > 0 || trim1 > 0) {
                std::vector<Opening> kept;
                for (Opening o : ops) {
                    o.u0 = std::max(o.u0, trim0 + 0.1 * m), o.u1 = std::min(o.u1, L - trim1 - 0.1 * m);
                    if (o.u1 - o.u0 >= 0.4 * m) kept.push_back(o);
                }
                ops = std::move(kept);
            }
            B.bays += bays;
            double c0 = 0, c1 = 0, cz = 0;
            if (i == 0 && outerRing && r.canopyDepth > 0 && f.slope > 75.0 * ON_PI / 180) {
                if (type == "shopfront" && !ops.empty() && hint.front != 0) {
                    c0 = ops.front().u0 - 0.3 * m, c1 = ops.back().u1 + 0.3 * m;
                    double head = 0;
                    for (const Opening& o : ops) head = std::max(head, o.v1);
                    cz = zb + head + 0.1 * m;
                } else if (entrance) {
                    for (const Opening& o : ops)
                        if (o.type == "door") c0 = o.u0 - 0.6 * m, c1 = o.u1 + 0.6 * m, cz = zb + o.v1 + 0.15 * m;
                }
            }
            if (straightUp) {
                const double pierA = r.pier > 0 && !inBase && cvA && outerRing ? r.pier : 0, pierB = r.pier > 0 && !inBase && cvB && outerRing ? r.pier : 0;
                buildFacade(r, a, b, zb, hw, ops, base0, bb, nb, c0, c1, cz, fo, trim0, trim1, proj, pierA, pierB);
                if (r.mod && outerRing && !inBase && !hint.party) {
                    double door = -1;
                    if (entrance)
                        for (const Opening& o : ops)
                            if (o.type == "door") door = (o.u0 + o.u1) / 2;
                    styled::facadeDress(fo.parts, *r.mod, a, b, zb, hw, r.slab, i, n, brg, L / std::max(1, nb), door);
                }
                return;
            }
            if (planeWall) {
                const std::vector<Pt> outline = planeOutline(f, zb, hw);
                buildFacade(r, a, b, zb, hw, ops, base0, bb, nb, c0, c1, cz, fo, 0, 0, 0, 0, 0, &outline);
                if (!directRoof) wallRails(rails, f, zb, hw, m, B.roofSlope);
                return;
            }
            // Sloped, twisted or curved: built on a straight line of its length, then moved onto the surface.
            FacadeOut tmp;
            const std::vector<Pt> outline = bandOutline(f, -r.slab, hw);
            buildFacade(r, a, b, zb, hw, ops, base0, bb, nb, c0, c1, cz, tmp, 0, 0, 0, 0, 0, &outline);
            // Card 59C2: Panels=flat keeps each pane flat (a plane through its corners on the surface), set in only by
            // the pane's own sag; a pane whose sag is more than kFollowSag (5 cm: more than the frame's depth takes) follows
            // the surface instead. The frames follow the wall.
            form::MorphMap winMap = wallMap, glassMap = wallMap;
            if (panelsRule == "flat") {
                const double limit = kFollowSag * m;
                bool follows = false;
                for (const Opening& o : ops) {
                    const double in = form::flatInset(f, o.u0, o.u1, zb + o.v0, zb + o.v1);
                    if (in <= limit) winMap.flats.push_back({o.u0, o.u1, zb + o.v0, zb + o.v1, in});
                    else follows = true;
                }
                if (!follows) winMap.stepU = 0;
                if (tmp.glass.b)
                    for (int gi = 0; gi < tmp.glass.b->m_F.Count(); ++gi) {
                        const ON_BoundingBox gb = tmp.glass.b->m_F[gi].BoundingBox();
                        double u0 = 1e300, u1 = -1e300;
                        for (int c = 0; c < 8; ++c) {
                            const ON_3dPoint q = gb.Corner(c & 1, (c >> 1) & 1, (c >> 2) & 1);
                            const double u = (q.x - f.a.x) * f.d.x + (q.y - f.a.y) * f.d.y;
                            u0 = std::min(u0, u), u1 = std::max(u1, u);
                        }
                        const double z0 = gb.m_min.z, z1 = gb.m_max.z;
                        if (!(u1 > u0) || !(z1 > z0)) continue;
                        const double in = form::flatInset(f, u0, u1, z0, z1);
                        if (in <= limit) glassMap.flats.push_back({u0, u1, z0, z1, in});
                        else ++B.followPanes;
                    }
            }
            morphAcc(tmp.wall, wallMap);
            morphAcc(tmp.balcony, wallMap);
            morphAcc(tmp.canopy, wallMap);
            morphAcc(tmp.glass, panelsRule == "flat" ? glassMap : winMap);
            morphAcc(tmp.frame, panelsRule == "flat" ? wallMap : winMap);
            mergeAcc(fo.wall, tmp.wall), mergeAcc(fo.balcony, tmp.balcony), mergeAcc(fo.canopy, tmp.canopy);
            mergeAcc(fo.glass, tmp.glass), mergeAcc(fo.frame, tmp.frame);
            for (FacadeOut::Comp& c : tmp.comps) {
                morphAcc(c.acc, winMap);
                const ON_3dPoint O = c.c.frame.origin, O2 = winMap(O);
                ON_3dVector X = winMap(O + c.c.frame.xaxis * (0.1 * m)) - O2, Y = winMap(O + c.c.frame.yaxis * (0.1 * m)) - O2;
                if (X.Unitize() && Y.Unitize()) c.c.frame = ON_Plane(O2, X, Y);
                fo.comps.push_back(std::move(c));
            }
        };
        if (onForm) {
            for (const form::RingBand& rb : bands[size_t(i)].rings)
                for (size_t k = 0; k < rb.facades.size(); ++k) doFacade(rb.facades[k], rb, k);
        } else {
            doRing(s.plan.outer, true);
            for (const Ring& h : s.plan.holes) doRing(h, false);
        }
        addWallPieces(B, i, s.function, inBase ? "base" : "wall", std::move(fo.wall), rules.wallSides);  // card 73B
        addPiece(B, Part::Wall, i, s.function, "column", std::move(openCols));  // card 74C4: open sides
        addPiece(B, Part::Frame, i, s.function, "rail", std::move(openRails));
        addPiece(B, Part::Roof, i, s.function, "roof", std::move(roofSkin));
        addPiece(B, Part::Roof, i, s.function, "railing", std::move(rails));
        addKit(B, fo.parts, i, s.function);
        // Card 49D: the floor slab carried out as a band (cantilever slab in the style's list).
        if (r.mod && r.mod->ledge && i > 0 && !openStorey) {
            kit::Kit K;
            styled::ledgeRing(K, *r.mod, s.plan, s.z, r.slab, r.wall);
            addKit(B, K, i, s.function, "ledge", Part::Slab);
        }
        // Card 49A: the string course over the base, the columns of open storeys and colonnades.
        styleExtras(B, rules, r, s, i, n, inBase && (i + 1 >= n || !isBaseStorey(rules.comp, B.storeys, i + 1, in.z0 + plinthH, m)), mp, entranceEdge, eps);
        addPiece(B, Part::Glass, i, s.function, "glass", std::move(fo.glass));
        addPiece(B, Part::Frame, i, s.function, "frame", std::move(fo.frame));
        if (cwOn) {  // card 59F: the curtain wall's pieces, each with the storey's record
            char head[480];
            std::snprintf(head, sizeof head, "{\"type\": \"curtain-wall\", \"module_mm\": %.0f, \"system\": \"%s\", \"grid\": \"%s\", \"division\": \"%s\", \"fins_mm\": %.0f, \"mullion_mm\": %.0f, \"double_skin\": %s, \"storey\": %d, \"facades\": [",
                          cwP.module * 1000, cwP.stick ? "stick" : "unitized", B.curtain.grid.c_str(), B.curtain.division.c_str(), cwP.fins * 1000, cwP.mullion * 1000, cwP.doubleSkin ? "true" : "false", i);
            const std::string record = std::string(head) + cwFacades + "]}";
            const size_t first = B.pieces.size();
            static const char* const kCwKinds[3] = {"curtain-flat", "curtain-bent", "curtain-curved"};
            for (int k = 0; k < 3; ++k) addPiece(B, Part::Glass, i, s.function, kCwKinds[k], std::move(cwGlass[k]));
            addPiece(B, Part::Wall, i, s.function, "spandrel", std::move(cwSpan));
            addPiece(B, Part::Frame, i, s.function, "mullion", std::move(cwFrame));
            addPiece(B, Part::Frame, i, s.function, "fin", std::move(cwFins));
            addPiece(B, Part::Glass, i, s.function, "skin", std::move(cwSkin));
            addPiece(B, Part::Frame, i, s.function, "skin", std::move(cwSkinFrame));
            addPiece(B, Part::Balcony, i, s.function, "walkway", std::move(cwWalk));
            if (!cwFacades.empty())
                for (size_t q = first; q < B.pieces.size(); ++q) B.pieces[q].record = record;
        }
        for (FacadeOut::Comp& c : fo.comps) {  // card 50C: each window a piece of its own
            const size_t before = B.pieces.size();
            addPiece(B, Part::Frame, i, s.function, "component", std::move(c.acc));
            if (B.pieces.size() > before) B.pieces.back().component = c.c;
        }
        addPiece(B, Part::Balcony, i, s.function, "balcony", std::move(fo.balcony));
        addPiece(B, Part::Canopy, i, s.function, "canopy", std::move(fo.canopy));
        // Card 59C: on a mass, a core only where the storey holds it (a dome's small top storeys have none).
        // Card 59F: inside the storey at its foot and its head (coreIn).
        auto coreHere = [&](const CoreBox& c) {
            if (!onForm) return true;
            const size_t ci = size_t(&c - cores.data());
            return ci < cores.size() && coreIn[size_t(i)][ci] != 0;
        };
        // Core: this storey's piece.
        {
            Acc a;
            for (const CoreBox& c : cores) {
                if (!coreHere(c)) continue;
                // Core walls round the shafts (hollow: a section shows its walls, not a black block).
                Region cr{c.ring(), {}};
                CoreBox inner = c;
                inner.l -= 0.5 * m, inner.w -= 0.5 * m;
                if (inner.l > 0.5 * m && inner.w > 0.5 * m) {
                    Ring h = inner.ring();
                    std::reverse(h.begin(), h.end());
                    cr.holes.push_back(h);
                }
                FaceInfo fi;
                ON_Brep* br = slabOf(cr, s.z, s.height);
                if (br) {
                    const auto fs = describeByNormals(*br);
                    const int before = a.b ? a.b->m_F.Count() : 0;
                    a.add(br, fi);
                    for (size_t f = 0; f < fs.size(); ++f) a.faces[size_t(before) + f] = fs[f];
                }
            }
            addPiece(B, Part::Core, i, s.function, "core", std::move(a));
        }
        // 46E: stairs in the cores, and the storey's units with their inner walls.
        if (wantStairs && !cores.empty() && (i < n - 1 || overrun)) {
            Acc st, sw;
            bool small = false;
            for (const CoreBox& c : cores)
                if (coreHere(c) && !addStair(st, sw, c, s.z + r.slab, s.height, m)) small = true;
            if (small && i == 0) B.warnings.push_back("a core is too small for a stair (about 2.6 x 5 m inside)");
            addPiece(B, Part::Stair, i, s.function, "stair", std::move(st));
            addPiece(B, Part::Partition, i, s.function, "core", std::move(sw));
        }
        if (wantUnits && s.function == "residential" && (i > 0 || n == 1)) {
            // Card 59C2: on a mass, the units in what the storey's whole height has (a wall leaning in would have the
            // inner walls stand out of it).
            const Region* unitPlan = &s.plan;
            if (onForm) {
                Region in2;
                if (largest(combine(secAt(s.z + r.slab + eLevel), secAt(s.z + s.height - eLevel), 0), in2)) {
                    innerPlans[size_t(i)] = tidy(in2, std::max(tol, 0.01 * m));
                    unitPlan = &innerPlans[size_t(i)];
                }
            }
            if (!cachedPlan || !samePlan(*cachedPlan, *unitPlan)) {
                layoutCache = units::layout(*unitPlan, ucores, up);
                cachedPlan = unitPlan;
                for (const std::string& w : layoutCache.notes) B.warnings.push_back(w);
            }
            const units::Layout& L = layoutCache;
            if (L.ok) {
                Storey& st = B.storeys[size_t(i)];
                st.netArea = L.net, st.corridorArea = L.corridorArea, st.access = L.access;
                const double zb = s.z + r.slab, hw = s.height - r.slab, t = 0.2 * m;
                Acc pa;
                for (const units::Wall& w : L.walls) {
                    const ON_2dVector d = w.b - w.a;
                    const double l = len(d);
                    if (!(l > 0.05 * m)) continue;
                    const ON_2dVector u = d / l, nn(-u.y, u.x);
                    const double ext = w.door ? 0 : t / 2;
                    pa.addBox(P3(w.a - u * ext - nn * (t / 2), zb), ON_3dVector(u.x, u.y, 0) * (l + 2 * ext), ON_3dVector(nn.x, nn.y, 0) * t, ON_3dVector(0, 0, hw), FaceInfo{});
                }
                addPiece(B, Part::Partition, i, s.function, "partition", std::move(pa));
                for (size_t k = 0; k < L.units.size(); ++k) {
                    Unit u;
                    u.storey = i, u.index = int(k), u.shape = L.units[k], u.area = L.units[k].area(), u.access = L.access;
                    u.id = std::to_string(i + 1) + (k + 1 < 10 ? "0" : "") + std::to_string(k + 1);
                    st.unitArea += u.area;
                    Acc ua;
                    ON_Plane pl = ON_Plane::World_xy;
                    pl.origin = ON_3dPoint(0, 0, zb);
                    pl.UpdateEquation();
                    ua.addPrism(pl, u.shape.outer, u.shape.holes, ON_3dVector(0, 0, hw), FaceInfo{});
                    ua.area = u.area;
                    addPiece(B, Part::Unit, i, s.function, "unit", std::move(ua));
                    if (!B.pieces.empty() && B.pieces.back().part == Part::Unit) B.pieces.back().unit = u.id;
                    B.units.push_back(std::move(u));
                }
            }
        }
        // The storey's volume (programme, floor area).
        {
            Acc a;
            if (onForm) {
                // Card 59C: the part of the mass the whole storey is in.
                for (const Region& g : combine(secAt(s.z + eLevel), secAt(s.z + s.height - eLevel), 0)) {
                    if (g.area() < 0.5 * m * m) continue;
                    if (ON_Brep* br = slabOf(g, s.z, s.height)) {
                        const auto fs = describeByNormals(*br);
                        const size_t before = a.faces.size();
                        a.add(br, FaceInfo{});
                        for (size_t f = 0; f < fs.size() && before + f < a.faces.size(); ++f) a.faces[before + f] = fs[f];
                    }
                }
            } else if (ON_Brep* br = slabOf(s.plan, s.z, s.height)) {
                a.faces = describeByNormals(*br);
                a.b.reset(br);
            }
            a.area = s.area;
            B.gfa += s.area;
            addPiece(B, Part::Floor, i, s.function, roleFor(s.function), std::move(a));
        }
    }

    // ---- roof
    const Storey& last = B.storeys.back();
    styled::Extras ex;  // card 49C: what the roof tells the style's extras
    // Card 59C: on a mass, the roof is on the top's section (a tapering mass's smaller top); a mass reaching higher than
    // the top storey has its own top made the roof: the surface above in bands like the storeys', a lid on what is left.
    Region roofPlanHold = last.plan;
    bool capped = false;
    if (onForm) {
        Region tp;
        if (largest(secAt(ztop - eLevel), tp)) roofPlanHold = tidy(tp, std::max(tol, 0.01 * m));
        capped = massTop - ztop > std::max(1.5 * r.slab, 0.3 * m);
    }
    const Region& roofPlan = roofPlanHold;
    if (capped) {
        if (!flat) B.warnings.push_back("the mass has its own top; the roof rule (" + roofType + ") is not used");
        {
            // The slab over the top storey (the floor of what is under the mass's top).
            Acc a;
            for (const Region& g : combine(secAt(ztop + eLevel), secAt(ztop + r.slab - eLevel), 0)) {
                if (g.area() < 0.5 * m * m) continue;
                if (ON_Brep* br = slabOf(g, ztop, r.slab)) {
                    const auto fs = describeByNormals(*br);
                    const size_t before = a.faces.size();
                    a.add(br, FaceInfo{});
                    for (size_t f = 0; f < fs.size() && before + f < a.faces.size(); ++f) a.faces[before + f] = fs[f];
                }
                a.area += g.area();
            }
            addPiece(B, Part::Slab, n, last.function, "floor", std::move(a));
        }
        Acc skin, capRails;
        const double step = std::min(r.ht, 3.0 * m);
        double zc = ztop;
        std::vector<Region> topRegions;
        // Card 59C2: a top of planar faces (a ramp, a shed) made face by face: one surface each, no bands.
        const bool direct = directAll;
        if (direct) mergeAcc(skin, directSkin), mergeAcc(capRails, directRails);
        for (int guard = 0; !direct && zc < massTop - 0.02 * m && guard < 400; ++guard) {
            double z1 = std::min(massTop, zc + step);
            form::Band bd = form::band(secAt, zc, z1, tol, m);
            // Where the top thins out (a sloping roof's high edge, a dome's top), a lower band whose rings are still found.
            for (int tries = 0; tries < 6 && z1 - zc > 0.3 * m; ++tries) {
                bool all = true;
                for (const form::RingBand& rb : bd.rings) all = all && rb.matched;
                if (all) break;
                z1 = zc + 0.5 * (z1 - zc);
                bd = form::band(secAt, zc, z1, tol, m);
            }
            if (bd.foot.empty()) break;
            const double h = z1 - zc;
            for (const form::RingBand& rb : bd.rings)
                for (const form::Facade& f : rb.facades) {
                    if (f.roofLike && directRoof) continue;  // card 59C2: made whole from the mass's face
                    FacadeOut ro;
                    const bool plane = f.kind == form::Facade::Kind::Plane;
                    const std::vector<Pt> outline = plane ? planeOutline(f, zc, h) : bandOutline(f, 0, h);
                    FaceInfo fi;
                    if (!f.roofLike) fi.orientation = f.bearing;
                    const Pt b2(f.a.x + f.d.x * f.L, f.a.y + f.d.y * f.L);
                    buildFacade(r, f.a, b2, zc, h, {}, fi, {}, 0, 0, 0, 0, ro, 0, 0, 0, 0, 0, &outline);
                    if (!plane && !(f.kind == form::Facade::Kind::Upright && !f.curved)) {
                        ++B.formFacades;
                        morphAcc(ro.wall, form::MorphMap{&f, f.roofLike, {}, stepFor(f), form::spanBreaks(f, kSpanTurn, 2 * stepFor(f))});
                    }
                    if (f.roofLike) {
                        const double rise = form::gentlest(f);
                        if (rise > 0 && f.L >= 6 * m && (B.roofSlope < 0 || rise < B.roofSlope)) B.roofSlope = rise;  // not the small rings round a dome's top
                    }
                    if (plane && !directRoof) wallRails(capRails, f, zc, h, m, B.roofSlope);
                    mergeAcc(skin, ro.wall);
                }
            topRegions = secAt(z1 - eLevel);
            zc = z1;
        }
        // A lid on what is left at the top (a flat part; the small ring round a dome's top).
        const double lidT = std::min(r.slab, 0.5 * (massTop - ztop));
        for (const Region& g : topRegions) {
            if (g.area() < 0.05 * m * m) continue;
            if (ON_Brep* br = slabOf(g, massTop - lidT, lidT)) {
                const auto fs = describeByNormals(*br);
                const size_t before = skin.faces.size();
                skin.add(br, FaceInfo{});
                for (size_t f = 0; f < fs.size() && before + f < skin.faces.size(); ++f) skin.faces[before + f] = fs[f];
            }
        }
        addPiece(B, Part::Roof, n, last.function, "roof", std::move(skin));
        addPiece(B, Part::Roof, n, last.function, "railing", std::move(capRails));
        B.height = massTop - in.z0;
    } else {
        if (flat) {
            Region rs = roofPlan;
            if (overrun)
                for (size_t ci = 0; ci < coreRings.size(); ++ci)
                    if (coreIn.back()[ci]) rs.holes.push_back(coreRings[ci]);  // card 59F: the cores that reach the top
            Acc a;
            if (ON_Brep* br = slabOf(rs, ztop, r.slab)) {
                a.faces = describeByNormals(*br);
                a.b.reset(br);
            }
            addPiece(B, Part::Roof, n, last.function, "roof", std::move(a));
            if (r.parapet > 0 && r.sty && r.sty->balustrade) {
                // Card 49B: a balustrade on the roof's edge instead of the parapet, pedestals at the bays.
                kit::Kit K;
                styled::balustradeRing(K, *r.sty, roofPlan, ztop + r.slab, r.parapet, 0.15 * m, r.bay);
                addKit(B, K, n, last.function);
            } else if (r.parapet > 0) {
                Acc p;
                for (const Edge& e : edgesOf(roofPlan)) {
                    const ON_2dVector d = e.b - e.a;
                    const double l = len(d);
                    if (!(l > eps)) continue;
                    const ON_2dVector u = d / l;
                    const ON_3dVector U(u.x, u.y, 0), N(u.y, -u.x, 0);
                    FaceInfo fi;
                    fi.orientation = bearing(ON_2dVector(N.x, N.y));
                    const Ring& ring = e.ring == 0 ? roofPlan.outer : roofPlan.holes[size_t(e.ring - 1)];
                    const auto [t0, t1] = acuteTrims(ring, size_t(e.index), 0.25 * m);
                    p.addBox(P3(e.a + u * t0, ztop + r.slab), U * (l - t0 - t1), ON_3dVector(0, 0, r.parapet), -N * (0.25 * m), fi);
                    addMitres(p, e.a, e.b, ztop + r.slab, r.parapet, 0.25 * m, t0, t1, fi);
                }
                addPiece(B, Part::Roof, n, last.function, "parapet", std::move(p));
            }
            if (overrun && !cores.empty()) {
                Acc a2;
                for (const CoreBox& c : cores) {
                    if (!coreIn.back()[size_t(&c - cores.data())]) continue;  // card 59F: a core that stopped below the top
                    // The core's walls carried up past the roof, capped by a slab (hollow, as the core below it).
                    Region ring{c.ring(), {}};
                    CoreBox inner = c;
                    inner.l -= 0.5 * m, inner.w -= 0.5 * m;
                    ON_Plane pl = ON_Plane::World_xy;
                    pl.origin = ON_3dPoint(0, 0, ztop);
                    pl.UpdateEquation();
                    const double capT = std::min(r.slab, 0.25 * m);
                    if (inner.l > 0.5 * m && inner.w > 0.5 * m) {
                        Ring h = inner.ring();
                        std::reverse(h.begin(), h.end());
                        a2.addPrism(pl, ring.outer, {h}, ON_3dVector(0, 0, r.slab + overrunH - capT), FaceInfo{});
                        pl.origin.z = ztop + r.slab + overrunH - capT;
                        pl.UpdateEquation();
                        a2.addPrism(pl, ring.outer, {}, ON_3dVector(0, 0, capT), FaceInfo{});
                    } else {
                        a2.addPrism(pl, ring.outer, {}, ON_3dVector(0, 0, r.slab + overrunH), FaceInfo{});
                    }
                }
                addPiece(B, Part::Core, n, last.function, "overrun", std::move(a2));
            }
            // Card 49E: a flat roof without a parapet and with an overhang set (by a style): the roof slab carried out
            // as a thin plate. Nothing changes for a flat roof without an overhang.
            if (rules.overhang > 0.05 && r.parapet <= 0.05 * m) {
                kit::Kit K;
                const double reach = std::min(rules.overhang, 6.0) * m, t = std::max(r.slab, rules.fascia > 0 ? std::min(rules.fascia, 1.5) * m : 0.0);
                styled::roofPlate(K, roofPlan, ztop, t, reach, r.wall);
                addKit(B, K, n, last.function, "eave", Part::Roof);
            }
            // Card 49D: the roof slab carried out as a band, trusses over the roof.
            if (r.mod && (r.mod->ledge || r.mod->truss)) {
                kit::Kit K;
                styled::ledgeRing(K, *r.mod, roofPlan, ztop, r.slab, r.wall);
                addKit(B, K, n, last.function, "ledge", Part::Slab);
                styled::roofTruss(K, *r.mod, roofPlan, ztop + r.slab, r.parapet);
                addKit(B, K, n, last.function);
            }
            B.height = ztop + r.slab - in.z0;
        } else if (!vault.empty() && [&] {
                       // Card 74G: the barrel vault or butterfly roof; a plan far from a rectangle gets a hip roof, said.
                       Acc a, ends;
                       double top = ztop;
                       std::string why;
                       const double ov = (rules.overhang >= 0 ? std::min(rules.overhang, 6.0) : 0.4) * m;
                       const double th = std::max(0.2 * m, (rules.fascia > 0 ? std::min(rules.fascia, 1.5) : 0.25) * m);
                       if (!vaultRoof(a, ends, roofPlan, vault, ztop, std::clamp(rules.pitch, 3.0, 80.0), ov, th, r.wall, m, top, why)) {
                           // A butterfly falls back on a shed, a barrel on a hip; a style's roof says so in the notes.
                           if (vault == "butterfly") rt = roof::Type::Shed;
                           const std::string say = "no " + vault + " roof: " + why + "; a " + (vault == "butterfly" ? "shed" : "hip") + " roof instead";
                           (rules.roofByStyle ? B.notes : B.warnings).push_back(say);
                           return false;
                       }
                       if (a.empty()) {
                           B.warnings.push_back("no " + vault + " roof: its section was not made; a hip roof instead");
                           return false;
                       }
                       a.faces = describeByNormals(*a.b);
                       addPiece(B, Part::Roof, n, last.function, "roof", std::move(a));
                       addPiece(B, Part::Wall, n - 1, last.function, "gable", std::move(ends));
                       ex.eaveZ = ztop, ex.overhang = ov, ex.pitch = rules.pitch;
                       B.height = top - in.z0;
                       return true;
                   }()) {
        } else {
            roof::Params p;
            p.type = rt;
            p.pitch = std::clamp(rules.pitch, 5.0, 75.0);
            p.overhang = (rules.overhang >= 0 ? std::min(rules.overhang, 6.0) : 0.5) * m, p.fascia = (rules.fascia >= 0 ? std::min(rules.fascia, 1.5) : 0.2) * m;
            p.wallTop = ztop;
            p.ridgeShift = std::clamp(rules.ridgeOffset, -10.0, 10.0) * m;  // card 73C
            p.curve = std::clamp(rules.roofCurve, 0.0, 1.0);                 // card 74G: 举折
            // Card 49B: bracket sets on the top storey's walls lift the roof by their height; the roof gets tile rolls,
            // ridges and upturned corners.
            kit::Kit K;
            double fen = 0;
            if (r.sty && r.sty->chinese()) {
                fen = parts::fenMetres(parts::gradeForColumn(std::clamp(rules.columnSize, 0.2, 2.0))) * m;
                if (r.sty->bracket) p.wallTop += styled::bracketRing(K, *r.sty, roofPlan, ztop, r.bay, fen, r.wall);
                styled::cornerLift(*r.sty, p, fen);  // the eaves' corners turned up in the roof itself
            }
            std::vector<std::vector<ON_2dPoint>> loops{roofPlan.outer};
            for (const Ring& h : roofPlan.holes) loops.push_back(h);
            roof::Result rr = roof::build(loops, p, tol);
            if (r.sty && r.sty->chinese() && rr.ok) styled::roofDress(K, *r.sty, rr, fen, p.pitch, p.fascia, true);
            if (rr.ok) ex.gables = rr.gableEdges, ex.eaveZ = rr.eaveZ, ex.overhang = p.overhang, ex.pitch = p.pitch;
            addKit(B, K, n, last.function);
            for (const std::string& w : rr.warnings)
                if (w.find("ridge") != std::string::npos) B.warnings.push_back(w);
            if (rr.ok && rr.solid) {
                Acc a;
                a.faces = describeByNormals(*rr.solid);
                a.b = std::move(rr.solid);
                if (!rules.roofCover.empty()) coverRoof(a, rr, loops, rules.roofCover, p, m, B);  // card 73C
                addPiece(B, Part::Roof, n, last.function, "roof", std::move(a));
                B.height = rr.topZ - in.z0;
            } else {
                B.warnings.push_back("no " + std::string(roof::typeName(rt)) + " roof: " + rr.why + "; a flat roof instead");
                Acc a;
                if (ON_Brep* br = slabOf(roofPlan, ztop, r.slab)) {
                    a.faces = describeByNormals(*br);
                    a.b.reset(br);
                }
                addPiece(B, Part::Roof, n, last.function, "roof", std::move(a));
                B.height = ztop + r.slab - in.z0;
            }
        }
    }
    // Card 49C: the style's buttresses, fins, pinnacles, domes, spires, gable walls, rose windows, iwan.
    if (r.sty && styled::hasExtras(*r.sty)) {
        const Storey& s0 = B.storeys.front();
        ex.base = s0.plan.outer, ex.baseHoles = s0.plan.holes, ex.top = last.plan;
        for (size_t i = 0; i < ex.base.size(); ++i) {
            const Pt& p0 = ex.base[i];
            const Pt& p1 = ex.base[(i + 1) % ex.base.size()];
            double top = s0.z + s0.height;
            for (const Storey& st : B.storeys) {
                bool h0 = false, h1 = false;
                for (const Pt& q : st.plan.outer) h0 = h0 || len(q - p0) < 0.01 * m, h1 = h1 || len(q - p1) < 0.01 * m;
                if (!h0 || !h1) break;
                top = st.z + st.height;
            }
            ex.edgeTop.push_back(std::min(top, ztop));
        }
        ex.z0 = s0.z, ex.wallTop = ztop, ex.roofZ = ztop + r.slab, ex.parapet = r.parapet, ex.flat = flat;
        int firstBody = 0;
        while (firstBody < int(B.storeys.size()) - 1 && isBaseStorey(rules.comp, B.storeys, firstBody, in.z0 + plinthH, m)) ++firstBody;
        ex.zBody = B.storeys[size_t(firstBody)].z;
        ex.entrance = entranceEdge;
        ex.bays = [&r](double L) { return bayCount(r, L); };
        kit::Kit K;
        styled::extras(K, *r.sty, ex);
        addKit(B, K, n, last.function);
    }
    // Card 49A: the cornice round the roof, the plinth under it all.
    styleRoofAndPlinth(B, rules, r, in.z0, plinthH, ztop, flat, mp, eps, entranceEdge);
    // Card 65F: the moves' own parts (BuildingShape.h): the entrance canopy, the arcade, the crown, the atrium's glass,
    // the roof's edge.
    if (shape::any(rules)) {
        shape::Context sc;
        sc.m = m, sc.slab = r.slab, sc.wall = r.wall, sc.parapet = r.parapet, sc.ztop = ztop, sc.bay = r.bay;
        sc.flat = flat && !capped;
        sc.roofPlan = roofPlan;
        sc.entranceEdge = entranceEdge;
        sc.eaveZ = ex.eaveZ, sc.overhang = capped ? -1 : ex.overhang, sc.gables = ex.gables;
        sc.fascia = (rules.fascia >= 0 ? std::min(rules.fascia, 1.5) : 0.2) * m;
        {
            // Card 74G: the building's size against a small block.
            ON_BoundingBox pb;
            for (const Pt& q : roofPlan.outer) pb.Set(ON_3dPoint(q.x, q.y, 0), true);
            const double side = pb.IsValid() ? std::max(pb.m_max.x - pb.m_min.x, pb.m_max.y - pb.m_min.y) : 0;
            sc.scale = std::clamp(std::max(side / (40 * m), (ztop - in.z0) / (20 * m)), 1.0, 2.5);
            sc.storeys = int(B.storeys.size());
        }
        shape::addParts(B, rules, sp, sc);
    }
    B.walkable = B.roofSlope >= 0 && B.roofSlope <= 1.0 / 12 * 1.05;
    if (B.followPanes > 0)
        B.warnings.push_back(std::to_string(B.followPanes) + " panes on walls curved both ways follow the surface (flat they would sit more than 5 cm in)");
    // Card 59C: ramped floors: each slab tilted about its storey's middle (a ramp building's continuous floors).
    if (rules.ramp > 0) {
        const double sl = std::min(rules.ramp, 0.25);
        double brg = 0;
        {
            std::string t = rules.rampToward;
            for (char& c : t) c = char(std::toupper(static_cast<unsigned char>(c)));
            static const std::map<std::string, double> words{{"N", 0},   {"NE", 45},  {"E", 90},  {"SE", 135}, {"S", 180}, {"SW", 225}, {"W", 270}, {"NW", 315},
                                                             {"", 0}};
            if (auto it = words.find(t); it != words.end()) brg = it->second;
            else {
                char* end = nullptr;
                const double v = std::strtod(rules.rampToward.c_str(), &end);
                if (end && end != rules.rampToward.c_str() && std::isfinite(v)) brg = v;
                else {
                    B.ok = false;
                    B.why = "Ramp Toward is a compass word (N, NE ...) or a bearing in degrees (not \"" + rules.rampToward + "\")";
                    return B;
                }
            }
        }
        const double dx = std::sin(brg * ON_PI / 180), dy = std::cos(brg * ON_PI / 180);
        for (Piece& p : B.pieces) {
            if (p.part != Part::Slab || p.kind != "floor" || !p.brep || p.storey < 0 || p.storey >= int(B.storeys.size())) continue;
            const Pt c = urban::centroid(B.storeys[size_t(p.storey)].plan.outer);
            ON_Xform xf(1);
            xf.m_xform[2][0] = sl * dx, xf.m_xform[2][1] = sl * dy, xf.m_xform[2][3] = -sl * (dx * c.x + dy * c.y);
            p.brep->Transform(xf);
        }
        B.warnings.push_back("the slabs slope " + std::to_string(int(std::lround(1 / sl))) + " to 1 rising toward " + std::to_string(int(std::lround(brg))) + " degrees");
    }
    // Card 59D: what the style's form shows and the storeys are not cut from (a shell, a ribbon, crumpled panels,
    // capsules) stands with the building (59C builds on its cut pieces), on the roof's part.
    if (madeForm) {
        std::map<std::string, Acc> byKind;
        for (const dn::arch::mass::Piece& p : madeForm->pieces)
            if (!p.cut && p.shown && p.brep && p.kind != "roof") byKind[p.kind].add(p.brep->Duplicate(), FaceInfo{});  // a warped roof: 59C's own
        for (auto& [k, a] : byKind) addPiece(B, k == "window" ? Part::Glass : Part::Roof, n, last.function, "form " + k, std::move(a));
    }
    // Card 59F: nothing inside the building stands out of the mass.
    if (onForm) {
        B.outside = standOut(B, raw, tol, m);
        if (!B.outside.empty()) {
            std::string all;
            for (size_t k = 0; k < B.outside.size() && k < 6; ++k) all += (k ? ", " : "") + B.outside[k];
            B.warnings.push_back(std::to_string(B.outside.size()) + " parts inside the building stand out of the mass: " + all + (B.outside.size() > 6 ? " ..." : ""));
        }
    }
    B.ok = true;
    return B;
}

}  // namespace

std::vector<std::string> standOut(const Building& B, const std::vector<const ON_Geometry*>& masses, double tol, double m)
{
    // The cores, stairs, inner walls and flats checked at their corners and their edges' middles against the mass's
    // section at the storey's foot, middle or head (whichever the point is nearest), 2 cm of grace.
    std::vector<std::string> out;
    if (masses.empty()) return out;
    const double grace = 0.02 * m, eLevel = 0.05 * m;  // 5 cm inside the storey: the same cut whatever the units
    std::map<double, std::vector<Region>> cache;
    auto secAt = [&](double z) -> const std::vector<Region>& {
        auto it = cache.find(z);
        if (it == cache.end()) it = cache.emplace(z, form::sections(masses, z, tol)).first;
        return it->second;
    };
    std::map<std::pair<int, int>, double> worst;  // (storey, part) -> how far out
    const int n = int(B.storeys.size());
    for (const Piece& p : B.pieces) {
        if (!p.brep || p.storey < 0 || p.storey >= n) continue;
        if (p.part != Part::Core && p.part != Part::Stair && p.part != Part::Partition && p.part != Part::Unit) continue;
        const Storey& st = B.storeys[size_t(p.storey)];
        const double zf = st.z + eLevel, zh = st.z + st.height - eLevel, zm = 0.5 * (zf + zh);
        const ON_Brep& b = *p.brep;
        std::vector<ON_3dPoint> pts;
        for (int v = 0; v < b.m_V.Count(); ++v) pts.push_back(b.m_V[v].point);
        for (int e = 0; e < b.m_E.Count(); ++e)
            if (b.m_E[e].m_vi[0] >= 0 && b.m_E[e].m_vi[1] >= 0) pts.push_back(0.5 * (b.m_V[b.m_E[e].m_vi[0]].point + b.m_V[b.m_E[e].m_vi[1]].point));
        double far = 0;
        for (const ON_3dPoint& q : pts) {
            const double zq = q.z < st.z + st.height / 3 ? zf : q.z > st.z + 2 * st.height / 3 ? zh : zm;
            const auto& rs = secAt(zq);
            const Pt q2(q.x, q.y);
            bool in2 = false;
            double d = 1e300;
            for (const Region& g : rs) {
                if (g.contains(q2)) in2 = true;
                d = std::min(d, distToRegion(g, q2));
            }
            if (!in2 && d < 1e299) far = std::max(far, d);
        }
        if (far > grace) {
            double& w = worst[{p.storey, int(p.part)}];
            w = std::max(w, far);
        }
    }
    for (const auto& [key, d] : worst) {
        char b[96];
        std::snprintf(b, sizeof b, "%dF %s by %.2f m", key.first + 1, partName(Part(key.second)), d / m);
        out.push_back(b);
    }
    return out;
}

// Card 65F: plain solids for BuildingShape.cpp (BuildingRules.h).
ON_Brep* slabBrep(const Region& g, double z, double h) { return slabOf(g, z, h); }

ON_Brep* boxBrep(const ON_3dPoint& o, const ON_3dVector& u, const ON_3dVector& v, const ON_3dVector& w)
{
    ON_Brep* b = ON_Brep::New();
    appendBox(*b, o, u, v, w);
    return b;
}

}  // namespace dn::arch::building
