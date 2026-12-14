// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49B: the medieval, modern, Japanese, Islamic and decorative style components (StyleParts.h). Each by a few rules
// in modules (the type's module: a foot for the medieval and Islamic ones, a shaku for the Japanese, a decimetre for the
// modern and decorative ones); our own simplifications of commonly described elements, no building copied. Gothic
// tracery is 47C's (core/TraceryDesign.h): a window's head and a rose are real tracery bars, cached by their spec.
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

#include "core/TraceryDesign.h"
#include "core/arch/StylePartsImpl.h"

namespace dn::arch::parts {

using kit::Ring2;
using namespace impl;

namespace {

// 47C tracery bars for a spec, made once at its own size and kept; a copy scaled to `s` (the spec's size in the
// component: an arch's span, a circle's radius) comes back, laid in the
// component's elevation plane (x across, z up, its depth centred on y = yc), its foot's middle at the origin.
std::unique_ptr<ON_Brep> traceryBars(const tracery::MotifSpec& spec, double s, double yc, double fitWidth = 0, double fitHeight = 0)
{
    static std::mutex mu;
    static std::map<std::string, std::shared_ptr<ON_Brep>> cache;
    const std::string key = tracery::structureKey(spec) + "|" + std::to_string(spec.size) + "|" + std::to_string(spec.bar) + "|" + std::to_string(spec.depth) + "|" +
                            std::to_string(spec.jambs) + "|" + std::to_string(spec.count) + "|" + std::to_string(spec.hub);
    std::shared_ptr<ON_Brep> made;
    {
        std::lock_guard<std::mutex> lock(mu);
        auto it = cache.find(key);
        if (it != cache.end()) made = it->second;
    }
    if (!made) {
        std::string why;
        auto g = tracery::motifGraph(spec, "style", &why);
        if (!g) return nullptr;
        // The bars' depth from the spec's root.
        const tracery::Evaluation e = tracery::evaluate(*g);
        auto b = tracery::makeBars(*g, e, 1e-6 * std::max(1.0, spec.size), why);
        if (!b) return nullptr;
        made = std::shared_ptr<ON_Brep>(b.release());
        std::lock_guard<std::mutex> lock(mu);
        cache[key] = made;
    }
    auto out = std::make_unique<ON_Brep>(*made);
    ON_BoundingBox bb = out->BoundingBox();
    // graph (x, y, z) -> component (x, z) across and up, the graph's z (depth) along -y
    ON_Xform move = ON_Xform::TranslationTransformation(-bb.Center().x, -bb.m_min.y, -bb.Center().z);
    ON_Xform swap = ON_Xform::IdentityTransformation;
    swap.m_xform[1][1] = 0, swap.m_xform[1][2] = -1;
    swap.m_xform[2][1] = 1, swap.m_xform[2][2] = 0;
    // fitWidth, fitHeight: the bars' outer edge made exactly that wide and high (their own frame round the opening)
    const double k = s / std::max(spec.size, 1e-9);
    const double sx = fitWidth > 0 ? fitWidth / std::max(bb.m_max.x - bb.m_min.x, 1e-9) : k;
    const double sy = fitHeight > 0 ? fitHeight / std::max(bb.m_max.y - bb.m_min.y, 1e-9) : fitWidth > 0 ? sx : k;
    ON_Xform scale = ON_Xform::DiagonalTransformation(sx, sy, k);
    ON_Xform shift = ON_Xform::TranslationTransformation(0, yc, 0);
    out->Transform(shift * swap * scale * move);
    return out;
}

// A kit's brep placed: the component's frame to the model.
void placedBrep(Kit& k, std::unique_ptr<ON_Brep> b)
{
    if (!b) return;
    ON_Xform x = ON_Xform::IdentityTransformation;
    const kit::Place& p = k.place;
    for (int r = 0; r < 3; ++r) {
        x.m_xform[r][0] = p.x[r], x.m_xform[r][1] = p.y[r], x.m_xform[r][2] = p.z[r], x.m_xform[r][3] = p.o[r];
    }
    b->Transform(x);
    k.brep(std::move(b));
}

void sphere(Kit& k, const ON_3dPoint& c, double r, int n)
{
    std::vector<V2> prof{{0, -r}};
    const int lv = std::max(2, n / 2);
    for (int i = 1; i < lv; ++i) {
        const double t = -ON_PI / 2 + ON_PI * i / lv;
        prof.push_back({r * std::cos(t), r * std::sin(t)});
    }
    prof.push_back({0, r});
    k.lathe(c, prof, n);
}

// A dome's profile (radius, height) from its springing (radius R) to the tip.
std::vector<V2> domeProfile(const std::string& kind, double R, int n)
{
    std::vector<V2> p;
    if (kind == "onion") {
        // Swelling out past the drum, then drawn in to a point: a bulb.
        const double bulge = 1.18 * R;
        for (int i = 0; i <= n; ++i) {
            const double t = double(i) / n;
            const double r = t < 0.45 ? R + (bulge - R) * std::sin(t / 0.45 * ON_PI / 2) : bulge * std::pow(std::cos((t - 0.45) / 0.55 * ON_PI / 2), 1.35);
            const double z = R * (t < 0.45 ? 0.9 * t / 0.45 : 0.9 + 1.25 * (t - 0.45) / 0.55);
            p.push_back({std::max(r, 0.0), z});
        }
        p.back().x = 0;
    } else if (kind == "pointed") {
        // Two arcs struck from points inside the springing circle (radius 1.25 R): a pointed section.
        const double Rc = 1.25 * R, cx = R - Rc;  // the centre's radius (negative: past the axis)
        const double top = std::sqrt(Rc * Rc - cx * cx);
        for (int i = 0; i <= n; ++i) {
            const double z = top * i / n;
            p.push_back({std::max(0.0, cx + std::sqrt(std::max(0.0, Rc * Rc - z * z))), z});
        }
        p.back().x = 0;
    } else {
        for (int i = 0; i <= n; ++i) {
            const double t = ON_PI / 2 * i / n;
            p.push_back({R * std::cos(t), R * std::sin(t)});
        }
        p.back().x = 0;
    }
    return p;
}

// Slats across a rectangle (x0..x1, z0..z1) standing out from y = 0 to `depth`: level (or upright) and turned by `angle`.
void slats(Kit& k, double x0, double x1, double z0, double z1, bool upright, double depth, double t, double spacing, double angleDeg)
{
    const double a = angleDeg * ON_PI / 180;
    const Ring2 sec = {{0, -t / 2}, {depth, -t / 2}, {depth, t / 2}, {0, t / 2}};
    Ring2 rs;
    for (const V2& p : sec) rs.push_back({p.x * std::cos(a) - p.y * std::sin(a), p.x * std::sin(a) + p.y * std::cos(a)});
    if (!upright) {
        for (double z = z0 + spacing / 2; z < z1; z += spacing) k.extrude(ON_3dPoint(x0, 0.02 * depth, z), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), rs, {}, ON_3dVector(x1 - x0, 0, 0));
    } else {
        for (double x = x0 + spacing / 2; x < x1; x += spacing) k.extrude(ON_3dPoint(x, 0.02 * depth, z0), ON_3dVector(0, 1, 0), ON_3dVector(1, 0, 0), rs, {}, ON_3dVector(0, 0, z1 - z0));
    }
}

}  // namespace

namespace impl {

Made buildMore(const std::string& b, const Values& a, const Ctx& c, Kit& k)
{
    const double M = c.module;
    const bool full = c.full;
    Made m;
    const std::string keep = k.group;
    // ------------------------------------------------ medieval
    if (b == "style.pointed_window") {
        // A pointed window in a wall panel: moulded jambs and arch (two orders), 47C tracery (two lancets with a foiled
        // oculus over them) in the opening, glass behind, a sloping sill.
        const double W = num(a, "width", 6) * M, spring = num(a, "spring", 9) * M, t = num(a, "depth", 2.5) * M;
        const std::string arch = word(a, "arch", "equilateral");
        const int lights = std::clamp(whole(a, "lights", 2), 0, 2);
        const std::vector<V2> hole = archOpening(arch, W, spring, 0, full ? 20 : 10);
        double top = 0;
        for (const V2& p : hole) top = std::max(top, p.y);
        const double margin = 1.6 * M;
        k.group = "stone";
        elev(k, kit::rect(-W / 2 - margin, -0.6 * M, W / 2 + margin, top + margin), -t, -0.2 * t, {hole});
        // the jamb orders: bands round the opening, stepping out
        for (int order = 0; order < 2; ++order) {
            const double w0 = 0.32 * M * order, w1 = w0 + 0.32 * M;
            std::vector<ON_3dPoint> path;
            for (const V2& p : hole) path.push_back(ON_3dPoint(p.x, -0.2 * t, p.y));
            k.sweep(path, true, {{w0, -0.05 * t}, {w1, -0.05 * t}, {w1, 0.12 * t * (2 - order)}, {w0, 0.12 * t * (2 - order)}}, ON_3dVector(0, 1, 0), false);
        }
        // the sill, sloping outwards
        side(k, {{-0.2 * t, -0.6 * M}, {0.35 * t, -0.6 * M}, {0.35 * t, -0.45 * M}, {-0.2 * t, 0.15 * M}}, -W / 2 - 0.4 * M, W / 2 + 0.4 * M);
        // tracery
        k.group = "trim";
        tracery::MotifSpec s;
        s.frame = "arch", s.arch = arch == "lancet" || arch == "drop" ? arch : "equilateral", s.lights = lights, s.motif = "foils", s.count = 3, s.cusps = false;
        s.size = 100, s.jambs = spring / W * 100, s.bar = 6, s.depth = 8;
        if (lights == 0) s.motif = "none";
        auto bars = full ? traceryBars(s, W, -0.55 * t, W, top) : nullptr;
        if (bars) placedBrep(k, std::move(bars));
        else {
            // simple: one mullion
            k.box(ON_3dPoint(-0.06 * W, -0.65 * t, 0), ON_3dPoint(0.06 * W, -0.45 * t, spring + 0.3 * (top - spring)));
        }
        k.group = "glass";
        pane(k, hole, -0.75 * t, 0.01 * M);
        m.ok = true, m.width = W + 2 * margin, m.height = top + margin, m.depth = t;
        m.dims["spring"] = spring, m.dims["top"] = top;
    } else if (b == "style.rose_window") {
        const double R = num(a, "radius", 8) * M, t = num(a, "depth", 2.5) * M;
        tracery::MotifSpec s;
        s.frame = "circle", s.motif = word(a, "motif", "petals"), s.count = std::clamp(whole(a, "count", 12), 3, 24), s.size = 100;
        s.bar = std::clamp(num(a, "bar", 0.05), 0.02, 0.15) * 100, s.depth = 8, s.hub = 0.22, s.cusps = false;
        if (s.motif != "petals" && s.motif != "foils" && s.motif != "mouchettes" && s.motif != "fill" && s.motif != "star") s.motif = "petals";
        if (s.motif == "foils" || s.motif == "fill") s.count = std::clamp(s.count, 3, 8);
        const int n = full ? 48 : 20;
        std::vector<V2> hole;
        for (const V2& p : kit::circle(R, n)) hole.push_back({p.x, R + 0.6 * M + p.y});
        const double margin = 1.2 * M;
        k.group = "stone";
        elev(k, kit::rect(-R - margin, 0, R + margin, 2 * R + 0.6 * M + margin), -t, -0.2 * t, {hole});
        std::vector<ON_3dPoint> path;
        for (const V2& p : hole) path.push_back(ON_3dPoint(p.x, -0.2 * t, p.y));
        k.sweep(path, true, {{0, -0.05 * t}, {0.45 * M, -0.05 * t}, {0.45 * M, 0.2 * t}, {0, 0.2 * t}}, ON_3dVector(0, 1, 0), false);
        k.group = "trim";
        if (auto bars = full ? traceryBars(s, R, -0.55 * t, 2 * R) : nullptr) {
            // the bars stand on the window's foot: lift them to the circle
            ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 0.6 * M);
            bars->Transform(up);
            placedBrep(k, std::move(bars));
        } else {
            for (int i = 0; i < 8; ++i) {
                const double ang = i * ON_PI / 8;
                elev(k, strip({{-R * std::cos(ang), R + 0.6 * M - R * std::sin(ang)}, {R * std::cos(ang), R + 0.6 * M + R * std::sin(ang)}}, 0.08 * R), -0.65 * t, -0.45 * t);
            }
        }
        k.group = "glass";
        pane(k, hole, -0.75 * t, 0.01 * M);
        m.ok = true, m.width = 2 * (R + margin), m.height = 2 * R + 0.6 * M + margin, m.depth = t;
    } else if (b == "style.buttress") {
        const double H = num(a, "height", 40) * M, w = num(a, "width", 3) * M, d0 = num(a, "depth", 5) * M;
        const int stages = std::clamp(whole(a, "stages", 3), 1, 5);
        std::vector<V2> prof{{0, 0}, {d0, 0}};
        for (int i = 1; i <= stages; ++i) {
            const double z = H * i / stages, d = d0 * (1 - 0.22 * i);
            const double dPrev = d0 * (1 - 0.22 * (i - 1));
            if (i < stages) {
                prof.push_back({dPrev, z - 0.06 * H}), prof.push_back({d, z});
            } else {
                // the top: a steep weathering back to the wall
                prof.push_back({dPrev, z - 0.06 * H}), prof.push_back({0.25 * dPrev, z + 0.12 * H}), prof.push_back({0, z + 0.12 * H});
            }
        }
        k.group = "stone";
        side(k, prof, -w / 2, w / 2);
        if (yes(a, "pinnacle", false)) {
            // on the last set-off
            const double d = d0 * (1 - 0.22 * (stages - 1));
            k.place = k.place.moved(ON_3dPoint(0, 0.6 * d, H - 0.06 * H));
            Values pa;
            pa.num["width"] = w * 0.7 / M, pa.num["height"] = 0.3 * H / M;
            buildMore("style.pinnacle", pa, c, k);
            k.place = k.place.moved(ON_3dPoint(0, -0.6 * d, -(H - 0.06 * H)));
        }
        m.ok = true, m.width = w, m.height = H * 1.12, m.depth = d0;
    } else if (b == "style.flying_buttress") {
        // A pier standing `span` out from the wall, a pinnacle on it; the flyer: a sloping coping over a quarter arch
        // from the pier up to the wall.
        const double S = num(a, "span", 18) * M, Hp = num(a, "pier_height", 36) * M, pw = num(a, "pier_width", 3) * M, pd = num(a, "pier_depth", 5) * M;
        const double zw = num(a, "wall_height", 48) * M, ft = num(a, "flyer", 1.6) * M, w = num(a, "width", 2) * M;
        k.group = "stone";
        k.box(ON_3dPoint(-pw / 2, S, 0), ON_3dPoint(pw / 2, S + pd, Hp));
        const double zp = Hp - 0.25 * (zw - Hp + S * 0.3);  // where the flyer springs from the pier
        // the flyer's underside: an arc from the pier (S, zp) to the wall (0, zw - 2 ft), rising
        const V2 A{S, zp}, B{0, zw - 2 * ft};
        std::vector<V2> poly;
        const int n = full ? 12 : 5;
        for (int i = 0; i <= n; ++i) {
            const double t = double(i) / n;
            const double y = A.x + (B.x - A.x) * t, z = A.y + (B.y - A.y) * std::sin(t * ON_PI / 2);
            poly.push_back({y, z});
        }
        poly.push_back({0, zw + ft}), poly.push_back({S, Hp + 0.4 * ft});
        side(k, poly, -w / 2, w / 2);
        k.place = k.place.moved(ON_3dPoint(0, S + pd / 2, Hp));
        Values pa;
        pa.num["width"] = pw * 0.8 / M, pa.num["height"] = 0.32 * Hp / M;
        buildMore("style.pinnacle", pa, c, k);
        k.place = k.place.moved(ON_3dPoint(0, -(S + pd / 2), -Hp));
        m.ok = true, m.width = pw, m.depth = S + pd, m.height = std::max(zw + ft, Hp * 1.32);
    } else if (b == "style.pinnacle") {
        // A square shaft with a gablet on each face, a pyramid spire with crockets on its edges, a finial.
        const double w = num(a, "width", 2) * M, H = num(a, "height", 12) * M, hs = 0.38 * H;
        k.group = "stone";
        boxC(k, 0, 0, 0, w, w, hs);
        for (int i = 0; i < 4; ++i) {
            const double ang = i * ON_PI / 2;
            const ON_3dVector d(std::cos(ang), std::sin(ang), 0), u(-std::sin(ang), std::cos(ang), 0);
            const Place keepPlace = k.place;
            k.place = keepPlace.inside(ON_3dPoint(0, 0, hs) + d * (w / 2), u, d, ON_3dVector(0, 0, 1));
            elev(k, {{-w / 2 - 0.05 * w, -0.04 * hs}, {w / 2 + 0.05 * w, -0.04 * hs}, {0, 0.35 * w}}, -0.2 * w, 0.08 * w);
            k.place = keepPlace;
        }
        const double r = w / std::sqrt(2.0) * 0.85;
        k.stack(ON_3dPoint(0, 0, hs), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {0, H - hs - 0.08 * H}, {kit::circle(r, 4, ON_PI / 4), Ring2{{0, 0}}});
        if (full)
            for (int e = 0; e < 4; ++e) {
                const double ang = ON_PI / 4 + e * ON_PI / 2;
                for (int j = 1; j <= 3; ++j) {
                    const double f = j / 4.0;
                    const ON_3dPoint p(r * (1 - f) * std::cos(ang), r * (1 - f) * std::sin(ang), hs + (H - hs - 0.08 * H) * f);
                    sphere(k, p + ON_3dVector(std::cos(ang), std::sin(ang), 0) * (0.06 * w), 0.09 * w, 6);
                }
            }
        k.lathe(ON_3dPoint(0, 0, H - 0.1 * H), {{0.02 * w, 0}, {0.14 * w, 0.03 * H}, {0.08 * w, 0.06 * H}, {0, 0.1 * H}}, 8);
        m.ok = true, m.width = w, m.height = H;
    }
    // ------------------------------------------------ modern
    else if (b == "style.post") {
        const double d = num(a, "size", 4) * M, H = num(a, "height", 35) * M;
        const std::string shape = word(a, "shape", "round");
        k.group = "column";
        if (shape == "square") boxC(k, 0, 0, 0, d, d, H);
        else if (shape == "cross") {
            const double f = 0.32 * d;
            plan(k, {{-f / 2, -d / 2}, {f / 2, -d / 2}, {f / 2, -f / 2}, {d / 2, -f / 2}, {d / 2, f / 2}, {f / 2, f / 2}, {f / 2, d / 2}, {-f / 2, d / 2}, {-f / 2, f / 2},
                     {-d / 2, f / 2}, {-d / 2, -f / 2}, {-f / 2, -f / 2}},
                 0, H);
        } else if (shape == "h") {
            const double f = 0.08 * d;
            plan(k, {{-d / 2, -d / 2}, {d / 2, -d / 2}, {d / 2, -d / 2 + f}, {f / 2, -d / 2 + f}, {f / 2, d / 2 - f}, {d / 2, d / 2 - f}, {d / 2, d / 2}, {-d / 2, d / 2},
                     {-d / 2, d / 2 - f}, {-f / 2, d / 2 - f}, {-f / 2, -d / 2 + f}, {-d / 2, -d / 2 + f}},
                 0, H);
        } else
            k.lathe(ON_3dPoint(0, 0, 0), {{d / 2, 0}, {d / 2, H}}, full ? 24 : 12);
        m.ok = true, m.width = d, m.height = H;
    } else if (b == "style.sun_breaker") {
        // Brise-soleil: upright fins and level shelves crossing in front of the wall (an egg crate).
        const double W = num(a, "width", 36) * M, H = num(a, "height", 30) * M, d = num(a, "depth", 6) * M, t = num(a, "thickness", 1.2) * M;
        const double sx = num(a, "spacing_x", 9) * M, sz = num(a, "spacing_z", 10) * M;
        k.group = "trim";
        const int nx = std::max(1, int(std::lround(W / sx))), nz = std::max(1, int(std::lround(H / sz)));
        for (int i = 0; i <= nx; ++i) {
            const double x = -W / 2 + W * i / nx;
            k.box(ON_3dPoint(x - t / 2, 0, 0), ON_3dPoint(x + t / 2, d, H));
        }
        for (int j = 0; j <= nz; ++j) {
            const double z = H * j / nz;
            k.box(ON_3dPoint(-W / 2, 0, std::min(z, H - t)), ON_3dPoint(W / 2, d * 0.98, std::min(z, H - t) + t));
        }
        m.ok = true, m.width = W, m.height = H, m.depth = d;
    } else if (b == "style.louvres") {
        const double W = num(a, "width", 30) * M, H = num(a, "height", 28) * M;
        k.group = "metal";
        slats(k, -W / 2, W / 2, 0, H, word(a, "direction", "horizontal") == "vertical", num(a, "depth", 1.5) * M, num(a, "thickness", 0.2) * M, num(a, "spacing", 1.5) * M,
              num(a, "angle", 30));
        k.box(ON_3dPoint(-W / 2 - 0.4 * M, 0, -0.4 * M), ON_3dPoint(-W / 2, 1.6 * M, H + 0.4 * M));
        k.box(ON_3dPoint(W / 2, 0, -0.4 * M), ON_3dPoint(W / 2 + 0.4 * M, 1.6 * M, H + 0.4 * M));
        m.ok = true, m.width = W, m.height = H;
    } else if (b == "style.board_concrete") {
        // Board-marked concrete: form panels with fine joints between them, the boards' edges as faint ribs, tie holes
        // in a grid on each panel.
        const double W = num(a, "width", 54) * M, H = num(a, "height", 30) * M, pw = num(a, "panel_width", 18) * M, ph = num(a, "panel_height", 9) * M;
        const double board = num(a, "board", 1.5) * M, tie = num(a, "tie_radius", 0.15) * M, j = 0.08 * M;
        k.group = "plaster";
        k.box(ON_3dPoint(-W / 2, -2 * M, 0), ON_3dPoint(W / 2, -0.05 * M, H));
        k.group = "concrete";
        for (double x = -W / 2; x < W / 2 - 1e-9; x += pw)
            for (double z = 0; z < H - 1e-9; z += ph) {
                const double x1 = std::min(x + pw, W / 2), z1 = std::min(z + ph, H);
                k.box(ON_3dPoint(x + j / 2, -0.1 * M, z + j / 2), ON_3dPoint(x1 - j / 2, 0, z1 - j / 2));
                if (full) {
                    for (double zb = z + board; zb < z1 - 0.5 * board; zb += board) k.box(ON_3dPoint(x + j, 0, zb - 0.02 * M), ON_3dPoint(x1 - j, 0.012 * M, zb + 0.02 * M));
                    k.group = "hole";
                    for (int ix = 1; ix <= 3; ++ix)
                        for (int iz = 1; iz <= 2; ++iz) {
                            const double hx = x + (x1 - x) * ix / 4, hz = z + (z1 - z) * iz / 3;
                            k.latheAxis(ON_3dPoint(hx, -0.01 * M, hz), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), {{tie, 0}, {tie * 0.6, 0.02 * M}}, 8);
                        }
                    k.group = "concrete";
                }
            }
        m.ok = true, m.width = W, m.height = H;
    } else if (b == "style.skylight") {
        const double W = num(a, "width", 12) * M, L = num(a, "length", 24) * M, h = num(a, "height", 4) * M, t = 0.4 * M;
        const std::string kind = word(a, "kind", "ridge");
        k.group = "trim";
        plan(k, kit::rect(-W / 2, -L / 2, W / 2, L / 2), 0, h, {kit::rect(-W / 2 + t, -L / 2 + t, W / 2 - t, L / 2 - t)});
        k.group = "glass";
        if (kind == "flat" || kind == "slot") {
            plan(k, kit::rect(-W / 2 + t, -L / 2 + t, W / 2 - t, L / 2 - t), h - 0.1 * M, h);
        } else if (kind == "pyramid") {
            k.stack(ON_3dPoint(0, 0, h), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {0, 0.35 * std::min(W, L)},
                    {{{W / 2, -L / 2}, {W / 2, L / 2}, {-W / 2, L / 2}, {-W / 2, -L / 2}}, Ring2{{0, 0}}});
        } else {  // ridge: a glazed gable along the length
            side(k, {{-W / 2, h}, {W / 2, h}, {0, h + 0.4 * W}}, -L / 2, L / 2);
            k.group = "metal";
            for (double y = -L / 2; y <= L / 2 + 1e-9; y += std::max(2 * M, L / std::max(1.0, std::round(L / (6 * M)))))
                side(k, {{-W / 2, h}, {-W / 2 + 0.2 * M, h}, {0, h + 0.4 * W - 0.2 * M}, {W / 2 - 0.2 * M, h}, {W / 2, h}, {0, h + 0.4 * W + 0.1 * M}}, y - 0.08 * M, y + 0.08 * M);
        }
        m.ok = true, m.width = W, m.depth = L, m.height = h;
    } else if (b == "style.cantilever") {
        // A slab reaching out from the wall, thinning to its edge, a glass balustrade on it.
        const double W = num(a, "width", 36) * M, D = num(a, "depth", 24) * M, t0 = num(a, "root", 3) * M, t1 = num(a, "edge", 1.5) * M;
        k.group = "concrete";
        side(k, {{-1 * M, -t0}, {D, -t1}, {D, 0}, {-1 * M, 0}}, -W / 2, W / 2);
        if (yes(a, "rail", true)) {
            k.group = "glass";
            k.box(ON_3dPoint(-W / 2 + 0.2 * M, D - 0.3 * M, 0), ON_3dPoint(W / 2 - 0.2 * M, D - 0.2 * M, 10 * M));
            k.box(ON_3dPoint(-W / 2 + 0.2 * M, 0, 0), ON_3dPoint(-W / 2 + 0.3 * M, D - 0.2 * M, 10 * M));
            k.box(ON_3dPoint(W / 2 - 0.3 * M, 0, 0), ON_3dPoint(W / 2 - 0.2 * M, D - 0.2 * M, 10 * M));
        }
        m.ok = true, m.width = W, m.depth = D, m.height = t0;
    } else if (b == "style.space_truss") {
        // A tube truss: top and bottom chords (two on top: a triangular section), diagonals, nodes where they meet.
        const double L = num(a, "length", 120) * M, D = num(a, "depth", 12) * M, r1 = num(a, "chord", 0.6) * M, r2 = num(a, "web", 0.35) * M;
        const int bays = std::clamp(whole(a, "bays", 8), 2, 60);
        const double half = 0.5 * D;
        k.group = "metal";
        const int sides = full ? 10 : 6;
        const ON_3dPoint b0(-L / 2, 0, 0), b1(L / 2, 0, 0);
        const ON_3dPoint tA0(-L / 2, -half, D), tA1(L / 2, -half, D), tB0(-L / 2, half, D), tB1(L / 2, half, D);
        k.tube(b0, b1, r1, sides), k.tube(tA0, tA1, r1, sides), k.tube(tB0, tB1, r1, sides);
        for (int i = 0; i <= bays; ++i) {
            const double x = -L / 2 + L * i / bays, xn = -L / 2 + L * (i + 0.5) / bays;
            const ON_3dPoint ta(x, -half, D), tb(x, half, D);
            k.tube(ta, tb, r2, sides);
            if (i < bays) {
                const ON_3dPoint bm(xn, 0, 0), ta2(-L / 2 + L * (i + 1) / bays, -half, D), tb2(-L / 2 + L * (i + 1) / bays, half, D);
                k.tube(ta, bm, r2, sides), k.tube(tb, bm, r2, sides), k.tube(bm, ta2, r2, sides), k.tube(bm, tb2, r2, sides);
                k.group = "trim";
                sphere(k, bm, 1.7 * r1, sides);
                k.group = "metal";
            }
            k.group = "trim";
            sphere(k, ta, 1.7 * r1, sides), sphere(k, tb, 1.7 * r1, sides);
            k.group = "metal";
        }
        m.ok = true, m.width = L, m.height = D, m.depth = D;
    } else if (b == "style.double_skin") {
        // A second glass skin `gap` out from the wall: panes on a mullion grid, a grated walkway at each floor, brackets.
        const double W = num(a, "width", 48) * M, H = num(a, "height", 36) * M, gap = num(a, "gap", 8) * M, floor = num(a, "storey", 36) * M / 3.0 * 1.0;
        const double pw = num(a, "pane", 15) * M;
        k.group = "glass";
        k.box(ON_3dPoint(-W / 2, gap, 0), ON_3dPoint(W / 2, gap + 0.12 * M, H));
        k.group = "metal";
        for (double x = -W / 2; x <= W / 2 + 1e-9; x += pw) k.box(ON_3dPoint(x - 0.1 * M, gap - 0.4 * M, 0), ON_3dPoint(x + 0.1 * M, gap + 0.25 * M, H));
        for (double z = 0; z <= H + 1e-9; z += floor) {
            k.box(ON_3dPoint(-W / 2, 0.2 * M, z - 0.15 * M), ON_3dPoint(W / 2, gap - 0.4 * M, z));
            if (full)
                for (double x = -W / 2 + pw / 2; x < W / 2; x += pw) k.box(ON_3dPoint(x - 0.1 * M, 0, z - 0.8 * M), ON_3dPoint(x + 0.1 * M, gap - 0.4 * M, z - 0.15 * M));
        }
        m.ok = true, m.width = W, m.height = H, m.depth = gap;
    } else if (b == "style.perforated") {
        const double W = num(a, "width", 24) * M, H = num(a, "height", 30) * M, d = num(a, "hole", 0.8) * M, s = num(a, "spacing", 1.6) * M, t = num(a, "thickness", 0.3) * M;
        std::vector<std::vector<V2>> holes;
        const int n = full ? 10 : 6;
        int row = 0;
        for (double z = s; z < H - 0.6 * s; z += s * 0.866, ++row)
            for (double x = -W / 2 + s * (row % 2 ? 1.0 : 0.5); x < W / 2 - 0.5 * s; x += s) {
                std::vector<V2> h;
                for (const V2& p : kit::circle(d / 2, n)) h.push_back({x + p.x, z + p.y});
                holes.push_back(h);
            }
        k.group = "metal";
        elev(k, kit::rect(-W / 2, 0, W / 2, H), 0, t, holes);
        m.ok = true, m.width = W, m.height = H, m.dims["holes"] = double(holes.size());
    } else if (b == "style.battens") {
        const double W = num(a, "width", 24) * M, H = num(a, "height", 30) * M, bw = num(a, "batten", 0.5) * M, bd = num(a, "depth", 0.8) * M, gap = num(a, "gap", 0.5) * M;
        k.group = "timber";
        const bool level = word(a, "direction", "vertical") == "horizontal";
        if (!level)
            for (double x = -W / 2; x + bw <= W / 2 + 1e-9; x += bw + gap) k.box(ON_3dPoint(x, 0, 0), ON_3dPoint(x + bw, bd, H));
        else
            for (double z = 0; z + bw <= H + 1e-9; z += bw + gap) k.box(ON_3dPoint(-W / 2, 0, z), ON_3dPoint(W / 2, bd, z + bw));
        k.group = "metal";
        for (double f : {0.15, 0.85}) {
            if (!level) k.box(ON_3dPoint(-W / 2, -0.4 * M, f * H - 0.3 * M), ON_3dPoint(W / 2, 0, f * H + 0.3 * M));
            else k.box(ON_3dPoint(-W / 2 + f * W - 0.3 * M, -0.4 * M, 0), ON_3dPoint(-W / 2 + f * W + 0.3 * M, 0, H));
        }
        m.ok = true, m.width = W, m.height = H;
    } else if (b == "style.green_balcony") {
        const double W = num(a, "width", 30) * M, D = num(a, "depth", 15) * M, t = num(a, "thickness", 2) * M, ph = num(a, "planter", 8) * M;
        k.group = "concrete";
        k.box(ON_3dPoint(-W / 2, 0, -t), ON_3dPoint(W / 2, D, 0));
        // a planter along the edge, plants in it
        plan(k, kit::rect(-W / 2, D - 4 * M, W / 2, D), 0, ph, {kit::rect(-W / 2 + 0.4 * M, D - 3.6 * M, W / 2 - 0.4 * M, D - 0.4 * M)});
        k.group = "plant";
        const int nPl = full ? std::max(2, int(W / (4 * M))) : std::max(1, int(W / (9 * M)));
        static const double sizes[] = {1.0, 1.35, 0.85, 1.2, 1.1, 0.9};
        for (int i = 0; i < nPl; ++i) {
            const double x = -W / 2 + W * (i + 0.5) / nPl, s = sizes[i % 6];
            sphere(k, ON_3dPoint(x, D - 2 * M, ph + 1.6 * M * s), 2.4 * M * s, full ? 8 : 5);
            if (full && i % 2 == 0) sphere(k, ON_3dPoint(x + 1.5 * M, D - 1.4 * M, ph + 0.5 * M), 1.6 * M, 6);
        }
        k.group = "glass";
        k.box(ON_3dPoint(-W / 2, D - 0.15 * M, ph), ON_3dPoint(W / 2, D - 0.05 * M, ph + 3 * M));
        m.ok = true, m.width = W, m.depth = D, m.height = ph;
    } else if (b == "style.membrane") {
        // A saddle of fabric between two high and two low corners on masts, edge cables, stays to the ground.
        const double S = num(a, "span", 60) * M, Hh = num(a, "high", 45) * M, Hl = num(a, "low", 25) * M, t = 0.05 * M;
        const ON_3dPoint P[4] = {P3(-S / 2, -S / 2, Hl), P3(S / 2, -S / 2, Hh), P3(S / 2, S / 2, Hl), P3(-S / 2, S / 2, Hh)};
        const int n = full ? 10 : 5;
        // the surface: a ruled saddle between the four corners, drawn in a little along its edges (the cables' sag)
        auto at = [&](double u, double v) {
            ON_3dPoint q = P[0] * ((1 - u) * (1 - v)) + P[1] * (u * (1 - v)) + P[2] * (u * v) + P[3] * ((1 - u) * v);
            const double sag = 0.08 * S;
            q.x -= sag * std::sin(ON_PI * v) * (u < 0.5 ? -1 : 1) * std::pow(std::abs(2 * u - 1), 6);
            q.y -= sag * std::sin(ON_PI * u) * (v < 0.5 ? -1 : 1) * std::pow(std::abs(2 * v - 1), 6);
            return q;
        };
        kit::Poly sheet;
        std::vector<std::vector<int>> topI(size_t(n) + 1, std::vector<int>(size_t(n) + 1)), botI = topI;
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j) {
                const ON_3dPoint q = at(double(i) / n, double(j) / n);
                topI[size_t(i)][size_t(j)] = sheet.add(q + ON_3dVector(0, 0, t / 2));
                botI[size_t(i)][size_t(j)] = sheet.add(q - ON_3dVector(0, 0, t / 2));
            }
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                const size_t I = size_t(i), J = size_t(j);
                sheet.f.push_back({{topI[I][J], topI[I + 1][J], topI[I + 1][J + 1], topI[I][J + 1]}, {}});
                sheet.f.push_back({{botI[I][J], botI[I][J + 1], botI[I + 1][J + 1], botI[I + 1][J]}, {}});
            }
        for (int i = 0; i < n; ++i) {
            const size_t I = size_t(i), N = size_t(n);
            sheet.f.push_back({{topI[I][0], botI[I][0], botI[I + 1][0], topI[I + 1][0]}, {}});
            sheet.f.push_back({{topI[I + 1][N], botI[I + 1][N], botI[I][N], topI[I][N]}, {}});
            sheet.f.push_back({{topI[0][I + 1], botI[0][I + 1], botI[0][I], topI[0][I]}, {}});
            sheet.f.push_back({{topI[N][I], botI[N][I], botI[N][I + 1], topI[N][I + 1]}, {}});
        }
        k.group = "membrane";
        k.poly(sheet);
        k.group = "metal";
        for (int i = 0; i < 4; ++i) {
            const ON_3dPoint base(P[i].x * 1.08, P[i].y * 1.08, 0);
            k.tube(base, P[i] + ON_3dVector(P[i].x * 0.04, P[i].y * 0.04, 0.06 * S), 0.35 * M, 8);
            k.tube(P[i], ON_3dPoint(P[i].x * 1.45, P[i].y * 1.45, 0), 0.08 * M, 6);
        }
        m.ok = true, m.width = S, m.depth = S, m.height = Hh;
    }
    // ------------------------------------------------ japanese
    else if (b == "style.engawa") {
        const double L = num(a, "length", 24) * M, D = num(a, "depth", 3) * M, H = num(a, "height", 1.6) * M, bd = 0.04 * M * 3;
        k.group = "timber";
        const double boardW = 0.35 * M;
        for (double y = 0; y < D - 0.01 * M; y += boardW) k.box(ON_3dPoint(-L / 2, y + 0.01 * M, H - bd), ON_3dPoint(L / 2, std::min(D, y + boardW) - 0.01 * M, H));
        k.box(ON_3dPoint(-L / 2, D - 0.25 * M, H - 0.45 * M), ON_3dPoint(L / 2, D, H - bd));  // the edge beam
        for (double x = -L / 2 + 0.2 * M; x <= L / 2; x += 6 * M) boxC(k, x, D - 0.5 * M, 0, 0.3 * M, 0.3 * M, H - 0.45 * M);
        k.group = "stone";
        boxC(k, 0, D + 1.2 * M, 0, 2.4 * M, 1.6 * M, 0.55 * H);  // the step stone
        m.ok = true, m.width = L, m.depth = D, m.height = H;
    } else if (b == "style.deep_eave") {
        // A thin roof plate reaching `depth` out, exposed rafters under it, a fascia on their ends.
        const double L = num(a, "length", 24) * M, D = num(a, "depth", 4) * M, p = num(a, "pitch", 22) * ON_PI / 180, rs = num(a, "rafters", 1.5) * M;
        const double t = 0.2 * M, rw = 0.18 * M, rh = 0.25 * M;
        const ON_3dVector down(0, std::cos(p), -std::sin(p));
        k.group = "tile";
        k.extrude(ON_3dPoint(-L / 2, 0, 0), ON_3dVector(1, 0, 0), down, kit::rect(0, 0, L, D + 0.4 * M), {}, ON_3dVector(0, 0, t));
        k.group = "timber";
        for (double x = -L / 2 + rs / 2; x < L / 2; x += rs) k.extrude(ON_3dPoint(x - rw / 2, 0, -rh), ON_3dVector(1, 0, 0), down, kit::rect(0, 0, rw, D + 0.25 * M), {}, ON_3dVector(0, 0, rh));
        const ON_3dPoint e = ON_3dPoint(0, 0, 0) + down * (D + 0.25 * M);
        k.box(ON_3dPoint(-L / 2, e.y, e.z - rh - 0.1 * M), ON_3dPoint(L / 2, e.y + 0.15 * M, e.z + t));
        m.ok = true, m.width = L, m.depth = D, m.height = D * std::sin(p);
    } else if (b == "style.shoji") {
        const double W = num(a, "width", 3) * M, H = num(a, "height", 5.8) * M, f = num(a, "frame", 0.1) * M, kb = num(a, "kumiko", 0.03) * M;
        const int rows = std::clamp(whole(a, "rows", 7), 1, 30), cols = std::clamp(whole(a, "columns", 3), 1, 12);
        const double koshi = num(a, "koshi", 0.8) * M;
        k.group = "timber";
        frameElev(k, -W / 2, 0, W / 2, H, f, -0.05 * M, 0.05 * M);
        if (koshi > 0) k.box(ON_3dPoint(-W / 2 + f, -0.03 * M, f), ON_3dPoint(W / 2 - f, 0.03 * M, koshi));
        const double z0 = koshi > 0 ? koshi : f;
        gridElev(k, -W / 2 + f, z0, W / 2 - f, H - f, full ? cols - 1 : 1, full ? rows - 1 : 2, kb * (full ? 1 : 1.5), -0.03 * M, 0.03 * M);
        k.group = "paper";
        k.box(ON_3dPoint(-W / 2 + f, -0.035 * M, z0), ON_3dPoint(W / 2 - f, -0.03 * M, H - f));
        m.ok = true, m.width = W, m.height = H;
    } else if (b == "style.degoshi") {
        // A projecting lattice (出格子): a shallow box of fine upright slats in front of a window, rails top and bottom.
        const double W = num(a, "width", 9) * M, H = num(a, "height", 5) * M, P = num(a, "projection", 1) * M, sw = num(a, "slat", 0.1) * M, sp = num(a, "spacing", 0.22) * M;
        k.group = "timber";
        k.box(ON_3dPoint(-W / 2, 0, 0), ON_3dPoint(W / 2, P, 0.25 * M));
        k.box(ON_3dPoint(-W / 2, 0, H - 0.2 * M), ON_3dPoint(W / 2, P, H));
        for (int s : {-1, 1}) k.box(ON_3dPoint(s * W / 2 - (s > 0 ? 0.15 * M : 0), 0, 0), ON_3dPoint(s * W / 2 + (s < 0 ? 0.15 * M : 0), P, H));
        const double step = full ? sp : 2 * sp;
        for (double x = -W / 2 + 0.15 * M + step; x < W / 2 - 0.15 * M; x += step) k.box(ON_3dPoint(x - sw / 2, P - 0.15 * M, 0.25 * M), ON_3dPoint(x + sw / 2, P, H - 0.2 * M));
        if (full) k.box(ON_3dPoint(-W / 2, P - 0.15 * M, 0.45 * H), ON_3dPoint(W / 2, P, 0.45 * H + 0.06 * M));
        // a small roof board on top
        k.group = "tile";
        side(k, {{0, H}, {P + 0.3 * M, H + 0.05 * M}, {P + 0.3 * M, H + 0.15 * M}, {0, H + 0.45 * M}}, -W / 2 - 0.2 * M, W / 2 + 0.2 * M);
        m.ok = true, m.width = W, m.height = H, m.depth = P;
    } else if (b == "style.earth_wall") {
        // An earth (plaster) wall over a band of upright boards (腰板) held by battens, a rail between.
        const double W = num(a, "width", 9) * M, H = num(a, "height", 9) * M, kh = num(a, "koshi", 3) * M, bw = num(a, "board", 0.8) * M;
        k.group = "plaster";
        k.box(ON_3dPoint(-W / 2, -0.4 * M, kh), ON_3dPoint(W / 2, 0, H));
        k.group = "timber";
        k.box(ON_3dPoint(-W / 2, -0.4 * M, 0), ON_3dPoint(W / 2, 0.03 * M, kh));
        if (full)
            for (double x = -W / 2 + bw; x < W / 2 - 0.1 * M; x += bw) k.box(ON_3dPoint(x - 0.04 * M, 0.03 * M, 0), ON_3dPoint(x + 0.04 * M, 0.12 * M, kh));
        k.box(ON_3dPoint(-W / 2, -0.05 * M, kh - 0.05 * M), ON_3dPoint(W / 2, 0.15 * M, kh + 0.25 * M));
        for (int s : {-1, 1}) k.box(ON_3dPoint(s * W / 2 - 0.2 * M, -0.1 * M, 0), ON_3dPoint(s * W / 2 + 0.2 * M, 0.2 * M, H));
        m.ok = true, m.width = W, m.height = H;
    }
    // ------------------------------------------------ islamic
    else if (b == "style.dome") {
        const double R = num(a, "radius", 15) * M, drum = num(a, "drum", 8) * M;
        const std::string kind = word(a, "profile", "onion");
        const int n = full ? 32 : 12;
        k.group = "stone";
        if (drum > 0) {
            k.lathe(ON_3dPoint(0, 0, 0), {{R * 1.04, 0}, {R * 1.04, drum}, {R * 1.1, drum + 0.03 * R}, {R, drum + 0.06 * R}}, n);
        }
        k.group = "dome";  // card 74G: its own material (materials.dome, else the roof's)
        std::vector<V2> prof = domeProfile(kind, R, full ? 16 : 8);
        double top = 0;
        for (V2& p : prof) p.y += drum + 0.06 * R, top = std::max(top, p.y);
        k.lathe(ON_3dPoint(0, 0, 0), prof, n);
        k.group = "metal";
        k.lathe(ON_3dPoint(0, 0, top - 0.02 * R), {{0.05 * R, 0}, {0.09 * R, 0.08 * R}, {0.03 * R, 0.14 * R}, {0.07 * R, 0.2 * R}, {0, 0.32 * R}}, 8);
        m.ok = true, m.width = 2.4 * R, m.height = top + 0.3 * R;
    } else if (b == "style.iwan") {
        // An iwan: a tall rectangular frame (pishtaq) round a pointed arch, a vaulted hall behind it open to the front.
        const double W = num(a, "width", 30) * M, H = num(a, "height", 50) * M, D = num(a, "depth", 20) * M, f = num(a, "frame", 4) * M;
        const std::string arch = word(a, "arch", "drop");
        const double span = W - 2 * f, spring = H - f - 0.62 * span;
        const std::vector<V2> hole = archOpening(arch, span, spring, 0, full ? 24 : 10);
        double top = 0;
        for (const V2& p : hole) top = std::max(top, p.y);
        const double Hf = std::max(H, top + f);
        k.group = "stone";
        elev(k, kit::rect(-W / 2, 0, W / 2, Hf), -f * 0.8, 0, {hole});
        // the band round the frame (alfiz)
        k.group = "trim";
        elev(k, kit::rect(-W / 2 + 0.3 * f, 0.3 * f, W / 2 - 0.3 * f, Hf - 0.3 * f), 0, 0.12 * f, {kit::rect(-W / 2 + 0.55 * f, 0.55 * f, W / 2 - 0.55 * f, Hf - 0.55 * f)});
        // the hall: side walls, a back wall, the vault (the arch's outline pushed back)
        k.group = "stone";
        const double wt = 0.8 * f;
        k.box(ON_3dPoint(-span / 2 - wt, -D, 0), ON_3dPoint(-span / 2, -f * 0.8, spring));
        k.box(ON_3dPoint(span / 2, -D, 0), ON_3dPoint(span / 2 + wt, -f * 0.8, spring));
        k.box(ON_3dPoint(-span / 2, -D - wt, 0), ON_3dPoint(span / 2, -D, top));
        std::vector<V2> vault;
        std::vector<V2> arcIn = archCurve(arch, span, 0, full ? 24 : 10);
        std::vector<V2> arcOut = archCurve(arch, span + 2 * wt, 0, full ? 24 : 10);
        for (const V2& p : arcOut) vault.push_back({p.x, spring + p.y});
        for (auto it = arcIn.rbegin(); it != arcIn.rend(); ++it) vault.push_back({it->x, spring + it->y});
        elev(k, vault, -D - wt, -f * 0.8);
        // a muqarnas-like stepped hood would go in the head: left as plain courses (no star patterns)
        m.ok = true, m.width = W, m.height = Hf, m.depth = D + wt;
    } else if (b == "style.mashrabiya") {
        // A lattice screen of turned spindles on a square grid, a bead where they cross, a frame.
        const double W = num(a, "width", 6) * M, H = num(a, "height", 8) * M, cell = num(a, "cell", 0.35) * M, bar = num(a, "bar", 0.06) * M;
        k.group = "timber";
        frameElev(k, -W / 2, 0, W / 2, H, 0.25 * M, -0.12 * M, 0.12 * M);
        const double x0 = -W / 2 + 0.25 * M, x1 = W / 2 - 0.25 * M, z0 = 0.25 * M, z1 = H - 0.25 * M;
        const double c2 = full ? cell : 2 * cell;
        const int nx = std::max(1, int((x1 - x0) / c2)), nz = std::max(1, int((z1 - z0) / c2));
        for (int i = 1; i < nx; ++i) {
            const double x = x0 + (x1 - x0) * i / nx;
            k.latheAxis(ON_3dPoint(x, 0, z0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {{bar / 2, 0}, {bar / 2, z1 - z0}}, 6);
        }
        for (int j = 1; j < nz; ++j) {
            const double z = z0 + (z1 - z0) * j / nz;
            k.latheAxis(ON_3dPoint(x0, 0, z), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1), {{bar / 2, 0}, {bar / 2, x1 - x0}}, 6);
        }
        if (full)
            for (int i = 1; i < nx; ++i)
                for (int j = 1; j < nz; ++j) {
                    const double x = x0 + (x1 - x0) * i / nx, z = z0 + (z1 - z0) * j / nz;
                    k.latheAxis(ON_3dPoint(x, -1.1 * bar, z), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), {{0.6 * bar, 0}, {1.1 * bar, 0.6 * bar}, {1.1 * bar, 1.6 * bar}, {0.6 * bar, 2.2 * bar}}, 8);
                }
        m.ok = true, m.width = W, m.height = H;
    }
    // ------------------------------------------------ decorative
    else if (b == "style.ironwork") {
        // An Art Nouveau railing: rails, posts, and in each bay a pair of whiplash curves (an S that ends in a spiral).
        const double L = num(a, "length", 30) * M, H = num(a, "height", 10) * M, bar = num(a, "bar", 0.18) * M;
        const int bays = std::clamp(whole(a, "bays", 3), 1, 30);
        k.group = "metal";
        k.box(ON_3dPoint(-L / 2, -bar, H - 2 * bar), ON_3dPoint(L / 2, bar, H));
        k.box(ON_3dPoint(-L / 2, -bar / 2, 0.08 * H), ON_3dPoint(L / 2, bar / 2, 0.08 * H + bar));
        const double bw = L / bays;
        for (int i = 0; i <= bays; ++i) boxC(k, -L / 2 + i * bw, 0, 0, 1.6 * bar, 1.6 * bar, H);
        const int n = full ? 40 : 14;
        for (int i = 0; i < bays; ++i) {
            const double x0 = -L / 2 + i * bw;
            for (int sgn : {-1, 1}) {
                std::vector<V2> line;
                for (int j = 0; j <= n; ++j) {
                    const double t = double(j) / n;
                    // a lash from the bay's foot rising across, then curling into a spiral near the top
                    double x = bw * (0.5 + sgn * (0.42 - 0.55 * t + 0.13 * std::sin(3 * ON_PI * t)));
                    double z = H * (0.1 + 0.62 * t + 0.08 * std::sin(2 * ON_PI * t));
                    if (t > 0.75) {
                        const double s = (t - 0.75) / 0.25, r = 0.12 * bw * (1 - 0.6 * s), ang = -sgn * 2.2 * ON_PI * s;
                        const double cx = bw * (0.5 + sgn * (0.42 - 0.55 * 0.75 + 0.13 * std::sin(3 * ON_PI * 0.75))) + sgn * 0.12 * bw;
                        const double cz = H * (0.1 + 0.62 * 0.75 + 0.08 * std::sin(2 * ON_PI * 0.75));
                        x = cx - sgn * r * std::cos(ang), z = cz + r * std::sin(-ang * sgn) * sgn;
                    }
                    line.push_back({x0 + x, z});
                }
                elev(k, strip(line, bar), -bar / 2, bar / 2);
            }
        }
        m.ok = true, m.width = L, m.height = H;
    } else if (b == "style.deco_fins") {
        // Art Deco piers: upright fins up the whole facade, their tops stepping down from the middle, spandrels set back.
        const double W = num(a, "width", 120) * M, H = num(a, "height", 300) * M, d = num(a, "depth", 4) * M, fw = num(a, "fin", 3) * M;
        const int fins = std::clamp(whole(a, "fins", 9), 2, 60), steps = std::clamp(whole(a, "steps", 3), 0, 8);
        k.group = "plaster";
        k.box(ON_3dPoint(-W / 2, -6 * M, 0), ON_3dPoint(W / 2, -0.5 * M, H));
        k.group = "trim";
        for (int i = 0; i < fins; ++i) {
            const double x = -W / 2 + W * i / (fins - 1);
            const int fromMid = std::abs(2 * i - (fins - 1)) / 2;
            const double top = H + std::max(0, steps - fromMid) * 0.06 * H / std::max(1, steps) * 2;
            k.box(ON_3dPoint(x - fw / 2, -0.5 * M, 0), ON_3dPoint(x + fw / 2, d, top));
            if (full && steps > 0) k.box(ON_3dPoint(x - fw * 0.3, -0.5 * M, top), ON_3dPoint(x + fw * 0.3, d * 0.6, top + 0.03 * H));
        }
        m.ok = true, m.width = W, m.height = H * 1.15;
    } else if (b == "style.deco_spire") {
        // A setback crown: tiers stepping in, fins at their corners, a needle on top.
        const double B = num(a, "base", 60) * M, H = num(a, "height", 160) * M, s = std::clamp(num(a, "setback", 0.78), 0.4, 0.95);
        const int tiers = std::clamp(whole(a, "tiers", 4), 1, 8);
        double w = B, z = 0;
        const double th = 0.62 * H / tiers;
        for (int i = 0; i < tiers; ++i) {
            k.group = "plaster";
            boxC(k, 0, 0, z, w, w, th);
            k.group = "trim";
            for (int c2 = 0; c2 < 4; ++c2) {
                const double ang = ON_PI / 4 + c2 * ON_PI / 2, r = w / std::sqrt(2.0);
                const ON_3dVector dv(std::cos(ang), std::sin(ang), 0);
                const ON_3dPoint p = ON_3dPoint(0, 0, z) + dv * r;
                boxC(k, p.x, p.y, z, 0.08 * w, 0.08 * w, th * 1.12);
            }
            if (full)
                for (int f = -1; f <= 1; ++f)
                    for (int sd = 0; sd < 4; ++sd) {
                        const double ang = sd * ON_PI / 2;
                        const ON_3dVector dv(std::cos(ang), std::sin(ang), 0), uv(-std::sin(ang), std::cos(ang), 0);
                        const ON_3dPoint p = ON_3dPoint(0, 0, z) + dv * (w / 2) + uv * (f * w * 0.22);
                        boxC(k, p.x, p.y, z + 0.05 * th, 0.03 * w + std::abs(dv.y) * 0.02 * w, 0.03 * w + std::abs(dv.x) * 0.02 * w, th * 0.9);
                    }
            z += th, w *= s;
        }
        k.group = "metal";
        k.lathe(ON_3dPoint(0, 0, z), {{w * 0.35, 0}, {w * 0.2, 0.1 * H}, {0.02 * B, H - z - 0.02 * H}, {0, H - z}}, full ? 12 : 6);
        m.ok = true, m.width = B, m.height = H;
    } else if (b == "style.secession_grid") {
        // A Secession panel: a field of small square tiles in a grid, framed by bands of squares, a plain border.
        const double W = num(a, "width", 30) * M, H = num(a, "height", 20) * M, cell = num(a, "cell", 1) * M;
        k.group = "plaster";
        k.box(ON_3dPoint(-W / 2, -1 * M, 0), ON_3dPoint(W / 2, 0, H));
        k.group = "trim";
        const double sq = 0.62 * cell;
        const double step = full ? cell : 2 * cell;
        // the bands: two rows of squares round the edge; a sparser field inside
        for (double x = -W / 2 + cell; x <= W / 2 - cell + 1e-9; x += step)
            for (double z = cell; z <= H - cell + 1e-9; z += step) {
                const double ex = std::min(x + W / 2, W / 2 - x), ez = std::min(z, H - z);
                const bool band = ex < 3.2 * cell || ez < 3.2 * cell;
                const bool field = int(std::lround((x + W / 2) / cell)) % 4 == 0 && int(std::lround(z / cell)) % 4 == 0;
                if (band || field) k.box(ON_3dPoint(x - sq / 2, 0, z - sq / 2), ON_3dPoint(x + sq / 2, 0.12 * cell, z + sq / 2));
            }
        frameElev(k, -W / 2, 0, W / 2, H, 0.5 * cell, 0, 0.2 * cell);
        m.ok = true, m.width = W, m.height = H;
    } else {
        return m;
    }
    k.group = keep;
    return m;
}

}  // namespace impl

}  // namespace dn::arch::parts
