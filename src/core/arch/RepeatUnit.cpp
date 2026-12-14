// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C3: repeat_unit (RepeatUnit.h).
#include "core/arch/RepeatUnit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/Terrain.h"
#include "core/arch/ArchFit.h"

namespace dn::arch::repeat {

namespace {

constexpr double kPi = 3.14159265358979323846;
using Ring = bld::Ring;

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string num(double v)
{
    std::ostringstream o;
    o.precision(3);
    o << (std::fabs(v) < 1e-9 ? 0.0 : v);
    return o.str();
}

// A small seeded generator, the same numbers on every machine.
struct Rng {
    std::uint64_t s;
    explicit Rng(int seed) : s(0x9E3779B97F4A7C15ull ^ (std::uint64_t(std::uint32_t(seed)) * 0xBF58476D1CE4E5B9ull)) { next(); }
    double next()
    {
        std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return double(z >> 11) / double(1ull << 53);
    }
    double in(double lo, double hi) { return lo + (hi - lo) * next(); }
    double in(const Range& r) { return in(r.lo, r.hi); }
};

// Degrees clockwise from north: N 0, E 90; a number is degrees. -1 when it is neither.
double bearingOf(const std::string& w0)
{
    const std::string w = lower(w0);
    static const std::map<std::string, double> c = {{"n", 0},   {"nne", 22.5}, {"ne", 45},  {"ene", 67.5}, {"e", 90},  {"ese", 112.5}, {"se", 135}, {"sse", 157.5},
                                                    {"s", 180}, {"ssw", 202.5}, {"sw", 225}, {"wsw", 247.5}, {"w", 270}, {"wnw", 292.5}, {"nw", 315}, {"nnw", 337.5}};
    if (auto it = c.find(w); it != c.end()) return it->second;
    char* end = nullptr;
    const double v = std::strtod(w.c_str(), &end);
    if (end && end != w.c_str() && *end == 0 && std::isfinite(v)) return std::fmod(std::fmod(v, 360) + 360, 360);
    return -1;
}
ON_2dVector dirOf(double bearing) { return ON_2dVector(std::sin(bearing * kPi / 180), std::cos(bearing * kPi / 180)); }

ON_2dVector rot(const ON_2dVector& v, double deg)
{
    const double a = deg * kPi / 180, c = std::cos(a), s = std::sin(a);
    return ON_2dVector(c * v.x - s * v.y, s * v.x + c * v.y);
}
double dot(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.x + a.y * b.y; }
double cross(const ON_2dVector& a, const ON_2dVector& b) { return a.x * b.y - a.y * b.x; }
double len(const ON_2dVector& v) { return std::hypot(v.x, v.y); }
double angleOf(const ON_2dVector& v) { return std::atan2(v.y, v.x) * 180 / kPi; }
double wrap180(double a)
{
    a = std::fmod(a + 180, 360);
    if (a < 0) a += 360;
    return a - 180;
}

// The unit's own frame: its oriented box's middle, long axis u, across v (left of u), half lengths.
struct Frame {
    Pt c;
    ON_2dVector u{1, 0}, v{0, 1};
    double hu = 0, hv = 0;
};
Frame frameOf(const Ring& r)
{
    Frame f;
    const dn::urban::Obb o = dn::urban::orientedBox(r);
    f.c = o.c, f.u = o.u, f.hu = o.hu, f.hv = o.hv;
    if (!(len(f.u) > 0)) f.u = ON_2dVector(1, 0);
    // the long axis pointing east-ish (so "along the unit" reads the same whatever the box's points' order)
    if (f.u.x < -1e-9 || (std::fabs(f.u.x) <= 1e-9 && f.u.y < 0)) f.u = -f.u;
    f.v = ON_2dVector(-f.u.y, f.u.x);
    return f;
}

Pt mapPoint(const Frame& f, const Placed& p, const Pt& q)
{
    const ON_2dVector d = q - f.c;
    const double a = dot(d, f.u) * p.stretch, b = dot(d, f.v);
    const ON_2dVector uu = rot(f.u, p.turn), vv = rot(f.v, p.turn);
    return p.centre + uu * a + vv * b;
}

Ring ringAt(const Frame& f, const Ring& base, const Placed& p)
{
    Ring r;
    r.reserve(base.size());
    for (const Pt& q : base) r.push_back(mapPoint(f, p, q));
    return r;
}

bool segCross(const Pt& a, const Pt& b, const Pt& c, const Pt& d)
{
    const double d1 = cross(b - a, c - a), d2 = cross(b - a, d - a), d3 = cross(d - c, a - c), d4 = cross(d - c, b - c);
    const double e = 1e-12 * std::max({1.0, len(b - a) * len(d - c)});
    return ((d1 > e && d2 < -e) || (d1 < -e && d2 > e)) && ((d3 > e && d4 < -e) || (d3 < -e && d4 > e));
}

// Strictly inside (a point on the edge, within `tol`, is not).
bool strictlyIn(const Ring& r, const Pt& p, double tol) { return dn::urban::inRing(r, p) && dn::urban::distToRing(r, p) > tol; }

std::vector<Pt> hull(std::vector<Pt> pts)
{
    if (pts.size() < 3) return pts;
    std::sort(pts.begin(), pts.end(), [](const Pt& a, const Pt& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    std::vector<Pt> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 1] - h[k - 2], pts[i] - h[k - 2]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 1] - h[k - 2], pts[i] - h[k - 2]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k > 1 ? k - 1 : k);
    return h;
}

// ---- reading

bool rangeOf(const Json& v, Range& r, double lo, double hi, const std::string& key, std::string& why)
{
    double a = 0, b = 0;
    if (v.isNumber()) a = b = v.n;
    else if (v.isArray() && v.items.size() == 2 && v.items[0].isNumber() && v.items[1].isNumber()) a = v.items[0].n, b = v.items[1].n;
    else return why = key + ": a number or [least, most]", false;
    if (a > b) std::swap(a, b);
    if (!(a >= lo - 1e-9 && b <= hi + 1e-9)) return why = key + ": " + num(a) + (a == b ? "" : ".." + num(b)) + " is out of range (" + num(lo) + " to " + num(hi) + ")", false;
    r.lo = a, r.hi = b, r.set = true;
    return true;
}
bool numberOf(const Json& v, double& out, double lo, double hi, const std::string& key, std::string& why)
{
    if (!v.isNumber()) return why = key + ": a number from " + num(lo) + " to " + num(hi), false;
    if (v.n < lo - 1e-9 || v.n > hi + 1e-9) return why = key + ": " + num(v.n) + " is out of range (" + num(lo) + " to " + num(hi) + ")", false;
    out = v.n;
    return true;
}
bool wordOf(const Json& v, std::string& out, const std::vector<std::string>& allowed, const std::string& key, std::string& why)
{
    if (!v.isString()) return why = key + ": a word", false;
    const std::string w = lower(v.s);
    if (!allowed.empty() && std::find(allowed.begin(), allowed.end(), w) == allowed.end()) {
        std::string l;
        for (const auto& a : allowed) l += (l.empty() ? "" : ", ") + a;
        return why = key + ": \"" + v.s + "\" is not one of " + l, false;
    }
    out = w;
    return true;
}

}  // namespace

const std::vector<std::string>& arrangements()
{
    static const std::vector<std::string> a = {"step_down", "scatter", "groups", "line", "radial", "stagger_line"};
    return a;
}

bool fromJson(const Json& o, Spec& s, std::string& why)
{
    if (!o.isObject()) return why = "repeat: a group of fields {arrange, count, ...}", false;
    Spec t = s;
    for (const auto& [k0, v] : o.fields) {
        if (k0.empty() || k0[0] == '_') continue;
        const std::string k = lower(k0);
        bool ok = true;
        if (k == "arrange") {
            ok = wordOf(v, t.arrange, arrangements(), k, why);
            if (ok) t.on = true;
        } else if (k == "count") {
            Range r;
            ok = rangeOf(v, r, 1, 60, k, why);
            if (ok) {
                if (r.lo == r.hi) t.count = int(std::lround(r.lo)), t.countRange = {};
                else t.countRange = r, t.count = 0;
            }
        } else if (k == "drop") ok = rangeOf(v, t.drop, 0, 6, k, why);
        else if (k == "drop_max") ok = numberOf(v, t.drop.hi, 0, 6, k, why), t.drop.lo = std::min(t.drop.lo, t.drop.hi);
        else if (k == "jog") ok = rangeOf(v, t.jog, 0, 10, k, why);
        else if (k == "jog_max") ok = numberOf(v, t.jog.hi, 0, 10, k, why), t.jog.lo = std::min(t.jog.lo, t.jog.hi);
        else if (k == "turn_last") ok = numberOf(v, t.turnLast, -90, 90, k, why);
        else if (k == "gap") ok = numberOf(v, t.gap, 0, 60, k, why);
        else if (k == "toward") {
            if (!v.isString() && !v.isNumber()) ok = false, why = "toward: a compass word (N, SE ...) or degrees";
            else {
                const std::string w = v.isString() ? v.s : num(v.n);
                if (bearingOf(w) < 0) ok = false, why = "toward: \"" + w + "\" is no compass word (N, NE, E ... or degrees)";
                else t.toward = w;
            }
        } else if (k == "spacing") {
            ok = rangeOf(v, t.spacing, 1, 500, k, why);
        } else if (k == "spacing_max") {
            double hi = 0;
            ok = numberOf(v, hi, 1, 500, k, why);
            if (ok) t.spacing.hi = hi, t.spacing.lo = t.spacing.set ? std::min(t.spacing.lo, hi) : 0.6 * hi, t.spacing.set = true;
        } else if (k == "rotate") {
            if (v.isNumber()) {
                double a = 0;
                ok = numberOf(v, a, 0, 180, k, why);
                if (ok) t.rotate = {-std::fabs(a), std::fabs(a), true};
            } else {
                ok = rangeOf(v, t.rotate, -180, 180, k, why);
            }
        } else if (k == "plot") ok = numberOf(v, t.plot, 5, 2000, k, why);
        else if (k == "shape") ok = wordOf(v, t.shape, {"l", "u", "ring"}, k, why), t.shape = t.shape == "ring" ? t.shape : std::string(1, char(std::toupper(t.shape.empty() ? 'u' : t.shape[0])));
        else if (k == "per_group") {
            double n = 0;
            ok = numberOf(v, n, 2, 12, k, why);
            t.perGroup = int(std::lround(n));
        } else if (k == "turn") ok = rangeOf(v, t.turn, 0, 60, k, why);
        else if (k == "turn_max") ok = numberOf(v, t.turn.hi, 0, 60, k, why), t.turn.lo = std::min(t.turn.lo, t.turn.hi);
        else if (k == "group_gap") ok = numberOf(v, t.groupGap, 0, 200, k, why);
        else if (k == "path") {
            t.path.clear();
            if (!v.isArray() || v.items.size() < 2) ok = false, why = "path: a list of points [[x, y], ...] in metres from the unit's middle (two or more)";
            else
                for (const Json& p : v.items) {
                    if (!p.isArray() || p.items.size() < 2 || !p.items[0].isNumber() || !p.items[1].isNumber()) {
                        ok = false, why = "path: each point [x, y] in metres";
                        break;
                    }
                    t.path.push_back(Pt(p.items[0].n, p.items[1].n));
                }
        } else if (k == "radius") ok = numberOf(v, t.radius, -2000, 2000, k, why);
        else if (k == "stretch") ok = rangeOf(v, t.stretch, 0.3, 4, k, why);
        else if (k == "stretch_max") ok = numberOf(v, t.stretch.hi, 0.3, 4, k, why), t.stretch.lo = std::min(t.stretch.lo, t.stretch.hi);
        else if (k == "sweep") ok = numberOf(v, t.sweep, 20, 360, k, why);
        else if (k == "stagger") ok = numberOf(v, t.stagger, 0, 40, k, why);
        else if (k == "vary_height") ok = numberOf(v, t.varyHeight, 0, 0.6, k, why);
        else if (k == "vary_turn") ok = numberOf(v, t.varyTurn, 0, 60, k, why);
        else if (k == "clear") ok = numberOf(v, t.clear, 0, 60, k, why);
        else if (k == "follow") ok = wordOf(v, t.follow, {"none", "terrain", "slope"}, k, why);
        else if (k == "grade") ok = numberOf(v, t.grade, 0, 1.5, k, why);
        else if (k == "seed") {
            double n = 0;
            ok = numberOf(v, n, 0, 1e9, k, why);
            t.seed = int(std::lround(n));
        } else if (k == "link") ok = wordOf(v, t.link, {"none", "walkway"}, k, why);
        else if (k == "link_width") ok = numberOf(v, t.linkWidth, 1, 8, k, why);
        else if (k == "link_height") ok = numberOf(v, t.linkHeight, 2.2, 8, k, why);
        else {
            ok = false;
            why = "repeat has no " + k0 + " (arrange, count, drop, drop_max, jog, jog_max, turn_last, gap, toward, spacing, spacing_max, rotate, plot, shape, "
                  "per_group, turn, turn_max, group_gap, path, radius, stretch, stretch_max, sweep, stagger, vary_height, vary_turn, clear, follow, grade, "
                  "seed, link, link_width, link_height)";
        }
        if (!ok) return false;
    }
    s = t;
    return true;
}

bool fromText(const std::string& text0, Spec& s, std::string& why)
{
    std::string text = text0;
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
    if (text.empty()) return true;
    if (text[0] == '{') {
        std::string jwhy;
        const auto j = dn::json::parse(text, &jwhy);
        if (!j) return why = "Arch.Repeat: " + jwhy, false;
        return fromJson(*j, s, why);
    }
    if (lower(text.substr(0, 7)) == "repeat:") text = text.substr(7);
    else if (lower(text.substr(0, 7)) == "repeat=") text = text.substr(7);
    Json o = Json::object();
    std::string tok;
    std::vector<std::string> toks;
    for (char ch : text) {
        if (ch == ',' || ch == ';' || ch == ' ' || ch == '\t') {
            if (!tok.empty()) toks.push_back(tok), tok.clear();
        } else {
            tok += ch;
        }
    }
    if (!tok.empty()) toks.push_back(tok);
    for (const std::string& t : toks) {
        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            o.set("arrange", Json::string(t));
            continue;
        }
        const std::string k = t.substr(0, eq), v = t.substr(eq + 1);
        auto number = [](const std::string& x, double& out) {
            char* end = nullptr;
            out = std::strtod(x.c_str(), &end);
            return end && end != x.c_str() && *end == 0 && std::isfinite(out);
        };
        double a = 0, b = 0;
        if (lower(k) == "path") {
            // x:y/x:y/...
            Json pts = Json::array();
            std::stringstream ss(v);
            for (std::string p; std::getline(ss, p, '/');) {
                const size_t c = p.find(':');
                double x = 0, y = 0;
                if (c == std::string::npos || !number(p.substr(0, c), x) || !number(p.substr(c + 1), y)) return why = "path: points x:y/x:y in metres", false;
                Json q = Json::array();
                q.push(Json::number(x)), q.push(Json::number(y));
                pts.push(q);
            }
            o.set("path", pts);
        } else if (const size_t dd = v.find(".."); dd != std::string::npos && number(v.substr(0, dd), a) && number(v.substr(dd + 2), b)) {
            Json r = Json::array();
            r.push(Json::number(a)), r.push(Json::number(b));
            o.set(k, r);
        } else if (number(v, a)) {
            o.set(k, Json::number(a));
        } else {
            o.set(k, Json::string(v));
        }
    }
    return fromJson(o, s, why);
}

Spec specFor(const Json* style, const std::string& massAttr, const std::vector<std::string>& tags,
             const std::vector<std::pair<std::string, std::string>>& userStrings, std::vector<std::string>& notes)
{
    Spec s;
    std::string why;
    if (style)
        if (const Json* r = style->get("repeat"); r && r->isObject() && !r->fields.empty()) {
            if (fromJson(*r, s, why)) s.from.push_back("style");
            else notes.push_back("repeat (style): " + why + "; the style's repeat left out"), s = Spec();
        }
    auto over = [&](const std::string& text, const char* where) {
        Spec t = s;
        std::string w;
        if (fromText(text, t, w)) {
            s = t;
            s.from.push_back(where);
        } else {
            notes.push_back(std::string("repeat (") + where + "): " + w + "; left out");
        }
    };
    if (!massAttr.empty()) over(massAttr, "mass");
    for (const std::string& t : tags)
        if (lower(t.substr(0, 7)) == "repeat:") over(t, "mass tag");
    for (const auto& [k, v] : userStrings)
        if (k == "Arch.Repeat" && !v.empty()) over(v, "mass Arch.Repeat");
    if (s.on && s.arrange.empty()) s.on = false;
    return s;
}

std::string tagOf(const Spec& s)
{
    std::ostringstream o;
    o << "repeat:" << s.arrange;
    if (s.countRange.set) o << ",count=" << num(s.countRange.lo) << ".." << num(s.countRange.hi);
    else if (s.count > 0) o << ",count=" << s.count;
    auto r = [&](const char* k, const Range& x) {
        if (x.set) o << "," << k << "=" << num(x.lo) << (x.lo == x.hi ? std::string() : ".." + num(x.hi));
    };
    if (s.arrange == "step_down") {
        r("drop", s.drop), r("jog", s.jog);
        o << ",turn_last=" << num(s.turnLast);
    } else if (s.arrange == "scatter") {
        r("spacing", s.spacing), r("rotate", s.rotate);
        if (s.plot > 0) o << ",plot=" << num(s.plot);
    } else if (s.arrange == "groups") {
        o << ",shape=" << s.shape;
        if (s.perGroup > 0) o << ",per_group=" << s.perGroup;
        r("turn", s.turn);
    } else if (s.arrange == "line") {
        r("spacing", s.spacing), r("stretch", s.stretch);
        if (s.radius != 0) o << ",radius=" << num(s.radius);
    } else if (s.arrange == "radial") {
        if (s.radius > 0) o << ",radius=" << num(s.radius);
        if (s.sweep < 360) o << ",sweep=" << num(s.sweep);
    } else if (s.arrange == "stagger_line") {
        o << ",stagger=" << num(s.stagger);
    }
    if (s.gap >= 0) o << ",gap=" << num(s.gap);
    if (!s.toward.empty()) o << ",toward=" << s.toward;
    if (s.varyHeight > 0) o << ",vary_height=" << num(s.varyHeight);
    if (s.varyTurn > 0) o << ",vary_turn=" << num(s.varyTurn);
    if (s.follow != "none") o << ",follow=" << s.follow;
    if (s.follow == "slope") o << ",grade=" << num(s.grade);
    if (s.link != "none") o << ",link=" << s.link;
    o << ",seed=" << s.seed;
    return o.str();
}

bool tooNear(const Ring& a, const Ring& b, double clear)
{
    if (a.size() < 3 || b.size() < 3) return false;
    const double tol = 1e-9 * std::max(1.0, clear);
    for (size_t i = 0; i < a.size(); ++i)
        for (size_t j = 0; j < b.size(); ++j)
            if (segCross(a[i], a[(i + 1) % a.size()], b[j], b[(j + 1) % b.size()])) return true;
    for (const Pt& p : a)
        if (strictlyIn(b, p, tol)) return true;
    for (const Pt& p : b)
        if (strictlyIn(a, p, tol)) return true;
    // one inside the other with no vertex strictly inside (the same ring): their middles
    if (strictlyIn(b, dn::urban::centroid(a), tol) || strictlyIn(a, dn::urban::centroid(b), tol)) return true;
    if (clear <= 0) return false;
    for (const Pt& p : a)
        if (dn::urban::distToRing(b, p) < clear - tol) return true;
    for (const Pt& p : b)
        if (dn::urban::distToRing(a, p) < clear - tol) return true;
    return false;
}

const dn::Terrain* terrainUnder(const dn::Document& doc, double x, double y, dn::Terrain& keep)
{
    for (const Object& o : doc.objects()) {
        if (!o.geometry || o.hidden || !dn::isTerrain(*o.geometry)) continue;
        if (auto t = dn::terrainOf(*o.geometry); t && t->valid() && t->contains(x, y)) {
            keep = std::move(*t);
            return &keep;
        }
    }
    return nullptr;
}

// ---- arranging

Arrangement arrange(const Spec& s, const bld::Input& in, double unit, const dn::Terrain* terrain)
{
    Arrangement A;
    const double m = unit > 0 ? unit : 1;
    const Ring& base = in.footprint.outer;
    if (base.size() < 3) return A.why = "repeat: the unit has no plan", A;
    if (std::find(arrangements().begin(), arrangements().end(), s.arrange) == arrangements().end())
        return A.why = "repeat: arrange is step_down, scatter, groups, line, radial or stagger_line", A;
    const Frame F = frameOf(base);
    const double L = 2 * F.hu, D = 2 * F.hv;  // model units
    Rng rng(s.seed);
    int n = s.count;
    if (s.countRange.set) n = int(std::lround(rng.in(s.countRange)));
    if (n <= 0) n = s.arrange == "groups" ? 9 : s.arrange == "radial" ? 6 : s.arrange == "line" || s.arrange == "stagger_line" ? 4 : 5;
    n = std::clamp(n, 1, 60);
    // the built units' eaves and verandas kept apart too: twice the reach past the mass
    const double reach = std::clamp(s.reach, 0.0, 3.0) * m;
    const double gap0 = (s.gap >= 0 ? s.gap : s.arrange == "groups" ? 0.6 : 0.3) * m;
    const double clear = (s.clear >= 0 ? s.clear * m : std::min(0.2 * m, 0.9 * gap0 > 0 ? 0.9 * gap0 : 0.2 * m)) + 2 * reach;
    const double gap = gap0 + 2 * reach;
    const bool onTerrain = s.follow == "terrain" && terrain;
    if (s.follow == "terrain" && !terrain) A.notes.push_back("follow terrain: no terrain under the units (Terrain makes one); they stand at the mass's foot");
    // the fall line: toward, else the terrain's, else south
    ON_2dVector fall = dirOf(180);
    std::string fallFrom = "south (assumed)";
    if (!s.toward.empty()) fall = dirOf(bearingOf(s.toward)), fallFrom = "toward " + s.toward;
    else if (onTerrain) {
        const double h = 2 * m;
        const double gx = terrain->heightAt(F.c.x + h, F.c.y) - terrain->heightAt(F.c.x - h, F.c.y);
        const double gy = terrain->heightAt(F.c.x, F.c.y + h) - terrain->heightAt(F.c.x, F.c.y - h);
        if (std::hypot(gx, gy) > 1e-6 * m) fall = ON_2dVector(-gx, -gy) / std::hypot(gx, gy), fallFrom = "the terrain's fall line";
    }
    auto zAt = [&](const Pt& c, double fallback) {
        if (onTerrain) return terrain->heightAt(c.x, c.y);
        if (s.follow == "slope") return in.z0 - s.grade * dot(c - F.c, fall);
        return fallback;
    };
    // base frame (x along the unit, y across it) to the world
    auto world = [&](double x, double y) { return F.c + F.u * x + F.v * y; };
    auto ringOf = [&](const Placed& p) { return ringAt(F, base, p); };
    auto clearOfAll = [&](const Placed& p, const std::vector<Placed>& others, size_t skip = size_t(-1)) {
        const Ring r = ringOf(p);
        for (size_t i = 0; i < others.size(); ++i)
            if (i != skip && tooNear(r, ringOf(others[i]), clear)) return false;
        return true;
    };
    std::vector<Placed>& U = A.units;
    Placed first;
    first.centre = F.c;
    first.z0 = zAt(F.c, in.z0);
    std::ostringstream sum;

    if (s.arrange == "step_down") {
        const ON_2dVector side(-fall.y, fall.x);
        double lo = 1e300, hi = -1e300;
        for (const Pt& q : base) lo = std::min(lo, dot(q - F.c, fall)), hi = std::max(hi, dot(q - F.c, fall));
        const double ext = hi - lo;
        U.push_back(first);
        std::vector<double> drops;
        for (int k = 1; k < n; ++k) {
            const double j = rng.in(s.jog) * m * (k % 2 ? 1 : -1);
            const double dr = rng.in(s.drop) * m;
            Placed p;
            p.centre = U.back().centre + fall * (ext + gap) + side * j;
            p.z0 = (onTerrain || s.follow == "slope") ? zAt(p.centre, 0) : U.back().z0 - dr;
            drops.push_back((U.back().z0 - p.z0) / m);
            U.push_back(p);
        }
        if (n > 1 && std::fabs(s.turnLast) > 1e-9) {
            Placed& last = U.back();
            last.turn = s.turnLast * (rng.next() < 0.5 ? -1 : 1);
            for (int t = 0; t < 200 && !clearOfAll(last, std::vector<Placed>(U.begin(), U.end() - 1)); ++t) last.centre = last.centre + fall * (0.1 * m);
            if (onTerrain || s.follow == "slope") last.z0 = zAt(last.centre, last.z0);
        }
        for (size_t k = 1; k < U.size(); ++k) A.links.push_back({int(k - 1), int(k)});
        double dmin = 1e300, dmax = 0;
        for (double d : drops) dmin = std::min(dmin, d), dmax = std::max(dmax, d);
        sum << "step_down: " << U.size() << " units down " << fallFrom << ", each " << (drops.empty() ? "0" : num(dmin) + "-" + num(dmax)) << " m lower, jogged "
            << num(s.jog.lo) << "-" << num(s.jog.hi) << " m" << (n > 1 && std::fabs(s.turnLast) > 1e-9 ? ", the last turned " + num(U.back().turn) + " deg" : "");
    } else if (s.arrange == "scatter") {
        Range sp = s.spacing;
        if (!sp.set) sp = {3 * L / m, 5 * L / m, true};
        if (sp.hi - sp.lo < 1e-9) sp.lo *= 0.85, sp.hi *= 1.15;
        const double plot = (s.plot > 0 ? s.plot : sp.hi * (std::sqrt(double(n)) + 1)) * m;
        U.push_back(first);
        int missed = 0;
        for (int k = 1; k < n; ++k) {
            bool placed = false;
            for (int t = 0; t < 600 && !placed; ++t) {
                Placed p;
                p.centre = F.c + ON_2dVector{rng.in(-0.5, 0.5) * plot, rng.in(-0.5, 0.5) * plot};
                p.turn = rng.in(s.rotate);
                double nn = 1e300;
                for (const Placed& q : U) nn = std::min(nn, len(p.centre - q.centre));
                const double relax = t > 400 ? 1.6 : t > 250 ? 1.25 : 1.0;
                if (nn < sp.lo * m || nn > sp.hi * m * relax) continue;
                if (!clearOfAll(p, U)) continue;
                p.z0 = zAt(p.centre, in.z0);
                U.push_back(p);
                placed = true;
            }
            if (!placed) ++missed;
        }
        if (missed) A.notes.push_back("scatter: " + std::to_string(missed) + " unit(s) found no place in the plot at that spacing (make plot= larger)");
        // a walk along the shortest tree through the middles
        std::vector<bool> inTree(U.size(), false);
        inTree[0] = true;
        for (size_t added = 1; added < U.size(); ++added) {
            double best = 1e300;
            int bi = -1, bj = -1;
            for (size_t i = 0; i < U.size(); ++i)
                if (inTree[i])
                    for (size_t j = 0; j < U.size(); ++j)
                        if (!inTree[j] && len(U[i].centre - U[j].centre) < best) best = len(U[i].centre - U[j].centre), bi = int(i), bj = int(j);
            if (bj < 0) break;
            inTree[size_t(bj)] = true;
            A.links.push_back({bi, bj});
        }
        double rlo = 1e300, rhi = -1e300;
        for (const Placed& p : U) rlo = std::min(rlo, p.turn), rhi = std::max(rhi, p.turn);
        sum << "scatter: " << U.size() << " units in a plot " << num(plot / m) << " m across, nearest " << num(sp.lo) << "-" << num(sp.hi) << " m apart, turned "
            << num(rlo) << ".." << num(rhi) << " deg";
    } else if (s.arrange == "groups") {
        const std::string shape = s.shape.empty() ? std::string("U") : s.shape;
        const int per = s.perGroup > 0 ? s.perGroup : shape == "L" ? 2 : shape == "ring" ? 4 : 3;
        const int groups = (n + per - 1) / per;
        // one group's units in its own frame (x along the base unit, y across), turn in degrees
        struct Local {
            double x, y, turn;
        };
        auto layout = [&](int k) {
            std::vector<Local> v;
            if (shape == "ring") {
                const double a = 2 * kPi / std::max(k, 1);
                double R = k > 1 ? (L + gap + D) / (2 * std::sin(a / 2)) : 0;
                R = std::max(R, k > 1 ? D / 2 + 3 * m : 0.0);
                for (int i = 0; i < k; ++i) {
                    const double th = -kPi / 2 + i * a;
                    v.push_back({R * std::cos(th), R * std::sin(th) + R, (th + kPi / 2) * 180 / kPi});
                }
            } else if (shape == "L") {
                const int la = (k + 1) / 2, lb = k - la;
                for (int i = 0; i < la; ++i) v.push_back({i * (L + gap), 0, 0});
                const double xe = (la - 1) * (L + gap) + L / 2 - D / 2;
                for (int j = 0; j < lb; ++j) v.push_back({xe, D / 2 + gap + L / 2 + j * (L + gap), 90});
            } else {  // U
                const int wings = k >= 3 ? 2 : k - 1, nb = k - wings;
                for (int i = 0; i < nb; ++i) v.push_back({i * (L + gap), 0, 0});
                const double W = nb * L + (nb - 1) * gap;
                const double court = W - 2 * D, want = std::max(4 * m, 0.4 * L);
                const double out = court < want ? (want - court) / 2 : 0;
                const double y = D / 2 + gap + L / 2;
                if (wings >= 1) v.push_back({-L / 2 + D / 2 - out, y, 90});
                if (wings >= 2) v.push_back({W - L / 2 - D / 2 + out, y, 90});
            }
            // about the group's middle
            double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
            for (const Local& q : v) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
            for (Local& q : v) q.x -= 0.5 * (x0 + x1), q.y -= 0.5 * (y0 + y1);
            return v;
        };
        double X = 0;
        int placedCount = 0;
        std::vector<double> turns;
        for (int g = 0; g < groups; ++g) {
            const int k = std::min(per, n - placedCount);
            const std::vector<Local> loc = layout(k);
            const double tg = rng.in(s.turn) * (g % 2 ? -1 : 1);
            turns.push_back(tg);
            auto make = [&](double gx) {
                std::vector<Placed> ps;
                for (const Local& q : loc) {
                    const ON_2dVector r = rot(ON_2dVector(q.x, q.y), tg);
                    Placed p;
                    p.centre = world(gx + r.x, r.y);
                    p.turn = tg + q.turn;
                    p.group = g;
                    p.z0 = zAt(p.centre, in.z0);
                    ps.push_back(p);
                }
                return ps;
            };
            // the group's width along x when turned
            double w0 = 1e300, w1 = -1e300;
            for (const Placed& p : make(0)) {
                for (const Pt& q : ringOf(p)) {
                    const double x = dot(q - F.c, F.u);
                    w0 = std::min(w0, x), w1 = std::max(w1, x);
                }
            }
            double gx = g == 0 ? 0 : X - w0 + s.groupGap * m;
            std::vector<Placed> ps = make(gx);
            auto clearGroup = [&](const std::vector<Placed>& ps2) {
                for (const Placed& p : ps2)
                    if (!clearOfAll(p, U)) return false;
                return true;
            };
            for (int t = 0; t < 400 && g > 0 && !clearGroup(ps); ++t) gx += 0.5 * m, ps = make(gx);
            X = gx + w1;
            const size_t start = U.size();
            for (const Placed& p : ps) U.push_back(p);
            for (size_t i = start + 1; i < U.size(); ++i) A.links.push_back({int(i - 1), int(i)});
            if (shape == "ring" && U.size() - start > 2) A.links.push_back({int(U.size() - 1), int(start)});
            if (g > 0) A.links.push_back({int(start - 1), int(start)});
            placedCount += k;
        }
        sum << "groups: " << U.size() << " units in " << groups << " " << shape << " group(s) of " << per << " round courts, turned " << num(s.turn.lo) << "-"
            << num(s.turn.hi) << " deg alternately";
    } else if (s.arrange == "line") {
        // the path in the world (model units), from the unit's middle
        std::vector<Pt> P;
        if (!s.path.empty()) {
            for (const Pt& q : s.path) P.push_back(F.c + ON_2dVector(q.x, q.y) * m - ON_2dVector(s.path.front().x, s.path.front().y) * m);
        } else if (std::fabs(s.radius) > 1e-9) {
            const double R = std::fabs(s.radius) * m, sg = s.radius > 0 ? 1 : -1;
            const Pt o = F.c + F.v * (sg * R);
            const double a0 = angleOf(F.c - o) * kPi / 180;
            const double total = n * (L * std::max(1.0, s.stretch.hi) + (s.spacing.set ? s.spacing.hi * m : L)) + L;
            const double sweep = std::min(2 * kPi * 0.95, total / R);
            for (int i = 0; i <= 180; ++i) {
                const double a = a0 + sg * sweep * i / 180;
                P.push_back(o + ON_2dVector(std::cos(a), std::sin(a)) * R);
            }
        } else {
            P = {F.c, F.c + F.u * (n * (L * std::max(1.0, s.stretch.hi) + (s.spacing.set ? s.spacing.hi * m : L)) + 2 * L)};
        }
        std::vector<double> acc(P.size(), 0);
        for (size_t i = 1; i < P.size(); ++i) acc[i] = acc[i - 1] + len(P[i] - P[i - 1]);
        auto at = [&](double sAt, Pt& p, ON_2dVector& t) {
            if (sAt > acc.back() + 1e-9) return false;
            size_t i = 1;
            while (i + 1 < P.size() && acc[i] < sAt) ++i;
            const double seg = acc[i] - acc[i - 1];
            const double f = seg > 0 ? (sAt - acc[i - 1]) / seg : 0;
            p = P[i - 1] + (P[i] - P[i - 1]) * f;
            t = seg > 0 ? (P[i] - P[i - 1]) / seg : F.u;
            return true;
        };
        const double u0 = angleOf(F.u);
        double sAt = 0, prevHalf = 0;
        std::vector<double> stretches;
        for (int k = 0; k < n; ++k) {
            const double st = rng.in(s.stretch);
            const double half = L * st / 2;
            const double g = k == 0 ? 0 : (s.spacing.set ? rng.in(s.spacing) * m : L);
            if (k > 0) sAt += prevHalf + g + half;
            Placed p;
            ON_2dVector t;
            p.stretch = st;
            bool fits = false;
            for (int tries = 0; tries < 200; ++tries) {
                if (!at(sAt, p.centre, t)) break;
                p.turn = wrap180(angleOf(t) - u0);
                if (clearOfAll(p, U)) {
                    fits = true;
                    break;
                }
                sAt += 0.25 * m;
            }
            if (!fits) {
                A.notes.push_back("line: the path ends after " + std::to_string(U.size()) + " units");
                break;
            }
            p.z0 = zAt(p.centre, in.z0);
            U.push_back(p);
            stretches.push_back(st);
            prevHalf = half;
        }
        for (size_t k = 1; k < U.size(); ++k) A.links.push_back({int(k - 1), int(k)});
        double slo = 1e300, shi = 0;
        for (double x : stretches) slo = std::min(slo, x), shi = std::max(shi, x);
        sum << "line: " << U.size() << " units along " << (!s.path.empty() ? "the path" : std::fabs(s.radius) > 1e-9 ? "an arc of " + num(s.radius) + " m" : std::string("the unit's length"))
            << ", " << (s.spacing.set ? num(s.spacing.lo) + "-" + num(s.spacing.hi) : num(L / m)) << " m apart, stretched " << num(slo) << "-" << num(shi);
    } else if (s.arrange == "radial") {
        const double sweep = std::clamp(s.sweep, 20.0, 360.0) * kPi / 180;
        const double a = n > 1 ? (s.sweep >= 359.999 ? sweep / n : sweep / (n - 1)) : 0;
        double R = s.radius > 0 ? s.radius * m : std::max(n > 1 ? (L + std::max(gap, 2 * m) + D * std::sin(std::min(a, kPi / 2))) / (2 * std::sin(std::max(a, 1e-3) / 2)) : 0.0, D / 2 + 8 * m);
        auto ring = [&](double Rr) {
            std::vector<Placed> ps;
            const Pt o = F.c + F.v * Rr;
            const double th0 = angleOf(F.c - o) * kPi / 180;
            for (int k = 0; k < n; ++k) {
                Placed p;
                const double th = th0 + k * a;
                p.centre = o + ON_2dVector(std::cos(th), std::sin(th)) * Rr;
                p.turn = k * a * 180 / kPi;
                p.z0 = zAt(p.centre, in.z0);
                ps.push_back(p);
            }
            return ps;
        };
        std::vector<Placed> ps = ring(R);
        auto clearRing = [&](const std::vector<Placed>& v) {
            for (size_t i = 0; i < v.size(); ++i)
                for (size_t j = i + 1; j < v.size(); ++j)
                    if (tooNear(ringOf(v[i]), ringOf(v[j]), clear)) return false;
            return true;
        };
        for (int t = 0; t < 200 && !clearRing(ps); ++t) R *= 1.05, ps = ring(R);
        U = ps;
        for (size_t k = 1; k < U.size(); ++k) A.links.push_back({int(k - 1), int(k)});
        if (s.sweep >= 359.999 && U.size() > 2) A.links.push_back({int(U.size() - 1), 0});
        sum << "radial: " << U.size() << " units round a yard " << num(2 * (R - D / 2) / m) << " m across, each turned to its middle (" << num(a * 180 / kPi) << " deg apart)";
    } else {  // stagger_line
        U.push_back(first);
        for (int k = 1; k < n; ++k) {
            Placed p;
            p.centre = world(k * s.stagger * m, k * (D + gap));
            p.z0 = zAt(p.centre, in.z0);
            for (int t = 0; t < 200 && !clearOfAll(p, U); ++t) p.centre = p.centre + F.v * (0.1 * m);
            U.push_back(p);
        }
        for (size_t k = 1; k < U.size(); ++k) A.links.push_back({int(k - 1), int(k)});
        sum << "stagger_line: " << U.size() << " units side by side, each stepped back " << num(s.stagger) << " m (a diagonal of "
            << num(std::atan2(s.stagger * m, D + gap) * 180 / kPi) << " deg)";
    }
    // small variation per unit: height and a little turn (kept only where it stays clear)
    if (s.varyHeight > 0 || s.varyTurn > 0) {
        for (size_t k = 0; k < U.size(); ++k) {
            if (s.varyHeight > 0) U[k].heightScale = 1 + rng.in(-s.varyHeight, s.varyHeight);
            if (s.varyTurn > 0 && k > 0) {
                const double was = U[k].turn;
                U[k].turn += rng.in(-s.varyTurn, s.varyTurn);
                if (!clearOfAll(U[k], U, k)) U[k].turn = was;
            }
        }
        sum << "; varied: height +-" << num(s.varyHeight * 100) << " %" << (s.varyTurn > 0 ? ", turn +-" + num(s.varyTurn) + " deg" : std::string());
    }
    if (onTerrain) {
        sum << "; each on the terrain";
        int off = 0;
        for (const Placed& p : U) off += terrain->contains(p.centre.x, p.centre.y) ? 0 : 1;
        if (off) A.notes.push_back("follow terrain: " + std::to_string(off) + " unit(s) stand past the terrain's edge (at its edge's height): make the terrain larger");
    }
    else if (s.follow == "slope") sum << "; on a slope of " << num(s.grade) << " toward " << (s.toward.empty() ? std::string("S") : s.toward);
    if (U.empty()) return A.why = "repeat: no unit placed", A;
    A.summary = sum.str();
    A.ok = true;
    return A;
}

bld::Input placed(const bld::Input& in, const Placed& p)
{
    const Frame F = frameOf(in.footprint.outer);
    bld::Input out = in;
    out.footprint.outer = ringAt(F, in.footprint.outer, p);
    for (Ring& h : out.footprint.holes) h = ringAt(F, h, p);
    for (auto& e : out.hints) e.a = mapPoint(F, p, e.a), e.b = mapPoint(F, p, e.b);
    if (len(out.facing) > 0) out.facing = rot(out.facing, p.turn);
    out.z0 = p.z0;
    // the height varies on the building made (Building Rules counts storeys, not the mass's height): see heightScale
    return out;
}

// ---- the covered walk

bool isWalkwayKind(const std::string& kind) { return kind.rfind("walkway", 0) == 0; }

namespace {

std::unique_ptr<ON_Brep> boxOn(const Pt& a, double za, const Pt& b, double zb, double halfW, double thick)
{
    const ON_2dVector d = b - a;
    const double l = len(d);
    if (!(l > 0) || !(halfW > 0) || !(thick > 0)) return nullptr;
    const ON_2dVector n(-d.y / l, d.x / l);
    const Pt p0 = a - n * halfW, p1 = b - n * halfW, p2 = b + n * halfW, p3 = a + n * halfW;
    const ON_3dPoint c[8] = {ON_3dPoint(p0.x, p0.y, za), ON_3dPoint(p1.x, p1.y, zb), ON_3dPoint(p2.x, p2.y, zb), ON_3dPoint(p3.x, p3.y, za),
                             ON_3dPoint(p0.x, p0.y, za + thick), ON_3dPoint(p1.x, p1.y, zb + thick), ON_3dPoint(p2.x, p2.y, zb + thick), ON_3dPoint(p3.x, p3.y, za + thick)};
    std::unique_ptr<ON_Brep> br(ON_BrepBox(c));
    if (br && !br->IsSolid()) br->Flip();
    return br;
}

bld::Piece pieceOf(bld::Part part, const std::string& kind, std::unique_ptr<ON_Brep> b)
{
    bld::Piece p;
    p.part = part;
    p.storey = 0;
    p.kind = kind;
    p.brep = std::move(b);
    return p;
}

}  // namespace

std::vector<bld::Piece> walkway(const Spec& s, const std::vector<bld::Input>& units, const std::vector<std::pair<int, int>>& links, double unit)
{
    std::vector<bld::Piece> out;
    const double m = unit > 0 ? unit : 1;
    const double hw = 0.5 * s.linkWidth * m, H = s.linkHeight * m, slab = 0.15 * m, roof = 0.12 * m, post = 0.1 * m, over = 0.3 * m;
    for (const auto& [i, j] : links) {
        if (i < 0 || j < 0 || size_t(i) >= units.size() || size_t(j) >= units.size()) continue;
        const Ring &A = units[size_t(i)].footprint.outer, &B = units[size_t(j)].footprint.outer;
        const Pt ca = dn::urban::centroid(A), cb = dn::urban::centroid(B);
        const double total = len(cb - ca);
        if (!(total > 0)) continue;
        // where the line between the middles leaves A and reaches B
        const int N = 400;
        double t0 = 0, t1 = 1;
        for (int k = 0; k <= N; ++k)
            if (!dn::urban::inRing(A, ca + (cb - ca) * (double(k) / N))) {
                t0 = double(k) / N;
                break;
            }
        for (int k = N; k >= 0; --k)
            if (!dn::urban::inRing(B, ca + (cb - ca) * (double(k) / N))) {
                t1 = double(k) / N;
                break;
            }
        // a little into each unit, to meet its wall
        t0 = std::max(0.0, t0 - 0.05 * m / total), t1 = std::min(1.0, t1 + 0.05 * m / total);
        if ((t1 - t0) * total < 0.5 * m) continue;
        const Pt a = ca + (cb - ca) * t0, b = ca + (cb - ca) * t1;
        // never through another unit
        bool through = false;
        const ON_2dVector d = (b - a) / len(b - a), nn(-d.y, d.x);
        for (size_t o = 0; o < units.size() && !through; ++o) {
            if (int(o) == i || int(o) == j) continue;
            for (int k = 0; k <= 40 && !through; ++k)
                for (const double sd : {-1.0, 0.0, 1.0})
                    through = through || dn::urban::inRing(units[o].footprint.outer, a + (b - a) * (k / 40.0) + nn * (sd * hw));
        }
        if (through) continue;
        const double za = units[size_t(i)].z0, zb = units[size_t(j)].z0;
        out.push_back(pieceOf(bld::Part::Slab, "walkway", boxOn(a, za, b, zb, hw, slab)));
        // the roof a little wider and longer than the walk, over its posts
        const Pt ra = a - d * over, rb = b + d * over;
        const double l = len(b - a);
        const double slopeZ = (zb - za) / l;
        out.push_back(pieceOf(bld::Part::Roof, "walkway_roof", boxOn(ra, za - over * slopeZ + slab + H, rb, zb + over * slopeZ + slab + H, hw + over, roof)));
        const int posts = std::max(1, int(std::floor(l / (3 * m))));
        for (int k = 0; k <= posts; ++k) {
            const double f = double(k) / posts;
            const Pt c = a + (b - a) * std::clamp(f, 0.04, 0.96);
            const double z = za + (zb - za) * std::clamp(f, 0.04, 0.96) + slab;
            for (const double sd : {-1.0, 1.0}) {
                const Pt q = c + nn * (sd * (hw - post));
                out.push_back(pieceOf(bld::Part::Wall, "walkway_post", boxOn(q - d * (post / 2), z, q + d * (post / 2), z, post / 2, H)));
            }
        }
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const bld::Piece& p) { return !p.brep; }), out.end());
    return out;
}

// ---- describe

std::string text()
{
    std::ostringstream o;
    o << "repeat_unit (card 74C3): one unit (a mass, and the building the style makes on it) repeated by a rule; each unit is a building of its own in "
         "the style, never overlapping another. Said in the style's repeat layer (a design move sets repeat.arrange, repeat.count ...), or on the mass: "
         "name_object add_tags=[\"repeat:scatter,count=5,spacing=30..50\"] (or user text Arch.Repeat, the same text or JSON). Lengths in metres, angles in "
         "degrees, a range written lo..hi in a tag ([lo, hi] in JSON).\n"
         "arrange:\n"
         "  step_down     a row down the fall line (toward=S, or the terrain's): each unit drop=0.4..1.4 m lower, jogged jog=0.5..1 m left and right, "
         "gap=0.3 m apart, the last turned turn_last=25 deg (guest rooms down a slope).\n"
         "  scatter       inside a plot (plot= m across; default from the count), the nearest middles spacing=[min, max] m apart (default 3-5 x the unit's "
         "long side; cabins in woods: 30..50), each turned rotate=20 (+-deg) (cabins on a hillside, classrooms in a wood).\n"
         "  groups        per_group units (L 2, U 3, ring 4) round a court, shape=L | U | ring, groups in a row group_gap=8 m apart, each turned "
         "turn=5..15 deg alternately (wings of a village hotel round courts).\n"
         "  line          along a path: path=x:y/x:y (m from the unit's middle), or an arc radius= (+ left, - right), else straight along the unit; "
         "spacing= m between units (default the unit's length); stretch=0.8..1.4: each unit's length times this (shelters along a street).\n"
         "  radial        round a yard radius= m (default fitted), each unit turned to face the middle, over sweep=360 deg (classrooms round a yard).\n"
         "  stagger_line  side by side, each stepped back stagger=3 m (a diagonal of rooms).\n"
         "every arrangement: count= (or lo..hi drawn with the seed), seed=, vary_height=0.1 (+- share), vary_turn= (+- deg), clear= m kept between units, "
         "follow=terrain (each unit at the ground's height under its middle; a Terrain object under them) or follow=slope grade=0.15 toward=S, "
         "link=walkway (a covered walk between neighbours, link_width=2.5, link_height=2.9 m; posts every 3 m).\n"
         "Measures (check, design moves' checks): unit_count, unit_spacing (median nearest middles, m), unit_spread (their spread over the median), "
         "unit_turn (deg between the most and least turned), step_drop (median foot drop between neighbours, m). read_building gives units.\n"
         "Example: ArchStyle on a 6 x 4.5 m mass tagged repeat:scatter,count=5,spacing=24..36,rotate=20,follow=terrain.";
    return o.str();
}

// ---- measures

namespace {

struct UnitView {
    std::vector<Pt> pts;
    double foot = 1e300;
    Pt centre;
    double angle = 0;
};

// The units of a building's pieces: its lowest storey's slabs, walls and glass (not walkways, links or posts) in
// clusters that touch.
std::vector<UnitView> unitsOf(const dn::arch::fit::Building& b)
{
    const double m = b.metre > 0 ? b.metre : 1;
    struct Item {
        std::vector<Pt> hull;
        double foot = 1e300;
    };
    std::vector<Item> items;
    int lowest = 1 << 30;
    for (const auto& p : b.parts)
        if ((p.part == "slab" || p.part == "wall" || p.part == "glass") && p.storey >= 0) lowest = std::min(lowest, p.storey);
    for (const auto& p : b.parts) {
        if (!(p.part == "slab" || p.part == "wall" || p.part == "glass") || p.storey != lowest || !p.geometry) continue;
        if (isWalkwayKind(p.kind) || p.kind == "link" || p.kind == "column" || p.kind == "bridge" || p.kind.rfind("joint", 0) == 0) continue;
        const ON_Brep* br = ON_Brep::Cast(p.geometry.get());
        if (!br || br->m_V.Count() == 0) continue;
        Item it;
        for (int i = 0; i < br->m_V.Count(); ++i) it.foot = std::min(it.foot, br->m_V[i].point.z);
        std::vector<Pt> pts;
        for (int i = 0; i < br->m_V.Count(); ++i)
            if (br->m_V[i].point.z <= it.foot + 0.3 * m) pts.push_back(Pt(br->m_V[i].point.x, br->m_V[i].point.y));
        it.hull = hull(pts);
        if (it.hull.size() >= 2) items.push_back(std::move(it));
    }
    std::vector<int> parent(items.size());
    for (size_t i = 0; i < items.size(); ++i) parent[i] = int(i);
    std::function<int(int)> find = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = find(parent[size_t(x)]); };
    auto near = [&](const std::vector<Pt>& a, const std::vector<Pt>& c) {
        const double t = 0.05 * m;
        auto dist = [&](const std::vector<Pt>& r, const Pt& q) {
            double d = 1e300;
            for (size_t k = 0; k < r.size(); ++k) d = std::min(d, dn::urban::distToSegment(q, r[k], r[(k + 1) % r.size()]));
            return d;
        };
        if (a.size() >= 3 && c.size() >= 3 && tooNear(a, c, t)) return true;
        for (const Pt& q : a)
            if (dist(c, q) < t || (c.size() >= 3 && dn::urban::inRing(c, q))) return true;
        for (const Pt& q : c)
            if (dist(a, q) < t || (a.size() >= 3 && dn::urban::inRing(a, q))) return true;
        return false;
    };
    // boxes first (cheap), then the hulls
    std::vector<ON_BoundingBox> bb(items.size());
    for (size_t i = 0; i < items.size(); ++i)
        for (const Pt& q : items[i].hull) bb[i].Set(ON_3dPoint(q.x, q.y, 0), bb[i].IsValid());
    for (size_t i = 0; i < items.size(); ++i)
        for (size_t j = i + 1; j < items.size(); ++j) {
            if (find(int(i)) == find(int(j))) continue;
            const double t = 0.06 * m;
            if (bb[i].m_min.x > bb[j].m_max.x + t || bb[j].m_min.x > bb[i].m_max.x + t || bb[i].m_min.y > bb[j].m_max.y + t || bb[j].m_min.y > bb[i].m_max.y + t) continue;
            if (near(items[i].hull, items[j].hull)) parent[size_t(find(int(i)))] = find(int(j));
        }
    std::map<int, UnitView> by;
    for (size_t i = 0; i < items.size(); ++i) {
        UnitView& u = by[find(int(i))];
        for (const Pt& q : items[i].hull) u.pts.push_back(q);
        u.foot = std::min(u.foot, items[i].foot);
    }
    std::vector<UnitView> out;
    for (auto& [k, u] : by) {
        const std::vector<Pt> h = hull(u.pts);
        u.centre = h.size() >= 3 ? dn::urban::centroid(h) : (h.empty() ? Pt(0, 0) : h[0]);
        const dn::urban::Obb o = dn::urban::orientedBox(u.pts);
        u.angle = std::fmod(std::fmod(angleOf(o.u), 180) + 180, 180);
        out.push_back(std::move(u));
    }
    std::sort(out.begin(), out.end(), [](const UnitView& a, const UnitView& c) { return a.centre.x < c.centre.x || (a.centre.x == c.centre.x && a.centre.y < c.centre.y); });
    return out;
}

double median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
}

// Each unit's nearest neighbour (index), its distance (model units).
std::vector<std::pair<size_t, double>> nearest(const std::vector<UnitView>& u)
{
    std::vector<std::pair<size_t, double>> out;
    for (size_t i = 0; i < u.size(); ++i) {
        double best = 1e300;
        size_t bj = i;
        for (size_t j = 0; j < u.size(); ++j)
            if (j != i && len(u[i].centre - u[j].centre) < best) best = len(u[i].centre - u[j].centre), bj = j;
        out.push_back({bj, best});
    }
    return out;
}

std::once_flag g_measures;

}  // namespace

void registerMeasures()
{
    std::call_once(g_measures, [] {
        namespace fit = dn::arch::fit;
        fit::addPartsMeasure("unit_count", "card 74C3: separate units the building stands as (its lowest storey's pieces that touch; a covered walk between them not counted)", "count",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 const auto u = unitsOf(b);
                                 if (u.empty()) return why = "no slabs or walls", false;
                                 v = double(u.size());
                                 return true;
                             });
        fit::addPartsMeasure("unit_spacing", "card 74C3: how far apart the units' middles are, each to its nearest (the median, metres)", "m",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 const auto u = unitsOf(b);
                                 if (u.size() < 2) return why = "one unit only", false;
                                 std::vector<double> d;
                                 for (const auto& [j, x] : nearest(u)) d.push_back(x / (b.metre > 0 ? b.metre : 1));
                                 v = median(d);
                                 return true;
                             });
        fit::addPartsMeasure("unit_spread", "card 74C3: how much the nearest spacings differ (the largest less the smallest over the median: 0 a regular row, more a scatter)", "share",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 const auto u = unitsOf(b);
                                 if (u.size() < 2) return why = "one unit only", false;
                                 std::vector<double> d;
                                 for (const auto& [j, x] : nearest(u)) d.push_back(x);
                                 const double md = median(d);
                                 v = md > 0 ? (*std::max_element(d.begin(), d.end()) - *std::min_element(d.begin(), d.end())) / md : 0;
                                 return true;
                             });
        fit::addPartsMeasure("unit_turn", "card 74C3: how differently the units are turned (degrees between the most and least turned, square plans read modulo 90)", "deg",
                             [](const fit::Building& b, double& v, std::string& why) {
                                 const auto u = unitsOf(b);
                                 if (u.size() < 2) return why = "one unit only", false;
                                 double lo = 1e300, hi = -1e300;
                                 for (const auto& x : u) {
                                     double d = std::fmod(x.angle - u[0].angle + 540, 180) - 180;  // -180..180 folded
                                     if (d > 90) d -= 180;
                                     if (d < -90) d += 180;
                                     lo = std::min(lo, d), hi = std::max(hi, d);
                                 }
                                 v = hi - lo;
                                 return true;
                             });
        fit::addPartsMeasure("step_drop", "card 74C3: how much lower a unit's foot is than its nearest neighbour's (the median over the units, metres): units stepping down a slope",
                             "m", [](const fit::Building& b, double& v, std::string& why) {
                                 const auto u = unitsOf(b);
                                 if (u.size() < 2) return why = "one unit only", false;
                                 std::vector<double> d;
                                 const auto nn = nearest(u);
                                 for (size_t i = 0; i < u.size(); ++i) d.push_back(std::fabs(u[i].foot - u[nn[i].first].foot) / (b.metre > 0 ? b.metre : 1));
                                 v = median(d);
                                 return true;
                             });
    });
}

namespace {
[[maybe_unused]] const bool kRegistered = (registerMeasures(), true);

std::string userText(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
}  // namespace

// ---- read_building

Json reading(const dn::Document& doc)
{
    const double m = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double perM = m > 0 ? m : 1;
    struct One {
        ON_BoundingBox box;
        std::vector<ON_3dPoint> all;  // the pieces' corners: the plan is taken at the unit's foot
        std::vector<Pt> pts;
        double foot = 1e300;
    };
    struct Set {
        std::string arrange;
        int total = 0;
        std::map<int, One> units;
        int walkway = 0;
    };
    std::map<std::string, Set> sets;
    for (const Object& o : doc.objects()) {
        if (!o.geometry) continue;
        const std::string u = userText(o, "Arch.Unit");
        if (u.empty()) continue;
        const std::string key = userText(o, "Arch.UnitSet");
        Set& s = sets[key];
        s.arrange = userText(o, "Arch.Arrange");
        const size_t sl = u.find('/');
        const int k = std::atoi(u.substr(0, sl).c_str());
        if (sl != std::string::npos) s.total = std::max(s.total, std::atoi(u.substr(sl + 1).c_str()));
        if (o.name.find("walkway") != std::string::npos || k <= 0) {
            ++s.walkway;
            continue;
        }
        One& one = s.units[k];
        const ON_BoundingBox bb = o.geometry->BoundingBox();
        one.box.Union(bb);
        if (const ON_Brep* br = ON_Brep::Cast(o.geometry.get()))
            for (int i = 0; i < br->m_V.Count(); ++i) one.all.push_back(br->m_V[i].point), one.foot = std::min(one.foot, br->m_V[i].point.z);
    }
    for (auto& [key, s] : sets)
        for (auto& [k, one] : s.units)
            for (const ON_3dPoint& q : one.all)
                if (q.z <= one.foot + 0.3 * perM) one.pts.push_back(Pt(q.x, q.y));
    if (sets.empty()) return Json();
    Json out = Json::array();
    auto r1 = [](double v) { return Json::number(std::round(v * 10) / 10); };
    for (const auto& [key, s] : sets) {
        Json x = Json::object();
        x.set("arrange", Json::string(s.arrange));
        x.set("count", Json::number(double(s.units.size())));
        std::vector<UnitView> views;
        Json us = Json::array();
        for (const auto& [k, one] : s.units) {
            UnitView v;
            const std::vector<Pt> h = hull(one.pts);
            v.centre = h.size() >= 3 ? dn::urban::centroid(h) : Pt(0.5 * (one.box.m_min.x + one.box.m_max.x), 0.5 * (one.box.m_min.y + one.box.m_max.y));
            v.foot = one.foot < 1e299 ? one.foot : one.box.m_min.z;
            const dn::urban::Obb ob = dn::urban::orientedBox(one.pts.empty() ? std::vector<Pt>{v.centre} : one.pts);
            v.angle = std::fmod(std::fmod(angleOf(ob.u), 180) + 180, 180);
            views.push_back(v);
            Json j = Json::object();
            j.set("unit", Json::number(k));
            Json c = Json::array();
            c.push(r1(v.centre.x / perM)), c.push(r1(v.centre.y / perM));
            j.set("middle_m", c);
            j.set("foot_m", r1(v.foot / perM));
            Json sz = Json::array();
            sz.push(r1(2 * ob.hu / perM)), sz.push(r1(2 * ob.hv / perM));
            j.set("size_m", sz);
            j.set("top_m", r1(one.box.m_max.z / perM));
            j.set("turn_deg", Json::number(std::round(v.angle)));
            us.push(j);
        }
        x.set("units", us);
        if (views.size() >= 2) {
            std::vector<double> d, drops;
            const auto nn = nearest(views);
            for (size_t i = 0; i < views.size(); ++i) d.push_back(nn[i].second / perM), drops.push_back(std::fabs(views[i].foot - views[nn[i].first].foot) / perM);
            Json sp = Json::object();
            sp.set("min", r1(*std::min_element(d.begin(), d.end())));
            sp.set("median", r1(median(d)));
            sp.set("max", r1(*std::max_element(d.begin(), d.end())));
            x.set("nearest_m", sp);
            x.set("step_drop_m", Json::number(std::round(median(drops) * 100) / 100));
        }
        if (s.walkway) x.set("walkway_pieces", Json::number(s.walkway));
        out.push(x);
    }
    return out;
}

// ---- the words of a brief

Heard heard(const std::string& say0)
{
    Heard h;
    const std::string say = lower(say0);
    auto has = [&](std::initializer_list<const char*> ws, std::string* which = nullptr) {
        for (const char* w : ws)
            if (say.find(w) != std::string::npos) {
                if (which) *which = w;
                return true;
            }
        return false;
    };
    std::string w;
    std::string arr;
    if (has({"顺坡", "一间间降", "一间比一间低", "逐间跌落", "跌落", "层层跌落", "stepping down", "step down", "steps down", "down the slope"}, &w)) arr = "step_down";
    else if (has({"围着院子", "围绕院子", "围合院子", "绕着院子", "围着一个院子", "环绕", "around a yard", "round a yard", "around a courtyard", "round a courtyard",
                  "around a court", "ring of", "around a playground", "round a playground"},
                 &w))
        arr = "radial";
    else if (has({"成组", "几组", "围成院", "围院", "in groups", "grouped", "wings around", "wings round", "clusters of"}, &w)) arr = "groups";
    else if (has({"斜线错开", "错开一排", "逐间错开", "staggered row", "stagger", "stepped back one"}, &w)) arr = "stagger_line";
    else if (has({"沿路", "沿街", "沿着路", "沿着街", "沿河", "一排", "成排", "along the road", "along the street", "along a road", "along a street", "along the river",
                  "a row of", "row of", "along the"},
                 &w))
        arr = "line";
    else if (has({"散落", "散放", "散布", "散在", "散开", "零散", "星散", "scattered", "dotted", "spread across", "spread over", "dispersed", "each turned"}, &w)) arr = "scatter";
    if (arr.empty()) return h;
    h.on = true;
    h.words.push_back(w + " -> repeat_unit " + arr);
    Spec& s = h.spec;
    s.on = true;
    s.arrange = arr;
    // the unit
    std::string u;
    if (has({"小木屋", "木屋", "小屋", "cabin", "hut", "lodge", "chalet"}, &u)) h.unit = "a cabin", h.width = 6, h.depth = 4.5, h.height = 4.2;
    else if (has({"教室", "classroom", "班级"}, &u)) h.unit = "a classroom", h.width = 9, h.depth = 7.2, h.height = 4.5;
    else if (has({"客房", "房间", "guest room", "room", "间"}, &u)) h.unit = "a guest room", h.width = 5.5, h.depth = 4.5, h.height = 3.6;
    else if (has({"候车亭", "车站", "亭", "shelter", "bus stop", "kiosk"}, &u)) h.unit = "a shelter", h.width = 7, h.depth = 2.4, h.height = 3;
    else if (has({"翼", "wing", "坡顶房", "农房", "farmhouse"}, &u)) h.unit = "a wing", h.width = 16, h.depth = 7, h.height = 6.5;
    else if (has({"住宅", "house", "villa", "别墅"}, &u)) h.unit = "a house", h.width = 10, h.depth = 8, h.height = 6.5;
    else if (has({"pavilion", "展亭", "小馆"}, &u)) h.unit = "a pavilion", h.width = 8, h.depth = 6, h.height = 4.2;
    if (!h.unit.empty()) h.words.push_back(u + " -> the unit " + h.unit + " (" + num(h.width) + " x " + num(h.depth) + " m, " + num(h.height) + " m high)");
    // how many: a number before 座 间 栋 个 or an English number
    {
        static const std::vector<std::pair<std::string, int>> zh = {{"十二", 12}, {"十", 10}, {"九", 9}, {"八", 8}, {"七", 7}, {"六", 6}, {"五", 5}, {"四", 4}, {"三", 3}, {"两", 2}, {"二", 2}};
        static const std::vector<std::pair<std::string, int>> en = {{"twelve", 12}, {"ten", 10}, {"nine", 9}, {"eight", 8}, {"seven", 7}, {"six", 6}, {"five", 5},
                                                                    {"four", 4},    {"three", 3}, {"two", 2}};
        int count = 0;
        for (const char* cl : {"座", "间", "栋", "个", "幢", "组"}) {
            for (const auto& [t, v] : zh)
                if (say.find(t + std::string(cl)) != std::string::npos) {
                    count = v;
                    break;
                }
            if (count) break;
        }
        for (size_t i = 0; i < say.size() && !count; ++i)
            if (std::isdigit(static_cast<unsigned char>(say[i])) && (i == 0 || !std::isdigit(static_cast<unsigned char>(say[i - 1])))) {
                const int v = std::atoi(say.c_str() + i);
                if (v >= 2 && v <= 60) count = v;
            }
        for (const auto& [t, v] : en)
            if (!count && say.find(t + std::string(" ")) != std::string::npos) count = v;
        if (count) s.count = count, h.words.push_back(std::to_string(count) + " -> count " + std::to_string(count));
    }
    const bool slope = has({"山坡", "坡地", "坡上", "顺坡", "山地", "hillside", "slope", "hill"});
    if (arr == "scatter") {
        if (h.unit == "a classroom") s.spacing = {16, 24, true}, s.rotate = {-25, 25, true};
        else s.spacing = {std::max(14.0, 3 * h.width), std::max(22.0, 5 * h.width), true}, s.rotate = {-20, 20, true};
        if (h.width == 0) s.spacing = {18, 30, true};
    } else if (arr == "step_down") {
        if (h.unit.empty()) h.unit = "a guest room", h.width = 5.5, h.depth = 4.5, h.height = 3.6;
        s.drop = {0.6, 1.2, true}, s.jog = {0.5, 1.0, true}, s.turnLast = 25;
    } else if (arr == "radial") {
        if (h.unit.empty()) h.unit = "a classroom", h.width = 9, h.depth = 7.2, h.height = 4.5;
        s.link = "walkway";  // round 3's 65: classrooms round a yard tied by a covered walk
        h.words.push_back("round a yard -> link walkway (a covered walk between the rooms)");
    } else if (arr == "groups") {
        if (h.unit.empty()) h.unit = "a wing", h.width = 16, h.depth = 7, h.height = 6.5;
        s.shape = has({"l形", "l-shaped", " l "}) ? "L" : "U";
    } else if (arr == "line") {
        if (h.unit.empty()) h.unit = "a shelter", h.width = 7, h.depth = 2.4, h.height = 3;
        s.spacing = {h.width * 1.2, h.width * 2.5, true};
        s.stretch = {0.8, 1.3, true};
    } else if (arr == "stagger_line") {
        if (h.unit.empty()) h.unit = "a room", h.width = 7, h.depth = 4.5, h.height = 4;
        s.stagger = 3;
    }
    if (h.unit == "a cabin" || h.unit == "a classroom" || h.unit == "a guest room") s.varyHeight = 0.08;
    if (slope) {
        s.follow = "terrain";
        h.words.push_back("slope -> follow terrain (each unit at the ground's height when a Terrain is under them)");
    }
    if (has({"连廊", "廊", "covered walk", "walkway", "covered way"})) s.link = "walkway";
    return h;
}

}  // namespace dn::arch::repeat
