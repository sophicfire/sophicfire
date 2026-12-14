// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E: check jewelry_ready (core/JewelryReady.h).
#include "core/JewelryReady.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

#include "core/ClippingSection.h"
#include "core/Jewelry.h"
#include "core/JewelryPiece.h"
#include "core/ProductionMesh.h"
#include "core/Thickness.h"

namespace dn::jewelry::ready {
namespace {

using production::SolidMesh;

// ---------------------------------------------------------------- the table

std::mutex& tableLock()
{
    static std::mutex m;
    return m;
}
std::vector<Standard>& table()
{
    static std::vector<Standard> t;
    return t;
}
std::string& defaultId()
{
    static std::string s = "casting";
    return s;
}
bool& loaded()
{
    static bool b = false;
    return b;
}

Standard readStandard(const Json& v)
{
    Standard s;
    s.id = v.str("id", s.id), s.name = v.str("name", s.id), s.nameZh = v.str("name_zh"), s.about = v.str("about");
    s.minWall = v.num("min_wall", s.minWall), s.goodWall = v.num("good_wall", s.goodWall), s.minBezelWall = v.num("min_bezel_wall", s.minBezelWall);
    s.minProng = v.num("min_prong", s.minProng), s.prongRatio = v.num("prong_ratio", s.prongRatio), s.minWire = v.num("min_wire", s.minWire);
    s.minProngSmall = v.num("min_prong_small", s.minProngSmall), s.smallStone = v.num("small_stone", s.smallStone);
    s.minBead = v.num("min_bead", s.minBead), s.minPost = v.num("min_post", s.minPost);
    s.stoneGap = v.num("stone_gap", s.stoneGap), s.holderBite = v.num("holder_bite", s.holderBite);
    s.gripAbove = v.num("grip_above", s.gripAbove), s.gripOver = v.num("grip_over", s.gripOver);
    s.symmetryDeg = v.num("symmetry", s.symmetryDeg), s.heightSpread = v.num("height_spread", s.heightSpread);
    s.edgeAngle = v.num("edge_angle", s.edgeAngle), s.comfortDome = v.num("comfort_dome", s.comfortDome);
    s.fingerClearance = v.num("finger_clearance", s.fingerClearance);
    s.overhangDeg = v.num("overhang", s.overhangDeg), s.supports = v.flag("supports", s.supports);
    if (const Json* sp = v.get("sprue")) {
        s.sprueMin = sp->num("min", s.sprueMin), s.sprueMax = sp->num("max", s.sprueMax), s.sprueRatio = sp->num("ratio", s.sprueRatio);
        s.spruePerMm3 = sp->num("per_mm3", s.spruePerMm3);
    }
    s.shrink = v.num("shrink", s.shrink), s.loss = v.num("loss", s.loss);
    return s;
}

void loadLocked()
{
    if (loaded()) return;
    loaded() = true;
    table().clear();
    auto read = [&](const std::string& text) {
        const auto v = dn::json::parse(text);
        if (!v || !v->isObject()) return false;
        if (const Json* list = v->get("processes"))
            for (const Json& e : list->items)
                if (!e.str("id").empty()) table().push_back(readStandard(e));
        defaultId() = v->str("default_process", "casting");
        return !table().empty();
    };
    if (!read(jewelryTableText("production"))) {
        table().clear();
        table().push_back(Standard{});  // the built-in casting numbers
    }
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string fmt(double v, int d = 2)
{
    if (!std::isfinite(v)) return "?";
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}
std::string pointText(const ON_3dPoint& p) { return "(" + fmt(p.x, 3) + ", " + fmt(p.y, 3) + ", " + fmt(p.z, 3) + ")"; }

// ---------------------------------------------------------------- roles

bool isRole(const std::string& r, std::initializer_list<const char*> list)
{
    for (const char* x : list)
        if (r == x) return true;
    return false;
}
bool holderRole(const std::string& r) { return isRole(r, {"prong", "bezel", "rim", "head", "setting", "bead", "claw", "basket", "gallery", "seat"}); }
bool wireRole(const std::string& r) { return isRole(r, {"wire", "scroll", "twisted", "rope", "link", "filigree", "tendril", "loop", "chain"}); }
bool postRole(const std::string& r) { return isRole(r, {"post", "pin"}); }
bool beadRole(const std::string& r) { return isRole(r, {"bead", "granule"}); }
bool bezelRole(const std::string& r) { return isRole(r, {"bezel", "rim"}); }
bool bodyRole(const std::string& r) { return !holderRole(r) && !wireRole(r) && !postRole(r) && !beadRole(r) && !isRole(r, {"inlay", "relief", "facet", "leaf"}); }

// ---------------------------------------------------------------- the piece, read once

struct Metal {
    int index = -1;
    std::string role, name;
    std::shared_ptr<const ON_Geometry> g;
    SolidMesh mesh;
    bool closed = false;
    int unit = 0;
    // Wall samples (ProductionMesh's wallRays), made once, when first asked.
    using Ray = production::WallRay;
    mutable std::vector<Ray> rays;
    mutable bool rayed = false;
    const std::vector<Ray>& samples() const
    {
        if (!rayed) rays = production::wallRays(mesh, 1500), rayed = true;
        return rays;
    }
};

struct Stone {
    int index = -1;
    std::string name;
    GemInfo info;
    double k = 1;  // model units per mm of this gem
    std::vector<ON_2dPoint> outline;  // mm, in its frame
    double girdleTop = 0, tableTop = 0, culet = 0;
    SolidMesh mesh;
    ON_3dPoint at(double x, double y, double z) const
    {
        return info.frame.origin + info.frame.xaxis * (x * k) + info.frame.yaxis * (y * k) + info.frame.zaxis * (z * k);
    }
    // A model point in the frame, in mm.
    ON_3dPoint local(const ON_3dPoint& p) const
    {
        const ON_3dVector v = p - info.frame.origin;
        return ON_3dPoint((v * info.frame.xaxis) / k, (v * info.frame.yaxis) / k, (v * info.frame.zaxis) / k);
    }
    // The girdle's distance from the middle at an angle (mm).
    double radiusAt(double ang) const
    {
        const ON_2dVector d(std::cos(ang), std::sin(ang));
        double best = 0;
        for (size_t i = 0; i < outline.size(); ++i) {
            const ON_2dPoint a = outline[i], b = outline[(i + 1) % outline.size()];
            // Ray from the origin along d meets segment ab.
            const ON_2dVector e = b - a;
            const double den = d.x * e.y - d.y * e.x;
            if (std::abs(den) < 1e-14) continue;
            const double t = (a.x * e.y - a.y * e.x) / den;
            const double u = (a.x * d.y - a.y * d.x) / den;
            if (t > 0 && u >= -1e-9 && u <= 1 + 1e-9) best = std::max(best, t);
        }
        return best;
    }
    double width() const { return info.spec.width; }
    std::string label() const
    {
        std::string cut = gemCutName(info.spec.cut);
        for (char& c : cut) c = char(std::tolower(static_cast<unsigned char>(c)));
        return name + " (" + fmt(info.spec.width, 2) + " mm " + cut + ")";
    }
};

struct Ctx {
    const Piece& p;
    const Standard& s;
    const Options& o;
    Report& r;
    double k = 1;  // model units per mm
    std::vector<Metal> metals;
    std::vector<Stone> stones;
    std::map<int, int> metalOf;  // part index -> metals index
    mutable std::vector<std::vector<size_t>> neighbours;  // per metal part: the others whose boxes meet it
    // Touching groups per unit (worked out once: connected and the sprues both need them).
    mutable std::map<int, std::vector<std::vector<int>>> groupsByUnit;
    mutable bool grouped = false;
    mutable std::vector<std::vector<int>> allGroups;
    double mm(double model) const { return model / k; }
    void add(Item it)
    {
        if (it.level == "fail") ++r.fails;
        if (it.level == "warn") ++r.warns;
        r.items.push_back(std::move(it));
    }
};

Item item(const std::string& check, const std::string& level, const std::string& text)
{
    Item i;
    i.check = check, i.level = level, i.text = text;
    return i;
}

// The parts of other metal at p (other than `skip`).
bool insideOtherMetal(const Ctx& c, size_t skip, const ON_3dPoint& p)
{
    // The parts whose boxes meet this one's (worked out once).
    if (c.neighbours.size() != c.metals.size()) {
        c.neighbours.assign(c.metals.size(), {});
        const double pad = 0.1 * c.k;
        for (size_t i = 0; i < c.metals.size(); ++i) {
            ON_BoundingBox a = c.metals[i].mesh.box();
            a.m_min -= ON_3dVector(pad, pad, pad), a.m_max += ON_3dVector(pad, pad, pad);
            for (size_t j = 0; j < c.metals.size(); ++j) {
                ON_BoundingBox meet;
                if (j != i && !c.metals[j].mesh.empty() && meet.Intersection(a, c.metals[j].mesh.box())) c.neighbours[i].push_back(j);
            }
        }
    }
    for (size_t j : c.neighbours[skip]) {
        if (!c.metals[j].mesh.box().IsPointIn(p)) continue;
        if (c.metals[j].mesh.inside(p)) return true;
    }
    return false;
}

// The samples of a part's walls (ThicknessAnalysis's rays), those where it meets or overlaps another part left out.
struct WallSamples {
    bool measured = false;
    std::string why;
    std::vector<double> t, area;  // model units
    std::vector<ON_3dPoint> at;
    double totalArea = 0;
    double doubledArea = 0;  // faces with another face right behind them (under 0.01 mm): doubled, not a wall
    ON_3dPoint doubledAt;
};
WallSamples wallSamples(const Ctx& c, size_t mi)
{
    WallSamples w;
    const Metal& m = c.metals[mi];
    if (!m.closed) {
        w.why = "not a closed solid";
        return w;
    }
    const double step = 0.03 * c.k;
    for (const auto& r : m.samples()) {
        w.totalArea += r.area;
        if (!std::isfinite(r.t) || r.t <= 0) continue;
        if (r.t < 0.03 * c.k) {
            if (w.doubledArea == 0) w.doubledAt = r.p;
            w.doubledArea += r.area;
            continue;
        }
        // Covered by another part (a face where two parts meet or overlap), or the wall going on into another part.
        if (insideOtherMetal(c, mi, r.p + r.n * step) || insideOtherMetal(c, mi, r.p - r.n * (r.t + step))) continue;
        w.t.push_back(r.t), w.area.push_back(r.area), w.at.push_back(r.p);
    }
    w.measured = true;
    return w;
}

// The area-weighted share-th value of the samples (0.2: a fifth of the surface is thinner).
double quantile(const WallSamples& w, double share, size_t* which = nullptr)
{
    if (w.t.empty()) return NAN;
    std::vector<size_t> order(w.t.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return w.t[a] < w.t[b]; });
    double total = 0;
    for (double a : w.area) total += a;
    double run = 0;
    for (size_t i : order) {
        run += w.area[i];
        if (run >= share * total) {
            if (which) *which = i;
            return w.t[i];
        }
    }
    if (which) *which = order.back();
    return w.t[order.back()];
}

bool near(const ON_BoundingBox& a, const ON_BoundingBox& b, double pad);

// Whether a prong holds a stone: somewhere between the culet and a little over the table it comes to (or into) the
// stone's outline.
double approach(const Stone& st, const Metal& m)
{
    double closest = INFINITY;
    for (const ON_3dPoint& q : m.mesh.points()) {
        const ON_3dPoint l = st.local(q);
        if (l.z < st.culet - 0.2 || l.z > st.tableTop + 2.5) continue;
        closest = std::min(closest, std::hypot(l.x, l.y) - st.radiusAt(std::atan2(l.y, l.x)));
    }
    return closest;
}
bool holds(const Stone& st, const Metal& m)
{
    if (!near(st.mesh.box(), m.mesh.box(), 0.6 * st.k)) return false;
    return approach(st, m) <= 0.05;
}

// ---------------------------------------------------------------- walls and diameters

void checkWalls(Ctx& c)
{
    struct Kind {
        std::string check, what;
        double limit;
    };
    std::map<std::string, std::vector<Item>> found;
    std::map<std::string, int> checked;
    std::map<std::string, double> worst;  // the thinnest of each kind (pass lines)
    int marks = 0;
    for (size_t mi = 0; mi < c.metals.size(); ++mi) {
        const Metal& m = c.metals[mi];
        Kind k{"wall", "wall", c.s.minWall};
        double share = 0;  // 0: the thinnest sample; else a quantile (a diameter)
        if (m.role == "prong") k = {"prong", "diameter", c.s.minProng}, share = 0.5;
        else if (wireRole(m.role)) k = {"wire", "diameter", c.s.minWire}, share = 0.5;
        else if (postRole(m.role)) k = {"post", "diameter", c.s.minPost}, share = 0.5;
        else if (beadRole(m.role)) k = {"bead", "diameter", c.s.minBead}, share = 0.5;
        else if (bezelRole(m.role)) k = {"wall", "bezel wall", c.s.minBezelWall};
        // Card 66E-2: tool marks drawn as slivers on a face (engraved lines, punched dots, chased relief) stand for work in the metal
        // they sit on; they are that face's texture, not walls. One left standing on nothing is measured as any part.
        if (isRole(m.role, {"engraved", "punch", "relief"})) {
            bool on = false;
            const auto& pts = m.mesh.points();
            for (size_t i = 0; i < pts.size() && !on; i += std::max<size_t>(1, pts.size() / 60)) on = insideOtherMetal(c, mi, pts[i]);
            if (on) {
                ++marks;
                continue;
            }
        }
        const WallSamples w = wallSamples(c, mi);
        if (!w.measured) {
            Item it = item("wall", "warn", m.name + ": " + w.why + ", its walls not measured (MakeReady repairs meshes; a polysurface needs Join or Cap)");
            it.part = m.name, it.partIndex = m.index;
            found["wall"].push_back(it);
            continue;
        }
        if (w.doubledArea > 0 && w.doubledArea > 0.002 * w.totalArea) {
            Item it = item("wall", "warn",
                           m.name + ": " + fmt(100 * w.doubledArea / std::max(w.totalArea, 1e-300), 1) + " % of its surface has another face right behind it (under 0.03 mm), from " +
                               pointText(w.doubledAt) + ": faces doubled inside the solid (not a wall; a mesh made from it needs them gone)");
            it.part = m.name, it.partIndex = m.index, it.hasAt = true, it.at = w.doubledAt;
            found["wall"].push_back(it);
        }
        if (w.t.empty()) continue;  // wholly inside other parts
        ++checked[k.check];
        // A prong's limit grows with its stone.
        double limit = k.limit;
        if (k.check == "prong") {
            // The stones it holds: a small stone's prong may be thinner, a large one's must be thicker.
            double widest = 0;
            for (const Stone& st : c.stones)
                if (holds(st, m)) widest = std::max(widest, st.width());
            limit = widest > 0 && widest < c.s.smallStone ? c.s.minProngSmall : limit;
            limit = std::max(limit, c.s.prongRatio * widest);
        }
        size_t at = 0;
        double v = 0;
        if (share > 0) {
            v = c.mm(quantile(w, share, &at));
        } else {
            for (size_t i = 0; i < w.t.size(); ++i)
                if (i == 0 || w.t[i] < w.t[at]) at = i;
            v = c.mm(w.t[at]);
        }
        worst[k.check] = worst.count(k.check) ? std::min(worst[k.check], v) : v;
        if (v + 0.005 >= limit) {  // within 5 microns: the limit itself
            // A wall: thin over a large share of the part, below what a workshop likes.
            if (k.check == "wall" && !bezelRole(m.role) && c.s.goodWall > limit) {
                double thin = 0;
                for (size_t i = 0; i < w.t.size(); ++i)
                    if (c.mm(w.t[i]) < c.s.goodWall) thin += w.area[i];
                const double frac = w.totalArea > 0 ? thin / w.totalArea : 0;
                if (frac > 0.25) {
                    Item it = item("wall", "warn",
                                   m.name + ": " + fmt(100 * frac, 0) + " % of it is under " + fmt(c.s.goodWall) + " mm (thinnest " + fmt(v) + " mm at " + pointText(w.at[at]) +
                                       "): " + std::string(c.s.casts() ? "it casts" : "it can be made") + ", but thicker is safer");  // card 66G: hand work is not cast
                    it.part = m.name, it.partIndex = m.index, it.value = v, it.limit = c.s.goodWall, it.by = c.s.goodWall - v;
                    it.hasAt = true, it.at = w.at[at];
                    found["wall"].push_back(it);
                }
            }
            continue;
        }
        // Thinner than the limit: how much of it.
        double thin = 0;
        for (size_t i = 0; i < w.t.size(); ++i)
            if (c.mm(w.t[i]) < limit) thin += w.area[i];
        const double frac = w.totalArea > 0 ? thin / w.totalArea : 0;
        // A sliver at an edge (under 2 % of the part) is a feather edge, not the wall.
        const bool sliver = share == 0 && frac < 0.02;
        // A bezel's lip leaning in over its stone is modelled already pushed over: thin by design, cast upright.
        if (bezelRole(m.role) && share == 0) {
            double lipArea = 0, bodyThin = INFINITY;
            size_t bodyAt = 0;
            for (size_t i = 0; i < w.t.size(); ++i) {
                bool lip = false;
                for (const Stone& st : c.stones) {
                    const ON_3dPoint l = st.local(w.at[i]);
                    if (l.z > st.girdleTop - 0.02 && std::hypot(l.x, l.y) < st.radiusAt(std::atan2(l.y, l.x)) + 0.6) lip = true;
                }
                if (lip && c.mm(w.t[i]) < limit) lipArea += w.area[i];
                if (!lip && c.mm(w.t[i]) < bodyThin) bodyThin = c.mm(w.t[i]), bodyAt = i;
            }
            if (lipArea >= 0.9 * thin && (!std::isfinite(bodyThin) || bodyThin + 0.005 >= limit)) {
                Item it = item("wall", "warn",
                               m.name + ": its lip over the stone thins to " + fmt(v) + " mm at " + pointText(w.at[at]) +
                                   ": modelled pushed over the stone already; cast it standing upright (" + fmt(std::isfinite(bodyThin) ? bodyThin : limit) +
                                   " mm wall) and push it over when setting");
                it.part = m.name, it.partIndex = m.index, it.value = v, it.limit = limit, it.by = limit - v, it.hasAt = true, it.at = w.at[at];
                found["wall"].push_back(it);
                (void)bodyAt;
                continue;
            }
            // The wall itself is thin: say so by the wall (the lip below it is thinner by design).
            if (lipArea > 0 && std::isfinite(bodyThin) && bodyThin + 0.005 < limit) {
                double bodyArea = 0;
                for (size_t i = 0; i < w.t.size(); ++i) bodyArea += c.mm(w.t[i]) < limit ? w.area[i] : 0;
                bodyArea -= lipArea;
                Item it = item("wall", "fail",
                               m.name + ": bezel wall " + fmt(bodyThin) + " mm at " + pointText(w.at[bodyAt]) + ", " + fmt(limit - bodyThin) + " under the " + fmt(limit) + " mm " +
                                   c.s.id + " needs (" + fmt(100 * std::max(0.0, bodyArea) / std::max(w.totalArea, 1e-300), 0) +
                                   " % of its surface; its lip over the stone, modelled pushed over, thins to " + fmt(v) + ")");
                it.part = m.name, it.partIndex = m.index, it.value = bodyThin, it.limit = limit, it.by = limit - bodyThin, it.hasAt = true, it.at = w.at[bodyAt];
                found["wall"].push_back(it);
                continue;
            }
        }
        Item it = item(k.check, sliver ? "warn" : "fail",
                       m.name + ": " + k.what + " " + fmt(v) + " mm at " + pointText(w.at[at]) + ", " + fmt(limit - v) + " under the " + fmt(limit) + " mm " + c.s.id +
                           " needs" + (share == 0 ? " (" + fmt(100 * frac, frac < 0.1 ? 1 : 0) + " % of its surface)" : "") + (sliver ? "; only a sliver at an edge" : ""));
        it.part = m.name, it.partIndex = m.index, it.value = v, it.limit = limit, it.by = limit - v, it.hasAt = true, it.at = w.at[at];
        found[k.check].push_back(it);
    }
    if (marks) c.add(item("wall", "info", std::to_string(marks) + " tool mark(s) (engraved lines, punched dots, chased relief) on the faces they sit on: their texture, not walls"));
    const std::vector<std::pair<std::string, std::string>> kinds = {
        {"wall", "walls"}, {"prong", "prongs"}, {"wire", "wires"}, {"post", "posts and pins"}, {"bead", "beads"}};
    for (const auto& [check, plural] : kinds) {
        auto& v = found[check];
        std::sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return (a.level == "fail") > (b.level == "fail") || (a.level == b.level && a.by > b.by); });
        int listed = 0;
        for (auto& it : v)
            if (listed++ < c.o.most) c.add(it);
        if (int(v.size()) > c.o.most) c.add(item(check, "info", "and " + std::to_string(v.size() - size_t(c.o.most)) + " more " + plural + " like these"));
        const bool anyFail = std::any_of(v.begin(), v.end(), [](const Item& i) { return i.level == "fail"; });
        if (checked[check] > 0 && !anyFail) {
            Item it = item(check, "pass", std::to_string(checked[check]) + " " + (checked[check] == 1 ? check : plural) + " checked, the thinnest " + fmt(worst[check]) + " mm");
            it.value = worst[check];
            c.add(it);
        }
    }
}

// ---------------------------------------------------------------- stones

// Points where a mesh crosses a plane.
std::vector<ON_3dPoint> sectionPoints(const SolidMesh& m, const ON_Plane& pl)
{
    std::vector<ON_3dPoint> out;
    const auto& P = m.points();
    for (const auto& f : m.triangles()) {
        double d[3];
        for (int i = 0; i < 3; ++i) d[i] = pl.DistanceTo(P[size_t(f[size_t(i)])]);
        for (int i = 0; i < 3; ++i) {
            const int j = (i + 1) % 3;
            if ((d[i] < 0) != (d[j] < 0)) {
                const double t = d[i] / (d[i] - d[j]);
                out.push_back(P[size_t(f[size_t(i)])] + t * (P[size_t(f[size_t(j)])] - P[size_t(f[size_t(i)])]));
            }
        }
    }
    return out;
}

double angDiff(double a, double b)
{
    double d = std::fmod(a - b, 2 * ON_PI);
    if (d > ON_PI) d -= 2 * ON_PI;
    if (d < -ON_PI) d += 2 * ON_PI;
    return std::abs(d);
}

bool near(const ON_BoundingBox& a, const ON_BoundingBox& b, double pad)
{
    ON_BoundingBox x = a;
    x.m_min -= ON_3dVector(pad, pad, pad), x.m_max += ON_3dVector(pad, pad, pad);
    ON_BoundingBox m;
    return m.Intersection(x, b);
}

void checkStones(Ctx& c)
{
    int gapPairs = 0;
    std::vector<Item> gaps, seats, throughs, bites, grips, syms;
    double closest = INFINITY;
    // Stone and stone.
    for (size_t i = 0; i < c.stones.size(); ++i)
        for (size_t j = i + 1; j < c.stones.size(); ++j) {
            const Stone& a = c.stones[i];
            const Stone& b = c.stones[j];
            if (!near(a.mesh.box(), b.mesh.box(), (c.s.stoneGap + 0.5) * c.k)) continue;
            ++gapPairs;
            // The girdles' nearest points; overlapping when one's girdle is inside the other.
            double best = INFINITY, deepest = 0;
            ON_3dPoint where;
            for (const auto& q : a.outline) {
                const ON_3dPoint pa = a.at(q.x, q.y, 0);
                ON_3dPoint nb;
                const double d = c.mm(b.mesh.distance(pa, &nb));
                if (b.mesh.inside(pa)) {
                    if (d > deepest) deepest = d, where = pa;
                } else if (d < best) {
                    best = d, where = ON_3dPoint(0.5 * (ON_3dVector(pa) + ON_3dVector(nb)));
                }
            }
            const double gap = deepest > 0 ? -deepest : best;
            closest = std::min(closest, gap);
            if (gap + 1e-9 < c.s.stoneGap) {
                Item it = item("stone_gap", "fail",
                               gap < 0 ? a.label() + " and " + b.label() + " overlap by " + fmt(-gap) + " mm at " + pointText(where) + " (they need " + fmt(c.s.stoneGap) + " mm between them)"
                                       : a.label() + " and " + b.label() + " are " + fmt(gap) + " mm apart at " + pointText(where) + ", " + fmt(c.s.stoneGap - gap) + " short of " +
                                             fmt(c.s.stoneGap) + " mm");
                it.part = a.name + " / " + b.name, it.partIndex = a.index, it.value = gap, it.limit = c.s.stoneGap, it.by = c.s.stoneGap - gap;
                it.hasAt = true, it.at = where;
                gaps.push_back(it);
            }
        }
    // Stone and metal.
    for (const Stone& st : c.stones) {
        const double gt = st.girdleTop;
        std::vector<size_t> nearMetal;
        for (size_t mi = 0; mi < c.metals.size(); ++mi)
            if (!c.metals[mi].mesh.empty() && near(st.mesh.box(), c.metals[mi].mesh.box(), 0.6 * c.k)) nearMetal.push_back(mi);
        // Buried: crown and pavilion points inside metal that is not a setting.
        double crownDeep = 0, pavDeep = 0;
        ON_3dPoint crownAt, pavAt;
        std::string crownIn, pavIn;
        int crownPart = -1, pavPart = -1;
        for (size_t mi : nearMetal) {
            const Metal& m = c.metals[mi];
            if (holderRole(m.role)) continue;
            auto probe = [&](double x, double y, double z, bool crown) {
                const ON_3dPoint q = st.at(x, y, z);
                if (!m.mesh.box().IsPointIn(q) || !m.mesh.inside(q)) return;
                const double d = c.mm(m.mesh.distance(q));
                if (crown && d > crownDeep) crownDeep = d, crownAt = q, crownIn = m.name, crownPart = m.index;
                if (!crown && d > pavDeep) pavDeep = d, pavAt = q, pavIn = m.name, pavPart = m.index;
            };
            for (size_t n = 0; n < st.outline.size(); n += std::max<size_t>(1, st.outline.size() / 24)) {
                const ON_2dPoint q = st.outline[n];
                probe(q.x * 0.97, q.y * 0.97, 0, true);
                probe(q.x * 0.75, q.y * 0.75, gt + 0.5 * (st.tableTop - gt), true);
                probe(q.x * 0.66, q.y * 0.66, st.culet * 0.33, false);
                probe(q.x * 0.33, q.y * 0.33, st.culet * 0.66, false);
            }
            probe(0, 0, st.tableTop * 0.98, true);
            probe(0, 0, st.culet * 0.98, false);
        }
        if (crownDeep > c.s.holderBite) {
            Item it = item("stone_seat", "fail",
                           st.label() + " is buried " + fmt(crownDeep) + " mm deep in " + crownIn + " at " + pointText(crownAt) + " (its girdle and crown must stand free: " +
                               fmt(crownDeep - c.s.holderBite) + " past the " + fmt(c.s.holderBite) + " mm a seat may cover)");
            it.part = st.name, it.partIndex = st.index, it.value = crownDeep, it.limit = c.s.holderBite, it.by = crownDeep - c.s.holderBite, it.hasAt = true, it.at = crownAt;
            seats.push_back(it);
        } else if (pavDeep > 0.05) {
            Item it = item("stone_seat", "warn",
                           st.label() + ": its pavilion sits " + fmt(pavDeep) + " mm deep in " + pavIn + " at " + pointText(pavAt) +
                               ": its seat is not cut (GemCutter or CutFor makes it before casting)");
            it.part = st.name, it.partIndex = st.index, it.value = pavDeep, it.by = pavDeep, it.hasAt = true, it.at = pavAt;
            seats.push_back(it);
        }
        (void)crownPart, (void)pavPart;
        // Through: the line from the girdle's middle down to the culet runs into metal and out again before the culet.
        {
            const ON_3dPoint top = st.at(0, 0, 0);
            ON_3dVector down = -st.info.frame.zaxis;
            down.Unitize();
            const double reach = -st.culet * st.k;
            for (size_t mi : nearMetal) {
                const Metal& m = c.metals[mi];
                if (holderRole(m.role)) continue;
                const auto x = m.mesh.crossings(top, down, reach * 1.5);
                const bool startIn = m.mesh.inside(top + down * (1e-4 * c.k));
                // The last way out before the culet, after being inside.
                double out = -1;
                bool in = startIn;
                for (const auto& h : x) {
                    if (h.entering) in = true;
                    else if (in) out = h.t, in = false;
                    if (h.t > reach) break;
                }
                if (out > 0 && out < reach - 0.02 * c.k && !in) {
                    const double by = c.mm(reach - out);
                    const ON_3dPoint culet = st.at(0, 0, st.culet);
                    Item it = item("stone_through", "fail",
                                   st.label() + " pokes " + fmt(by) + " mm out through the back of " + m.name + ": its culet is at " + pointText(culet) +
                                       ", the metal ends " + fmt(by) + " mm above it (cut a seat through, or set it higher)");
                    it.part = st.name, it.partIndex = st.index, it.value = by, it.limit = 0, it.by = by, it.hasAt = true, it.at = culet;
                    throughs.push_back(it);
                    break;
                }
            }
        }
        // Holders: how far each reaches into the stone at the girdle, and the prongs' grip.
        ON_Plane girdle(st.at(0, 0, 0), st.info.frame.xaxis, st.info.frame.yaxis);
        struct ProngAt {
            double ang = 0, top = 0, over = -INFINITY;
            ON_3dPoint topAt;
            std::string name;
            int index = -1;
        };
        std::vector<ProngAt> prongs;
        for (size_t mi : nearMetal) {
            const Metal& m = c.metals[mi];
            if (!holderRole(m.role)) continue;
            // Bite: at the girdle's plane, the holder's points inside the outline.
            double bite = 0, nearest = INFINITY;
            ON_3dPoint biteAt;
            double angSum = 0, angCos = 0, angSin = 0;
            int angN = 0;
            for (const ON_3dPoint& q : sectionPoints(m.mesh, girdle)) {
                const ON_3dPoint l = st.local(q);
                const double ang = std::atan2(l.y, l.x), r = std::hypot(l.x, l.y), R = st.radiusAt(ang);
                nearest = std::min(nearest, r - R);
                if (R - r > bite) bite = R - r, biteAt = q;
                angCos += std::cos(ang), angSin += std::sin(ang), ++angN;
                (void)angSum;
            }
            if (bite > c.s.holderBite + 0.01 && bite < 0.9 * st.width() / 2) {
                Item it = item("holder_bite", "fail",
                               m.name + " cuts " + fmt(bite) + " mm into " + st.label() + " at its girdle " + pointText(biteAt) + ", " + fmt(bite - c.s.holderBite) + " past the " +
                                   fmt(c.s.holderBite) + " mm notch allowed");
                it.part = m.name, it.partIndex = m.index, it.value = bite, it.limit = c.s.holderBite, it.by = bite - c.s.holderBite, it.hasAt = true, it.at = biteAt;
                bites.push_back(it);
            }
            if (m.role != "prong") continue;
            // A prong of this stone: it comes within a prong's width of the girdle somewhere from the culet to the table.
            ProngAt pa;
            pa.name = m.name, pa.index = m.index;
            double closest2 = INFINITY;
            double cx = 0, cy = 0;
            int cn = 0;
            pa.top = -INFINITY;
            for (const ON_3dPoint& q : m.mesh.points()) {
                const ON_3dPoint l = st.local(q);
                if (l.z < st.culet - 0.2 || l.z > st.tableTop + 2.5) continue;
                const double ang = std::atan2(l.y, l.x), r = std::hypot(l.x, l.y);
                const double R = st.radiusAt(ang);
                closest2 = std::min(closest2, r - R);
                if (std::abs(l.z) < 0.6 + st.girdleTop) cx += l.x, cy += l.y, ++cn;
                if (l.z > pa.top) pa.top = l.z, pa.topAt = q;
                if (l.z > gt) pa.over = std::max(pa.over, R - r);
            }
            if (!(closest2 <= 0.05) || angN + cn == 0) continue;  // not one of its prongs
            pa.ang = cn > 0 ? std::atan2(cy, cx) : std::atan2(angSin, angCos);
            prongs.push_back(pa);
        }
        // How many hold it well: a prong only a little short over the edge is a warning while three others hold.
        // Over the edge: grip_over, less on a small stone (6 % of its width).
        const double needOver = std::min(c.s.gripOver, 0.06 * st.width());
        int gripping = 0;
        for (const ProngAt& pa : prongs) gripping += pa.top >= gt + c.s.gripAbove - 0.01 && pa.over >= needOver - 0.01;
        for (const ProngAt& pa : prongs) {
            if (pa.top < gt + c.s.gripAbove - 0.01) {
                const double by = gt + c.s.gripAbove - pa.top;
                Item it = item("grip", "fail",
                               pa.name + " of " + st.label() + " ends " + (pa.top < gt ? fmt(gt - pa.top) + " mm below the girdle's top" : fmt(pa.top - gt) + " mm above the girdle") +
                                   " at " + pointText(pa.topAt) + ": it must reach " + fmt(c.s.gripAbove) + " mm above it to hold the stone (" + fmt(by) + " short)");
                it.part = pa.name, it.partIndex = pa.index, it.value = pa.top - gt, it.limit = c.s.gripAbove, it.by = by, it.hasAt = true, it.at = pa.topAt;
                grips.push_back(it);
            } else if (pa.over < needOver - 0.01) {
                const double by = needOver - std::max(pa.over, -10.0);
                const bool others = gripping >= 3;
                Item it = item("grip", others ? "warn" : "fail",
                               pa.name + " of " + st.label() + " reaches " + (pa.over < 0 ? "no way" : fmt(pa.over) + " mm") + " in over the girdle's edge at " + pointText(pa.topAt) +
                                   " (it needs " + fmt(needOver) + " mm over it to hold the stone; " + fmt(by) + " short" +
                                   (others ? "; " + std::to_string(gripping) + " other prongs hold it)" : std::string(")")));
                it.part = pa.name, it.partIndex = pa.index, it.value = pa.over, it.limit = needOver, it.by = by, it.hasAt = true, it.at = pa.topAt;
                grips.push_back(it);
            }
        }
        // Symmetry: three or more prongs round a stone of 2.5 mm or more.
        if (prongs.size() >= 3 && st.width() >= 2.5) {
            const size_t n = prongs.size();
            std::vector<double> a;
            for (const auto& pa : prongs) a.push_back(pa.ang);
            std::vector<size_t> order(n);
            for (size_t i = 0; i < n; ++i) order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return a[x] < a[y]; });
            // Even: the best turn of an even spacing.
            double sx = 0, sy = 0;
            for (size_t i = 0; i < n; ++i) {
                const double off = a[order[i]] - 2 * ON_PI * double(i) / double(n);
                sx += std::cos(off), sy += std::sin(off);
            }
            const double turn = std::atan2(sy, sx);
            double even = 0;
            size_t evenWorst = 0;
            for (size_t i = 0; i < n; ++i) {
                const double d = angDiff(a[order[i]], turn + 2 * ON_PI * double(i) / double(n));
                if (d > even) even = d, evenWorst = order[i];
            }
            // Mirrored across the stone's x or y axis.
            auto mirrored = [&](bool acrossX, size_t& worstOut) {
                double worstD = 0;
                for (size_t i = 0; i < n; ++i) {
                    const double want = acrossX ? -a[i] : ON_PI - a[i];
                    double best = INFINITY;
                    for (size_t j = 0; j < n; ++j) best = std::min(best, angDiff(a[j], want));
                    if (best / 2 > worstD) worstD = best / 2, worstOut = i;
                }
                return worstD;
            };
            size_t wx = 0, wy = 0;
            const double mx = mirrored(true, wx), my = mirrored(false, wy);
            double dev = even;
            size_t worst = evenWorst;
            std::string how = "an even spacing";
            if (mx < dev) dev = mx, worst = wx, how = "a mirror image across the stone";
            if (my < dev) dev = my, worst = wy, how = "a mirror image across the stone";
            const double devDeg = dev * 180 / ON_PI;
            double lo = INFINITY, hi = -INFINITY;
            size_t lowest = 0;
            for (size_t i = 0; i < n; ++i) {
                if (prongs[i].top < lo) lo = prongs[i].top, lowest = i;
                hi = std::max(hi, prongs[i].top);
            }
            if (devDeg > c.s.symmetryDeg) {
                Item it = item("symmetry", "fail",
                               "the " + std::to_string(n) + " prongs of " + st.label() + " stand up to " + fmt(devDeg, 0) + " degrees off " + how + " (" + fmt(c.s.symmetryDeg, 0) +
                                   " allowed, " + fmt(devDeg - c.s.symmetryDeg, 0) + " too many): " + prongs[worst].name + " at " + pointText(prongs[worst].topAt));
                it.part = prongs[worst].name, it.partIndex = prongs[worst].index, it.value = devDeg, it.limit = c.s.symmetryDeg, it.by = devDeg - c.s.symmetryDeg, it.unit = "deg";
                it.hasAt = true, it.at = prongs[worst].topAt;
                syms.push_back(it);
            } else if (hi - lo > c.s.heightSpread) {
                Item it = item("symmetry", "warn",
                               "the prongs of " + st.label() + " differ " + fmt(hi - lo) + " mm in height (" + fmt(c.s.heightSpread) + " allowed): " + prongs[lowest].name +
                                   " is the lowest, at " + pointText(prongs[lowest].topAt));
                it.part = prongs[lowest].name, it.partIndex = prongs[lowest].index, it.value = hi - lo, it.limit = c.s.heightSpread, it.by = hi - lo - c.s.heightSpread;
                it.hasAt = true, it.at = prongs[lowest].topAt;
                syms.push_back(it);
            } else {
                Item it = item("symmetry", "pass",
                               st.label() + ": " + std::to_string(n) + " prongs within " + fmt(devDeg, 0) + " degrees of " + how + ", tops within " + fmt(hi - lo) + " mm");
                it.part = st.name, it.partIndex = st.index, it.value = devDeg, it.limit = c.s.symmetryDeg, it.unit = "deg";
                syms.push_back(it);
            }
        }
    }
    auto list = [&](std::vector<Item>& v, const std::string& check, const std::string& passText) {
        std::sort(v.begin(), v.end(), [](const Item& a, const Item& b) {
            const int la = a.level == "fail" ? 0 : a.level == "warn" ? 1 : 2, lb = b.level == "fail" ? 0 : b.level == "warn" ? 1 : 2;
            return la != lb ? la < lb : a.by > b.by;
        });
        int listed = 0, passes = 0;
        for (auto& it : v) {
            if (it.level == "pass") {
                ++passes;
                if (passes > 2) continue;
            }
            if (listed++ < c.o.most) c.add(it);
        }
        if (int(v.size()) > c.o.most) c.add(item(check, "info", "and " + std::to_string(v.size() - size_t(c.o.most)) + " more like these"));
        if (v.empty() && !passText.empty()) c.add(item(check, "pass", passText));
    };
    if (c.stones.empty()) return;
    list(gaps, "stone_gap", gapPairs ? std::to_string(gapPairs) + " neighbouring pairs of stones, the closest " + fmt(closest) + " mm apart" : "no stones near each other");
    list(seats, "stone_seat", "no stone buried in metal that is not its setting");
    list(throughs, "stone_through", "no stone pokes out through the metal behind it");
    list(bites, "holder_bite", "no setting cuts into its stone past " + fmt(c.s.holderBite) + " mm");
    int prongStones = 0;
    for (const Metal& m : c.metals) prongStones += m.role == "prong";
    list(grips, "grip", prongStones ? "every prong reaches above its girdle and over its edge" : "");
    list(syms, "symmetry", "");
}

// ---------------------------------------------------------------- the band

void checkBand(Ctx& c)
{
    if (!c.p.hasBand || c.p.innerRadius <= 0 || c.p.innerRadius > 12.5) return;
    if (!c.p.piece.empty() && c.p.piece != "ring" && c.p.piece != "model") return;  // an ear cuff's band is no finger ring  // a ring (up to 25 mm inside), not a bangle or collar
    ON_3dVector ax = c.p.axis.Direction();
    if (!ax.Unitize()) return;
    const ON_3dPoint mid = c.p.axis.PointAt(0.5);
    const double inner = c.p.innerRadius * c.k;
    auto radial = [&](const ON_3dPoint& q, double* along = nullptr) {
        const ON_3dVector v = q - mid;
        const double a = v * ax;
        if (along) *along = a;
        return (v - a * ax).Length();
    };
    // Nothing inside the finger.
    {
        double deepest = 0;
        ON_3dPoint where;
        std::string what;
        int index = -1;
        auto test = [&](const ON_3dPoint& q, const std::string& name, int idx) {
            double a = 0;
            const double r = radial(q, &a);
            if (std::abs(a) > c.p.axis.Length() * 0.5 + 0.5 * c.k) return;
            const double d = c.mm(inner - r);
            if (d > deepest) deepest = d, where = q, what = name, index = idx;
        };
        for (const Metal& m : c.metals)
            for (const auto& q : m.mesh.points()) test(q, m.name, m.index);
        for (const Stone& st : c.stones) {
            for (const auto& q : st.mesh.points()) test(q, st.label(), st.index);
        }
        if (deepest > c.s.fingerClearance) {
            Item it = item("finger", "fail",
                           what + " comes " + fmt(deepest) + " mm inside the ring's inner circle (" + fmt(2 * c.p.innerRadius) + " mm across) at " + pointText(where) +
                               ": it would press into the finger");
            it.part = what, it.partIndex = index, it.value = deepest, it.limit = c.s.fingerClearance, it.by = deepest - c.s.fingerClearance, it.hasAt = true, it.at = where;
            c.add(it);
        } else {
            c.add(item("finger", "pass", "nothing comes inside the " + fmt(2 * c.p.innerRadius) + " mm inner circle"));
        }
    }
    // The inside's section at the bottom of the band (away from the head).
    ON_3dVector down = -ON_3dVector::ZAxis;
    if (!c.p.units.empty()) {
        const ON_3dVector v = c.p.units[0].face.origin - mid;
        down = -(v - (v * ax) * ax);
    }
    down = down - (down * ax) * ax;
    if (!down.Unitize()) return;
    // A little off the very bottom: a turned band's seam often lies there.
    {
        ON_Xform turn;
        turn.Rotation(7.0 * ON_PI / 180.0, ax, ON_3dPoint::Origin);
        down.Transform(turn);
    }
    const ON_Plane plane(mid, ax, down);
    struct Loop {
        std::vector<ON_2dPoint> pts;  // (along, radius) in mm
        std::string name;
        int index = -1;
        std::vector<ON_3dPoint> world;
    };
    std::vector<Loop> loops;
    for (const Metal& m : c.metals) {
        if (!(isRole(m.role, {"shank", "band", "hoop"}) || m.role == "metal")) continue;
        // The band's fine mesh cut by the plane, chained into loops.
        const SolidMesh fine = SolidMesh::of(*m.g, 2);
        std::vector<std::array<int, 4>> quads;
        for (const auto& t : fine.triangles()) quads.push_back({t[0], t[1], t[2], t[2]});
        for (const auto& pts : meshSectionLoops(fine.points(), quads, plane, 1e-4 * c.k)) {
            if (pts.size() < 8) continue;
            Loop l;
            l.name = m.name, l.index = m.index;
            bool downSide = false;
            for (const ON_3dPoint& q : pts) {
                double a = 0;
                const double r = radial(q, &a);
                if (!l.pts.empty() && l.pts.back().DistanceTo(ON_2dPoint(c.mm(a), c.mm(r))) < 1e-6) continue;
                l.pts.push_back(ON_2dPoint(c.mm(a), c.mm(r)));
                l.world.push_back(q);
                downSide = downSide || (q - mid) * down > 0;
            }
            if (l.pts.size() > 2 && l.pts.front().DistanceTo(l.pts.back()) < 1e-6) l.pts.pop_back(), l.world.pop_back();
            if (downSide) loops.push_back(std::move(l));
        }
    }
    // The loop nearest the finger.
    const Loop* best = nullptr;
    double bestR = INFINITY;
    for (const auto& l : loops)
        for (const auto& q : l.pts)
            if (q.y < bestR) bestR = q.y, best = &l;
    if (!best || bestR > c.p.innerRadius + 1.0) return;
    const auto& P = best->pts;
    const size_t n = P.size();
    double rMax = 0;
    for (const auto& q : P) rMax = std::max(rMax, q.y);
    const double band = std::min(0.35, 0.3 * (rMax - bestR));
    // Interior angles along the inside (the loop's own turning, 0.12 mm either side).
    const double area = production::polygonArea(P);
    double minAngle = 180;
    size_t minAt = 0;
    double total = 0;
    std::vector<double> run(n + 1, 0);
    for (size_t i = 0; i < n; ++i) run[i + 1] = run[i] + P[i].DistanceTo(P[(i + 1) % n]), total = run[i + 1];
    auto pointAt = [&](double s) {
        s = std::fmod(s + 4 * total, total);
        const size_t i = size_t(std::upper_bound(run.begin(), run.end(), s) - run.begin()) - 1;
        const size_t j = (i + 1) % n;
        const double seg = run[i + 1] - run[i];
        const double t = seg > 0 ? (s - run[i]) / seg : 0;
        return ON_2dPoint(P[i].x + t * (P[j].x - P[i].x), P[i].y + t * (P[j].y - P[i].y));
    };
    const double reach = 0.12;
    double aLo = INFINITY, aHi = -INFINITY;
    for (size_t i = 0; i < n; ++i) {
        if (P[i].y > bestR + band) continue;
        aLo = std::min(aLo, P[i].x), aHi = std::max(aHi, P[i].x);
        const ON_2dPoint b = pointAt(run[i] - reach), f = pointAt(run[i] + reach);
        ON_2dVector u = P[i] - b, v = f - P[i];
        if (u.Length() < 1e-9 || v.Length() < 1e-9) continue;
        const double turn = std::atan2(u.x * v.y - u.y * v.x, u * v) * 180 / ON_PI;  // left turn positive
        const double interior = 180 - (area > 0 ? turn : -turn);
        if (interior < minAngle) minAngle = interior, minAt = i;
    }
    // The bulge: the middle of the inside nearer the finger than its edges (the outline walked every 0.02 mm).
    std::vector<ON_2dPoint> Q;
    for (double sd = 0; sd < total; sd += 0.02) Q.push_back(pointAt(sd));
    const double w = aHi - aLo;
    auto nearest = [&](double at) {
        double r = INFINITY;
        for (const auto& q : Q)
            if (std::abs(q.x - at) < 0.03 && q.y <= bestR + band) r = std::min(r, q.y);
        return r;
    };
    const double rMid = nearest(0.5 * (aLo + aHi));
    double rEdge = 0;
    int edgeN = 0;
    for (const double at : {aLo + 0.15 * w, aHi - 0.15 * w})
        if (const double r = nearest(at); std::isfinite(r)) rEdge += r, ++edgeN;
    const double dome = edgeN && std::isfinite(rMid) ? rEdge / edgeN - rMid : 0;
    const ON_3dPoint where = best->world[minAt];
    if (minAngle < c.s.edgeAngle) {
        Item it = item("inside_edge", "fail",
                       best->name + ": the inside of the band has a " + fmt(minAngle, 0) + " degree edge at " + pointText(where) + ", " + fmt(c.s.edgeAngle - minAngle, 0) +
                           " degrees sharper than the " + fmt(c.s.edgeAngle, 0) + " allowed: it would cut the finger (round it or use a comfort profile)");
        it.part = best->name, it.partIndex = best->index, it.value = minAngle, it.limit = c.s.edgeAngle, it.by = c.s.edgeAngle - minAngle, it.unit = "deg";
        it.hasAt = true, it.at = where;
        c.add(it);
    } else {
        Item it = item("inside_edge", "pass", best->name + ": the inside's sharpest edge is " + fmt(minAngle, 0) + " degrees (" + fmt(c.s.edgeAngle, 0) + " or more allowed)");
        it.part = best->name, it.partIndex = best->index, it.value = minAngle, it.limit = c.s.edgeAngle, it.unit = "deg";
        c.add(it);
    }
    if (dome >= c.s.comfortDome) {
        Item it = item("comfort", "pass", best->name + ": a comfort fit, the inside bulges " + fmt(dome) + " mm towards the finger");
        it.value = dome, it.limit = c.s.comfortDome, it.part = best->name, it.partIndex = best->index;
        c.add(it);
    } else {
        Item it = item("comfort", "info",
                       best->name + ": a standard fit, not a comfort fit: the inside is flat (bulges " + fmt(std::max(0.0, dome)) + " mm; a comfort fit bulges " +
                           fmt(c.s.comfortDome) + " or more) with " + fmt(minAngle, 0) + " degree edges; easing them a little makes it kinder to wear");
        it.value = dome, it.limit = c.s.comfortDome, it.by = c.s.comfortDome - dome, it.part = best->name, it.partIndex = best->index;
        it.hasAt = true, it.at = where;
        c.add(it);
    }
}

// ---------------------------------------------------------------- whole piece

void checkConnected(Ctx& c)
{
    std::map<int, std::vector<size_t>> byUnit;
    for (size_t i = 0; i < c.metals.size(); ++i)
        if (!c.metals[i].mesh.empty()) byUnit[c.metals[i].unit].push_back(i);
    int floating = 0, separate = 0;
    for (const auto& [unit, idx] : byUnit) {
        std::vector<const SolidMesh*> ms;
        for (size_t i : idx) ms.push_back(&c.metals[i].mesh);
        if (!c.groupsByUnit.count(unit)) c.groupsByUnit[unit] = production::touchingGroups(ms, 0.02 * c.k);
        const auto& groups = c.groupsByUnit[unit];
        for (size_t g = 1; g < groups.size(); ++g) {
            // Fittings made apart by design: a chain's links, an earring's back, a clasp.
            bool apart = false;
            for (int i : groups[g]) apart = apart || isRole(c.metals[idx[size_t(i)]].role, {"link", "back", "clasp", "chain"});
            if (apart) {
                ++separate;
                continue;
            }
            ++floating;
            if (floating > c.o.most) continue;
            // The nearest gap to the main body.
            double gap = INFINITY;
            ON_3dPoint where;
            for (int a : groups[g])
                for (const auto& q : ms[size_t(a)]->points())
                    for (int b : groups[0]) {
                        if (!near(ms[size_t(b)]->box(), ON_BoundingBox(q, q), std::isfinite(gap) ? gap : 1e9)) continue;
                        const double d = ms[size_t(b)]->distance(q, nullptr, nullptr, gap);  // card 75C: no further than the nearest so far
                        if (d < gap) gap = d, where = q;
                    }
            std::string names;
            for (size_t i = 0; i < groups[g].size() && i < 4; ++i) names += (i ? ", " : "") + c.metals[idx[size_t(groups[g][i])]].name;
            if (groups[g].size() > 4) names += " and " + std::to_string(groups[g].size() - 4) + " more";
            Item it = item("connected", "fail",
                           names + (groups[g].size() == 1 ? " floats" : " float") + " free of the rest" + (byUnit.size() > 1 ? " of unit " + std::to_string(unit + 1) : "") + ", " +
                               fmt(c.mm(gap)) + " mm away at " + pointText(where) + ": join it, or it falls off when cast");
            const Metal& first = c.metals[idx[size_t(groups[g][0])]];
            it.part = first.name, it.partIndex = first.index, it.value = c.mm(gap), it.limit = 0, it.by = c.mm(gap), it.hasAt = true, it.at = where;
            c.add(it);
        }
    }
    if (floating > c.o.most) c.add(item("connected", "info", "and " + std::to_string(floating - c.o.most) + " more parts floating free"));
    if (separate) c.add(item("connected", "info", std::to_string(separate) + (separate == 1 ? " fitting" : " fittings") + " (chain links, earring backs, clasps) made apart, as they are meant to be"));
    if (!floating) c.add(item("connected", "pass", "every metal part touches the rest" + std::string(byUnit.size() > 1 ? " of its unit" : "") + (separate ? " (fittings apart)" : "")));
}

void checkOverhangs(Ctx& c)
{
    double low = INFINITY;
    ON_3dVector up = c.o.up;
    if (!up.Unitize()) up = ON_3dVector::ZAxis;
    for (const Metal& m : c.metals)
        for (const auto& q : m.mesh.points()) low = std::min(low, ON_3dVector(q) * up);
    const double limitDeg = c.s.overhangDeg > 0 ? c.s.overhangDeg : 45;
    double area = 0, worstDeg = 0, regionArea = 0;
    int regions = 0;
    ON_3dPoint where;
    std::string where_part;
    int wherePart = -1;
    for (size_t mi = 0; mi < c.metals.size(); ++mi) {
        const Metal& m = c.metals[mi];
        if (m.mesh.empty()) continue;
        const auto o = production::overhangs(m.mesh, up, limitDeg, 0.05 * c.k, low);
        if (o.triangles.empty()) continue;
        // Faces inside other parts do not hang in the air; nor faces on the bed.
        double a = 0;
        for (size_t t : o.triangles) {
            const ON_3dPoint q = m.mesh.centre(t);
            if (ON_3dVector(q) * up <= low + 0.05 * c.k) continue;
            if (insideOtherMetal(c, mi, q - up * (0.03 * c.k))) continue;
            a += m.mesh.area(t);
        }
        if (a <= 0) continue;
        area += a, regions += o.regions, worstDeg = std::max(worstDeg, o.worstDeg);
        if (o.worstRegionArea > regionArea) regionArea = o.worstRegionArea, where = o.worst, where_part = m.name, wherePart = m.index;
    }
    const double mm2 = area / (c.k * c.k);
    if (mm2 < 0.05) {
        c.add(item("overhang", "pass", "nothing hangs over past " + fmt(limitDeg, 0) + " degrees from the vertical (as it lies, +Z up)"));
        return;
    }
    const bool printed = c.s.overhangDeg > 0;
    Item it = item("overhang", printed && c.s.supports ? "warn" : "info",
                   fmt(mm2, 1) + " mm2 hangs over past " + fmt(limitDeg, 0) + " degrees from the vertical (+Z up, as it lies), the steepest " + fmt(worstDeg, 0) + " degrees, in " +
                       std::to_string(regions) + (regions == 1 ? " patch" : " patches") + "; the largest, " + fmt(regionArea / (c.k * c.k), 1) + " mm2, under " + where_part + " at " +
                       pointText(where) + (printed ? ": supports needed there (MakeReady adds them)" : ": casting does not mind, a printed pattern needs supports there"));
    it.part = where_part, it.partIndex = wherePart, it.value = mm2, it.unit = "mm2", it.limit = 0, it.by = mm2, it.hasAt = true, it.at = where;
    c.add(it);
}

}  // namespace

// ---------------------------------------------------------------- public

const std::vector<Standard>& standards()
{
    std::lock_guard<std::mutex> l(tableLock());
    loadLocked();
    return table();
}

const Standard* standard(const std::string& text)
{
    const auto& all = standards();
    const std::string t = lower(text);
    const Standard* hit = nullptr;
    int n = 0;
    for (const auto& s : all) {
        if (lower(s.id) == t || lower(s.name) == t || s.nameZh == text) return &s;
        if (!t.empty() && (lower(s.id).rfind(t, 0) == 0 || lower(s.name).rfind(t, 0) == 0)) hit = &s, ++n;
    }
    // A few plain words.
    if (!hit) {
        if (t == "cast" || t == "wax") return standard("casting");
        if (t == "resin" || t == "print" || t == "resinprint") return standard("resin_print");
        if (t == "metal" || t == "metalprint" || t == "slm" || t == "dmls") return standard("metal_print");
        if (t == "bench" || t == "handmade" || t == "fabricated" || text == "手工") return standard("hand");  // card 66G
    }
    return n == 1 ? hit : nullptr;
}

const Standard& defaultStandard()
{
    const auto& all = standards();
    std::string id;
    {
        std::lock_guard<std::mutex> l(tableLock());
        id = defaultId();
    }
    for (const auto& s : all)
        if (s.id == id) return s;
    return all.front();
}

std::string standardNames()
{
    std::string s;
    const auto& all = standards();
    for (size_t i = 0; i < all.size(); ++i) s += (i ? (i + 1 == all.size() ? " or " : ", ") : "") + all[i].id;
    return s;
}

void reloadStandards()
{
    std::lock_guard<std::mutex> l(tableLock());
    loaded() = false;
}

std::string Report::summary() const
{
    std::string s = standard.name + ": " + (fails == 0 ? std::string("ready") : std::to_string(fails) + (fails == 1 ? " problem" : " problems"));
    if (warns) s += ", " + std::to_string(warns) + (warns == 1 ? " warning" : " warnings");
    std::string first;
    int n = 0;
    for (const auto& it : items)
        if ((it.level == "fail" || it.level == "warn") && n++ < 2) first += (first.empty() ? "" : "; ") + it.text;
    if (!first.empty()) s += " (" + first + (fails + warns > 2 ? "; ..." : "") + ")";
    char b[160];
    std::snprintf(b, sizeof b, ". %.2f g of %s, %d stones %.3f ct", grams, metalName.c_str(), gems, carats);
    return s + b;
}

std::string Report::text() const
{
    std::string s = summary() + "\n";
    for (const auto& it : items) s += "  [" + it.level + "] " + it.check + ": " + it.text + "\n";
    return s;
}

std::string Report::shortLine() const
{
    if (fails == 0 && warns == 0) return {};
    std::string s = (fails ? std::to_string(fails) + (fails == 1 ? " problem" : " problems") : std::string()) +
                    (warns ? std::string(fails ? ", " : "") + std::to_string(warns) + (warns == 1 ? " warning" : " warnings") : std::string()) + " for " + standard.id + ": ";
    int n = 0;
    for (const auto& it : items) {
        if (it.level != "fail" && it.level != "warn") continue;
        if (n++ == 3) {
            s += "; ...";
            break;
        }
        s += (n > 1 ? "; " : "") + it.check + " " + it.text;
    }
    return s;
}

Json Report::json() const
{
    Json j = Json::object();
    j.set("process", Json::string(standard.id));
    j.set("fabrication", Json::string(fabrication));  // card 66G
    j.set("ready", Json::boolean(fails == 0));
    j.set("fails", Json::number(fails));
    j.set("warnings", Json::number(warns));
    j.set("grams", Json::number(std::round(grams * 1000) / 1000));
    j.set("carats", Json::number(std::round(carats * 1000) / 1000));
    j.set("summary", Json::string(summary()));
    Json list = Json::array();
    for (const auto& it : items) {
        Json x = Json::object();
        x.set("check", Json::string(it.check));
        x.set("level", Json::string(it.level));
        if (!it.part.empty()) x.set("part", Json::string(it.part));
        if (std::isfinite(it.value)) x.set("value", Json::number(it.value));
        if (std::isfinite(it.limit)) x.set("limit", Json::number(it.limit));
        if (std::isfinite(it.by)) x.set("by", Json::number(it.by));
        if (std::isfinite(it.value)) x.set("unit", Json::string(it.unit));
        if (it.hasAt) x.set("at", Json::array({Json::number(it.at.x), Json::number(it.at.y), Json::number(it.at.z)}));
        x.set("text", Json::string(it.text));
        list.push(std::move(x));
    }
    j.set("items", std::move(list));
    Json sp = Json::array();
    for (const auto& s : sprues) {
        Json x = Json::object();
        x.set("at", Json::array({Json::number(s.at.x), Json::number(s.at.y), Json::number(s.at.z)}));
        x.set("out", Json::array({Json::number(s.out.x), Json::number(s.out.y), Json::number(s.out.z)}));
        x.set("diameter", Json::number(s.diameter));
        x.set("part", Json::string(s.part));
        sp.push(std::move(x));
    }
    j.set("sprues", std::move(sp));
    return j;
}

namespace {

// The metal parts and stones, read once.
void readPiece(Ctx& c)
{
    std::map<std::string, int> count;
    int stoneN = 0;
    for (size_t i = 0; i < c.p.parts.size(); ++i) {
        const Part& part = c.p.parts[i];
        if (!part.geometry) continue;
        const std::string given = i < c.o.partNames.size() ? c.o.partNames[i] : std::string();
        if (auto gi = gemOf(*part.geometry)) {
            Stone st;
            st.index = int(i), st.info = *gi, st.k = gi->scale > 0 ? gi->scale : c.k;
            st.name = !given.empty() ? given : "stone " + std::to_string(++stoneN);
            st.outline = gemOutline(gi->spec);
            st.girdleTop = gemGirdleTop(gi->spec), st.tableTop = gemTableTop(gi->spec), st.culet = gemCuletBottom(gi->spec);
            st.mesh = SolidMesh::of(*part.geometry, 0);
            c.stones.push_back(std::move(st));
            continue;
        }
        // Card 66E-2: enamel (glass fired into the cells after casting) and pearls (drilled and set on afterwards) are
        // not cast: no wall, wire or sprue of theirs is metal's.
        if (part.role == "enamel" || part.role == "pearl") continue;
        Metal m;
        m.index = int(i), m.role = part.role.empty() ? "metal" : part.role, m.g = part.geometry, m.unit = part.unit;
        m.name = !given.empty() ? given : m.role + " " + std::to_string(++count[m.role]);
        m.mesh = SolidMesh::of(*part.geometry, 1);
        if (const auto* b = ON_Brep::Cast(part.geometry.get())) m.closed = b->IsSolid();
        else if (const auto* me = ON_Mesh::Cast(part.geometry.get())) m.closed = me->IsClosed();
        else if (const auto* e = ON_Extrusion::Cast(part.geometry.get())) m.closed = e->IsSolid();
        else if (const auto* sd = ON_SubD::Cast(part.geometry.get())) m.closed = sd->IsSolid();
        if (m.mesh.empty()) continue;
        c.metalOf[int(i)] = int(c.metals.size());
        c.metals.push_back(std::move(m));
    }
}

void weigh(Ctx& c)
{
    std::vector<const SolidMesh*> ms;
    for (const Metal& m : c.metals)
        if (m.closed) ms.push_back(&m.mesh);
    const double vol = production::unionVolume(ms);
    c.r.metalMm3 = vol / (c.k * c.k * c.k);
    const Density* d = findDensity(metalDensities(), c.p.metal);
    c.r.metalName = d ? d->name : c.p.metal;
    c.r.grams = d ? c.r.metalMm3 / 1000.0 * d->density : 0;
    for (const Stone& st : c.stones) c.r.carats += gemCarats(st.info.spec);
    c.r.gems = int(c.stones.size());
    Item w = item("weight", "info",
                  fmt(c.r.grams, 2) + " g of " + c.r.metalName + " (" + fmt(c.r.metalMm3, 1) + " mm3, overlaps counted once)" +
                      (c.s.loss > 0 ? "; with " + fmt(c.s.loss, 1) + " % lost in making, order " + fmt(c.r.grams * (1 + c.s.loss / 100), 2) + " g" : std::string()) +
                      (c.s.shrink > 0 ? "; the metal shrinks " + fmt(c.s.shrink, 1) + " %: the pattern at " + fmt(100 + c.s.shrink, 1) + " % keeps the size" : std::string()));
    w.value = c.r.grams, w.unit = "g";
    c.add(w);
    Item k = item("carats", "info", c.stones.empty() ? std::string("no stones") : fmt(c.r.carats, 3) + " ct in " + std::to_string(c.stones.size()) + (c.stones.size() == 1 ? " stone" : " stones"));
    k.value = c.r.carats, k.unit = "ct";
    c.add(k);
}

std::vector<Sprue> sprues(Ctx& c)
{
    std::vector<Sprue> out;
    if (!c.s.casts() || c.metals.empty()) return out;
    // The way a sprue prefers to leave: a ring's band at its bottom, else the back.
    ON_3dVector pref = -ON_3dVector::ZAxis;
    ON_3dPoint mid = ON_3dPoint::UnsetPoint;
    ON_3dVector ax = ON_3dVector::ZeroVector;
    if (c.p.hasBand) {
        mid = c.p.axis.PointAt(0.5);
        ax = c.p.axis.Direction();
        ax.Unitize();
        if (!c.p.units.empty()) {
            const ON_3dVector v = c.p.units[0].face.origin - mid;
            pref = -(v - (v * ax) * ax);
            pref.Unitize();
        }
    } else if (!c.p.units.empty()) {
        pref = -c.p.units[0].face.zaxis;
        pref.Unitize();
    }
    struct Cand {
        ON_3dPoint at;
        ON_3dVector n;
        double t, score;
        size_t metal;
    };
    std::vector<Cand> cands;
    // On the body first; a piece with none (a chain of links, wires only) on any part.
    // (A third time even next to the stones: an eternity band is stones all round.)
    for (int pass = 0; pass < 3 && cands.empty(); ++pass)
    for (size_t mi = 0; mi < c.metals.size(); ++mi) {
        const Metal& m = c.metals[mi];
        if ((pass == 0 && !bodyRole(m.role)) || !m.closed) continue;
        const auto& rays = m.samples();
        const size_t stride = std::max<size_t>(1, rays.size() / 1500);
        for (size_t i = 0; i < rays.size(); i += stride) {
            const double t = rays[i].t;
            if (!std::isfinite(t)) continue;
            const ON_3dPoint p = rays[i].p;
            ON_3dVector n = rays[i].n;
            if (insideOtherMetal(c, mi, p + n * (0.05 * c.k))) continue;
            // Away from the stones.
            bool clear = true;
            for (const Stone& st : c.stones) {
                ON_BoundingBox b = st.mesh.box();
                b.m_min -= ON_3dVector(1, 1, 1) * c.k, b.m_max += ON_3dVector(1, 1, 1) * c.k;
                clear = clear && !b.IsPointIn(p);
            }
            if (!clear && pass < 2) continue;
            double facing = n * pref;
            // A band's inside is no place for a sprue.
            if (c.p.hasBand) {
                const ON_3dVector v = p - mid;
                const ON_3dVector rad = v - (v * ax) * ax;
                if (n * rad < 0) continue;
            }
            const double score = c.mm(t) * (0.35 + 0.65 * std::max(0.0, facing));
            cands.push_back({p, n, t, score, mi});
        }
    }
    if (cands.empty()) return out;
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
    ON_BoundingBox all;
    for (const Metal& m : c.metals) all.Union(m.mesh.box());
    const double size = all.Diagonal().Length();
    int want = std::clamp(int(std::ceil(c.r.metalMm3 / std::max(c.s.spruePerMm3, 1.0))), 1, 4);
    // Each part floating free gets its own.
    // The touching groups (by unit, as the connected check made them; worked out here when it did not run).
    std::vector<std::vector<int>> groups;
    {
        std::map<int, std::vector<size_t>> byUnit;
        for (size_t i = 0; i < c.metals.size(); ++i)
            if (!c.metals[i].mesh.empty()) byUnit[c.metals[i].unit].push_back(i);
        for (const auto& [unit, idx] : byUnit) {
            if (!c.groupsByUnit.count(unit)) {
                std::vector<const SolidMesh*> ms;
                for (size_t i : idx) ms.push_back(&c.metals[i].mesh);
                c.groupsByUnit[unit] = production::touchingGroups(ms, 0.02 * c.k);
            }
            for (const auto& g : c.groupsByUnit[unit]) {
                std::vector<int> global;
                for (int i : g) global.push_back(int(idx[size_t(i)]));
                groups.push_back(std::move(global));
            }
        }
    }
    std::vector<int> groupOf(c.metals.size(), 0);
    for (size_t g = 0; g < groups.size(); ++g)
        for (int i : groups[g]) groupOf[size_t(i)] = int(g);
    std::set<int> fed;
    auto take = [&](const Cand& cd) {
        Sprue s;
        s.at = cd.at, s.out = cd.n, s.feeds = c.mm(cd.t);
        s.diameter = std::clamp(c.mm(cd.t) * c.s.sprueRatio, c.s.sprueMin, c.s.sprueMax);
        s.partIndex = c.metals[cd.metal].index, s.part = c.metals[cd.metal].name;
        out.push_back(s);
        fed.insert(groupOf[cd.metal]);
    };
    for (const Cand& cd : cands) {
        if (int(out.size()) >= want) break;
        bool apart = true;
        for (const Sprue& s : out) apart = apart && s.at.DistanceTo(cd.at) > 0.35 * size;
        if (apart) take(cd);
    }
    for (size_t g = 0; g < groups.size(); ++g) {
        if (fed.count(int(g))) continue;
        for (const Cand& cd : cands)
            if (groupOf[cd.metal] == int(g)) {
                take(cd);
                break;
            }
    }
    return out;
}

}  // namespace

std::vector<Sprue> suggestSprues(const Piece& p, const Standard& s)
{
    Report r;
    Options o;
    Ctx c{p, s, o, r};
    c.k = p.scale > 0 ? p.scale : 1;
    readPiece(c);
    std::vector<const SolidMesh*> ms;
    for (const Metal& m : c.metals) ms.push_back(&m.mesh);
    r.metalMm3 = production::unionVolume(ms) / (c.k * c.k * c.k);
    return sprues(c);
}

bool check(const Piece& p, const Options& o, Report& out, std::string& why)
{
    const auto t0 = std::chrono::steady_clock::now();
    // Card 66G: a hand-made style's piece (Piece::fabrication "hand") is checked against the bench's minimums by default;
    // a process asked for by name wins (process=casting checks it for casting).
    const Standard* handMade = p.fabrication == "hand" ? standard("hand") : nullptr;
    const Standard* s = o.process.empty() ? (handMade ? handMade : &defaultStandard()) : standard(o.process);
    if (!s) {
        why = "no process \"" + o.process + "\" (" + standardNames() + ")";
        return false;
    }
    out = Report{};
    out.standard = *s;
    out.fabrication = p.fabrication;
    Ctx c{p, *s, o, out};
    if (p.fabrication == "hand") {
        Item it;
        it.check = "fabrication";
        it.level = "info";
        it.text = s->id == "hand" ? "hand-fabricated: this style is made at the bench from sheet and wire (its fine wires, thin sheet and open work as drawn), so it is "
                                    "checked against hand work's minimums, not casting's (check process=casting for a cast copy)"
                                  : "hand-fabricated style checked for " + s->name + " as asked: its fine wires and thin sheet are drawn for bench work";
        out.items.push_back(it);
    }
    c.k = p.scale > 0 ? p.scale : 1;
    const bool debug = std::getenv("DNURBS_66E_DEBUG") != nullptr;
    auto lap = [&, last = t0](const char* what) mutable {
        const auto now = std::chrono::steady_clock::now();
        if (debug) std::fprintf(stderr, "  66e %s %.2f s\n", what, std::chrono::duration<double>(now - last).count());
        last = now;
    };
    readPiece(c);
    lap("read");
    if (c.metals.empty()) {
        why = "no metal parts to check";
        return false;
    }
    if (debug) {
        size_t rays = 0, tris = 0;
        for (const Metal& m : c.metals) rays += m.samples().size(), tris += m.mesh.triangles().size();
        std::fprintf(stderr, "  66e %zu parts, %zu triangles, %zu rays\n", c.metals.size(), tris, rays);
        lap("rays");
    }
    checkWalls(c);
    lap("walls");
    checkStones(c);
    lap("stones");
    checkBand(c);
    lap("band");
    checkConnected(c);
    lap("connected");
    checkOverhangs(c);
    lap("overhangs");
    weigh(c);
    lap("weight");
    out.sprues = sprues(c);
    lap("sprues");
    if (s->casts()) {
        std::string list;
        for (size_t i = 0; i < out.sprues.size(); ++i)
            list += (i ? "; " : "") + std::string("diameter ") + fmt(out.sprues[i].diameter, 1) + " mm on " + out.sprues[i].part + " at " + pointText(out.sprues[i].at) + " (feeds " +
                    fmt(out.sprues[i].feeds, 1) + " mm)";
        Item it = item("sprues", "info", std::to_string(out.sprues.size()) + (out.sprues.size() == 1 ? " sprue: " : " sprues: ") + (list.empty() ? "no place found" : list));
        if (!out.sprues.empty()) it.hasAt = true, it.at = out.sprues.front().at, it.value = out.sprues.front().diameter;
        c.add(it);
    }
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

bool findBand(Piece& p)
{
    if (p.hasBand) return true;
    // Card 66G: a piece JewelryStyle or JewelryPiece made says what it is ("stud earrings", "filigree pendant"): a pendant
    // or earrings has no band, however round its open plate is (a filigree stud's was read as an 11 mm ring).
    if (const size_t sp = p.entry.rfind(' '); sp != std::string::npos) {
        const std::string what = p.entry.substr(sp + 1);
        if (what == "pendant" || what == "earrings") return false;
    }
    const double k = p.scale > 0 ? p.scale : 1;
    const Part* big = nullptr;
    double size = 0;
    for (const Part& part : p.parts) {
        if (!part.geometry || part.role == "gem" || gemOf(*part.geometry)) continue;
        const double d = part.geometry->BoundingBox().Diagonal().Length();
        if (d > size) size = d, big = &part;
    }
    if (!big) return false;
    const SolidMesh m = SolidMesh::of(*big->geometry, 0);
    if (m.empty()) return false;
    const ON_BoundingBox b = m.box();
    const ON_3dVector d = b.Diagonal();
    int axis = 0;
    for (int a = 1; a < 3; ++a)
        if (d[a] < d[axis]) axis = a;
    ON_3dVector ax(0, 0, 0);
    ax[axis] = 1;
    const ON_3dPoint centre = b.Center();
    if (m.inside(centre)) return false;
    ON_3dVector u, v;
    u.PerpendicularTo(ax);
    u.Unitize();
    v = ON_CrossProduct(ax, u);
    double inner = INFINITY;
    for (int i = 0; i < 12; ++i) {
        const double t = 2 * ON_PI * i / 12;
        const auto x = m.crossings(centre, std::cos(t) * u + std::sin(t) * v);
        if (x.empty()) return false;
        inner = std::min(inner, x.front().t);
    }
    p.hasBand = true;
    p.axis = ON_Line(centre - ax * (0.5 * d[axis]), centre + ax * (0.5 * d[axis]));
    p.innerRadius = inner / k;
    return true;
}

void installPieceHook()
{
    namespace jp = dn::jewelry::piece;
    jp::setCheckHook([](const jp::Built& b) -> std::string {
        // A size set checks each piece twice (build, then the set): the answer for the same parts is kept.
        static std::mutex lock;
        static std::vector<std::pair<std::weak_ptr<const ON_Geometry>, std::string>> seen;
        const std::shared_ptr<const ON_Geometry> key = b.piece.parts.empty() ? nullptr : b.piece.parts.front().geometry;
        if (key) {
            std::lock_guard<std::mutex> l(lock);
            for (const auto& [k, v] : seen)
                if (k.lock() == key) return v;
        }
        Report r;
        std::string why;
        Options o;
        if (!check(b.piece, o, r, why)) return why;
        const std::string line = r.shortLine();
        std::lock_guard<std::mutex> l(lock);
        seen.push_back({key, line});
        if (seen.size() > 64) seen.erase(seen.begin());
        return line;
    });
}

}  // namespace dn::jewelry::ready
