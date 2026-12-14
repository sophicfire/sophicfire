// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2: surface textures by formula and basic sections (SurfaceTextures.h). Our own code.
#include "core/SurfaceTextures.h"
#include "SameRandom.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <random>

#include "core/ScaleDecor.h"

namespace dn::textures {

namespace {

constexpr double kPi = ON_PI;

std::string lowered(std::string s)
{
    std::string o;
    for (char c : s)
        if (c != ' ' && c != '_' && c != '-') o += char(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

double frac(double x) { return x - std::floor(x); }
double smooth01(double x)
{
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3 - 2 * x);
}
// Distance on the unit torus (the picture repeats).
double wrapDist(double x, double y, double cx, double cy)
{
    double dx = std::abs(x - cx), dy = std::abs(y - cy);
    dx = std::min(dx, 1 - dx), dy = std::min(dy, 1 - dy);
    return std::hypot(dx, dy);
}

struct Seed {
    double x, y, r;
};

std::vector<Seed> jittered(int g, double jitter, double r0, double r1, std::mt19937& rng)
{
    dn::UniformReal u(0, 1);
    std::vector<Seed> s;
    for (int i = 0; i < g; ++i)
        for (int j = 0; j < g; ++j)
            s.push_back({(i + 0.5 + jitter * (u(rng) - 0.5)) / g, (j + 0.5 + jitter * (u(rng) - 0.5)) / g, (r0 + (r1 - r0) * u(rng)) / g});
    return s;
}

// The two nearest seeds' distances.
void nearestTwo(const std::vector<Seed>& s, double x, double y, double& d1, double& d2)
{
    d1 = d2 = 1e9;
    for (const Seed& p : s) {
        const double d = wrapDist(x, y, p.x, p.y);
        if (d < d1) d2 = d1, d1 = d;
        else if (d < d2) d2 = d;
    }
}

}  // namespace

const std::vector<std::string>& textureNames()
{
    static const std::vector<std::string> n = {"Hammered", "Pitted", "Nugget", "Triangles", "Hexagons", "Squares", "Diamonds", "RaisedPoints"};
    return n;
}

std::optional<GrayImage> texturePicture(const std::string& name, int size, int seed)
{
    std::string which;
    for (const auto& n : textureNames())
        if (lowered(n) == lowered(name)) which = n;
    if (which.empty()) return std::nullopt;
    if (which == "Hammered") return scaletools::builtinPicture("Hammered", size);
    GrayImage img;
    img.width = img.height = std::max(16, size);
    img.values.resize(size_t(img.width) * size_t(img.height));
    std::mt19937 rng(unsigned(seed) * 2654435761u + 41u);
    std::vector<Seed> seeds;
    if (which == "Pitted") seeds = jittered(9, 0.9, 0.12, 0.3, rng);
    if (which == "Nugget") seeds = jittered(6, 0.8, 0, 0, rng);
    std::vector<Seed> hexes;
    if (which == "Hexagons") {
        const int n = 4, m = 4;  // rows m (even) so the hex rows repeat
        for (int j = 0; j < m; ++j)
            for (int i = 0; i < n; ++i) hexes.push_back({(i + 0.5 * (j % 2)) / n, (j + 0.5) / m, 0});
    }
    for (int py = 0; py < img.height; ++py)
        for (int px = 0; px < img.width; ++px) {
            const double x = (px + 0.5) / img.width, y = 1 - (py + 0.5) / img.height;
            double v = 0;
            if (which == "Pitted") {
                v = 1;
                for (const Seed& s : seeds) {
                    const double d = wrapDist(x, y, s.x, s.y) / s.r;
                    if (d < 1) v = std::min(v, d * d * d);  // a deep pit with a sharp rim
                }
            } else if (which == "Nugget") {
                double d1, d2;
                nearestTwo(seeds, x, y, d1, d2);
                v = std::sqrt(std::clamp(1 - std::pow(d1 / std::max(1e-9, d2), 2), 0.0, 1.0));
            } else if (which == "Triangles") {
                const int n = 4, m = 4;
                const double vv = y * m, uu = x * n - 0.5 * vv;
                const double fu = frac(uu), fv = frac(vv);
                double a, b, c;
                if (fu + fv < 1) a = fu, b = fv, c = 1 - fu - fv;
                else a = 1 - fu, b = 1 - fv, c = fu + fv - 1;
                v = std::clamp(3 * std::min({a, b, c}), 0.0, 1.0);
            } else if (which == "Hexagons") {
                double d1, d2;
                nearestTwo(hexes, x, y, d1, d2);
                v = std::clamp((d2 - d1) / std::max(1e-9, d2 + d1) * 2.2, 0.0, 1.0);
            } else if (which == "Squares") {
                const int n = 5;
                v = 1 - 2 * std::max(std::abs(frac(x * n) - 0.5), std::abs(frac(y * n) - 0.5));
            } else if (which == "Diamonds") {
                const int n = 4;
                const double u = (x + y) * n, w = (x - y) * n;
                v = 1 - 2 * std::max(std::abs(frac(u) - 0.5), std::abs(frac(w) - 0.5));
            } else if (which == "RaisedPoints") {
                const int n = 6;
                const double d = std::hypot(frac(x * n) - 0.5, frac(y * n) - 0.5) / 0.42;
                v = std::max(0.0, 1 - d);
            }
            img.values[size_t(py) * size_t(img.width) + size_t(px)] = float(std::clamp(v, 0.0, 1.0));
        }
    return img;
}

// ---------------------------------------------------------------- sections

namespace {

struct Builder {
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    void line(ON_3dPoint a, ON_3dPoint b)
    {
        if (a.DistanceTo(b) > 1e-12) pieces.push_back(std::make_unique<ON_LineCurve>(a, b));
    }
    void arc3(ON_3dPoint a, ON_3dPoint m, ON_3dPoint b)
    {
        ON_Arc arc;
        if (arc.Create(a, m, b)) pieces.push_back(std::make_unique<ON_ArcCurve>(arc));
        else line(a, b);
    }
    // An arc from a to b with tangent t at a.
    void arcTan(ON_3dPoint a, ON_3dVector t, ON_3dPoint b)
    {
        ON_Arc arc;
        if (arc.Create(a, t, b)) pieces.push_back(std::make_unique<ON_ArcCurve>(arc));
        else line(a, b);
    }
    void polyline(const std::vector<ON_3dPoint>& p, bool close)
    {
        for (size_t i = 0; i + 1 < p.size(); ++i) line(p[i], p[i + 1]);
        if (close && p.size() > 2) line(p.back(), p.front());
    }
    std::unique_ptr<ON_Curve> done()
    {
        auto pc = std::make_unique<ON_PolyCurve>();
        for (auto& p : pieces) pc->Append(p.release());
        pieces.clear();
        return pc;
    }
};

// A smooth closed curve on the points as control points, then fitted to `W` x `H` (its sampled extent), standing on
// y = 0 and centred on x = 0.
std::unique_ptr<ON_Curve> smoothLoop(const std::vector<ON_3dPoint>& p, double W, double H)
{
    auto c = std::make_unique<ON_NurbsCurve>();
    if (!c->CreatePeriodicUniformNurbs(3, 4, int(p.size()), p.data())) return nullptr;
    ON_BoundingBox b;
    const ON_Interval d = c->Domain();
    for (int i = 0; i <= 720; ++i) b.Set(c->PointAt(d.ParameterAt(i / 720.0)), i > 0);
    const double w = b.m_max.x - b.m_min.x, h = b.m_max.y - b.m_min.y;
    if (!(w > 0) || !(h > 0)) return c;
    c->Transform(ON_Xform::TranslationTransformation(-0.5 * (b.m_min.x + b.m_max.x), -b.m_min.y, 0));
    c->Transform(ON_Xform::DiagonalTransformation(W / w, H / h, 1));
    return c;
}

}  // namespace

const std::vector<std::string>& profileNames()
{
    static const std::vector<std::string> n = {"Round", "Oval",  "Square",  "Rounded",   "HalfRound", "Comfort", "Drum",   "Knife",
                                               "Bevel", "Diamond", "Trapezoid", "Heart", "Egg",       "Ogee",    "Channel"};
    return n;
}

std::unique_ptr<ON_Curve> basicProfile(const std::string& name, double W, double H, const ON_Plane& plane)
{
    std::string which;
    for (const auto& n : profileNames())
        if (lowered(n) == lowered(name)) which = n;
    if (which.empty() || !(W > 0) || !(H > 0) || !std::isfinite(W) || !std::isfinite(H)) return nullptr;
    const double w = W / 2;
    auto P = [](double x, double y) { return ON_3dPoint(x, y, 0); };
    Builder b;
    std::unique_ptr<ON_Curve> c;
    if (which == "Round") {
        c = std::make_unique<ON_ArcCurve>(ON_Circle(P(0, w), w));
    } else if (which == "Oval") {
        ON_Ellipse e(ON_Plane(P(0, H / 2), ON_3dVector::XAxis, ON_3dVector::YAxis), w, H / 2);
        auto n = std::make_unique<ON_NurbsCurve>();
        e.GetNurbForm(*n);
        c = std::move(n);
    } else if (which == "Square") {
        b.polyline({P(-w, 0), P(w, 0), P(w, H), P(-w, H)}, true);
    } else if (which == "Rounded") {
        const double r = 0.25 * std::min(W, H);
        b.line(P(-w + r, 0), P(w - r, 0));
        b.arcTan(P(w - r, 0), ON_3dVector::XAxis, P(w, r));
        b.line(P(w, r), P(w, H - r));
        b.arcTan(P(w, H - r), ON_3dVector::YAxis, P(w - r, H));
        b.line(P(w - r, H), P(-w + r, H));
        b.arcTan(P(-w + r, H), -ON_3dVector::XAxis, P(-w, H - r));
        b.line(P(-w, H - r), P(-w, r));
        b.arcTan(P(-w, r), -ON_3dVector::YAxis, P(-w + r, 0));
    } else if (which == "HalfRound") {
        b.line(P(-w, 0), P(w, 0));
        ON_Ellipse e(ON_xy_plane, w, H);
        // the upper half of the ellipse, from (w, 0) over to (-w, 0)
        ON_NurbsCurve full;
        e.GetNurbForm(full);
        // the ellipse starts at (w, 0) and turns counter-clockwise: its first half is the upper one, to (-w, 0)
        ON_Curve* half = full.DuplicateCurve();
        if (half->Trim(ON_Interval(full.Domain().Min(), full.Domain().Mid()))) b.pieces.emplace_back(half);
        else {
            delete half;
            b.arc3(P(w, 0), P(0, H), P(-w, 0));
        }
    } else if (which == "Comfort") {
        b.arc3(P(-w, 0.2 * H), P(0, 0), P(w, 0.2 * H));
        b.arc3(P(w, 0.2 * H), P(0, H), P(-w, 0.2 * H));
    } else if (which == "Drum") {
        b.arc3(P(-w, 0.12 * H), P(0, 0), P(w, 0.12 * H));
        b.line(P(w, 0.12 * H), P(w, 0.88 * H));
        b.arc3(P(w, 0.88 * H), P(0, H), P(-w, 0.88 * H));
        b.line(P(-w, 0.88 * H), P(-w, 0.12 * H));
    } else if (which == "Knife") {
        b.polyline({P(-w, 0), P(w, 0), P(w, 0.35 * H), P(0, H), P(-w, 0.35 * H)}, true);
    } else if (which == "Bevel") {
        const double k = 0.3 * std::min(W, H);
        b.polyline({P(-w, 0), P(w, 0), P(w, H - k), P(w - k, H), P(-w + k, H), P(-w, H - k)}, true);
    } else if (which == "Diamond") {
        b.polyline({P(0, 0), P(w, H / 2), P(0, H), P(-w, H / 2)}, true);
    } else if (which == "Trapezoid") {
        b.polyline({P(-w, 0), P(w, 0), P(0.6 * w, H), P(-0.6 * w, H)}, true);
    } else if (which == "Heart") {
        std::vector<ON_3dPoint> p;
        const int n = 48;
        for (int i = 0; i < n; ++i) {
            const double t = 2 * kPi * i / n;
            const double x = 16 * std::pow(std::sin(t), 3), y = 13 * std::cos(t) - 5 * std::cos(2 * t) - 2 * std::cos(3 * t) - std::cos(4 * t);
            p.push_back(P(x / 32 * W, (y + 17) / 29.5 * H));
        }
        c = smoothLoop(p, W, H);
    } else if (which == "Egg") {
        std::vector<ON_3dPoint> p;
        const int n = 32;
        for (int i = 0; i < n; ++i) {
            const double t = 2 * kPi * i / n;
            const double y = (1 - std::cos(t)) / 2;  // 0 at the bottom, 1 at the top
            const double x = std::sin(t) * w * (1.05 - 0.25 * y);
            p.push_back(P(x, y * H));
        }
        c = smoothLoop(p, W, H);
    } else if (which == "Ogee") {
        const double s = 0.18 * H;
        b.line(P(-w, 0), P(w, 0));
        b.line(P(w, 0), P(w, s));
        // the S: up from the right side curving over to the left, convex then concave
        const ON_3dPoint a = P(w, s), m = P(0, (s + H) / 2), e = P(-0.6 * w, H);
        b.arcTan(a, ON_3dVector::YAxis, m);
        ON_3dVector tm;
        if (!b.pieces.empty()) tm = b.pieces.back()->TangentAt(b.pieces.back()->Domain().Max());
        else tm = ON_3dVector(-1, 1, 0);
        b.arcTan(m, tm, e);
        b.line(e, P(-w, H));
        b.line(P(-w, H), P(-w, 0));
    } else if (which == "Channel") {
        const double g = 0.22 * W;
        b.polyline({P(-w, H), P(-w, 0), P(w, 0), P(w, H), P(g, H)}, false);
        b.arc3(P(g, H), P(0, H - g), P(-g, H));
        b.line(P(-g, H), P(-w, H));
    }
    if (!c) c = b.done();
    if (!c) return nullptr;
    ON_Xform x;
    x.ChangeBasis(plane, ON_xy_plane);
    c->Transform(x);
    return c;
}

}  // namespace dn::textures
