// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49B: the Chinese style components (StyleParts.h). Timber sizes are in fen (分): one fen is a fifteenth of the
// cai (材, the standard timber's height) of the hall's grade, read from 48B's cai-fen data (data/proportion_systems/
// cai-fen.json). The bracket sets follow the commonly described pattern of the Yingzao Fashi in our own simplified
// rules (a big bearing block, arms one cai high crossing in it, small blocks on their ends, one or two arms reaching
// out 30 fen each, an eave purlin on top); no measured building is copied.
#include <algorithm>
#include <cmath>

#include "core/Proportion.h"
#include "core/arch/StylePartsImpl.h"

namespace dn::arch::parts {

using kit::Ring2;
using namespace impl;

double fenMetres(int grade)
{
    const proportion::System* s = proportion::findSystem("cai-fen");
    if (!s) return 0.0187 - 0.0012 * (std::clamp(grade, 1, 8) - 1);  // never: the data is built in
    return proportion::fenMetres(*s, std::clamp(grade, 1, 8));
}

int gradeForColumn(double columnM)
{
    int best = 6;
    double err = 1e300;
    for (int g = 1; g <= 8; ++g) {
        const double e = std::abs(36 * fenMetres(g) - columnM);
        if (e < err) err = e, best = g;
    }
    return best;
}

double bracketHeightFen(int jumps)
{
    jumps = std::clamp(jumps, 1, 2);
    return 12 + 21 * (jumps + 1) + 30;
}
double bracketReachFen(int jumps) { return 30 * std::clamp(jumps, 1, 2); }

namespace {

// A loft through sections of the same number of points (each a closed loop), capped at both ends.
void loft(Kit& k, const std::vector<std::vector<ON_3dPoint>>& secs)
{
    if (secs.size() < 2) return;
    const size_t m = secs.front().size();
    for (const auto& s : secs)
        if (s.size() != m) return;
    kit::Poly p;
    std::vector<std::vector<int>> idx;
    for (const auto& s : secs) {
        std::vector<int> ix;
        for (const ON_3dPoint& q : s) ix.push_back(p.add(q));
        idx.push_back(ix);
    }
    for (size_t i = 0; i + 1 < idx.size(); ++i)
        for (size_t j = 0; j < m; ++j) p.f.push_back({{idx[i][j], idx[i][(j + 1) % m], idx[i + 1][(j + 1) % m], idx[i + 1][j]}, {}});
    std::vector<int> cap = idx.front();
    std::reverse(cap.begin(), cap.end());
    p.f.push_back({cap, {}});
    p.f.push_back({idx.back(), {}});
    k.poly(std::move(p));
}

// An arm (栱) along x centred on (cx, cy), `len` long, one cai (15 fen) high from z, 10 wide, its lower ends rounded
// back (卷杀) in three facets.
void armX(Kit& k, double F, double cx, double cy, double z, double len, double h = 15)
{
    const double L = len / 2;
    const std::vector<V2> p = {{cx - L, z + 0.4 * h}, {cx - L, z + h}, {cx + L, z + h}, {cx + L, z + 0.4 * h}, {cx + L - 2 * F, z + 0.2 * h * F / F},
                               {cx + L - 6 * F, z + 0.05 * h},  {cx + L - 12 * F, z},  {cx - L + 12 * F, z},  {cx - L + 6 * F, z + 0.05 * h},
                               {cx - L + 2 * F, z + 0.2 * h}};
    std::vector<V2> q = p;
    for (V2& v : q) v.y = z + (v.y - z) * F;  // heights given in fen above z
    for (V2& v : q) (void)v;
    elev(k, q, cy - 5 * F, cy + 5 * F);
}
// An arm along y from y0 to y1 at x = cx; `beak`: the outer end cut on a slant (耍头).
void armY(Kit& k, double F, double cx, double y0, double y1, double z, double h, bool beak)
{
    std::vector<V2> p;
    if (beak) {
        p = {{y0, z}, {y1 - 8 * F, z}, {y1, z + 0.45 * h * F}, {y1, z + h * F}, {y0, z + h * F}};
    } else {
        p = {{y0, z + 0.4 * h * F}, {y0, z + h * F}, {y1, z + h * F}, {y1, z + 0.4 * h * F}, {y1 - 2 * F, z + 0.2 * h * F}, {y1 - 6 * F, z + 0.05 * h * F},
             {y1 - 12 * F, z}, {y0 + 12 * F, z}, {y0 + 6 * F, z + 0.05 * h * F}, {y0 + 2 * F, z + 0.2 * h * F}};
    }
    side(k, p, cx - 5 * F, cx + 5 * F);
}
// A bearing block (斗): square `top` fen wide at its top, `bottom` at its foot, `h` high (the lower 4 / 10 tapering).
void dou(Kit& k, double F, double cx, double cy, double z, double top, double bottom, double h)
{
    const double r1 = top * F / std::sqrt(2.0), r0 = bottom * F / std::sqrt(2.0);
    const double taper = 0.4 * h * F;
    k.stack(ON_3dPoint(cx, cy, z), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {0, taper, h * F},
            {kit::circle(r0, 4, ON_PI / 4), kit::circle(r1, 4, ON_PI / 4), kit::circle(r1, 4, ON_PI / 4)});
}

// One bracket set projecting along +y (the kit's frame).
void setAlongY(Kit& k, double F, int J, bool withPurlinStubs)
{
    auto zl = [&](int l) { return (12 + 21 * l) * F; };
    // level 0: the wall arm and the first projecting arm, crossing in the big block
    armX(k, F, 0, 0, zl(0), 62 * F);
    armY(k, F, 0, -20 * F, 38 * F, zl(0), 15, false);
    for (double x : {-23.0, 23.0}) dou(k, F, x * F, 0, zl(0) + 15 * F, 16, 12, 10);
    dou(k, F, 0, 30 * F, zl(0) + 15 * F, 16, 12, 10);
    if (J == 1) {
        armX(k, F, 0, 30 * F, zl(1), 72 * F);                          // the outer arm (令栱)
        armY(k, F, 0, -20 * F, 54 * F, zl(1), 15, true);               // the beak (耍头)
        for (double x : {-28.0, 0.0, 28.0}) dou(k, F, x * F, 30 * F, zl(1) + 15 * F, 16, 12, 10);
    } else {
        armX(k, F, 0, 30 * F, zl(1), 62 * F);                          // 瓜子栱
        armY(k, F, 0, -20 * F, 68 * F, zl(1), 15, false);              // the second projecting arm
        for (double x : {-23.0, 23.0}) dou(k, F, x * F, 30 * F, zl(1) + 15 * F, 16, 12, 10);
        dou(k, F, 0, 60 * F, zl(1) + 15 * F, 16, 12, 10);
        armX(k, F, 0, 30 * F, zl(2), 92 * F);                          // 慢栱
        armX(k, F, 0, 60 * F, zl(2), 72 * F);                          // 令栱
        armY(k, F, 0, -20 * F, 84 * F, zl(2), 15, true);               // 耍头
        for (double x : {-28.0, 0.0, 28.0}) dou(k, F, x * F, 60 * F, zl(2) + 15 * F, 16, 12, 10);
    }
    if (withPurlinStubs) {
        // The wall plate over the wall arm and the eave purlin on the outer blocks: short pieces (a building runs them on).
        const double zt = zl(J + 1), reach = 30 * J * F;
        k.box(ON_3dPoint(-50 * F, -5 * F, zl(1)), ON_3dPoint(50 * F, 5 * F, zl(1) + 15 * F));
        k.box(ON_3dPoint(-60 * F, reach - 5 * F, zt), ON_3dPoint(60 * F, reach + 5 * F, zt + 30 * F));
    }
}

}  // namespace

Made bracketSet(Kit& k, double F, int J, const std::string& kind, bool full)
{
    Made m;
    J = std::clamp(J, 1, 2);
    if (!(F > 0)) {
        m.why = "a fen above 0";
        return m;
    }
    const std::string keep = k.group;
    k.group = "bracket";
    // The big bearing block: 32 fen square, 20 high (its lower 8 tapering to 24).
    k.stack(ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {0, 8 * F, 20 * F},
            {kit::circle(24 * F / std::sqrt(2.0), 4, ON_PI / 4), kit::circle(32 * F / std::sqrt(2.0), 4, ON_PI / 4), kit::circle(32 * F / std::sqrt(2.0), 4, ON_PI / 4)});
    if (!full) {
        // The simple reading (a street of halls, seen from afar): the crossing arms over the block, the upper tiers as
        // one stepped mass out to the purlin, the purlin.
        const double zl0 = 12 * F, top = bracketHeightFen(J) * F, reach = bracketReachFen(J) * F;
        armX(k, F, 0, 0, zl0, 62 * F);
        armY(k, F, 0, -20 * F, reach + 8 * F, zl0, 15, false);
        k.box(ON_3dPoint(-30 * F, -8 * F, zl0 + 21 * F), ON_3dPoint(30 * F, reach + 8 * F, top - 30 * F));
        k.box(ON_3dPoint(-45 * F, reach - 5 * F, top - 30 * F), ON_3dPoint(45 * F, reach + 5 * F, top));
        k.group = keep;
        m.ok = true;
        m.height = top, m.depth = reach + 8 * F, m.width = 62 * F;
        m.dims["height"] = top, m.dims["reach"] = reach, m.dims["ludou"] = 32 * F, m.dims["cai"] = 15 * F, m.dims["fen"] = F;
        return m;
    }
    setAlongY(k, F, J, true);
    if (kind == "corner") {
        // The other face's set (projecting along +x) and the corner arm on the diagonal.
        const Place keepPlace = k.place;
        k.place = keepPlace.inside(ON_3dPoint(0, 0, 0), ON_3dVector(0, -1, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
        setAlongY(k, F, J, true);
        k.place = keepPlace.inside(ON_3dPoint(0, 0, 0), ON_3dVector(std::sqrt(0.5), -std::sqrt(0.5), 0), ON_3dVector(std::sqrt(0.5), std::sqrt(0.5), 0),
                                   ON_3dVector(0, 0, 1));
        const double zl0 = 12 * F;
        for (int l = 0; l <= J; ++l)
            armY(k, F, 0, -20 * F, (30 * (l + 1) * std::sqrt(2.0) + 10) * F, zl0 + 21 * l * F, 15, l == J);
        k.place = keepPlace;
    }
    k.group = keep;
    m.ok = true;
    m.height = bracketHeightFen(J) * F, m.depth = (bracketReachFen(J) + 8) * F, m.width = 72 * F;
    m.dims["height"] = m.height, m.dims["reach"] = bracketReachFen(J) * F, m.dims["ludou"] = 32 * F, m.dims["cai"] = 15 * F, m.dims["fen"] = F;
    return m;
}

int tileRolls(Kit& k, const std::vector<ON_3dPoint>& face, const ON_3dVector& normal0, const ON_3dVector& downhill, double pitch, double r,
              bool joined)
{
    if (face.size() < 3 || !(pitch > 2 * r) || !(r > 0)) return 0;
    ON_3dVector nn = normal0;
    nn.Unitize();
    ON_3dVector d = downhill - nn * (downhill * nn);
    if (!d.Unitize()) return 0;
    const ON_3dVector across = ON_CrossProduct(nn, d);
    const ON_3dPoint o = face.front();
    std::vector<V2> poly;
    double s0 = 1e300, s1 = -1e300;
    for (const ON_3dPoint& p : face) {
        const ON_3dVector v = p - o;
        poly.push_back({v * across, v * d});
        s0 = std::min(s0, poly.back().x), s1 = std::max(s1, poly.back().x);
    }
    const Ring2 sec = {{-r, 0}, {r, 0}, {0.75 * r, 0.6 * r}, {0.3 * r, 0.95 * r}, {-0.3 * r, 0.95 * r}, {-0.75 * r, 0.6 * r}};
    int made = 0;
    const size_t n = poly.size();
    double first = s0 + pitch / 2;
    if (joined) {
        // On the model's grid: a roll where the level position along the eave is a whole number of pitches.
        ON_3dVector lev(across.x, across.y, 0);
        const double ll = lev.Length();
        const double c = ll > 0 ? (across * lev) / ll : 0;
        if (ll > 0 && c > 0.5) {
            lev = lev / ll;
            const double h0 = (o - ON_3dPoint::Origin) * lev;  // the level position of s = 0
            // s such that h0 + s c = (j + 0.5) pitch, the first at or past s0
            const double j = std::ceil(((h0 + s0 * c) / pitch) - 0.5);
            first = ((j + 0.5) * pitch - h0) / c;
            pitch = pitch / c;
        }
    }
    for (double s = first; s < s1 - (joined ? 0 : r); s += pitch) {
        // Where the line across = s runs inside the face: its crossings with the outline, paired.
        std::vector<double> ts;
        for (size_t i = 0; i < n; ++i) {
            const V2& a = poly[i];
            const V2& b = poly[(i + 1) % n];
            if ((a.x <= s && b.x > s) || (b.x <= s && a.x > s)) ts.push_back(a.y + (s - a.x) / (b.x - a.x) * (b.y - a.y));
        }
        std::sort(ts.begin(), ts.end());
        for (size_t i = 0; i + 1 < ts.size(); i += 2) {
            const double t0 = ts[i] + (joined ? 0 : r), t1 = ts[i + 1] - (joined ? 0 : 0.2 * r);
            if (t1 - t0 < (joined ? 0.3 : 3) * r) continue;
            k.extrude(o + across * s + d * t0, across, nn, sec, {}, d * (t1 - t0));
            ++made;
        }
    }
    return made;
}

void ridge(Kit& k, const ON_3dPoint& a, const ON_3dPoint& b, double w, double h, const std::string& kind, bool full)
{
    ON_3dVector d = b - a;
    const double L = d.Length();
    if (!(L > 0)) return;
    d = d / L;
    ON_3dVector sideV = ON_CrossProduct(ON_3dVector(0, 0, 1), d);
    if (!sideV.Unitize()) sideV = ON_3dVector(1, 0, 0);
    const ON_3dVector up = ON_CrossProduct(d, sideV);
    // The ridge: a solid set down a little into the roof (it sits on both slopes), its top rounded in full detail.
    const Ring2 sec = full ? Ring2{{-w / 2, -0.35 * h}, {w / 2, -0.35 * h}, {w / 2, 0.8 * h}, {0.3 * w, h}, {-0.3 * w, h}, {-w / 2, 0.8 * h}}
                           : Ring2{{-w / 2, -0.35 * h}, {w / 2, -0.35 * h}, {w / 2, h}, {-w / 2, h}};
    k.extrude(a, sideV, up, sec, {}, b - a);
    if (kind == "main") {
        // The end ornaments: a tall block curling up and inwards at each end of the main ridge.
        for (int e = 0; e < 2; ++e) {
            const ON_3dPoint p = e == 0 ? a : b;
            const ON_3dVector in = e == 0 ? d : -d;
            const std::vector<V2> hook = full ? std::vector<V2>{{0, -0.3 * h}, {1.0 * h, -0.3 * h}, {1.1 * h, 1.1 * h}, {0.8 * h, 1.9 * h}, {0.25 * h, 2.3 * h}, {-0.1 * h, 2.2 * h},
                                                                {0.35 * h, 1.7 * h}, {0.1 * h, 1.2 * h}, {-0.15 * h, 0.9 * h}}
                                              : std::vector<V2>{{0, -0.3 * h}, {1.0 * h, -0.3 * h}, {1.0 * h, 1.8 * h}, {0, 2.0 * h}};
            ON_3dVector s2 = ON_CrossProduct(ON_3dVector(0, 0, 1), in);
            s2.Unitize();
            k.extrude(p + s2 * (-0.45 * w), in, ON_3dVector(0, 0, 1), hook, {}, s2 * (0.9 * w));
        }
    }
}

void flyingCorner(Kit& k, const ON_3dPoint& c, const ON_3dVector& d1, const ON_3dVector& d2, double reach, double lift, double push, double t,
                  double pitchDeg, bool full, bool band)
{
    // d1, d2: the two eaves' directions arriving at the corner (level). The outward bisector is their sum.
    ON_3dVector a = d1, b = d2;
    a.z = b.z = 0;
    if (!a.Unitize() || !b.Unitize()) return;
    ON_3dVector bis = a + b;
    if (!bis.Unitize()) return;
    const double tp = std::tan(std::clamp(pitchDeg, 5.0, 60.0) * ON_PI / 180);
    const double w = std::min(0.9 * reach, std::max(4 * t, 0.35 * reach));  // how far in the lifted band reaches
    const int n = full ? 7 : 3;
    // Inwards from each eave (towards the roof): the outward normals of the two eaves, and their insides.
    auto inward = [&](const ON_3dVector& along) {
        ON_3dVector nrm(-along.y, along.x, 0);
        if (nrm * bis > 0) nrm = -nrm;  // away from the corner's outside
        return nrm;
    };
    const ON_3dVector in1 = inward(a), in2 = inward(b);
    std::vector<std::vector<ON_3dPoint>> secs;
    auto sec = [&](const ON_3dPoint& eave, const ON_3dVector& in, double s, double scaleIn) {
        // s from 0 (where the lift starts) to 1 (the corner): up by lift s^2, out by push s^2.
        const double up = lift * s * s, out = push * s * s;
        const ON_3dPoint o = eave + bis * out + ON_3dVector(0, 0, up);
        const ON_3dPoint i = eave + in * (w * scaleIn) + ON_3dVector(0, 0, w * scaleIn * tp + 0.25 * up);
        return std::vector<ON_3dPoint>{o + ON_3dVector(0, 0, -t), o + ON_3dVector(0, 0, 0.15 * t), i + ON_3dVector(0, 0, 0.15 * t), i + ON_3dVector(0, 0, -t)};
    };
    for (int i = 0; i <= n; ++i) {
        const double s = double(i) / n;
        secs.push_back(sec(c - a * (reach * (1 - s)), in1, s, 1));
    }
    {
        // the corner itself: its inside on the hip, further in by the mitre
        const double up = lift, out = push;
        const ON_3dPoint o = c + bis * out + ON_3dVector(0, 0, up);
        const ON_3dVector inC = -bis;
        const ON_3dPoint i = c + inC * (w * 1.41) + ON_3dVector(0, 0, w * 1.41 * tp * 0.72 + 0.25 * up);
        secs.push_back({o + ON_3dVector(0, 0, -t), o + ON_3dVector(0, 0, 0.15 * t), i + ON_3dVector(0, 0, 0.15 * t), i + ON_3dVector(0, 0, -t)});
    }
    for (int i = n; i >= 0; --i) {
        const double s = double(i) / n;
        secs.push_back(sec(c - b * (reach * (1 - s)), in2, s, 1));
    }
    const std::string keep = k.group;
    k.group = "tile";
    if (band) loft(k, secs);
    // The corner beam's end (仔角梁) rising out past the corner, tapering. On a roof turned up by itself: from under the
    // hip a little way in, out past the lifted corner, its tip curling up.
    k.group = "bracket";
    std::vector<std::vector<ON_3dPoint>> horn;
    const int hn = full ? 6 : 3;
    const double back = band ? 0.6 * reach : 0.25 * reach, ahead = band ? push * 1.35 : std::max(push, 2.5 * t);
    for (int i = 0; i <= hn; ++i) {
        const double s = double(i) / hn;
        const double along = -back + (back + ahead) * s;
        const double z = (along < 0 ? -along * tp * (band ? 0.72 : 0.3) : 0) + lift * 1.25 * s * s * s - (band ? 0.6 : 0.9) * t;
        const ON_3dPoint p = c + bis * along + ON_3dVector(0, 0, z);
        const double hw = t * (0.9 - 0.45 * s), hh = t * (1.3 - 0.6 * s);
        const ON_3dVector sd = ON_CrossProduct(ON_3dVector(0, 0, 1), bis);
        horn.push_back({p - sd * hw, p + sd * hw, p + sd * hw + ON_3dVector(0, 0, hh), p - sd * hw + ON_3dVector(0, 0, hh)});
    }
    loft(k, horn);
    k.group = keep;
}

namespace {

// Lines clipped to a convex outline (counterclockwise): the part of a-b inside, or nothing.
bool clipConvex(const std::vector<V2>& poly, V2& a, V2& b)
{
    double t0 = 0, t1 = 1;
    const double dx = b.x - a.x, dy = b.y - a.y;
    const size_t n = poly.size();
    for (size_t i = 0; i < n; ++i) {
        const V2& p = poly[i];
        const V2& q = poly[(i + 1) % n];
        const double ex = q.x - p.x, ey = q.y - p.y;
        // inside: left of p->q
        const double num = ex * (a.y - p.y) - ey * (a.x - p.x);
        const double den = ex * dy - ey * dx;
        if (std::abs(den) < 1e-15) {
            if (num < 0) return false;
            continue;
        }
        const double t = -num / den;
        if (den > 0) t0 = std::max(t0, t);
        else t1 = std::min(t1, t);
        if (t0 >= t1) return false;
    }
    const V2 a0 = a;
    a = {a0.x + dx * t0, a0.y + dy * t0};
    b = {a0.x + dx * t1, a0.y + dy * t1};
    return true;
}

// A pattern of bars inside a convex outline in the elevation plane: square, diamond, stepped (步步锦), ring, vertical.
void patternBars(Kit& k, const std::vector<V2>& outline0, const std::string& pattern, double cell, double bar, double y0, double y1, bool full)
{
    std::vector<V2> outline = outline0;
    if (kit::area(outline) < 0) std::reverse(outline.begin(), outline.end());
    double x0 = 1e300, x1 = -1e300, z0 = 1e300, z1 = -1e300;
    for (const V2& p : outline) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), z0 = std::min(z0, p.y), z1 = std::max(z1, p.y);
    if (!full) cell *= 1.8;
    auto barLine = [&](V2 a, V2 b) {
        if (!clipConvex(outline, a, b)) return;
        if (std::hypot(b.x - a.x, b.y - a.y) < bar) return;
        elev(k, strip({a, b}, bar), y0, y1);
    };
    const double cx = (x0 + x1) / 2, cz = (z0 + z1) / 2;
    if (pattern == "diamond") {
        const double ext = (x1 - x0) + (z1 - z0);
        for (double s = -ext; s <= ext; s += cell * std::sqrt(2.0)) {
            barLine({cx + s - ext, cz - ext}, {cx + s + ext, cz + ext});
            barLine({cx + s - ext, cz + ext}, {cx + s + ext, cz - ext});
        }
    } else if (pattern == "ring") {
        // Rings of the outline's own shape, shrinking to the middle, and four spokes.
        for (double f = 0.75; f > 0.15; f -= 0.25) {
            std::vector<V2> r;
            for (const V2& p : outline) r.push_back({cx + (p.x - cx) * f, cz + (p.y - cz) * f});
            for (size_t i = 0; i < r.size(); ++i) barLine(r[i], r[(i + 1) % r.size()]);
        }
        barLine({x0 - 1, cz}, {x1 + 1, cz});
        barLine({cx, z0 - 1}, {cx, z1 + 1});
    } else if (pattern == "stepped") {
        // Nested rectangles, the gaps between them bridged in turn by short level and upright bars (a rule, not a
        // drawing: each ring is a cell smaller than the one outside it).
        const double w = x1 - x0, h = z1 - z0;
        int ring = 0;
        for (double inset = cell * 0.7; 2 * inset < std::min(w, h) - cell * 0.6; inset += cell, ++ring) {
            const V2 a{x0 + inset, z0 + inset}, b{x1 - inset, z1 - inset};
            barLine({a.x, a.y}, {b.x, a.y}), barLine({b.x, a.y}, {b.x, b.y}), barLine({b.x, b.y}, {a.x, b.y}), barLine({a.x, b.y}, {a.x, a.y});
            const double prev = inset - cell;
            if (ring % 2 == 0) {
                barLine({cx, z0 + std::max(prev, 0.0)}, {cx, a.y}), barLine({cx, z1 - std::max(prev, 0.0)}, {cx, b.y});
            } else {
                barLine({x0 + std::max(prev, 0.0), cz}, {a.x, cz}), barLine({x1 - std::max(prev, 0.0), cz}, {b.x, cz});
            }
        }
    } else if (pattern == "vertical") {
        for (double x = x0 + cell / 2; x < x1; x += cell) barLine({x, z0 - 1}, {x, z1 + 1});
    } else {  // square
        for (double x = x0 + cell; x < x1 - 0.2 * cell; x += cell) barLine({x, z0 - 1}, {x, z1 + 1});
        for (double z = z0 + cell; z < z1 - 0.2 * cell; z += cell) barLine({x0 - 1, z}, {x1 + 1, z});
    }
}

// A run of lattice doors (格扇): `leaves` leaves across `width`, `height` high (model units), the lattice core over the
// upper 0.58, panels below.
void latticeDoors(Kit& k, double width, double height, int leaves, const std::string& pattern, double stile, bool full)
{
    leaves = std::clamp(leaves, 1, 12);
    const double lw = width / leaves, d = 0.6 * stile;
    const std::string keep = k.group;
    for (int i = 0; i < leaves; ++i) {
        const double x0 = -width / 2 + i * lw, x1 = x0 + lw;
        k.group = "frame";
        // stiles and rails (边梃, 抹头): five rails dividing the core, a band panel, the skirt panel and a band panel
        frameElev(k, x0, 0, x1, height, stile, -d / 2, d / 2);
        const double zs[] = {0.1, 0.32, 0.38, 0.96};
        const double h = height;
        for (double f : zs) k.box(ON_3dPoint(x0 + stile * 0.5, -d / 2, f * h - stile / 2), ON_3dPoint(x1 - stile * 0.5, d / 2, f * h + stile / 2));
        // panels (裙板, 绦环板) set back
        k.box(ON_3dPoint(x0 + stile, -d / 4, stile), ON_3dPoint(x1 - stile, d / 6, 0.32 * h));
        k.box(ON_3dPoint(x0 + stile, -d / 4, 0.32 * h), ON_3dPoint(x1 - stile, d / 6, 0.38 * h));
        // the lattice core and the paper behind it
        const std::vector<V2> core = kit::rect(x0 + stile, 0.38 * h + stile / 2, x1 - stile, 0.96 * h - stile / 2);
        patternBars(k, core, pattern, std::min(lw, h) * 0.16, stile * 0.32, -d / 4, d / 4, full);
        k.group = "paper";
        k.box(ON_3dPoint(x0 + stile, -d / 2 + 0.002 * h, 0.38 * h), ON_3dPoint(x1 - stile, -d / 4, 0.96 * h));
    }
    k.group = keep;
}

// A stepped gable wall (马头墙): the wall along x from -L/2 to L/2, `h0` high at its ends, rising in `tiers` level steps
// each side to the top over a roof of `pitch` degrees; capped with a little tiled roof on every step, its outer ends
// turned up.
Made gableWall(Kit& k, double L, double h0, int tiers, double pitchDeg, double t, double over, bool full)
{
    Made m;
    tiers = std::clamp(tiers, 1, 4);
    const double tp = std::tan(std::clamp(pitchDeg, 10.0, 45.0) * ON_PI / 180);
    const double apex = h0 + L / 2 * tp;
    // The steps: 2 * tiers - 1 level pieces; the middle is the top.
    const int segs = 2 * tiers - 1;
    std::vector<double> xs;
    for (int i = 0; i <= segs; ++i) xs.push_back(-L / 2 + L * i / segs);
    std::vector<double> zs(static_cast<size_t>(segs), 0.0);
    for (int i = 0; i < segs; ++i) {
        const int lvl = std::min(i, segs - 1 - i);  // 0 at the ends
        zs[size_t(i)] = h0 + over + (apex - h0) * (lvl + 1) / tiers;
    }
    std::vector<V2> outline{{-L / 2, 0}, {L / 2, 0}};
    for (int i = segs - 1; i >= 0; --i) outline.push_back({xs[size_t(i) + 1], zs[size_t(i)]}), outline.push_back({xs[size_t(i)], zs[size_t(i)]});
    const std::string keep = k.group;
    k.group = "plaster";
    elev(k, outline, -t / 2, t / 2);
    // A little tiled roof on each step, overhanging; the outer end of each lower step turned up.
    k.group = "tile";
    const double cw = t * 2.2, ch = t * 0.9;
    for (int i = 0; i < segs; ++i) {
        const double a = xs[size_t(i)] - (i == 0 ? 0.6 * t : 0.15 * t), b = xs[size_t(i) + 1] + (i == segs - 1 ? 0.6 * t : 0.15 * t);
        const double z = zs[size_t(i)];
        side(k, {{-cw / 2, z - 0.15 * ch}, {cw / 2, z - 0.15 * ch}, {0, z + ch}}, a, b);
        const int lvl = std::min(i, segs - 1 - i);
        if (lvl < tiers - 1 || segs == 1) {
            // the turned-up end (座头) on the step's outer end
            const bool left = i < segs / 2 || segs == 1;
            const double xe = left ? a : b, s = left ? -1 : 1;
            elev(k, {{xe, z - 0.1 * ch}, {xe - s * 1.4 * cw, z + 0.3 * ch}, {xe - s * 1.6 * cw, z + 1.5 * ch}, {xe - s * 0.4 * cw, z + 0.9 * ch}}, -cw * 0.3, cw * 0.3);
            if (segs == 1) {
                const double xe2 = b;
                elev(k, {{xe2, z - 0.1 * ch}, {xe2 + 1.4 * cw, z + 0.3 * ch}, {xe2 + 1.6 * cw, z + 1.5 * ch}, {xe2 + 0.4 * cw, z + 0.9 * ch}}, -cw * 0.3, cw * 0.3);
            }
        }
        (void)full;
    }
    k.group = keep;
    m.ok = true;
    m.width = L, m.height = apex + over + ch, m.depth = cw;
    return m;
}

}  // namespace

namespace impl {

Made buildChinese(const std::string& b, const Values& a, const Ctx& c, Kit& k)
{
    const double F = c.module;  // a fen (or the type's module for the walls and windows)
    Made m;
    const std::string keep = k.group;
    if (b == "style.bracket_set") {
        m = bracketSet(k, F, whole(a, "jumps", 1), word(a, "kind", "column"), c.full);
    } else if (b == "style.platform") {
        // 台基: a base course, the body, a coping of slabs, corner stones; steps on the front.
        const double W = num(a, "width", 960) * F, D = num(a, "depth", 640) * F, H = num(a, "height", 60) * F;
        const double e = 0.05 * H, cop = 0.2 * H;
        k.group = "stone";
        boxC(k, 0, 0, 0, W + 2 * e, D + 2 * e, 0.12 * H);
        k.group = "brick";
        boxC(k, 0, 0, 0.12 * H, W, D, H - cop - 0.12 * H);
        k.group = "stone";
        boxC(k, 0, 0, H - cop, W + e, D + e, cop);
        for (int sx : {-1, 1})
            for (int sy : {-1, 1}) boxC(k, sx * (W / 2 - 0.15 * H), sy * (D / 2 - 0.15 * H), 0.12 * H, 0.32 * H + 0.04 * H, 0.32 * H + 0.04 * H, H - cop - 0.12 * H);
        if (yes(a, "steps", true)) {
            const double sw = num(a, "step_width", 300) * F, riser = 12 * F, tread = 26 * F;
            const int n = std::max(1, int(std::lround(H / riser)));
            const double r = H / n;
            for (int i = 0; i < n; ++i) k.box(ON_3dPoint(-sw / 2, D / 2, i * r), ON_3dPoint(sw / 2, D / 2 + (n - i) * tread, (i + 1) * r));
            // the sloping side stones (垂带)
            for (int sx : {-1, 1}) side(k, {{D / 2, 0}, {D / 2 + n * tread + 0.3 * tread, 0}, {D / 2, H + 0.02 * H}}, sx * sw / 2 - (sx < 0 ? 0.12 * sw : 0), sx * sw / 2 + (sx > 0 ? 0.12 * sw : 0));
        }
        m.ok = true, m.width = W, m.depth = D, m.height = H;
    } else if (b == "style.eave_column") {
        // 檐柱 on a stone base (柱础): a square block and a low bulging drum; the shaft narrowing a little, its top
        // rounded back (卷杀).
        const double d = num(a, "diameter", 36) * F, H = num(a, "height", 280) * F;
        if (yes(a, "base", true)) {
            k.group = "stone";
            boxC(k, 0, 0, 0, 2 * d, 2 * d, 0.25 * d);
            k.lathe(ON_3dPoint(0, 0, 0.25 * d), {{0.85 * d, 0}, {0.82 * d, 0.06 * d}, {0.66 * d, 0.14 * d}, {0.55 * d, 0.18 * d}}, c.full ? 20 : 10);
        }
        k.group = "column";
        const double z0 = yes(a, "base", true) ? 0.4 * d : 0;
        k.lathe(ON_3dPoint(0, 0, z0), {{d / 2, 0}, {0.49 * d, 0.6 * (H - z0)}, {0.465 * d, H - z0 - 0.3 * d}, {0.42 * d, H - z0 - 0.08 * d}, {0.38 * d, H - z0}}, c.full ? 20 : 10);
        m.ok = true, m.width = 2 * d, m.height = H, m.dims["diameter"] = d;
    } else if (b == "style.beam") {
        // 阑额 (a beam between columns, 30 x 20 fen) and the plate on it (普拍方, laid flat).
        const double L = num(a, "length", 300) * F, h = num(a, "height", 30) * F, w = num(a, "width", 20) * F;
        k.group = "trim";
        k.box(ON_3dPoint(-L / 2, -w / 2, -h), ON_3dPoint(L / 2, w / 2, 0));
        if (yes(a, "plate", true)) k.box(ON_3dPoint(-L / 2, -0.75 * h, 0), ON_3dPoint(L / 2, 0.75 * h, 0.5 * h));
        m.ok = true, m.width = L, m.height = h * 1.5;
    } else if (b == "style.queti") {
        // 雀替: a pair of brackets under a beam, either side of a column (`gap` across), their undersides curving up.
        const double L = num(a, "length", 90) * F, h = num(a, "height", 36) * F, t = num(a, "thickness", 12) * F, g = num(a, "gap", 36) * F / 2;
        k.group = "bracket";
        for (int s : {-1, 1}) {
            std::vector<V2> p{{s * g, 0}, {s * (g + L), 0}, {s * (g + L), -0.12 * h}};
            const int pc = c.full ? 8 : 3;
            for (int i = 1; i <= pc; ++i) {
                const double f = double(i) / pc;
                const double x = g + L * (1 - f), z = -h * (0.12 + 0.88 * std::pow(f, 1.8));
                const double lobe = c.full ? 0.06 * h * std::sin(f * ON_PI * 3) : 0;
                p.push_back({s * x, z - lobe});
            }
            p.push_back({s * g, -h});
            elev(k, p, -t / 2, t / 2);
        }
        m.ok = true, m.width = 2 * (g + L), m.height = h;
    } else if (b == "style.lattice_door") {
        const double W = num(a, "width", 320) * F, H = num(a, "height", 280) * F;
        latticeDoors(k, W, H, whole(a, "leaves", 4), word(a, "pattern", "square"), num(a, "stile", 6) * F, c.full);
        m.ok = true, m.width = W, m.height = H;
    } else if (b == "style.gable_wall") {
        m = gableWall(k, num(a, "length", 90) * F, num(a, "height", 55) * F, whole(a, "tiers", 3), num(a, "pitch", 28), num(a, "thickness", 3.6) * F,
                      num(a, "above", 6) * F, c.full);
    } else if (b == "style.flying_corner") {
        // A corner of a hip roof (two slopes and the eave round the corner) with its corner turned up.
        const double R = num(a, "reach", 300) * F, lift = num(a, "lift", 40) * F, push = num(a, "push", 30) * F, t = num(a, "thickness", 16) * F;
        const double p = num(a, "pitch", 30), tp = std::tan(p * ON_PI / 180);
        const double S = 1.4 * R;  // the slopes' size
        k.group = "tile";
        // two slopes meeting on the hip from the corner (0,0) inwards to (-S, -S)
        kit::Poly roof;
        const double zt = S * tp;
        roof.p = {P3(0, 0, 0), P3(-S, 0, 0), P3(-S, -S, zt), P3(0, -S, 0), P3(0, 0, -t), P3(-S, 0, -t), P3(-S, -S, zt - t), P3(0, -S, -t)};
        roof.f = {{{0, 1, 2}, {}}, {{0, 2, 3}, {}}, {{4, 6, 5}, {}}, {{4, 7, 6}, {}}, {{0, 4, 5, 1}, {}}, {{3, 7, 4, 0}, {}}, {{1, 5, 6, 2}, {}}, {{2, 6, 7, 3}, {}}};
        k.poly(roof);
        if (c.full) {
            tileRolls(k, {P3(0, 0, 0), P3(-S, 0, 0), P3(-S, -S, zt)}, ON_CrossProduct(ON_3dVector(-S, 0, 0), ON_3dVector(-S, -S, zt)), ON_3dVector(0, 1, 0), 22 * F, 6 * F);
            tileRolls(k, {P3(0, 0, 0), P3(-S, -S, zt), P3(0, -S, 0)}, ON_CrossProduct(ON_3dVector(-S, -S, zt), ON_3dVector(0, -S, 0)), ON_3dVector(1, 0, 0), 22 * F, 6 * F);
        }
        ridge(k, ON_3dPoint(-S, -S, zt), ON_3dPoint(0, 0, 0), 14 * F, 18 * F, "hip", c.full);
        flyingCorner(k, ON_3dPoint(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), R, lift, push, t, p, c.full);
        m.ok = true, m.width = S, m.depth = S, m.height = zt + lift;
    } else if (b == "style.tile_roof") {
        // A sloping roof panel (its eave along x at the origin, rising back along -y) with tile rolls and a ridge.
        const double W = num(a, "width", 400) * F, Ls = num(a, "slope", 300) * F, p = num(a, "pitch", 30) * ON_PI / 180;
        const double t = num(a, "thickness", 16) * F;
        const ON_3dVector up(0, -std::cos(p), std::sin(p));
        k.group = "tile";
        k.extrude(ON_3dPoint(-W / 2, 0, -t), ON_3dVector(1, 0, 0), up, kit::rect(0, 0, W, Ls), {}, ON_3dVector(0, 0, t));
        const ON_3dPoint e0(-W / 2, 0, 0), e1(W / 2, 0, 0), r1 = e1 + up * Ls, r0 = e0 + up * Ls;
        if (c.full) tileRolls(k, {e0, e1, r1, r0}, ON_CrossProduct(ON_3dVector(1, 0, 0), up), ON_3dVector(0, 1, 0), num(a, "roll_pitch", 22) * F, num(a, "roll", 6) * F);
        ridge(k, r0, r1, 18 * F, 22 * F, "main", c.full);
        m.ok = true, m.width = W, m.depth = Ls * std::cos(p), m.height = Ls * std::sin(p);
    } else if (b == "style.hanging_gate") {
        // 垂花门: two posts on the wall line, two short posts hanging from beams cantilevered forwards (lotus buds under
        // them), a small gable roof of tiles across, doors between the posts, steps.
        const double S = num(a, "span", 260) * F, H = num(a, "height", 300) * F, P = num(a, "reach", 70) * F, d = 20 * F;
        k.group = "column";
        for (int sx : {-1, 1}) {
            boxC(k, sx * S / 2, 0, 0, d, d, H);
            boxC(k, sx * S / 2, P, H - 0.55 * P, 0.8 * d, 0.8 * d, 0.55 * P);
            k.group = "bracket";
            k.lathe(ON_3dPoint(sx * S / 2, P, H - 0.55 * P), {{0.0, -0.32 * P}, {0.35 * d, -0.26 * P}, {0.55 * d, -0.14 * P}, {0.5 * d, -0.04 * P}, {0.4 * d, 0}}, c.full ? 12 : 6);
            k.group = "column";
        }
        k.group = "trim";
        // the cantilevered beams and the cross beams
        for (int sx : {-1, 1}) k.box(ON_3dPoint(sx * S / 2 - 0.5 * d, -0.6 * P, H - 0.2 * d), ON_3dPoint(sx * S / 2 + 0.5 * d, P + 0.6 * d, H + 0.6 * d));
        for (double y : {0.0, P}) k.box(ON_3dPoint(-S / 2 - 0.5 * d, y - 0.4 * d, H - 0.55 * d), ON_3dPoint(S / 2 + 0.5 * d, y + 0.4 * d, H));
        // the roof: a gable across the opening
        const double rw = P + 1.6 * P, pitch = 0.5;
        const double yc = P / 2, zr = H + 0.6 * d, apex = zr + rw / 2 * pitch;
        k.group = "tile";
        side(k, {{yc - rw / 2, zr}, {yc + rw / 2, zr}, {yc + rw / 2, zr + 0.1 * d}, {yc, apex}, {yc - rw / 2, zr + 0.1 * d}}, -S / 2 - 0.9 * P, S / 2 + 0.9 * P);
        if (c.full)
            for (int s : {-1, 1}) {
                const ON_3dPoint e0(-S / 2 - 0.9 * P, yc + s * rw / 2, zr + 0.1 * d), e1(S / 2 + 0.9 * P, yc + s * rw / 2, zr + 0.1 * d);
                const ON_3dPoint t0(-S / 2 - 0.9 * P, yc, apex), t1(S / 2 + 0.9 * P, yc, apex);
                tileRolls(k, {e0, e1, t1, t0}, ON_3dVector(0, s * pitch, 1), ON_3dVector(0, double(s), 0), 22 * F, 6 * F);
            }
        ridge(k, ON_3dPoint(-S / 2 - 0.9 * P, yc, apex), ON_3dPoint(S / 2 + 0.9 * P, yc, apex), 16 * F, 20 * F, "main", c.full);
        // the doors
        k.group = "frame";
        k.box(ON_3dPoint(-S / 2 + d / 2, -0.25 * d, 0), ON_3dPoint(S / 2 - d / 2, 0.25 * d, H - 0.6 * d));
        // steps
        k.group = "stone";
        for (int i = 0; i < 3; ++i) k.box(ON_3dPoint(-S / 2 - d, 0.5 * d, -(i + 1) * 12 * F), ON_3dPoint(S / 2 + d, P + (3 - i) * 26 * F, -i * 12 * F));
        m.ok = true, m.width = S + 1.8 * P, m.height = apex - 0, m.depth = rw;
    } else if (b == "style.leak_window") {
        // 漏窗: a wall panel with an opening of a shape (round, hexagon, octagon, square, vase) filled with a pattern of
        // bars by rule, a moulded frame round it.
        const double Wd = num(a, "wall_width", 16) * F, Wh = num(a, "wall_height", 20) * F, t = num(a, "thickness", 2.4) * F;
        const double D = num(a, "size", 10) * F, zc = num(a, "centre", 11) * F;
        const std::string shape = word(a, "shape", "round");
        std::vector<V2> hole;
        if (shape == "square") hole = kit::rect(-D / 2, zc - D / 2, D / 2, zc + D / 2);
        else {
            const int n = shape == "hexagon" ? 6 : shape == "octagon" ? 8 : c.full ? 32 : 16;
            for (const V2& p : kit::circle(D / 2, n, shape == "hexagon" ? 0 : ON_PI / n)) hole.push_back({p.x, zc + p.y});
        }
        k.group = "plaster";
        elev(k, kit::rect(-Wd / 2, 0, Wd / 2, Wh), -t / 2, t / 2, {hole});
        k.group = "stone";
        // the frame: a band round the opening, both faces
        std::vector<V2> outer = grow(hole, 0.07 * D);
        elev(k, outer, t / 2 - 0.01 * t, t / 2 + 0.06 * t, {hole});
        elev(k, outer, -t / 2 - 0.06 * t, -t / 2 + 0.01 * t, {hole});
        k.group = "plaster";
        patternBars(k, hole, word(a, "pattern", "diamond"), D * 0.14, 0.035 * D, -t * 0.2, t * 0.2, c.full);
        // a tiled coping on the wall
        k.group = "tile";
        side(k, {{-t * 1.1, Wh}, {t * 1.1, Wh}, {0, Wh + 0.45 * t}}, -Wd / 2 - 0.2 * t, Wd / 2 + 0.2 * t);
        m.ok = true, m.width = Wd, m.height = Wh;
    } else if (b == "style.brick_stone") {
        // 出砖入石: bands of upright stones of uneven widths with brick courses packed into the slanting gaps between
        // them, between bands of plain brick; the bricks stand proud, the stones are set back. Widths by a fixed rule
        // (a repeating sequence), so the same panel always comes out the same.
        const double W = num(a, "width", 300) * F, H = num(a, "height", 240) * F, bh = num(a, "brick", 6) * F, proud = 0.15 * bh;
        const double sh = num(a, "stone", 42) * F;
        k.group = "plaster";
        k.box(ON_3dPoint(-W / 2, -2 * bh, 0), ON_3dPoint(W / 2, -0.35 * bh, H));
        static const double widths[] = {0.9, 1.25, 0.75, 1.1, 1.4, 0.85, 1.0, 1.2};
        static const double slants[] = {0.18, -0.12, 0.25, -0.2, 0.1, -0.25, 0.15, -0.08};
        double z = 0;
        int band = 0, wi = 0;
        const int brickCourses = c.full ? 3 : 2;
        while (z + bh < H) {
            if (band % 2 == 0) {
                // plain brick courses (running bond)
                for (int cnum = 0; cnum < brickCourses && z + bh <= H + 1e-9; ++cnum, z += bh) {
                    k.group = "brick";
                    const double bl = 4 * bh;
                    for (double x = -W / 2 - (cnum % 2) * bl / 2; x < W / 2; x += bl) {
                        const double x0 = std::max(x, -W / 2), x1 = std::min(x + bl - 0.15 * bh, W / 2);
                        if (x1 - x0 > 0.3 * bh) k.box(ON_3dPoint(x0, -0.4 * bh, z), ON_3dPoint(x1, proud, z + bh - 0.12 * bh));
                    }
                }
            } else {
                const double z0 = z, z1 = std::min(H, z + sh);
                double x = -W / 2;
                std::vector<std::pair<V2, V2>> gaps;  // the slanted gap's left edge (bottom, top) per stone
                double prevBot = -W / 2, prevTop = -W / 2;
                while (x < W / 2 - 0.5 * sh) {
                    const double w = sh * widths[wi % 8], s = sh * slants[wi % 8];
                    ++wi;
                    const double gap = 1.5 * bh;
                    const double lb = x + gap, lt = x + gap + s;  // the stone's left edge, bottom and top
                    const double rb = std::min(W / 2, lb + w), rt = std::min(W / 2, lt + w - 0.5 * s);
                    if (rb - lb < 0.4 * sh || rt - lt < 0.3 * sh) break;
                    k.group = "stone";
                    elev(k, {{lb, z0 + 0.06 * bh}, {rb, z0 + 0.06 * bh}, {rt, z1 - 0.06 * bh}, {lt, z1 - 0.06 * bh}}, -0.4 * bh, -0.05 * bh);
                    // bricks laid flat in the gap from the stone before
                    k.group = "brick";
                    const int nc = std::max(1, int((z1 - z0) / (bh * 0.55)));
                    for (int i = 0; i < nc; ++i) {
                        const double za = z0 + (z1 - z0) * i / nc, zb = z0 + (z1 - z0) * (i + 1) / nc - 0.1 * bh;
                        const double f = (i + 0.5) / nc;
                        const double gl = prevBot + (prevTop - prevBot) * f, gr = lb + (lt - lb) * f;
                        if (gr - gl > 0.4 * bh) k.box(ON_3dPoint(gl + 0.05 * bh, -0.4 * bh, za), ON_3dPoint(gr - 0.05 * bh, proud, zb));
                    }
                    prevBot = rb, prevTop = rt;
                    x = std::max(rb, rt);
                }
                z = z1;
            }
            ++band;
        }
        m.ok = true, m.width = W, m.height = H;
    } else {
        return m;
    }
    k.group = keep;
    return m;
}

}  // namespace impl

}  // namespace dn::arch::parts
