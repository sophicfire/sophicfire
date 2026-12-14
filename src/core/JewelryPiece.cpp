// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66B: a jewelry piece in one step - the types, their parameters and the builder (JewelryPiece.h). Reading back,
// the measures, the pictures and the size sets are in JewelryPieceRead.cpp.
#include "core/JewelryPiece.h"
#include "core/JewelryStyleLibrary.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>

#include "core/Boolean.h"
#include "core/Deform.h"
#include "core/Jewelry.h"
#include "core/JewelryCraft.h"
#include "core/JewelryFit.h"
#include "core/JewelryPave.h"
#include "core/Pipe.h"
#include "core/ProductionMesh.h"
#include "core/SurfaceTools.h"

namespace dn::jewelry::piece {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct TypeText {
    const char* name;
    const char* text;
};
const TypeText kTypeTexts[] = {
#include "core/JewelryTypesData.inc"
};

struct Library {
    std::map<std::string, Json> types;  // id -> as written
    std::vector<std::string> order;     // by family, then file order
    Json schema;
};

const Library& lib()
{
    static const Library L = [] {
        Library l;
        std::map<std::string, std::vector<std::string>> byFamily;
        for (const TypeText& t : kTypeTexts) {
            auto j = dn::json::parse(t.text);
            if (!j) continue;
            if (std::string(t.name) == "schema") {
                l.schema = *j;
                continue;
            }
            const std::string id = j->str("id", t.name);
            byFamily[j->str("family", "ring")].push_back(id);
            l.types[id] = std::move(*j);
        }
        for (const std::string& f : families())
            for (const std::string& id : byFamily[f]) l.order.push_back(id);
        return l;
    }();
    return L;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmt(double v, int decimals = 2)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

}  // namespace

// ---------------------------------------------------------------- types

const std::vector<std::string>& families()
{
    static const std::vector<std::string> f = {"ring", "pendant", "earrings", "bracelet", "brooch", "collar"};
    return f;
}

const std::vector<std::string>& typeIds() { return lib().order; }

const Json& typeSchema() { return lib().schema; }

const Json* typeOf(const std::string& idOrName)
{
    const Library& L = lib();
    const std::string want = lower(idOrName);
    if (auto it = L.types.find(want); it != L.types.end()) return &it->second;
    // Names and aliases: the type's own and its entry's.
    for (const std::string& id : L.order) {
        const Json about = typeAbout(id);
        std::vector<std::string> names = {about.str("name"), about.str("name_zh")};
        if (const Json* al = about.get("aliases"); al && al->isArray())
            for (const Json& a : al->items) names.push_back(a.s);
        for (const std::string& n : names)
            if (!n.empty() && lower(n) == want) return &L.types.at(id);
    }
    return nullptr;
}

std::string typeIdOf(const std::string& idOrName)
{
    const Json* t = typeOf(idOrName);
    return t ? t->str("id") : std::string();
}

std::string typeFamily(const std::string& id)
{
    const Json* t = typeOf(id);
    return t ? t->str("family", "ring") : std::string();
}

Json typeAbout(const std::string& id)
{
    Json out = Json::object();
    const Json* t = typeOf(id);
    if (!t) return out;
    const std::string entry = t->str("entry");
    if (!entry.empty()) {
        Json st;
        std::string why;
        if (library().resolve(entry, st, why))
            if (const Json* a = dn::style::layerOf(st, "about"))
                for (const auto& [k, v] : a->fields) out.set(k, v);
    }
    if (const Json* a = t->get("about"))
        for (const auto& [k, v] : a->fields) out.set(k, v);
    if (!t->str("group").empty()) out.set("group", Json::string(t->str("group")));
    out.set("kind", Json::string("type"));
    if (out.str("name").empty()) out.set("name", Json::string(t->str("id")));
    return out;
}

Json typeCriteria(const std::string& id)
{
    Json out = Json::object();
    const Json* t = typeOf(id);
    if (!t) return out;
    out.set("id", Json::string(t->str("id")));
    Json crit = Json::array();
    const Json* own = t->get("recognition");
    const bool replace = own && own->flag("replace");
    const std::string entry = t->str("entry");
    if (!entry.empty() && !replace) {
        Json st;
        std::string why;
        if (library().resolve(entry, st, why))
            if (const Json* r = dn::style::layerOf(st, "recognition"))
                if (const Json* c = r->get("criteria"); c && c->isArray())
                    for (const Json& x : c->items) crit.push(x);
    }
    if (own)
        if (const Json* c = own->get("criteria"); c && c->isArray())
            for (const Json& x : c->items) crit.push(x);
    Json rec = Json::object();
    rec.set("criteria", crit);
    out.set("recognition", rec);
    return out;
}

// ---------------------------------------------------------------- parameters

std::string keyOf(const std::string& option)
{
    // RingSize -> ring_size, BandWidth -> band_width, centre/center -> centre.
    std::string out;
    for (size_t i = 0; i < option.size(); ++i) {
        const char c = option[i];
        if (std::isupper(static_cast<unsigned char>(c)) && i > 0 && std::islower(static_cast<unsigned char>(option[i - 1]))) out += '_';
        out += char(std::tolower(static_cast<unsigned char>(c)));
    }
    if (out == "center") out = "centre";
    if (out == "size") out = "ring_size";
    if (out == "inside") out = "inner";
    return out;
}

Json paramsJson(const Params& p)
{
    Json j = Json::object();
    j.set("type", Json::string(p.type));
    if (!p.style.empty()) j.set("style", Json::string(p.style));
    Json v = Json::object();
    for (const auto& [k, x] : p.values) v.set(k, Json::string(x));
    j.set("values", v);
    return j;
}

bool paramsFromJson(const Json& j, Params& out, std::string* why)
{
    if (!j.isObject() || j.str("type").empty()) {
        if (why) *why = "no type in the parameters";
        return false;
    }
    out = Params();
    out.type = j.str("type");
    out.style = j.str("style");
    if (const Json* v = j.get("values"); v && v->isObject())
        for (const auto& [k, x] : v->fields) out.values[k] = x.isNumber() ? fmt(x.n, 4) : x.s;
    return true;
}

std::string paramsText(const Params& p)
{
    auto option = [](const std::string& key) {
        std::string o;
        bool up = true;
        for (char c : key) {
            if (c == '_') {
                up = true;
                continue;
            }
            o += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
            up = false;
        }
        return o;
    };
    std::string s = "Type=" + p.type;
    if (!p.style.empty()) s += " Style=" + p.style;
    for (const auto& [k, v] : p.values) s += " " + option(k) + "=" + v;
    return s;
}

const std::vector<std::string>& groupNames()
{
    static const std::vector<std::string> g = {"Band", "Body", "Setting", "Stones", "Decoration", "Fittings"};
    return g;
}

// ---------------------------------------------------------------- building

namespace {

using Geo = std::shared_ptr<const ON_Geometry>;

std::string groupOfRole(const std::string& role)
{
    if (role == "gem") return "Stones";
    if (role == "shank" || role == "band" || role == "hoop" || role == "link") return "Band";
    if (role == "prong" || role == "bezel" || role == "head" || role == "rim" || role == "seat") return "Setting";
    if (role == "plate" || role == "table" || role == "frame") return "Body";
    if (role == "bail" || role == "post" || role == "pin" || role == "clasp" || role == "loop" || role == "hinge" || role == "back" || role == "drop" || role == "end")
        return "Fittings";
    return "Decoration";
}

// The values: the type's params with the asked ones over them.
struct Values {
    Json v = Json::object();
    double num(const std::string& k, double fb) const
    {
        const Json* x = v.get(k);
        if (!x) return fb;
        if (x->isNumber()) return x->n;
        if (x->isString()) {
            char* end = nullptr;
            const double d = std::strtod(x->s.c_str(), &end);
            if (end && end != x->s.c_str() && *end == '\0') return d;
        }
        return fb;
    }
    std::string str(const std::string& k, const std::string& fb = {}) const
    {
        const Json* x = v.get(k);
        if (!x) return fb;
        if (x->isString()) return x->s;
        if (x->isNumber()) return fmt(x->n, 4);
        return fb;
    }
    bool has(const std::string& k) const { return v.get(k) != nullptr; }
};

// A move with its "$name" values read ("$centre", "$centre*0.5").
Json substitute(const Json& op, const Values& V)
{
    Json out = op;
    for (auto& [k, x] : out.fields) {
        if (!x.isString() || x.s.empty() || x.s[0] != '$') continue;
        std::string name = x.s.substr(1);
        double factor = 1;
        if (const size_t star = name.find('*'); star != std::string::npos) {
            factor = std::atof(name.c_str() + star + 1);
            name = name.substr(0, star);
        }
        const Json* val = V.v.get(name);
        if (!val) {
            x = Json();  // left out: the move's own default
            continue;
        }
        const double d = V.num(name, std::nan(""));
        if (!std::isnan(d)) x = Json::number(d * factor);
        else x = Json::string(V.str(name));
    }
    // Unset values dropped (a JSON null reads as the move's default anyway).
    out.fields.erase(std::remove_if(out.fields.begin(), out.fields.end(), [](const auto& f) { return f.second.isNull(); }), out.fields.end());
    return out;
}

// Small solids.
std::unique_ptr<ON_Brep> sphere(const ON_3dPoint& c, double r) { return std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(c, r))); }
std::unique_ptr<ON_Brep> torus(const ON_Plane& pl, double major, double minor) { return std::unique_ptr<ON_Brep>(ON_BrepTorus(ON_Torus(pl, major, minor))); }
std::unique_ptr<ON_Brep> cylinder(const ON_3dPoint& base, ON_3dVector axis, double r, double h)
{
    axis.Unitize();
    ON_Cylinder cyl(ON_Circle(ON_Plane(base, axis), r), h);
    return std::unique_ptr<ON_Brep>(ON_BrepCylinder(cyl, true, true));
}
std::unique_ptr<ON_Brep> box(const ON_Plane& f, double x0, double x1, double y0, double y1, double z0, double z1)
{
    ON_3dPoint c[8] = {f.PointAt(x0, y0, z0), f.PointAt(x1, y0, z0), f.PointAt(x1, y1, z0), f.PointAt(x0, y1, z0),
                       f.PointAt(x0, y0, z1), f.PointAt(x1, y0, z1), f.PointAt(x1, y1, z1), f.PointAt(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::unique_ptr<ON_Brep> pipe(const ON_Curve& path, double r, PipeCap cap = PipeCap::Round)
{
    PipeResult pr = makePipe(path, {{path.PointAtStart(), r}, {path.PointAtEnd(), r}}, cap, 0.001);
    return std::move(pr.brep);
}
std::unique_ptr<ON_Curve> curveThrough(const std::vector<ON_3dPoint>& pts, bool closed)
{
    if (pts.size() < 4) return nullptr;
    auto c = std::make_unique<ON_NurbsCurve>();
    if (closed) {
        // Control points pushed until the periodic cubic passes through the points (as JewelryStyle's smoothClosed).
        const int n = int(pts.size());
        std::vector<ON_3dPoint> cv(pts);
        for (int round = 0; round < 12; ++round)
            for (int i = 0; i < n; ++i) {
                const ON_3dPoint on = (cv[size_t((i + n - 1) % n)] + 4 * cv[size_t(i)] + cv[size_t((i + 1) % n)]) / 6.0;
                cv[size_t(i)] = cv[size_t(i)] + (pts[size_t(i)] - on);
            }
        if (!c->CreatePeriodicUniformNurbs(3, 4, n, cv.data())) return nullptr;
        return c;
    }
    // Open: interpolated closely enough by a clamped cubic through densely spaced points.
    const int n = int(pts.size());
    std::vector<ON_3dPoint> cv(pts);
    for (int round = 0; round < 12; ++round)
        for (int i = 1; i + 1 < n; ++i) {
            const ON_3dPoint on = (cv[size_t(i - 1)] + 4 * cv[size_t(i)] + cv[size_t(i + 1)]) / 6.0;
            cv[size_t(i)] = cv[size_t(i)] + (pts[size_t(i)] - on);
        }
    auto oc = std::make_unique<ON_NurbsCurve>(3, false, 4, n);
    for (int i = 0; i < n; ++i) oc->SetCV(i, cv[size_t(i)]);
    if (!ON_MakeClampedUniformKnotVector(4, n, oc->m_knot, 1.0)) return nullptr;
    return oc;
}

double smoothstep(double e0, double e1, double x)
{
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// The builder's state.
struct B {
    Built* out = nullptr;
    Values V;
    std::string family;
    std::string part = "piece";  // the skeleton part now being made
    int unit = 0;
    int failed = 0;
    std::vector<std::string>* notes = nullptr;

    Piece& P() { return out->piece; }
    void add(std::unique_ptr<ON_Brep> b, const std::string& role)
    {
        if (!b) {
            ++failed;
            return;
        }
        Part p;
        p.geometry = std::shared_ptr<const ON_Geometry>(b.release());
        p.role = role;
        p.unit = unit;
        out->piece.parts.push_back(std::move(p));
        out->partOf.push_back(part);
        out->groupOf.push_back(groupOfRole(role));
    }
    void addGem(const GemSpec& g, const ON_Plane& frame)
    {
        auto b = gemBrep(g, frame, 1);
        add(std::move(b), "gem");
    }
    // Parts made by runMoves since `from` take the current part's name.
    void tagSince(size_t from)
    {
        for (size_t i = from; i < out->piece.parts.size(); ++i) {
            if (i >= out->partOf.size()) out->partOf.push_back(part);
            if (i >= out->groupOf.size()) out->groupOf.push_back(groupOfRole(out->piece.parts[i].role));
            out->piece.parts[i].fromStyle = part == "style base" || part == "decoration";  // card 77N
        }
    }
    void note(const std::string& s)
    {
        if (notes) notes->push_back(s);
    }
};

// Claws on one gem down to `below` mm under the culet (the gem placed in the piece's millimetres); their feet. Card
// 66E-2: never thinner than casting takes (66E: 0.45 on a stone under 2.5 mm, 0.6 on a larger one).
std::vector<ON_3dPoint> clawsFor(B& b, const GemSpec& g, const ON_Plane& frame, int count, double below, double diameter = 0)
{
    GemInfo gi{g, frame, 1};
    ProngSettings ps;
    ps.count = count;
    const double least = g.width < 2.5 ? 0.45 : 0.6;
    ps.diameter = std::max(least, diameter > 0 ? diameter : std::clamp(0.12 * g.width, least, 1.1));
    ps.below = std::max(0.0, below);
    std::vector<ON_3dPoint> feet;
    for (const Prong& pr : prongLayout({gi}, ps)) {
        b.add(prongSolid(pr, ps, 1), "prong");
        feet.push_back(pr.base);
    }
    return feet;
}

// A leg (a round wire `r` thick) from each of these feet to `to`: claws standing beside a stone joined to what holds it.
void legsTo(B& b, const std::vector<ON_3dPoint>& feet, const ON_3dPoint& to, double r, const std::string& role = "head")
{
    for (const ON_3dPoint& f : feet) {
        if (f.DistanceTo(to) < 0.3) continue;
        ON_LineCurve leg(f, to);
        b.add(pipe(leg, r), role);
    }
}

// ---- rings and bands

double innerDiameterOf(const Values& V, const std::string& family, std::string& sizeText, std::string& why)
{
    if (V.num("inner", 0) > 0) {
        const double d = V.num("inner", 0);
        sizeText = fmt(d, 2) + " mm inside";
        if (family == "ring")
            if (auto n = nearestRingSize("US", d)) sizeText = "US " + n->size + " (" + fmt(d, 2) + " mm inside)";
        return d;
    }
    const std::string rs = V.str("ring_size");
    if (rs.empty()) return 0;
    // "US:7", "US 7", "EU:54", or a diameter in mm.
    std::string standard = "US", size = rs;
    const size_t sep = rs.find_first_of(": ");
    if (sep != std::string::npos) standard = rs.substr(0, sep), size = rs.substr(sep + 1);
    char* end = nullptr;
    const double d = std::strtod(rs.c_str(), &end);
    if (sep == std::string::npos && end && *end == '\0' && d > 8) {
        sizeText = fmt(d, 2) + " mm inside";
        if (auto n = nearestRingSize("US", d)) sizeText = "US " + n->size + " (" + fmt(d, 2) + " mm inside)";
        return d;
    }
    auto e = ringSize(standard, size);
    if (!e) {
        why = "no ring size \"" + rs + "\" (write it as US:7, EU:54, UK:N or a diameter in mm)";
        return 0;
    }
    for (char& c : standard) c = char(std::toupper(static_cast<unsigned char>(c)));
    sizeText = standard + " " + e->size + " (" + fmt(e->diameter, 2) + " mm inside)";
    return e->diameter;
}

ShankSpec shankSpecOf(const Values& V, double width, double thick)
{
    ShankSpec sp;
    sp.profile = shankProfileNamed(V.str("profile", "D")).value_or(ShankProfile::D);
    sp.width = V.num("band_width", width);
    sp.thickness = V.num("band_thickness", thick);
    sp.topWidth = V.num("top_width", 0);
    sp.topThickness = V.num("top_thickness", 0);
    return sp;
}

// The test ring's frame: the finger along x, the band in the yz plane, its top up (+z).
// (Made when asked: a namespace-scope plane would be built from ON_3dVector's statics before they are set.)
ON_Plane ringPlane() { return ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1)); }

// A band open over `gap` radians centred on the direction `gapDir` (square to the axis through `c` along `axis`): the
// shank's section turned round the rest of the circle and its two ends capped flat (no Boolean: a cut ring shank does
// not always join again).
std::unique_ptr<ON_Brep> openBand(const ON_3dPoint& c, ON_3dVector axis, ON_3dVector gapDir, double rin, ShankProfile profile, double width,
                                  double thick, double gap, std::string& why)
{
    axis.Unitize();
    gapDir = gapDir - (gapDir * axis) * axis;
    gapDir.Unitize();
    const double half = 0.5 * gap;
    ON_Xform rot;
    rot.Rotation(half, axis, ON_3dPoint::Origin);
    const ON_3dVector u = rot * gapDir;
    auto sec = shankSection(profile, width, thick);
    if (!sec) return why = "the section cannot be made", nullptr;
    for (int i = 0; i < sec->CVCount(); ++i) {
        ON_4dPoint q;
        sec->GetCV(i, q);
        const double wt = sec->IsRational() ? q.w : 1;
        const ON_3dPoint p = c + (rin + q.x / wt) * u + (q.y / wt) * axis;
        sec->SetCV(i, ON_4dPoint(p.x * wt, p.y * wt, p.z * wt, wt));
    }
    // Card 66E-2: the section turned piece by piece (split at its corners) and the pieces joined: turned whole, its one
    // face folded at each corner, which read as doubled faces inside the solid (13 % of a wide cuff as a 0.03 mm wall).
    std::unique_ptr<ON_Brep> b;
    if (width > 10) {  // a wide band only: on a narrow one the pieces joined capped badly (an ear cuff got a stray face)
        std::vector<double> cuts;
        const ON_Interval d = sec->Domain();
        double t0 = d.Min(), t = 0;
        while (sec->GetNextDiscontinuity(ON::continuity::G1_continuous, t0, d.Max(), &t) && t < d.Max() - 1e-9) {
            cuts.push_back(t);
            t0 = t;
        }
        std::vector<std::unique_ptr<ON_Brep>> pieces;
        double from = d.Min();
        cuts.push_back(d.Max());
        for (double to : cuts) {
            if (to - from < 1e-9) continue;
            std::unique_ptr<ON_NurbsCurve> seg(sec->Duplicate());
            if (!seg->Trim(ON_Interval(from, to))) break;
            std::string w2;
            if (auto f = revolveCurve(*seg, ON_Line(c, c + axis), 2 * kPi - gap, 0.001, w2)) pieces.push_back(std::move(f));
            from = to;
        }
        std::vector<const ON_Brep*> ptrs;
        for (const auto& f : pieces) ptrs.push_back(f.get());
        if (pieces.size() == cuts.size() && pieces.size() > 1) {
            JoinBrepsResult j = joinBreps(ptrs, 0.001);
            if (j.breps.size() == 1) b = std::move(j.breps.front());
        }
    }
    if (!b) b = revolveCurve(*sec, ON_Line(c, c + axis), 2 * kPi - gap, 0.001, why);
    if (!b) return nullptr;
    CapResult cr = capPlanarHoles(*b, 0.001);
    if (!cr.brep || !cr.brep->IsSolid()) return why = "the band's ends could not be capped", nullptr;
    return std::move(cr.brep);
}

std::unique_ptr<ON_Brep> shankAt(double rin, const ShankSpec& sp, std::string& why)
{
    return ringShank(ON_Circle(ringPlane(), rin), sp, 1, nullptr, nullptr, why);
}

// A strand round the finger: x(phi) across, at radius r, phi measured from the top (0) towards +y.
std::unique_ptr<ON_Curve> strand(double r, double phi0, double phi1, const std::function<double(double)>& x, bool closed, int n = 96)
{
    std::vector<ON_3dPoint> pts;
    const int m = closed ? n : n + 1;
    for (int i = 0; i < m; ++i) {
        const double phi = phi0 + (phi1 - phi0) * i / n;
        pts.push_back(ON_3dPoint(x(phi), r * std::sin(phi), r * std::cos(phi)));
    }
    return curveThrough(pts, closed);
}

// Bending to the band: points of the head (made flat over the band's top, the face's x along +y) taken round the axis.
ON_3dPoint bendPoint(const ON_3dPoint& p, double R)
{
    const double th = p.y / R;
    return ON_3dPoint(p.x, p.z * std::sin(th), p.z * std::cos(th));
}
// The rigid move of a part whose middle is at y = yc: back to y 0, then turned round the axis.
ON_Xform bendRigid(double yc, double R)
{
    ON_Xform back = ON_Xform::TranslationTransformation(0, -yc, 0);
    ON_Xform turn;
    turn.Rotation(-yc / R, ON_3dVector::XAxis, ON_3dPoint::Origin);
    return turn * back;
}

bool flexibleRole(const std::string& r)
{
    return r == "plate" || r == "step" || r == "rim" || r == "inlay" || r == "wire" || r == "scroll" || r == "relief";
}

// The style's moves split: what goes under the type's (plates, steps), and the decoration over it.
void styleMoves(const std::string& style, Json& under, Json& over, std::string& name, std::vector<std::string>& skipped)
{
    under = Json::array(), over = Json::array();
    Json st;
    std::string why;
    if (!styleLibrary().resolve(style, st, why)) return;  // card 66G: the whole style library
    name = dn::style::text(st, "about", "name", style);
    const Json* bl = dn::style::layerOf(st, "build");
    const Json* ops = bl ? bl->get("moves") : nullptr;
    if (!ops || !ops->isArray()) return;
    static const std::set<std::string> base = {"plate", "steps"};
    static const std::set<std::string> structural = {"centre", "halo", "side_stones", "band_stones", "cluster", "table", "hoop", "drop"};
    for (const Json& op : ops->items) {
        const std::string mv = op.str("move");
        if (base.count(mv)) under.push(op);
        else if (structural.count(mv)) skipped.push_back(mv);
        else over.push(op);
    }
}

}  // namespace

bool build(const Params& p, Built& out, std::string& why, const std::atomic<bool>* cancel)
{
    out = Built();
    const Json* T = typeOf(p.type);
    if (!T) {
        why = "no jewelry type \"" + p.type + "\" (JewelryPiece List names them)";
        return false;
    }
    const std::string id = T->str("id");
    B b;
    b.out = &out;
    b.notes = &out.piece.notes;
    b.family = T->str("family", "ring");
    out.family = b.family;
    out.typeName = typeAbout(id).str("name", id);
    out.params.type = id;
    out.params.style = p.style;
    // The values: the type's, then the asked ones.
    if (const Json* tp = T->get("params"))
        for (const auto& [k, v] : tp->fields) b.V.v.set(k, v);
    for (const auto& [k, v] : p.values) {
        char* end = nullptr;
        const double d = std::strtod(v.c_str(), &end);
        b.V.v.set(k, end && end != v.c_str() && *end == '\0' ? Json::number(d) : Json::string(v));
    }
    if (b.V.has("inner") && p.values.count("ring_size") && !p.values.count("inner") && b.family == "ring") b.V.v.set("inner", Json::number(0));
    if (p.values.count("inner") && b.family == "ring") b.V.v.set("ring_size", Json::string(""));
    for (const auto& [k, v] : b.V.v.fields) out.params.values[k] = v.isNumber() ? fmt(v.n, 4) : v.s;
    out.piece.piece = b.family == "ring" ? "ring" : b.family == "earrings" ? "earrings" : b.family == "bracelet" ? "bangle" : "pendant";
    out.piece.entry = id;
    out.piece.metal = b.V.str("metal", "18KY");
    if (!findDensity(metalDensities(), out.piece.metal)) {
        why = "no metal \"" + out.piece.metal + "\" (18KY, 18KW, 18KR, 14KY, Pt950, Ag925 ... as MetalWeight names them)";
        return false;
    }
    // The style.
    Json under = Json::array(), over = Json::array();
    std::string styleName;
    if (!p.style.empty()) {
        Json st;
        if (!styleLibrary().resolve(p.style, st, why)) return false;  // card 66G: the whole style library
        if (dn::style::text(st, "about", "kind") != "style") {
            why = p.style + " is a type, not a style (Style= takes art-deco, filigree ...; Type= the kind of piece)";
            return false;
        }
        out.params.style = st.str("id", p.style);
        out.piece.fabrication = fabricationOf(st);  // card 66G: a hand-made style's parts as drawn, checked for hand work
        std::vector<std::string> skipped;
        styleMoves(out.params.style, under, over, styleName, skipped);
        if (!skipped.empty()) {
            std::string s;
            for (const auto& x : skipped) s += (s.empty() ? "" : ", ") + x;
            b.note("style " + out.params.style + ": its " + s + " left to the type's own stones");
        }
    }

    // ---- where the head goes
    std::string sizeWhy;
    double inner = 0;
    if (b.family == "ring" || b.family == "bracelet" || b.family == "collar") {
        inner = innerDiameterOf(b.V, b.family, out.sizeText, sizeWhy);
        if (!sizeWhy.empty()) return why = sizeWhy, false;
        if (!(inner > 0)) inner = b.family == "ring" ? 17.35 : b.family == "bracelet" ? 60 : 128;
        out.innerDiameter = inner;
        if (out.sizeText.empty()) out.sizeText = fmt(inner, 2) + " mm inside";
    }
    const double rin = 0.5 * inner;

    // The head's panel and the units.
    Panel panel;
    panel.seed = id + (p.style.empty() ? "" : "+" + p.style);
    bool bend = false;      // a style's plate on a band: bent to it
    double bandTop = 0;     // the band's outer radius under the head
    const int units = b.family == "earrings" && id != "ear-cuff" ? 2 : 1;

    // The base (band, frame) first: shank kinds.
    const Json* parts = T->get("parts");
    if (!parts || !parts->isArray()) return why = "type " + id + " has no parts", false;
    auto kindOf = [](const Json& part) { return part.str("kind", "move"); };

    for (int u = 0; u < units; ++u) {
        b.unit = u;
        // ---- frames
        if (b.family == "ring" || (b.family == "bracelet")) {
            panel.piece = b.family == "ring" ? "ring" : "bangle";
            panel.face = ON_Plane(ON_3dPoint(0, 0, rin + 1.7), ON_3dVector::YAxis, -ON_3dVector::XAxis);
            panel.a = b.family == "ring" ? 7 : 12, panel.b = b.family == "ring" ? 5 : 7.5;
        } else if (b.family == "brooch") {
            panel.piece = "pendant";
            panel.face = ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::YAxis);
            panel.a = b.V.num("length", 19), panel.b = b.V.num("width", 13);
        } else if (b.family == "pendant") {
            panel.piece = "pendant";
            panel.face = ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, -ON_3dVector::XAxis);
            panel.a = b.V.num("height", 10), panel.b = b.V.num("width", 7.5);
        } else if (b.family == "earrings") {
            panel.piece = "earrings";
            const double off = units == 2 ? (u == 0 ? -9.0 : 9.0) : 0;
            panel.face = ON_Plane(ON_3dPoint(off, 0, 0), ON_3dVector::YAxis, -ON_3dVector::XAxis);
            panel.a = 6, panel.b = 6;
        } else {  // collar: the head is its ends
            panel.piece = "pendant";
        }
        panel.unit = u;

        // ---- the parts in order
        size_t skipTo = 0;
        for (size_t pi = 0; pi < parts->items.size(); ++pi) {
            if (pi < skipTo) continue;
            const Json& part = parts->items[pi];
            if (cancel && cancel->load()) return why = "cancelled", false;
            b.part = part.str("part", "part");
            const std::string kind = kindOf(part);
            const size_t before = out.piece.parts.size();
            if (kind == "shank") {
                const bool ring = b.family == "ring";
                ShankSpec sp = shankSpecOf(b.V, ring ? 2.2 : 6, ring ? 1.6 : 2.4);
                std::string w2;
                auto sh = shankAt(rin, sp, w2);
                if (!sh) return why = "the band could not be made: " + w2, false;
                b.add(std::move(sh), ring ? "shank" : "band");
                const double topT = sp.topThickness > 0 ? sp.topThickness : sp.thickness;
                bandTop = rin + topT;
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(-0.5 * sp.width, 0, 0), ON_3dPoint(0.5 * sp.width, 0, 0));
                out.piece.innerRadius = rin;
                panel.face.origin = ON_3dPoint(0, 0, bandTop);
                panel.face.UpdateEquation();
                panel.bandRadius = bandTop;
            } else if (kind == "split_shank") {
                const double wire = b.V.num("wire", 1.6), r = 0.5 * wire, rc = rin + r;
                const double split = b.V.num("split", 2.1), at = b.V.num("split_angle", 2.0);
                // The lower strand round the whole finger, parting to one side over the top; the other strand only over the top.
                auto x = [&](double phi, double side) { return side * split * smoothstep(at, 0.45, std::fabs(phi)); };
                auto c1 = strand(rc, -kPi, kPi, [&](double phi) { return x(phi, 1); }, true, 120);
                auto c2 = strand(rc, -at - 0.12, at + 0.12, [&](double phi) { return x(phi, -1); }, false, 80);
                if (c1) b.add(pipe(*c1, r), "shank");
                if (c2) b.add(pipe(*c2, r, PipeCap::Round), "shank");
                // A bridge under the head joining the strands (the basket stands on it).
                ON_Plane bp(ON_3dPoint(0, 0, rc), ON_3dVector::XAxis, ON_3dVector::YAxis);
                b.add(cylinder(ON_3dPoint(-split, 0, rc + 0.1), ON_3dVector::XAxis, 0.55 * r + 0.25, 2 * split), "shank");
                bandTop = rc + r;
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(-split - r, 0, 0), ON_3dPoint(split + r, 0, 0));
                out.piece.innerRadius = rin;
                panel.face.origin = ON_3dPoint(0, 0, rc + 0.3);
                panel.face.UpdateEquation();
                panel.bandRadius = 0;  // the basket stands on the bridge
            } else if (kind == "crossover") {
                const double wire = b.V.num("wire", 1.9), r = 0.5 * wire, rc = rin + r;
                const double beta = b.V.num("overlap", 0.34), d = b.V.num("offset", 1.25);
                // One strand from -beta (left of the top, at -d) round under the finger to 2 pi + beta (at +d).
                auto c = strand(rc, -beta, 2 * kPi + beta, [&](double phi) {
                    const double t = smoothstep(0.9, 2 * kPi - 0.9, phi);
                    return -d + 2 * d * t;
                }, false, 56);
                if (!c) return why = "the crossover's strand could not be made", false;
                b.add(pipe(*c, r, PipeCap::Round), "shank");
                bandTop = rc + r;
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(-d - r, 0, 0), ON_3dPoint(d + r, 0, 0));
                out.piece.innerRadius = rin;
                // Its ends, for end_stones.
                panel.a = beta, panel.b = d;
            } else if (kind == "end_stones") {
                // A stone on each end of the crossover's strand: on the diagonal, standing out radially.
                const double wire = b.V.num("wire", 1.9), r = 0.5 * wire, rc = rin + r;
                const double beta = panel.a, d = panel.b;
                const double w = b.V.num("end_stone", 4.2);
                GemSpec g = standardGem(gemCutNamed(b.V.str("cut", "Round")).value_or(GemCut::Round), w);
                for (int side : {-1, 1}) {
                    const double phi = side * beta;
                    const ON_3dVector radial(0, std::sin(phi), std::cos(phi));
                    const ON_3dVector tang(0, std::cos(phi), -std::sin(phi));
                    const double lift = r - 0.85 * gemCuletBottom(g) + 0.05;  // the culet just into the wire
                    ON_Plane fr(ON_3dPoint(side * d, 0, 0) + radial * (rc + lift), tang, ON_CrossProduct(radial, tang));
                    // ON_Plane(origin, x, y): normal x cross y = tang x (radial x tang) = radial.
                    b.addGem(g, fr);
                    const auto feet = clawsFor(b, g, fr, 4, 0.2 + r * 0.6);
                    // A short cup post into the wire's end.
                    b.add(cylinder(ON_3dPoint(side * d, 0, 0) + radial * (rc - 0.1 * r), radial, 0.3 * w, lift + gemCuletBottom(g) + 0.25), "head");
                    // Card 66E-2: the claws standing out beside the wire joined to it, each by a leg down into the wire's
                    // middle under the stone (they hung 0.5-0.8 mm off it).
                    legsTo(b, feet, ON_3dPoint(side * d, 0, 0) + radial * rc, 0.3);
                }
            } else if (kind == "tension") {
                ShankSpec sp = shankSpecOf(b.V, 3.6, 3.0);
                sp.profile = shankProfileNamed(b.V.str("profile", "Square")).value_or(ShankProfile::Square);
                const double w = b.V.num("centre", 5.2), grip = b.V.num("grip", 0.35);
                const double gap = std::max(1.0, w - 2 * grip);
                GemSpec g = standardGem(gemCutNamed(b.V.str("cut", "Round")).value_or(GemCut::Round), w);
                // Card 66E-2: the girdle high enough that the culet stays 0.1 mm out of the finger (it went 0.37 in).
                const double girdleR = rin + std::max(0.62 * sp.thickness, -gemCuletBottom(g) + 0.1);
                const ON_Plane gf(ON_3dPoint(0, 0, girdleR), ON_3dVector::YAxis, -ON_3dVector::XAxis);
                // The band open at the top (its ends `gap` apart where the girdle sits), then the stone's seat cut
                // into both ends (GemCutter's own solid).
                std::string w2;
                auto band = openBand(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis, rin, sp.profile, sp.width, sp.thickness,
                                     2 * std::asin(std::clamp(0.5 * gap / girdleR, 0.0, 0.9)), w2);
                if (!band) return why = "the band could not be made: " + w2, false;
                CutterSpec cs;
                cs.clearance = 0.02, cs.above = 0.2, cs.holeRatio = 0.3, cs.throughDepth = 0.4;
                if (auto seat = gemCutter(GemInfo{g, gf, 1}, cs)) {
                    BooleanResult r = booleanSolids(*band, *seat, BooleanOp::Difference, 0.001);
                    if (!r.breps.empty()) {
                        // The two ends may come back as one solid or two.
                        for (size_t i = 1; i < r.breps.size(); ++i) b.add(std::move(r.breps[i]), "shank");
                        band = std::move(r.breps.front());
                    } else
                        b.note("tension: the seats could not be cut (" + r.error + ")");
                }
                b.add(std::move(band), "shank");
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(-0.5 * sp.width, 0, 0), ON_3dPoint(0.5 * sp.width, 0, 0));
                out.piece.innerRadius = rin;
                bandTop = rin + sp.thickness;
                panel.face.origin = ON_3dPoint(0, 0, girdleR);
                panel.face.UpdateEquation();
            } else if (kind == "tension_stone") {
                const double w = b.V.num("centre", 5.2);
                GemSpec g = standardGem(gemCutNamed(b.V.str("cut", "Round")).value_or(GemCut::Round), w);
                b.addGem(g, panel.face);
            } else if (kind == "cuff" || (kind == "shank" && b.family == "bracelet")) {
                // An oval band (a circle squashed top to bottom), open at the back (the bottom).
                ShankSpec sp = shankSpecOf(b.V, 5, 2.4);
                std::string w2;
                const double gap = b.V.num("gap", 0);
                std::unique_ptr<ON_Brep> sh =
                    gap > 0 ? openBand(ON_3dPoint::Origin, ON_3dVector::XAxis, -ON_3dVector::ZAxis, rin, sp.profile, sp.width, sp.thickness,
                                       2 * std::asin(std::clamp(0.5 * gap / (rin + 0.5 * sp.thickness), 0.0, 0.9)), w2)
                            : shankAt(rin, sp, w2);
                if (!sh) return why = "the cuff could not be made: " + w2, false;
                const double oval = b.V.num("oval", 1.0);
                if (std::fabs(oval - 1) > 1e-6) sh->Transform(ON_Xform::DiagonalTransformation(1, 1, oval));
                b.add(std::move(sh), "band");
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(-0.5 * sp.width, 0, 0), ON_3dPoint(0.5 * sp.width, 0, 0));
                out.piece.innerRadius = rin;
                bandTop = (rin + sp.thickness) * oval;
                panel.face.origin = ON_3dPoint(0, 0, bandTop);
                panel.face.UpdateEquation();
                panel.bandRadius = bandTop;
            } else if (kind == "cuff_ends") {
                const double gap = b.V.num("gap", 26), oval = b.V.num("oval", 1.0);
                const double t = b.V.num("band_thickness", 2.4), w = b.V.num("band_width", 5);
                const double rm = rin + 0.5 * t;
                const double s = std::clamp(0.5 * gap / rm, -1.0, 1.0);
                const double phi = std::asin(s);
                const double ball = 0.56 * std::max(w, t) + 0.4;
                for (int side : {-1, 1}) {
                    const ON_3dPoint c(0, side * (rm * std::sin(phi) + 0.45 * ball), -oval * rm * std::cos(phi));
                    b.add(sphere(c, ball), "end");
                }
            } else if (kind == "tennis") {
                const double L = b.V.num("length", 178), s = b.V.num("accent", 3.0);
                const double pitch = s + 0.6 + 0.25, R = L / (2 * kPi);
                const int n = std::max(8, int(std::floor(L / pitch)));
                GemSpec g = standardGem(GemCut::Round, s);
                g.material = b.V.str("stone", "Diamond");
                const double claspHalf = 3.6 / R;  // the clasp's half angle
                b.part = "links";
                for (int i = 0; i < n; ++i) {
                    const double th = kPi + 2 * kPi * (i + 0.5) / n;  // from the bottom, round
                    double rel = std::remainder(th - kPi, 2 * kPi);
                    if (std::fabs(rel) < claspHalf) continue;
                    const ON_3dVector radial(0, std::sin(th), std::cos(th));
                    const ON_3dVector tang(0, std::cos(th), -std::sin(th));
                    const ON_Plane lf(ON_3dPoint(0, 0, 0) + radial * R, tang, ON_CrossProduct(radial, tang));
                    // The link: a square collar the stone's girdle rests on, its claws at the corners.
                    const double o = 0.5 * s + 0.3, in = 0.5 * s - 0.25;
                    auto outer = box(lf, -o, o, -o, o, -1.5, 0.05);
                    auto hole = box(lf, -in, in, -in, in, -2, 0.5);
                    if (outer && hole) {
                        BooleanResult r = booleanSolids(*outer, *hole, BooleanOp::Difference, 0.001);
                        if (!r.breps.empty()) b.add(std::move(r.breps.front()), "link");
                        else b.add(std::move(outer), "link");
                    }
                    ON_Plane gfr = lf;
                    gfr.origin = lf.PointAt(0, 0, 0.18);
                    gfr.UpdateEquation();
                    b.addGem(g, gfr);
                    clawsFor(b, g, gfr, 4, 0);  // card 66E-2: 0.6, not 0.5 (a 3 mm stone)
                }
                b.part = "clasp";
                const ON_3dVector radial(0, 0, -1), tang(0, -1, 0);
                const ON_Plane cf(radial * R, tang, ON_CrossProduct(radial, tang));
                b.add(box(cf, -3.5, 3.5, -2.3, 2.3, -1.6, 1.2), "clasp");
                b.add(box(cf, 3.5, 4.3, -1.0, 1.0, -0.6, 0.9), "clasp");  // the thumb piece
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(-0.5 * s - 0.3, 0, 0), ON_3dPoint(0.5 * s + 0.3, 0, 0));
                out.piece.innerRadius = R - 1.5;
                out.innerDiameter = 2 * out.piece.innerRadius;
                out.sizeText = fmt(L, 0) + " mm long (" + fmt(out.innerDiameter, 1) + " mm across inside)";
            } else if (kind == "clasp") {
                // Made with the tennis links.
            } else if (kind == "collar") {
                const double wire = b.V.num("wire", 3.2), r = 0.5 * wire, oval = b.V.num("oval", 0.9);
                const double rp = rin + r, gap = b.V.num("gap", 36);
                const double half = std::asin(std::clamp(0.5 * gap / rp, 0.0, 0.9));
                // Lying in the xy plane, open at the front (-y).
                std::vector<ON_3dPoint> pts;
                const int n = 40;
                for (int i = 0; i <= n; ++i) {
                    const double t = -0.5 * kPi + half + (2 * kPi - 2 * half) * i / n;
                    pts.push_back(ON_3dPoint(rp * std::cos(t), oval * rp * std::sin(t), 0));
                }
                auto c = curveThrough(pts, false);
                if (!c) return why = "the collar's wire could not be made", false;
                b.add(pipe(*c, r, PipeCap::Flat), "band");
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(0, 0, -r), ON_3dPoint(0, 0, r));
                out.piece.innerRadius = rin;
                // The ends, for collar_ends: their points and directions.
                const ON_3dPoint e0 = c->PointAtStart(), e1 = c->PointAtEnd();
                ON_3dVector t0 = -c->TangentAt(c->Domain()[0]), t1 = c->TangentAt(c->Domain()[1]);
                panel.face = ON_Plane(e0, t0);
                panel.a = e1.x, panel.b = e1.y;
                panel.outline = std::to_string(t1.x) + "," + std::to_string(t1.y);
            } else if (kind == "collar_ends") {
                const double w = b.V.num("end_stone", 6.0), r = 0.5 * b.V.num("wire", 3.2);
                GemSpec g = standardGem(GemCut::Round, w);
                const ON_3dPoint e0 = panel.face.origin, e1(panel.a, panel.b, 0);
                ON_3dVector t0 = panel.face.zaxis, t1;
                std::sscanf(panel.outline.c_str(), "%lf,%lf", &t1.x, &t1.y);
                t1.z = 0;
                for (int k = 0; k < 2; ++k) {
                    const ON_3dPoint e = k ? e1 : e0;
                    ON_3dVector t = k ? t1 : t0;
                    t.Unitize();
                    BezelSettings bs;
                    bs.thickness = 0.55;
                    bs.height = w * (g.pavilion + 0.08);
                    const double lift = -bezelBottom(g, bs) + 0.1;
                    ON_Plane fr(e + t * (lift - 0.4 * r), t);
                    b.addGem(g, fr);
                    if (auto bz = bezelSolid(GemInfo{g, fr, 1}, bs)) b.add(std::move(bz), "bezel");
                    // A plate closing the cup's back onto the wire.
                    b.add(cylinder(e - t * (0.4 * r), t, 0.5 * w + 0.3, lift - bs.height * 0.0 + bezelBottom(g, bs) + 0.5 * r + 0.15), "head");
                }
            } else if (kind == "move") {
                // This and the move parts right after it run as one chain (a halo needs the centre the move before set),
                // the style's plates under the first of them; each part made is named by the move that made it.
                Json chain = Json::array();
                std::vector<std::string> names;
                for (const Json& op : under.items) {
                    chain.push(op);
                    names.push_back("style base");
                    if (u == 0) out.moves.push_back(op.str("move") + " (" + styleName + ")");
                }
                if (!under.items.empty()) bend = panel.bandRadius > 0;
                under = Json::array();
                size_t k = pi;
                for (; k < parts->items.size() && kindOf(parts->items[k]) == "move"; ++k) {
                    const Json* mv = parts->items[k].get("move");
                    if (!mv) continue;
                    chain.push(substitute(*mv, b.V));
                    names.push_back(parts->items[k].str("part", "part"));
                    if (u == 0) out.moves.push_back(mv->str("move"));
                }
                skipTo = k;
                PanelState ps;
                size_t from = before;
                runMoves(chain, panel, out.piece, &ps, cancel, [&](size_t i) {
                    b.part = i < names.size() ? names[i] : std::string("part");
                    b.tagSince(from);
                    from = out.piece.parts.size();
                });
                b.failed += ps.failed;
            } else if (kind == "gallery") {
                // A round wall under a wide head, from inside the band up to the head's underside, so its outer stones
                // stand on metal and not on air where the band falls away beneath them.
                double reach = 0, under = 1e300;
                for (const Part& q : out.piece.parts) {
                    if (q.unit != u || !q.geometry || q.role == "shank" || q.role == "band" || q.role == "gem") continue;
                    const ON_BoundingBox bb = q.geometry->BoundingBox();
                    for (int k = 0; k < 8; ++k) {
                        double s = 0, t = 0;
                        panel.face.ClosestPointTo(bb.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1), &s, &t);
                        reach = std::max(reach, std::hypot(s, t));
                    }
                    under = std::min(under, panel.face.plane_equation.ValueAt(bb.m_min));
                }
                if (reach > 1 && under < 1e299) {
                    const double ro = part.num("share", 0.8) * reach, wall = 0.6;
                    const double R = panel.bandRadius > 0 ? panel.bandRadius : 0;
                    const double z0 = R > 0 ? std::sqrt(std::max(0.0, R * R - ro * ro)) - R - 0.5 : -0.5;
                    const double z1 = under + 0.35;
                    if (z1 - z0 > 0.3) {
                        const ON_Plane base(panel.face.PointAt(0, 0, z0), panel.face.zaxis);
                        ON_Cylinder co(ON_Circle(base, ro), z1 - z0), ci(ON_Circle(base, ro - wall), z1 - z0);
                        std::unique_ptr<ON_Brep> outer(ON_BrepCylinder(co, true, true)), inner(ON_BrepCylinder(ci, true, true));
                        if (outer && inner) {
                            BooleanResult r = booleanSolids(*outer, *inner, BooleanOp::Difference, 0.001);
                            b.add(r.breps.empty() ? std::move(outer) : std::move(r.breps.front()), "rim");
                        }
                    }
                }
            } else if (kind == "bail") {
                // A jump ring through the top of the head, and a bail standing across it (its hole along x: the chain
                // runs left to right).
                const ON_3dPoint o = panel.face.origin;
                double topY = -1e300, zlo = 1e300, zhi = -1e300;
                for (size_t i = 0; i < out.piece.parts.size(); ++i) {
                    const Part& q = out.piece.parts[i];
                    if (q.unit != u || !q.geometry) continue;
                    const ON_BoundingBox bb = q.geometry->BoundingBox();
                    if (bb.m_min.x - o.x <= 1.0 && bb.m_max.x - o.x >= -1.0) topY = std::max(topY, bb.m_max.y);
                    zlo = std::min(zlo, bb.m_min.z), zhi = std::max(zhi, bb.m_max.z);
                }
                if (topY < -1e299) topY = 0, zlo = -1, zhi = 1;
                const double chain = b.V.num("chain", 1.6);
                if (part.str("ring") == "edge") {
                    // A tag: a hole near its top edge and a jump ring through it.
                    // Card 66E-2: from the plate's real top on the middle line (its box reaches past a curved edge,
                    // which put the hole on the edge, a notch the ring hung in front of).
                    double realTop = topY, realZ = 0;
                    if (craft::metalTopAt(out.piece, u, o.x, realTop, realZ)) topY = realTop;
                    const double holeY = topY - 1.9;
                    for (size_t i = 0; i < out.piece.parts.size(); ++i) {
                        Part& q = out.piece.parts[i];
                        if (q.role != "plate") continue;
                        auto hole = cylinder(ON_3dPoint(o.x, holeY, zlo - 1), ON_3dVector::ZAxis, 0.85, zhi - zlo + 2);
                        const ON_Brep* pb = ON_Brep::Cast(q.geometry.get());
                        if (!pb || !hole) continue;
                        BooleanResult r = booleanSolids(*pb, *hole, BooleanOp::Difference, 0.001);
                        if (!r.breps.empty()) q.geometry = std::shared_ptr<const ON_Geometry>(r.breps.front().release());
                    }
                    const double zm = 0.5 * (zlo + zhi), R = 0.5 * (topY - holeY) + 0.5 * chain + 0.9;
                    // Card 66E-2: the ring hangs on the hole's top edge, as it does on a chain (it went through the
                    // middle of the hole touching nothing); cast on, or soldered there.
                    const double hang = 0.85 - 0.42 + 0.03;
                    ON_Plane jr(ON_3dPoint(o.x, holeY + hang + R, zm), ON_3dVector::YAxis, ON_3dVector::ZAxis);
                    b.add(torus(jr, R, 0.42), "bail");
                } else {
                    double zm = 0.5 * (std::max(zlo, -2.0) + std::min(zhi, 4.0));
                    // Card 66E-2: hung from metal - the highest metal on the middle line (a halo's rim, a basket's ring)
                    // and its height there, not the boxes' (the ring hung 0.4-0.6 mm in front of a halo's rim).
                    double metalTop = 0, metalZ = 0;
                    if (craft::metalTopAt(out.piece, u, o.x, metalTop, metalZ)) {
                        zm = metalZ;
                        // A stone on claws reaches past the metal at the top: a bar up from that metal gives the jump
                        // ring metal to hang on (it is never hung from the stone).
                        if (topY > metalTop + 0.2) {
                            ON_LineCurve bar(ON_3dPoint(o.x, metalTop - 0.4, zm), ON_3dPoint(o.x, topY + 0.1, zm));
                            b.add(pipe(bar, 0.4, PipeCap::Round), "bail");
                        }
                    } else if (topY > -1e299) {
                        const double zb = zlo + 0.55;
                        ON_LineCurve bar(ON_3dPoint(o.x, 0, zb), ON_3dPoint(o.x, topY + 0.1, zb));
                        b.add(pipe(bar, 0.4, PipeCap::Round), "bail");
                        zm = zb;
                    }
                    // The jump ring lies in the face (its hole along z), linking the head's top to the bail.
                    const double jr = 0.95, jw = 0.32;
                    ON_Plane jp(ON_3dPoint(o.x, topY + jr - 0.35, zm), ON_3dVector::XAxis, ON_3dVector::YAxis);
                    b.add(torus(jp, jr, jw), "bail");
                    // The bail stands across: its hole along x, big enough for the chain.
                    const double br = std::max(1.7, 0.5 * chain + 1.2), bw = 0.5;
                    ON_Plane bp(ON_3dPoint(o.x, topY + 2 * jr - 0.35 + br - 0.2, zm), ON_3dVector::YAxis, ON_3dVector::ZAxis);
                    b.add(torus(bp, br, bw), "bail");
                }
            } else if (kind == "post") {
                // A post behind the unit's head, and a butterfly back on it.
                const ON_3dPoint o = panel.face.origin;
                // Card 66E-2: the post goes into the metal on its own line (it stopped 0.15 mm short of a drop's
                // bezel, reaching only as far as the lowest box near it). Up the line x = o.x, y = 0 from behind: the
                // first metal met; an open bezel there (nothing on the line) gets a bar across its back to take it.
                double zback = 1e300, hostLow = 1e300;
                const Part* host = nullptr;
                for (const Part& q : out.piece.parts) {
                    if (q.unit != u || !q.geometry || q.role == "gem") continue;
                    const ON_BoundingBox bb = q.geometry->BoundingBox();
                    if (bb.m_min.x > o.x || bb.m_max.x < o.x || bb.m_min.y > 0 || bb.m_max.y < 0) continue;
                    if (bb.m_min.z < hostLow) hostLow = bb.m_min.z, host = &q;
                    const dn::production::SolidMesh m = dn::production::SolidMesh::of(*q.geometry, 1);
                    const auto hits = m.crossings(ON_3dPoint(o.x, 0, bb.m_min.z - 1), ON_3dVector::ZAxis);
                    if (!hits.empty()) zback = std::min(zback, bb.m_min.z - 1 + hits.front().t);
                }
                if (zback > 1e299 && host) {
                    // A V under the stone from one side of the bezel to the other, its point under the culet.
                    const ON_BoundingBox hb = host->geometry->BoundingBox();
                    double culet = hb.m_min.z;
                    for (const Part& q : out.piece.parts)
                        if (q.unit == u && q.geometry && q.role == "gem") {
                            const ON_BoundingBox gb = q.geometry->BoundingBox();
                            if (gb.m_min.x <= o.x && gb.m_max.x >= o.x && gb.m_min.y <= 0 && gb.m_max.y >= 0) culet = std::min(culet, gb.m_min.z);
                        }
                    const double zw = hb.m_min.z + 0.35;
                    zback = std::min(zw, culet - 0.5);
                    for (double side : {hb.m_min.x + 0.15, hb.m_max.x - 0.15}) {
                        ON_LineCurve leg(ON_3dPoint(side, 0, zw), ON_3dPoint(o.x, 0, zback));
                        b.add(pipe(leg, 0.4, PipeCap::Round), "post");
                    }
                }
                if (zback > 1e299) zback = -0.5;
                b.add(cylinder(ON_3dPoint(o.x, 0, zback + 0.3), -ON_3dVector::ZAxis, 0.4, 10.5), "post");
                const double zb = zback - 6.5;
                b.add(cylinder(ON_3dPoint(o.x, 0, zb), -ON_3dVector::ZAxis, 2.9, 0.65), "back");  // card 66E-2: 0.65 (0.6 to cast)
                b.add(cylinder(ON_3dPoint(o.x, 0, zb + 1.4), -ON_3dVector::ZAxis, 0.85, 1.4), "back");
                // The butterfly's two curls (rolled ends gripping the post).
                for (int s : {-1, 1}) {
                    ON_Plane cp(ON_3dPoint(o.x + s * 0.9, 0, zb + 0.75), ON_3dVector::YAxis, ON_3dVector::ZAxis);
                    b.add(torus(cp, 0.75, 0.3), "back");  // card 66E-2: a 0.6 wire (0.44 was under casting)
                }
            } else if (kind == "ear_cuff") {
                ShankSpec sp;
                sp.profile = ShankProfile::Flat;
                sp.width = b.V.num("band_width", 3.2), sp.thickness = b.V.num("band_thickness", 1.1);
                const double d = b.V.num("diameter", 13), gap = b.V.num("gap", 3.0);
                // In the face: its circle's normal out of the face, its gap at the left (where the ear's rim goes in).
                std::string w2;
                auto sh = openBand(ON_3dPoint::Origin, ON_3dVector::ZAxis, -ON_3dVector::XAxis, 0.5 * d, sp.profile, sp.width, sp.thickness,
                                   2 * std::asin(std::clamp(0.5 * gap / (0.5 * d + 0.5 * sp.thickness), 0.0, 0.9)), w2);
                if (!sh) return why = "the cuff could not be made: " + w2, false;
                b.add(std::move(sh), "band");
                // Rounded ends.
                const double rm = 0.5 * d + 0.5 * sp.thickness, a = std::asin(std::clamp(0.5 * gap / rm, 0.0, 1.0));
                for (int s : {-1, 1}) b.add(cylinder(ON_3dPoint(-rm * std::cos(a), s * rm * std::sin(a), -0.5 * sp.width), ON_3dVector::ZAxis, 0.5 * sp.thickness + 0.05, sp.width), "band");
                out.piece.hasBand = true;
                out.piece.axis = ON_Line(ON_3dPoint(0, 0, -0.5 * sp.width), ON_3dPoint(0, 0, 0.5 * sp.width));
                out.piece.innerRadius = 0.5 * d;
                out.innerDiameter = d;
                out.sizeText = fmt(d, 1) + " mm inside";
                panel.face = ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, -ON_3dVector::XAxis);
                panel.a = panel.b = 0.5 * d + sp.thickness;
            } else if (kind == "cuff_stones") {
                // Small stones along the cuff's outer face, over the right-hand third, shared beads between.
                const double d = b.V.num("diameter", 13), t = b.V.num("band_thickness", 1.1), s = b.V.num("accent", 1.5);
                const double R = 0.5 * d + t, gap = 0.15;
                const int n = std::max(3, int(std::floor((0.7 * kPi * R) / (s + gap))));
                GemSpec g = standardGem(GemCut::Round, s);
                for (int i = 0; i < n; ++i) {
                    const double th = -0.35 * kPi + 0.7 * kPi * (i + 0.5) / n;
                    const ON_3dVector radial(std::cos(th), std::sin(th), 0), tang(-std::sin(th), std::cos(th), 0);
                    ON_Plane fr(radial * (R + 0.1 * s), tang, ON_3dVector::ZAxis);
                    b.addGem(g, fr);
                    const double tb = th + 0.5 * 0.7 * kPi / n;
                    const ON_3dVector rb(std::cos(tb), std::sin(tb), 0);
                    // Card 66E-2: the shared beads closer in and fuller, so each reaches past both girdles.
                    for (int e : {-1, 1}) b.add(sphere(rb * (R + 0.08) + ON_3dVector(0, 0, e * 0.3 * s), 0.2 * s + 0.06), "prong");
                }
            } else if (kind == "enhancer") {
                // The U: a front strip down the face, an arc over the top into a back wire, a hinge at the bottom.
                const double h = b.V.num("height", 16), w = b.V.num("width", 4.2), depth = 3.4, t = 1.1, rw = 0.6;
                const double yTop = 0.5 * h - 2, yBot = -0.5 * h;
                b.add(box(ON_Plane::World_xy, -0.5 * w, 0.5 * w, yBot, yTop, 0, t), "frame");
                // The arc over the top (a round wire), from the strip's top back to the back wire.
                std::vector<ON_3dPoint> arc;
                for (int i = 0; i <= 24; ++i) {
                    const double a = kPi * i / 24;
                    arc.push_back(ON_3dPoint(0, yTop + 0.5 * (depth + t) * std::sin(a), 0.5 * t + (0.5 * (depth + t)) * (std::cos(a)) - 0.5 * (depth + t) + 0.5 * t));
                }
                // arc: from z = t/2 at the front down to z = -depth at the back.
                for (auto& q : arc) q.z = 0.5 * t - (0.5 * t + depth) * 0.5 * (1 - std::cos(kPi * (&q - &arc[0]) / 24.0));
                if (auto c = curveThrough(arc, false)) b.add(pipe(*c, 0.5 * t + 0.35, PipeCap::Round), "frame");
                ON_LineCurve back(ON_3dPoint(0, yTop, -depth), ON_3dPoint(0, yBot + 1.4, -depth));
                b.add(pipe(back, rw, PipeCap::Round), "frame");
                // The hinge: a barrel across the bottom joining strip and wire.
                b.add(cylinder(ON_3dPoint(-0.5 * w + 0.3, yBot + 0.7, -0.5 * depth), ON_3dVector::XAxis, 0.75, w - 0.6), "hinge");
                ON_LineCurve leg(ON_3dPoint(0, yBot + 1.4, -depth), ON_3dPoint(0, yBot + 0.7, -0.5 * depth));
                b.add(pipe(leg, rw, PipeCap::Round), "hinge");
                panel.face = ON_Plane(ON_3dPoint(0, 0, t), ON_3dVector::YAxis, -ON_3dVector::XAxis);
                panel.a = 0.5 * h, panel.b = 0.5 * w;
            } else if (kind == "enhancer_stones") {
                const int n = int(b.V.num("count", 5));
                const double big = b.V.num("accent", 2.4), small = 0.68 * big, h = b.V.num("height", 16);
                double y = 0.5 * h - 2 - 0.6;
                const double t = 1.1;
                for (int i = 0; i < n; ++i) {
                    const double s = big + (small - big) * (n > 1 ? double(i) / (n - 1) : 0);
                    y -= 0.5 * s;
                    GemSpec g = standardGem(GemCut::Round, s);
                    ON_Plane fr(ON_3dPoint(0, y, t + 0.22 * s), ON_3dVector::XAxis, ON_3dVector::YAxis);
                    b.addGem(g, fr);
                    for (int e : {-1, 1}) b.add(sphere(ON_3dPoint(e * (0.5 * s + 0.12), y, t + 0.15), 0.2 * s + 0.08), "prong");
                    y -= 0.5 * s + 0.28;
                }
            } else if (kind == "enhancer_loop") {
                const double h = b.V.num("height", 16), depth = 3.4;
                ON_Plane lp(ON_3dPoint(0, -0.5 * h - 1.0, -0.5 * depth), ON_3dVector::XAxis, ON_3dVector::YAxis);
                b.add(torus(lp, 1.25, 0.38), "loop");
            } else if (kind == "pin") {
                // Behind the plate a third of the way down: a hinge block, the stem, a C catch.
                double zb = 1e300, xmin = 1e300, xmax = -1e300;
                for (const Part& q : out.piece.parts)
                    if (q.geometry && q.role != "gem") {  // card 66E-2: on the metal's back, not under a stone's culet
                        const ON_BoundingBox bb = q.geometry->BoundingBox();
                        zb = std::min(zb, bb.m_min.z);
                        xmin = std::min(xmin, bb.m_min.x), xmax = std::max(xmax, bb.m_max.x);
                    }
                if (zb > 1e299) zb = -1;
                const double y = 0.33 * panel.b, half = 0.34 * (xmax - xmin);
                b.add(box(ON_Plane::World_xy, -half - 1.6, -half + 1.6, y - 1.3, y + 1.3, zb - 2.2, zb + 0.05), "hinge");
                b.add(cylinder(ON_3dPoint(-half - 1.4, y, zb - 1.4), ON_3dVector::XAxis, 0.62, 2.8), "hinge");
                ON_LineCurve stem(ON_3dPoint(-half, y, zb - 1.4), ON_3dPoint(half + 2.4, y - 0.2, zb - 1.75));
                b.add(pipe(stem, 0.5, PipeCap::Round), "pin");  // card 66E-2: 1.0 across (a pin casts from 0.8)
                b.add(box(ON_Plane::World_xy, half - 0.9, half + 0.9, y - 1.6, y + 1.0, zb - 1.0, zb + 0.05), "pin");
                ON_Plane cp(ON_3dPoint(half, y - 0.3, zb - 1.7), ON_3dVector::YAxis, ON_3dVector::ZAxis);
                b.add(torus(cp, 0.95, 0.43), "pin");  // card 66E-2: the catch 0.86 across (a pin casts from 0.8)
            } else {
                b.note("part " + b.part + ": no kind \"" + kind + "\" (skipped)");
            }
            b.tagSince(before);
        }
        Unit un;
        un.face = panel.face;
        double reach = 1;
        for (const Part& q : out.piece.parts)
            if (q.unit == u && q.geometry && (b.family != "ring" || q.role != "shank")) {
                const ON_BoundingBox bb = q.geometry->BoundingBox();
                for (int k = 0; k < 8; ++k) {
                    ON_3dPoint c = bb.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1);
                    double s, t;
                    un.face.ClosestPointTo(c, &s, &t);
                    reach = std::max(reach, std::min(std::hypot(s, t), b.family == "ring" ? 9.0 : 1e9));
                }
            }
        un.radius = b.family == "bracelet" || b.family == "collar" ? std::max(reach, 8.0) : reach;
        if (b.family == "ring" && id != "eternity" && id != "eternity-half" && id != "plain-band") un.radius = std::min(reach, 7.5);
        out.piece.units.push_back(un);
    }
    // The style's decoration over the head.
    if (!over.items.empty()) {
        const size_t before = out.piece.parts.size();
        b.part = "decoration";
        b.unit = 0;
        PanelState ps;
        for (int u = 0; u < units; ++u) {
            Panel pu = panel;
            pu.unit = u;
            pu.face = out.piece.units[size_t(u)].face;
            runMoves(over, pu, out.piece, &ps, cancel);
        }
        b.tagSince(before);
        for (const Json& op : over.items) out.moves.push_back(op.str("move") + " (" + styleName + ")");
    }
    // A style's plates on a band: bent round it (gems, claws and beads moved whole, keeping their shape).
    if (bend && panel.bandRadius > 0) {
        const double R = panel.bandRadius;
        int bent = 0;
        for (size_t i = 0; i < out.piece.parts.size(); ++i) {
            Part& q = out.piece.parts[i];
            if (!q.geometry || q.role == "shank" || q.role == "band") continue;
            const ON_BoundingBox bb = q.geometry->BoundingBox();
            if (bb.m_max.z < R - 4) continue;  // below the head
            if (flexibleRole(q.role)) {
                Deformed d = deform(*q.geometry, [R](const ON_3dPoint& p) { return bendPoint(p, R); }, 0.01);
                if (d.geometry) {
                    q.geometry = std::shared_ptr<const ON_Geometry>(d.geometry.release());
                    ++bent;
                }
            } else {
                const double yc = 0.5 * (bb.m_min.y + bb.m_max.y);
                if (std::fabs(yc) < 1e-6) continue;
                std::unique_ptr<ON_Geometry> g(q.geometry->Duplicate());
                g->Transform(bendRigid(yc, R));
                q.geometry = std::shared_ptr<const ON_Geometry>(g.release());
            }
        }
        if (bent) b.note(std::to_string(bent) + " plate part(s) bent to the band");
    }
    // Card 66E-2: the seats of stones sunk in the metal (pave, channel, a centre on a plate) cut, one at a time.
    if (cancel && cancel->load()) return why = "cancelled", false;
    {
        const size_t before = out.piece.parts.size();
        // (Not the ear cuff: half its seats would not cut on its turned band, and those that did meshed into stray faces in
        // the pictures; its stones keep the "seat not cut" warning.)
        if (id != "ear-cuff") craft::cutSeats(out.piece, &out.piece.notes);
        craft::joinFloating(out.piece, 3.0, &out.piece.notes);
        out.partOf.resize(before, "piece");
        out.groupOf.resize(before, "Decoration");
        for (size_t i = before; i < out.piece.parts.size(); ++i) {
            out.partOf.push_back(out.piece.parts[i].role == "bridge" ? "bridge" : "band");
            out.groupOf.push_back(groupOfRole(out.piece.parts[i].role));
        }
    }
    if (b.failed > 0) out.piece.notes.push_back(std::to_string(b.failed) + " part(s) could not be made and were left out");
    out.partOf.resize(out.piece.parts.size(), "piece");
    out.groupOf.resize(out.piece.parts.size(), "Decoration");

    // The centre stone's words.
    {
        const GemInfo* big = nullptr;
        std::optional<GemInfo> best;
        for (const Part& q : out.piece.parts)
            if (q.role == "gem" && q.geometry)
                if (auto gi = gemOf(*q.geometry); gi && (!best || gi->spec.width * gi->spec.length > best->spec.width * best->spec.length)) best = gi;
        (void)big;
        if (best) {
            out.centre = best->spec.width;
            std::string cut = gemCutName(best->spec.cut);
            for (char& c : cut) c = char(std::tolower(static_cast<unsigned char>(c)));
            std::string mat = best->spec.material;
            for (char& c : mat) c = char(std::tolower(static_cast<unsigned char>(c)));
            out.centreText = fmt(best->spec.width, 2) + (gemCutIsSquare(best->spec.cut) || best->spec.cut == GemCut::Round ? "" : " x " + fmt(best->spec.length, 2)) +
                             " mm " + cut + " " + mat + ", " + fmt(gemCarats(best->spec), 2) + " ct";
        }
    }
    out.weight = weights(out.piece);
    out.fit = typeFit(out.piece, id);
    out.description = describe(out);
    if (checkHook()) {
        const std::string c = checkHook()(out);
        if (!c.empty()) out.piece.notes.push_back("check: " + c);
    }
    return true;
}

}  // namespace dn::jewelry::piece
