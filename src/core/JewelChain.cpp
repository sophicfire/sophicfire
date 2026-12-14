// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The chain along a curve: card 66N-1's links (cable, oval, box, curb, figaro), extended by card 66F
// (docs/commands/batch66_jewelry_language.md, "66F"): rope and folded box links, links laid from hook to hook by chord
// (so each link stays straight and touches its neighbours on a bend, as a real chain lies), the count worked out from
// the length, a closed chain evened out to meet, and a check for links that run into each other on a tight bend.
// See core/JewelNodes.h. The link proportions are our own, from general jewellery practice (the wire, the inside length
// and width); no maker's chain is copied.
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#include "core/JewelNodes.h"
#include "core/ThroughPoints.h"

namespace dn::jewelnodes {

namespace {

// The links' own figures, in units of the wire (found by trying arrangements until neighbouring wires kept a wire
// apart and each link passed through the ones it should; see the card's notes).
constexpr double kBoxFold = 0.7;       // a box link is bent up at 0.7 of its half side
constexpr double kBoxPitch = 0.575;    // box links a 0.575 of their inside side apart, each a quarter turn round
constexpr double kRopeTilt = 20.0;     // rope rings lean 20 degrees along the chain
constexpr double kRopePitch = 0.4;     // rope rings 0.4 of their inside diameter apart (1.8 wires)
constexpr double kRopeTurn = 130.0;    // and each turned 130 degrees round the chain from the last (120 + a slow twist)

// A stadium (a rounded square for Box) as card 66N-1 drew it, x along the chain, y across: turned along its length
// for Curb and Figaro links so they lie flat against each other.
std::vector<ON_3dPoint> stadiumLine(LinkKind kind, double inLength, double inWidth, double wire)
{
    const double a = 0.5 * (inLength + wire), b = 0.5 * (inWidth + wire);
    std::vector<ON_2dPoint> q;
    const int n = 40;
    // Two half circles of radius b and straight sides (an ellipse when the link is round).
    const double flat = std::max(0.0, a - b);
    const double perim = 2 * ON_PI * b + 4 * flat;
    for (int j = 0; j < n; ++j) {
        double s = perim * j / n;
        ON_2dPoint p;
        if (s < ON_PI * b) {
            const double ang = -ON_PI / 2 + s / b;
            p = ON_2dPoint(flat + b * std::cos(ang), b * std::sin(ang));
        } else if ((s -= ON_PI * b) < 2 * flat) {
            p = ON_2dPoint(flat - s, b);
        } else if ((s -= 2 * flat) < ON_PI * b) {
            const double ang = ON_PI / 2 + s / b;
            p = ON_2dPoint(-flat + b * std::cos(ang), b * std::sin(ang));
        } else {
            s -= ON_PI * b;
            p = ON_2dPoint(-flat + s, -b);
        }
        q.push_back(p);
    }
    std::vector<ON_3dPoint> out;
    const bool twist = kind == LinkKind::Curb || kind == LinkKind::Figaro;
    for (const auto& p : q) {
        if (!twist) {
            out.emplace_back(p.x, p.y, 0);
            continue;
        }
        // Turned round x by up to 45 degrees at the ends, the other way at each end: a quarter turn from one end to
        // the next link's, as a curb link is twisted before it is pressed flat.
        const double psi = 0.25 * ON_PI * (p.x / std::max(1e-12, a));
        out.emplace_back(p.x, p.y * std::cos(psi), p.y * std::sin(psi));
    }
    return out;
}

// A box link: a rounded square of inside side q, its two ends bent up (+z) at kBoxFold of its half side, a U.
std::vector<ON_3dPoint> boxLine(double q, double wire)
{
    const double h = 0.5 * (q + wire), r = 0.3 * h, c = h - r, fold = kBoxFold * h;
    const double sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
    std::vector<ON_3dPoint> out;
    const int per = 12;
    for (int k = 0; k < 4; ++k)
        for (int j = 0; j < per; ++j) {
            const double ang = 0.5 * ON_PI * k + 0.5 * ON_PI * j / (per - 1);
            double x = sx[k] * c + r * std::cos(ang);
            const double y = sy[k] * c + r * std::sin(ang);
            double z = 0;
            if (std::abs(x) > fold) z = std::abs(x) - fold, x = x > 0 ? fold : -fold;
            if (j == per - 1 && k < 3) continue;  // the next corner starts here
            out.emplace_back(x, y, z);
        }
    return out;
}

// A rope ring: a circle of inside diameter q round the chain's line, its plane holding z and a direction leaning
// kRopeTilt from the chain (x) towards y.
std::vector<ON_3dPoint> ropeLine(double q, double wire)
{
    const double R = 0.5 * (q + wire), t = kRopeTilt * ON_PI / 180;
    const ON_3dVector u(std::cos(t), std::sin(t), 0);
    std::vector<ON_3dPoint> out;
    const int n = 36;
    for (int j = 0; j < n; ++j) {
        const double a = 2 * ON_PI * j / n;
        out.push_back(ON_3dPoint(0, 0, 0) + R * std::cos(a) * u + R * std::sin(a) * ON_3dVector::ZAxis);
    }
    return out;
}

double dist(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b); }

// The point a chord `c` on from arc length s0 (point p0), searching forward no further than sMax; false when the
// curve ends first.
bool stepChord(const CurveFrames& f, double s0, const ON_3dPoint& p0, double c, double sMax, double& s1, ON_3dPoint& p1)
{
    const double ds = std::max(1e-12, c / 8);
    double a = s0, b = s0;
    for (int k = 0;; ++k) {
        b = std::min(a + ds, sMax);
        if (dist(f.at(b).origin, p0) >= c) break;
        if (b >= sMax || k > 1000000) return false;
        a = b;
    }
    for (int it = 0; it < 48; ++it) {
        const double m = 0.5 * (a + b);
        (dist(f.at(m).origin, p0) < c ? a : b) = m;
    }
    s1 = b, p1 = f.at(b).origin;
    return true;
}

// Segment to segment distance (and the middle of the nearest points).
double segSeg(const ON_3dPoint& p1, const ON_3dPoint& q1, const ON_3dPoint& p2, const ON_3dPoint& q2, ON_3dPoint* mid)
{
    const ON_3dVector d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const double a = d1 * d1, e = d2 * d2, f = d2 * r, c = d1 * r, b = d1 * d2;
    double s = 0, t = 0;
    const double den = a * e - b * b;
    if (a <= 1e-300 && e <= 1e-300) {
        s = t = 0;
    } else if (a <= 1e-300) {
        t = std::clamp(f / e, 0.0, 1.0);
    } else if (e <= 1e-300) {
        s = std::clamp(-c / a, 0.0, 1.0);
    } else {
        s = den > 1e-300 ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0.0;
        t = (b * s + f) / e;
        if (t < 0) t = 0, s = std::clamp(-c / a, 0.0, 1.0);
        else if (t > 1) t = 1, s = std::clamp((b - c) / a, 0.0, 1.0);
    }
    const ON_3dPoint x = p1 + s * d1, y = p2 + t * d2;
    if (mid) *mid = 0.5 * (x + y);
    return x.DistanceTo(y);
}

double loopDistance(const std::vector<ON_3dPoint>& A, const std::vector<ON_3dPoint>& B, ON_3dPoint* at)
{
    double best = 1e300;
    const size_t n = A.size(), m = B.size();
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < m; ++j) {
            ON_3dPoint mid;
            const double d = segSeg(A[i], A[(i + 1) % n], B[j], B[(j + 1) % m], &mid);
            if (d < best) best = d, *at = mid;
        }
    return best;
}

struct Kind;
double pitchOf(LinkKind kind, const Kind& k, int i);

// Links may be pulled apart by this much of a wire at most (a taut link's wire already bears on the next one's: the
// clash check allows 0.06 of a wire).
constexpr double kStretch = 0.03;

// From arc length s0 (point p0), n links' hooks, each pitch times f on from the last; the last hook's arc length (1e300
// when the curve ends first).
double walkSpacing(const CurveFrames& frames, LinkKind kind, const Kind& k, int n, double s0, const ON_3dPoint& p0, double f, double sMax,
                   std::vector<double>* sOut, std::vector<ON_3dPoint>* pOut)
{
    double sw = s0;
    ON_3dPoint pw = p0;
    if (sOut) sOut->assign(1, s0), pOut->assign(1, p0);
    for (int i = 0; i < n; ++i) {
        double s1;
        ON_3dPoint p1;
        if (!stepChord(frames, sw, pw, f * pitchOf(kind, k, i), sMax, s1, p1)) return 1e300;
        sw = s1, pw = p1;
        if (sOut) sOut->push_back(sw), pOut->push_back(pw);
    }
    return sw;
}

// The spacing factor that puts the n-th hook at `target` (between half and twice the pitch); none when it cannot.
std::optional<double> solveSpacing(const CurveFrames& frames, LinkKind kind, const Kind& k, int n, double s0, const ON_3dPoint& p0,
                                   double target, double sMax)
{
    double lo = 0.5, hi = 2.0;
    if (walkSpacing(frames, kind, k, n, s0, p0, lo, sMax, nullptr, nullptr) > target) return std::nullopt;
    if (walkSpacing(frames, kind, k, n, s0, p0, hi, sMax, nullptr, nullptr) < target) return std::nullopt;
    for (int it = 0; it < 50; ++it) {
        const double m = 0.5 * (lo + hi);
        (walkSpacing(frames, kind, k, n, s0, p0, m, sMax, nullptr, nullptr) < target ? lo : hi) = m;
    }
    return 0.5 * (lo + hi);
}

// What laying links along a curve gives, before they are made solid.
struct Laid {
    std::vector<std::vector<ON_3dPoint>> lines;
    std::vector<double> along;  // each link's middle, as a length along the curve
    std::vector<ON_Plane> frames;
    double pitch = 0, length = 0;
    bool closed = false;
    std::string why;
};

struct Kind {
    double li = 0, wi = 0, d = 0;
};

Kind kindOf(const ChainSet& s)
{
    Kind k;
    k.d = s.wire;
    double li = 0, wi = 0;
    linkInside(s.kind, s.wire, li, wi);
    k.li = s.length > 0 ? s.length : li;
    k.wi = s.width > 0 ? s.width : wi;
    if (s.kind == LinkKind::Box || s.kind == LinkKind::Rope) {
        // One size: a square, a round ring.
        if (s.length <= 0 && s.width > 0) k.li = k.wi;
        k.wi = k.li;
    }
    return k;
}

// The distance from one link to the next.
double pitchOf(LinkKind kind, const Kind& k, int i)
{
    switch (kind) {
    case LinkKind::Box: return kBoxPitch * k.li;
    case LinkKind::Rope: return kRopePitch * k.li;
    case LinkKind::Figaro: return i % 4 == 3 ? 2.2 * k.li : k.li;
    default: return k.li;
    }
}

std::vector<ON_3dPoint> lineOf(LinkKind kind, const Kind& k, int i)
{
    switch (kind) {
    case LinkKind::Box: return boxLine(k.li, k.d);
    case LinkKind::Rope: return ropeLine(k.li, k.d);
    case LinkKind::Figaro: return stadiumLine(kind, i % 4 == 3 ? 2.2 * k.li : k.li, k.wi, k.d);
    default: return stadiumLine(kind, k.li, k.wi, k.d);
    }
}

// How far a link's wire (its centre line, as card 66N-1 measured a chain's length) reaches past its two hooks along the
// chain (a cable link: half a wire).
double reachPast(LinkKind kind, const Kind& k, int i)
{
    double mx = 0;
    for (const auto& p : lineOf(kind, k, i)) mx = std::max(mx, std::abs(p.x));
    return std::max(0.0, mx - 0.5 * pitchOf(kind, k, i));
}

// How many links a closed chain takes: links that turn must come round to where they started.
int roundTo(LinkKind kind)
{
    switch (kind) {
    case LinkKind::Cable:
    case LinkKind::Oval: return 2;
    case LinkKind::Box:
    case LinkKind::Figaro: return 4;
    case LinkKind::Rope: return 3;
    default: return 1;
    }
}

Laid lay(const CurveFrames& frames, const ChainSet& s)
{
    Laid out;
    const Kind k = kindOf(s);
    out.closed = s.closed < 0 ? frames.closed() : s.closed == 1;
    const double L = frames.length();
    std::vector<double> hs;  // the hooks, as lengths along
    std::vector<ON_3dPoint> hp;
    double turn = kRopeTurn;
    if (out.closed) {
        // As many whole links as fit round (a whole number of turns of the pattern), then each stretched a little
        // (never squeezed, so neighbours never press into each other) to meet the first.
        const ON_3dPoint p0 = frames.at(0).origin;
        int fit = 0;
        double sNow = 0;
        ON_3dPoint pNow = p0;
        for (int i = 0; i < 1000000; ++i) {
            double s1;
            ON_3dPoint p1;
            if (!stepChord(frames, sNow, pNow, pitchOf(s.kind, k, i), L, s1, p1)) break;
            // The last link must still reach back to the start.
            sNow = s1, pNow = p1, ++fit;
        }
        const int per = roundTo(s.kind);
        // A whole round of the pattern: the count below (links pulled a hair tighter) when that stays within a small
        // part of a wire, else the count above (links a little slack): a taut link cannot open further.
        int n = fit - fit % per;
        const auto down = n >= std::max(2, per) ? solveSpacing(frames, s.kind, k, n, 0, p0, L, 4 * L) : std::nullopt;
        if (!down || (*down - 1) * k.li > kStretch * k.d) {
            n = fit - fit % per + per;
            const auto up = solveSpacing(frames, s.kind, k, n, 0, p0, L, 4 * L);
            if (!up) return out.why = "Too short to close.", std::move(out);
            walkSpacing(frames, s.kind, k, n, 0, p0, *up, 4 * L, &hs, &hp);
        } else {
            walkSpacing(frames, s.kind, k, n, 0, p0, *down, 4 * L, &hs, &hp);
        }
        hp.back() = p0;  // exactly round
        if (s.kind == LinkKind::Rope) {
            // The rings' twist comes round too: 120 degrees a link and whole turns over the chain.
            const int j = std::max(0, int(std::lround(n * (kRopeTurn - 120.0) / 360.0)));
            turn = 120.0 + 360.0 * j / n;
        }
        out.length = L;
    } else {
        const double stop = s.total > 0 ? std::min(L, s.start + s.total) : L;
        double sNow = std::clamp(s.start + reachPast(s.kind, k, 0), 0.0, L);
        ON_3dPoint pNow = frames.at(sNow).origin;
        hs.push_back(sNow), hp.push_back(pNow);
        for (int i = 0; i < 1000000; ++i) {
            double s1;
            ON_3dPoint p1;
            if (!stepChord(frames, sNow, pNow, pitchOf(s.kind, k, i), stop, s1, p1)) break;
            if (s1 + reachPast(s.kind, k, i) > stop + 1e-9 * (1 + L)) break;
            sNow = s1, pNow = p1;
            hs.push_back(sNow), hp.push_back(pNow);
        }
        if (hs.size() < 2) return out.why = "The curve is shorter than one link.", std::move(out);
        int n = int(hs.size()) - 1;
        if (s.flatEnds && (s.kind == LinkKind::Cable || s.kind == LinkKind::Oval || s.kind == LinkKind::Box)) {
            // The last link turned like the first (an odd count), so a ring through either end stands across it.
            if (n > 1 && n % 2 == 0) --n;
        }
        hs.resize(size_t(n) + 1), hp.resize(size_t(n) + 1);
        if (s.fill) {
            // Spaced so the last link ends exactly at the end: these links pulled a hair tighter when that stays
            // within a small part of a wire, else one (or two, to keep the ends flat) more, a little slack.
            const double target = stop - reachPast(s.kind, k, n - 1);
            const ON_3dPoint start = hp[0];
            const double s0 = hs[0];
            const auto down = solveSpacing(frames, s.kind, k, n, s0, start, target, L);
            if (down && (*down - 1) * k.li <= kStretch * k.d) {
                walkSpacing(frames, s.kind, k, n, s0, start, *down, L, &hs, &hp);
            } else {
                const int more = s.flatEnds && (s.kind == LinkKind::Cable || s.kind == LinkKind::Oval || s.kind == LinkKind::Box) ? 2 : 1;
                if (const auto up = solveSpacing(frames, s.kind, k, n + more, s0, start, stop - reachPast(s.kind, k, n + more - 1), L)) {
                    n += more;
                    walkSpacing(frames, s.kind, k, n, s0, start, *up, L, &hs, &hp);
                }
            }
        }
        out.length = stop - s.start;
    }
    const int n = int(hs.size()) - 1;
    out.pitch = n > 0 ? hp[0].DistanceTo(hp[1]) : k.li;
    for (int i = 0; i < n; ++i) {
        const ON_3dPoint a = hp[size_t(i)], b = hp[size_t(i) + 1];
        ON_3dVector X = b - a;
        if (!X.Unitize()) X = frames.at(hs[size_t(i)]).xaxis;
        const double mid = 0.5 * (hs[size_t(i)] + hs[size_t(i) + 1]);
        const ON_Plane f = frames.at(mid);
        ON_3dVector Z = f.zaxis - (f.zaxis * X) * X;
        if (!Z.Unitize()) Z = f.yaxis;
        const ON_3dVector Y0 = ON_CrossProduct(Z, X);
        double roll = 0;
        switch (s.kind) {
        case LinkKind::Cable:
        case LinkKind::Oval: roll = i % 2 ? 90 : 0; break;
        case LinkKind::Box: roll = 90.0 * i; break;
        case LinkKind::Rope: roll = turn * i; break;
        default: break;
        }
        const double r = roll * ON_PI / 180;
        const ON_3dVector Y = std::cos(r) * Y0 + std::sin(r) * Z, Zr = -std::sin(r) * Y0 + std::cos(r) * Z;
        const ON_3dPoint o = 0.5 * (a + b);
        std::vector<ON_3dPoint> pts;
        for (const auto& p : lineOf(s.kind, k, i)) pts.push_back(o + X * p.x + Y * p.y + Zr * p.z);
        out.lines.push_back(std::move(pts));
        out.along.push_back(mid);
        out.frames.push_back(ON_Plane(o, X, Y));
    }
    return out;
}

// The radius of the circle through three points (0: in a line).
double radiusThrough(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const double A = a.DistanceTo(b), B = b.DistanceTo(c), C = c.DistanceTo(a);
    const double area2 = ON_CrossProduct(b - a, c - a).Length();
    return area2 > 1e-12 * (A * B + 1e-300) ? A * B * C / (2 * area2) : 0;
}

}  // namespace

// ---------------------------------------------------------------- names and proportions

const std::vector<std::string>& linkKindNames()
{
    static const std::vector<std::string> n{"Cable", "Oval", "Box", "Curb", "Figaro", "Rope"};
    return n;
}
std::optional<LinkKind> linkKindNamed(const std::string& text)
{
    const int i = namedIndex(text, linkKindNames());
    if (i < 0) return std::nullopt;
    return LinkKind(i);
}

void linkInside(LinkKind k, double d, double& length, double& width)
{
    switch (k) {
    case LinkKind::Cable: length = 3.2 * d, width = 1.8 * d; break;
    case LinkKind::Oval: length = 5 * d, width = 2.2 * d; break;
    case LinkKind::Box: length = width = 4 * d; break;
    case LinkKind::Curb: length = 4 * d, width = 2.4 * d; break;
    case LinkKind::Figaro: length = 3.2 * d, width = 2 * d; break;
    case LinkKind::Rope: length = width = 4.5 * d; break;
    }
}

double linkWidthForWire(LinkKind k, double d)
{
    // Across a link's outside (a rope chain's rings stand round its middle, so it is one ring across too).
    double li = 0, wi = 0;
    linkInside(k, d, li, wi);
    return wi + 2 * d;
}

double linkWireForWidth(LinkKind k, double width) { return width / std::max(1e-12, linkWidthForWire(k, 1.0)); }

// ---------------------------------------------------------------- the check

std::vector<ChainClash> chainClashes(const std::vector<std::vector<ON_3dPoint>>& lines, double wire, double allow, bool closed,
                                     const std::vector<double>& along)
{
    std::vector<ChainClash> out;
    const size_t n = lines.size();
    if (n < 2) return out;
    // Each link's middle and reach; only links whose spheres meet are measured (a grid of cells one reach across).
    std::vector<ON_3dPoint> mid(n);
    double reach = 0;
    for (size_t i = 0; i < n; ++i) {
        ON_3dPoint c(0, 0, 0);
        for (const auto& p : lines[i]) c += p;
        c = c / double(std::max<size_t>(1, lines[i].size()));
        mid[i] = c;
        for (const auto& p : lines[i]) reach = std::max(reach, c.DistanceTo(p));
    }
    const double cell = std::max(1e-12, 2 * reach + wire);
    std::map<std::tuple<long long, long long, long long>, std::vector<size_t>> grid;
    auto key = [&](const ON_3dPoint& p) {
        return std::make_tuple((long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell), (long long)std::floor(p.z / cell));
    };
    for (size_t i = 0; i < n; ++i) grid[key(mid[i])].push_back(i);
    for (size_t i = 0; i < n; ++i) {
        const auto [kx, ky, kz] = key(mid[i]);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = grid.find(std::make_tuple(kx + dx, ky + dy, kz + dz));
                    if (it == grid.end()) continue;
                    for (size_t j : it->second) {
                        if (j <= i || mid[i].DistanceTo(mid[j]) > cell) continue;
                        ON_3dPoint at;
                        const double d = loopDistance(lines[i], lines[j], &at);
                        if (d >= wire - allow) continue;
                        ChainClash c;
                        c.a = int(i), c.b = int(j), c.at = at, c.overlap = wire - d;
                        if (i < along.size()) c.along = along[i];
                        // The bend there: the circle through the middles of the link between the two and its
                        // neighbours' (an open chain's end link: the next one in).
                        size_t m = (i + j) / 2;
                        if (!closed) m = std::clamp<size_t>(m, 1, n >= 3 ? n - 2 : 1);
                        const size_t pi = m > 0 ? m - 1 : n - 1, ni = m + 1 < n ? m + 1 : 0;
                        if (n >= 3 && pi != m && ni != m) c.bend = radiusThrough(mid[pi], mid[m], mid[ni]);
                        out.push_back(c);
                    }
                }
    }
    std::sort(out.begin(), out.end(), [](const ChainClash& a, const ChainClash& b) { return a.a != b.a ? a.a < b.a : a.b < b.b; });
    return out;
}

double chainMinBend(const ChainSet& s)
{
    const Kind k = kindOf(s);
    if (!(k.d > 0)) return 0;
    const double allow = 0.06 * k.d;
    // Twelve links round an arc of radius R, open, in the xy plane.
    auto clashesAt = [&](double R) {
        const double len = 12 * pitchOf(s.kind, k, 0) + 4 * k.li;
        const double ang = std::min(1.9 * ON_PI, len / R);
        ON_Arc arc(ON_Circle(ON_xy_plane, R), ON_Interval(0, ang));
        ON_ArcCurve c(arc);
        const CurveFrames f(c, nullptr, 512);
        ChainSet t = s;
        t.closed = 0, t.total = 0, t.start = 0, t.fill = false;
        const Laid l = lay(f, t);
        if (l.lines.size() < 3) return true;  // the links do not even fit round
        return !chainClashes(l.lines, k.d, allow, false).empty();
    };
    // A straight chain must be clear first.
    {
        ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(20 * k.li, 0, 0));
        const CurveFrames f(line, nullptr, 512);
        ChainSet t = s;
        t.closed = 0, t.total = 0, t.start = 0, t.fill = false;
        const Laid l = lay(f, t);
        if (!chainClashes(l.lines, k.d, allow, false).empty()) return 0;
    }
    double lo = 0.2 * k.li, hi = 200 * k.li;
    if (!clashesAt(lo)) return lo;
    if (clashesAt(hi)) return hi;
    for (int it = 0; it < 30; ++it) {
        const double m = std::sqrt(lo * hi);
        (clashesAt(m) ? lo : hi) = m;
    }
    return hi;
}

// ---------------------------------------------------------------- the chain

ChainResult chain(const ON_Curve& path, const ChainSet& s, const ON_3dVector* up)
{
    ChainResult out;
    const double d = s.wire;
    if (!(d > 0)) return out.why = "The wire must be above 0.", std::move(out);
    double L0 = 0;
    {
        const CurveFrames probe(path, up, 16);
        if (!probe.ok()) return out.why = "The curve has no length.", std::move(out);
        L0 = probe.length();
    }
    const Kind k = kindOf(s);
    // Fine enough that a chord's end is found to a small part of a wire.
    const int samples = int(std::clamp(8.0 * L0 / std::max(1e-12, std::min(k.li, pitchOf(s.kind, k, 0))), 256.0, 200000.0));
    const CurveFrames frames(path, up, samples);
    if (!frames.ok()) return out.why = "The curve has no length.", std::move(out);
    Laid l = lay(frames, s);
    if (l.lines.empty()) return out.why = l.why.empty() ? "No link could be made." : l.why, std::move(out);
    out.closed = l.closed;
    out.length = l.length;
    out.pitch = l.pitch;
    out.wire = d;
    out.width = k.wi + 2 * d;
    if (s.solids) {
        for (const auto& line : l.lines)
            if (auto b = tubeThrough(line, std::vector<double>(line.size(), 0.5 * d), true, s.tol)) out.links.push_back(std::move(b));
        if (out.links.empty()) return out.why = "No link could be made.", std::move(out);
    }
    if (s.check) out.clashes = chainClashes(l.lines, d, 0.06 * d, l.closed, l.along);
    // The ends: the end links' farthest points on their wire (a ring through the end link is centred there).
    if (!l.closed) {
        for (int e = 0; e < 2; ++e) {
            const size_t i = e == 0 ? 0 : l.lines.size() - 1;
            const ON_Plane& f = l.frames[i];
            const ON_3dVector outward = e == 0 ? -f.xaxis : f.xaxis;
            ON_3dPoint far = l.lines[i].front();
            for (const auto& p : l.lines[i])
                if ((p - f.origin) * outward > (far - f.origin) * outward) far = p;
            out.hook[e] = far;
            out.out[e] = outward;
            // The end link's own plane: its centre line's spread least.
            ON_3dVector n = ON_CrossProduct(l.lines[i][0] - f.origin, l.lines[i][l.lines[i].size() / 4] - f.origin);
            if (!n.Unitize()) n = f.zaxis;
            out.across[e] = n;
        }
    }
    out.lines = std::move(l.lines);
    return out;
}

// ---------------------------------------------------------------- catenary

std::unique_ptr<ON_Curve> catenary(const ON_3dPoint& a, const ON_3dPoint& b, double length, const ON_3dVector& down)
{
    ON_3dVector dn = down;
    if (!dn.Unitize()) dn = -ON_3dVector::ZAxis;
    const ON_3dVector ab = b - a;
    const double Y = -(ab * dn);  // b above a
    ON_3dVector h = ab + Y * dn;  // the level part
    const double X = h.Length();
    const double span = ab.Length();
    if (!(span > 0)) return nullptr;
    const double S = std::max(length, span * (1 + 1e-9));
    std::vector<ON_3dPoint> pts;
    const int n = 96;
    if (X < 1e-9 * span || !h.Unitize()) {
        // Straight down: a line (the extra length cannot hang).
        return std::make_unique<ON_LineCurve>(a, b);
    }
    // sqrt(S^2 - Y^2) = 2 c sinh(X / 2c), for c.
    const double target = std::sqrt(std::max(S * S - Y * Y, X * X * (1 + 1e-12)));
    double lo = 1e-6 * X, hi = 1e6 * X;
    for (int it = 0; it < 200; ++it) {
        const double c = std::sqrt(lo * hi);
        const double v = 2 * c * std::sinh(std::min(700.0, X / (2 * c)));
        (v > target ? lo : hi) = c;
    }
    const double c = std::sqrt(lo * hi);
    const double x0 = 0.5 * X - c * std::atanh(std::clamp(Y / S, -0.999999999, 0.999999999));
    const double y0 = -c * std::cosh(-x0 / c);
    for (int i = 0; i <= n; ++i) {
        const double x = X * i / n;
        const double y = c * std::cosh((x - x0) / c) + y0;
        pts.push_back(a + x * h - y * dn);
    }
    pts.back() = b;
    auto crv = curveFromPoints(pts, 3, true, false);
    if (!crv) return nullptr;
    return std::unique_ptr<ON_Curve>(crv.release());
}

}  // namespace dn::jewelnodes
