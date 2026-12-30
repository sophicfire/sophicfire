// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77P: Knife on what a SubD shows (docs/commands/knife.md, decision 3 as changed on 2026-12-12): picks on the smooth
// surface's nodes and structure lines, the same cut as on the control net, the preview where the line lies after the cut.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Knife.h"
#include "core/KnifeSkin.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDInset.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDNet.h"
#include "core/SubDSmoothEdit.h"
#include "core/SubDPicking.h"
#include "core/SubDView.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

using dn::KnifeSpot;

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

dn::Make2DView parallelView(ON_3dVector f)
{
    f.Unitize();
    dn::Make2DView v;
    v.name = "Test";
    v.forward = f;
    ON_3dVector up = ON_3dVector::ZAxis - (ON_3dVector::ZAxis * f) * f;
    if (!up.Unitize()) up = ON_3dVector::YAxis;
    v.up = up;
    v.right = ON_CrossProduct(f, up);
    v.right.Unitize();
    v.eye = ON_3dPoint(0, 0, 0);
    return v;
}
dn::Make2DView perspectiveView(const ON_3dPoint& eye, const ON_3dPoint& at)
{
    dn::Make2DView v = parallelView(at - eye);
    v.perspective = true;
    v.eye = eye;
    return v;
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    dn::Make2DView view = parallelView(ON_3dVector(0.4, 1, -1));
    unsigned held = 0;
    double pixel = 0.01;  // model units at the middle of the object
    ON_3dPoint middle = ON_3dPoint::Origin;
    ~Session() { dn::knifeResetOptions(); }
    Session()
    {
        dn::knifeResetOptions();
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        run.setViewLookup([this](const std::string&) { return std::optional<dn::Make2DView>(view); });
        run.setHeldKeys([this] { return held; });
    }
    // As the window gives them: a parallel view's sight line starts just before its plane (through the world origin, so
    // often inside the object), a perspective view's at the eye.
    ON_Line rayThrough(const ON_3dPoint& p) const
    {
        if (view.perspective) {
            ON_3dVector d = p - view.eye;
            d.Unitize();
            return ON_Line(view.eye, view.eye + d);
        }
        const ON_3dPoint q = p - ((p - view.eye) * view.forward) * view.forward;
        return ON_Line(q - view.forward, q);
    }
    std::function<double(const ON_3dPoint&)> pixels() const
    {
        if (!view.perspective) return [this](const ON_3dPoint&) { return pixel; };
        const double d0 = (middle - view.eye) * view.forward;
        return [this, d0](const ON_3dPoint& p) { return pixel * ((p - view.eye) * view.forward) / d0; };
    }
    void hover(const ON_3dPoint& p) { run.setCursorRay(rayThrough(p), pixels()); }
    dn::Preview previewAt(const ON_3dPoint& p)
    {
        hover(p);
        return run.preview(p);
    }
    void click(const ON_3dPoint& p)
    {
        hover(p);
        run.input(dn::Input::picked(p));
    }
    void enter()
    {
        run.setCursorRay(std::nullopt, {});
        run.input(dn::Input::enter());
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool heard(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    const ON_SubD* subd(dn::ObjectId id) const { return ON_SubD::Cast(doc.find(id)->geometry.get()); }
    dn::SubDNet net(dn::ObjectId id) const { return dn::subdNet(*subd(id)); }
};

// ---- the three shapes

std::unique_ptr<ON_SubD> boxShape()
{
    dn::SubDNet n;
    n.pts = {P(0, 0, 0), P(4, 0, 0), P(4, 4, 0), P(0, 4, 0), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    n.faces = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    return dn::subdOfNet(n);
}

// A cup, 8 faces round, open at the top (a rim of open edges) with one eight-sided bottom, and a handle joined to its
// side: points where three and five edges meet, and a creased ring at the foot.
std::unique_ptr<ON_SubD> cupShape()
{
    dn::SubDNet n;
    const double z[] = {0, 2, 4, 6, 8}, r[] = {2.6, 3.4, 3.8, 3.9, 4.2};
    for (int j = 0; j < 5; ++j)
        for (int i = 0; i < 8; ++i) {
            const double a = (i - 0.5) * ON_PI / 4;
            n.pts.push_back(P(r[j] * std::cos(a), r[j] * std::sin(a), z[j]));
        }
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 8; ++i) n.faces.push_back({8 * j + i, 8 * j + (i + 1) % 8, 8 * (j + 1) + (i + 1) % 8, 8 * (j + 1) + i});
    n.faces.push_back({7, 6, 5, 4, 3, 2, 1, 0});
    for (int i = 0; i < 8; ++i) n.creases.insert(dn::SubDNet::key(i, (i + 1) % 8));
    // The handle: the two faces facing +x at rows 0..1 and 2..3 pulled out twice, the outer parts joined.
    const int low = 8 * 1 + 0, high = 8 * 3 + 0;
    for (int f : {low, high}) {
        dn::insetRegion(n, {f}, 0.5);
        dn::extrudeFaces(n, {f}, 1.2, ON_3dVector(1.2, 0, 0));
    }
    const auto a = dn::extrudeFaces(n, {low}, 1.0, ON_3dVector(1.0, 0, 0));
    const auto b = dn::extrudeFaces(n, {high}, 1.0, ON_3dVector(1.0, 0, 0));
    int up = -1, down = -1;
    for (int f : a)
        if (n.normal(f).z > 0.7) up = f;
    for (int f : b)
        if (n.normal(f).z < -0.7) down = f;
    if (up < 0 || down < 0) return nullptr;
    const auto U = n.faces[size_t(up)], D = n.faces[size_t(down)];
    dn::deleteFaces(n, {up, down});  // takes unused points out: none here, the loops are still used by their neighbours
    const auto ca = dn::openLoopThrough(n, U[0], U[1]), cb = dn::openLoopThrough(n, D[0], D[1]);
    if (ca.pts.empty() || cb.pts.empty() || dn::bridgeChains(n, ca, cb, 2).empty()) return nullptr;
    return dn::subdOfNet(n);
}

// A lumpy closed form: a cube's net of `side` x `side` faces a side put on a sphere pushed in and out.
std::unique_ptr<ON_SubD> organicShape(int side)
{
    dn::SubDNet n;
    std::map<std::array<int, 3>, int> at;
    auto point = [&](int x, int y, int z) {
        const auto [it, fresh] = at.emplace(std::array<int, 3>{x, y, z}, int(n.pts.size()));
        if (fresh) {
            ON_3dVector v(2.0 * x / side - 1, 2.0 * y / side - 1, 2.0 * z / side - 1);
            v.Unitize();
            const double r = 5 + 0.9 * std::sin(2.3 * v.x + 1) * std::cos(2.9 * v.y) + 0.7 * std::sin(3.1 * v.z + 0.4);
            n.pts.push_back(ON_3dPoint(1.3 * r * v.x, r * v.y, 0.8 * r * v.z));
        }
        return it->second;
    };
    for (int i = 0; i < side; ++i)
        for (int j = 0; j < side; ++j) {
            n.faces.push_back({point(i, j, side), point(i + 1, j, side), point(i + 1, j + 1, side), point(i, j + 1, side)});
            n.faces.push_back({point(i, j, 0), point(i, j + 1, 0), point(i + 1, j + 1, 0), point(i + 1, j, 0)});
            n.faces.push_back({point(i, 0, j), point(i + 1, 0, j), point(i + 1, 0, j + 1), point(i, 0, j + 1)});
            n.faces.push_back({point(i, side, j), point(i, side, j + 1), point(i + 1, side, j + 1), point(i + 1, side, j)});
            n.faces.push_back({point(0, i, j), point(0, i, j + 1), point(0, i + 1, j + 1), point(0, i + 1, j)});
            n.faces.push_back({point(side, i, j), point(side, i + 1, j), point(side, i + 1, j + 1), point(side, i, j + 1)});
        }
    return dn::subdOfNet(n);
}

struct Shape {
    const char* name;
    std::unique_ptr<ON_SubD> subd;
    dn::Make2DView view;
};
std::vector<Shape> threeShapes()
{
    std::vector<Shape> out;
    out.push_back({"box", boxShape(), parallelView(ON_3dVector(0.4, 1, -1))});
    out.push_back({"cup", cupShape(), perspectiveView(P(22, -26, 20), P(2, 0, 4))});
    out.push_back({"organic", organicShape(10), perspectiveView(P(16, -24, 17), P(0, 0, 0))});
    return out;
}

ON_3dPoint middleOf(const dn::SubDNet& n)
{
    ON_BoundingBox b;
    for (const auto& p : n.pts) b.Set(p, b.IsValid());
    return b.Center();
}

KnifeSpot onEdge(const dn::SubDNet& n, int a, int b, double t)
{
    KnifeSpot s;
    s.kind = KnifeSpot::Kind::Edge;
    s.a = a, s.b = b, s.t = t;
    s.f = n.facesOf(a, b).front().first;
    s.at = n.pts[size_t(a)] + t * (n.pts[size_t(b)] - n.pts[size_t(a)]);
    return s;
}
KnifeSpot onNode(const dn::SubDNet& n, int v)
{
    KnifeSpot s;
    s.kind = KnifeSpot::Kind::Vertex;
    s.v = v;
    s.at = n.pts[size_t(v)];
    for (size_t f = 0; f < n.faces.size(); ++f)
        if (std::find(n.faces[f].begin(), n.faces[f].end(), v) != n.faces[f].end()) s.f = int(f);
    return s;
}

bool sameSpot(const KnifeSpot& got, const KnifeSpot& want, double tol)
{
    if (got.kind != want.kind) return false;
    if (want.kind == KnifeSpot::Kind::Vertex) return got.v == want.v;
    if (want.kind != KnifeSpot::Kind::Edge || dn::SubDNet::key(got.a, got.b) != dn::SubDNet::key(want.a, want.b)) return false;
    const double g = got.a < got.b ? got.t : 1 - got.t, w = want.a < want.b ? want.t : 1 - want.t;
    return std::abs(g - w) <= tol;
}

// A path on a shape that can be clicked in both displays: from the visible faces, a strip of four-sided ones crossed from
// side to side at uneven places, begun at a node.
std::vector<KnifeSpot> pathFor(Session& s, const dn::SubDNet& net, const dn::KnifeSkin& smooth, const dn::KnifeSkin& flat)
{
    const dn::KnifeView view = dn::knifeView(s.view);
    dn::KnifeAim how;
    how.midpoint = false;
    auto both = [&](const KnifeSpot& spot) {
        for (const dn::KnifeSkin* k : {&smooth, &flat})
            if (!sameSpot(dn::knifeAim(net, *k, view, s.rayThrough(k->seen(net, spot)), s.pixels(), how), spot, 1e-6)) return false;
        return true;
    };
    const double places[] = {0.31, 0.62, 0.23, 0.44};
    std::vector<KnifeSpot> best;
    std::vector<size_t> order;  // the nearest the viewer first
    for (size_t f = 0; f < net.faces.size(); ++f) order.push_back(f);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return (net.center(int(a)) - view.eye) * view.forward < (net.center(int(b)) - view.eye) * view.forward;
    });
    for (size_t f0 : order)
        for (size_t turn = 0; turn < net.faces[f0].size(); ++turn) {
            if (net.faces[f0].size() != 4) continue;
            // From a corner of f0 to the far side, then on through the faces beyond.
            const KnifeSpot first = onNode(net, net.faces[f0][turn]);
            if (!both(first)) continue;
            std::vector<KnifeSpot> path{first};
            int f = int(f0);
            std::pair<int, int> out{net.faces[f0][(turn + 1) % 4], net.faces[f0][(turn + 2) % 4]};
            for (int k = 0; k < 4; ++k) {
                const KnifeSpot e = onEdge(net, out.first, out.second, places[k]);
                if (!both(e)) break;
                path.push_back(e);
                int next = -1;
                for (const auto& [g, i] : net.facesOf(out.first, out.second))
                    if (g != f) next = g;
                if (next < 0 || net.faces[size_t(next)].size() != 4) break;
                const auto& G = net.faces[size_t(next)];
                size_t i = 0;
                while (dn::SubDNet::key(G[i], G[(i + 1) % 4]) != dn::SubDNet::key(out.first, out.second)) ++i;
                out = {G[(i + 2) % 4], G[(i + 3) % 4]};
                f = next;
            }
            if (path.size() > best.size()) best = path;
            if (best.size() == 5) return best;
        }
    return best;
}

double largestDifference(const dn::SubDNet& a, const dn::SubDNet& b)
{
    if (a.pts.size() != b.pts.size() || a.faces != b.faces || a.creases != b.creases || a.corners != b.corners) return 1e300;
    double d = 0;
    for (size_t i = 0; i < a.pts.size(); ++i) d = std::max(d, a.pts[i].DistanceTo(b.pts[i]));
    return d;
}

double pointToSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector e = b - a;
    const double t = e * e > 0 ? std::clamp(((p - a) * e) / (e * e), 0.0, 1.0) : 0;
    return p.DistanceTo(a + t * e);
}
// The farthest any point of `from` (a smooth surface's mesh) lies from the mesh `to`.
double farthest(const ON_Mesh& from, const ON_Mesh& to)
{
    double worst = 0;
    std::vector<std::pair<ON_3dPoint, double>> round;  // each face's middle and how far its corners are from it
    for (int f = 0; f < to.m_F.Count(); ++f) {
        ON_BoundingBox b;
        for (int k = 0; k < 4; ++k) b.Set(to.Vertex(to.m_F[f].vi[k]), b.IsValid());
        round.push_back({b.Center(), 0.5 * b.Diagonal().Length()});
    }
    for (int i = 0; i < from.m_V.Count(); ++i) {
        const ON_3dPoint p = from.Vertex(i);
        double best = 1e300;
        for (int f = 0; f < to.m_F.Count(); ++f) {
            if (p.DistanceTo(round[size_t(f)].first) - round[size_t(f)].second >= best) continue;
            const ON_MeshFace& F = to.m_F[f];
            const ON_3dPoint q[4] = {to.Vertex(F.vi[0]), to.Vertex(F.vi[1]), to.Vertex(F.vi[2]), to.Vertex(F.vi[3])};
            for (int t = 0; t < 2; ++t) {
                // A triangle: its plane's point when inside, else its sides.
                const ON_3dPoint a = q[0], b = q[t + 1], c = q[t + 2];
                ON_3dVector n = ON_CrossProduct(b - a, c - a);
                if (!n.Unitize()) continue;
                const ON_3dPoint on = p - ((p - a) * n) * n;
                const bool in = ON_CrossProduct(b - a, on - a) * n >= 0 && ON_CrossProduct(c - b, on - b) * n >= 0 && ON_CrossProduct(a - c, on - c) * n >= 0;
                best = std::min(best, in ? p.DistanceTo(on) : std::min({pointToSegment(p, a, b), pointToSegment(p, b, c), pointToSegment(p, c, a)}));
            }
        }
        worst = std::max(worst, best);
    }
    return worst;
}

bool hasColor(const dn::Preview& pv, const ON_Color& c)
{
    return std::any_of(pv.marks.begin(), pv.marks.end(), [&](const dn::PreviewMarks& m) { return m.color == c && (!m.curves.empty() || !m.dots.empty()); });
}
const dn::PreviewMarks* cutMarks(const dn::Preview& pv)
{
    for (const auto& m : pv.marks)
        if (m.color == ON_Color(232, 71, 43) && !m.curves.empty()) return &m;
    return nullptr;
}

}  // namespace

// The same nodes and the same places along the same lines, clicked on the smooth surface and on the net: the same net;
// the old control points where they were; the preview line where the structure line lies afterwards.
TEST(fixes_77p_same_cut_smooth_and_polygon)
{
    for (Shape& shape : threeShapes()) {
        CHECK(shape.subd != nullptr);
        if (!shape.subd) continue;
        const dn::SubDNet before = dn::subdNet(*shape.subd);
        for (const bool through : {false, true}) {
            Session s[2];
            std::vector<KnifeSpot> path;
            dn::SubDNet cut[2];
            for (int flat = 0; flat < 2; ++flat) {
                Session& S = s[flat];
                S.view = shape.view;
                S.middle = middleOf(before);
                S.pixel = 0.0008 * dn::knifeNetSize(before);
                const dn::ObjectId id = S.doc.add(flat ? *dn::subdWithAppearanceToggled(*shape.subd) : *shape.subd);
                S.doc.clearSelection();
                const auto g = S.doc.find(id)->geometry;
                const dn::KnifeSkin skin = dn::knifeSkin(before, g, !flat), other = dn::knifeSkin(before, g, false);
                CHECK(skin.smooth == !flat);
                if (!flat) path = pathFor(S, before, skin, other);
                CHECK(path.size() >= 3);
                S.run.start("Knife", through ? "Through=Yes Midpoint=No" : "Midpoint=No");
                dn::Preview last;
                for (const KnifeSpot& p : path) {
                    const ON_3dPoint at = skin.seen(before, p);
                    last = S.previewAt(at);
                    CHECK(!hasColor(last, ON_Color(120, 126, 134)));  // no grey net any more
                    S.click(at);
                }
                const size_t undo = S.doc.undoCount();
                S.enter();
                CHECK(!S.run.active() && S.doc.undoCount() == undo + 1);
                cut[flat] = S.net(id);
                CHECK(cut[flat].pts.size() > before.pts.size() && cut[flat].faces.size() > before.faces.size());
                double moved = 0;
                for (size_t i = 0; i < before.pts.size(); ++i) moved = std::max(moved, cut[flat].pts[i].DistanceTo(before.pts[i]));
                CHECK(moved == 0);
                // The preview's lines: each lies on a line the cut object shows.
                const dn::PreviewMarks* m = cutMarks(last);
                CHECK(m != nullptr);
                const auto shown = dn::cachedSubDShown(S.doc.find(id)->geometry);
                double off = 0;
                if (m)
                    for (const auto& c : m->curves) {
                        const auto* pl = ON_PolylineCurve::Cast(c.get());
                        double best = 1e300;
                        for (const auto& w : shown->wire) {
                            double d = 0;
                            for (int i = 0; i < pl->m_pline.Count() && d < best; ++i) {
                                double one = 1e300;
                                for (size_t k = 0; k + 1 < w.size(); ++k) one = std::min(one, pointToSegment(pl->m_pline[i], w[k], w[k + 1]));
                                d = std::max(d, one);
                            }
                            best = std::min(best, d);
                        }
                        off = std::max(off, best);
                    }
                CHECK(off < 1e-4 * dn::knifeNetSize(before));
                if (!flat && !through) {
                    const ON_Mesh a = dn::subdSurfaceMesh(*shape.subd, before.faces.size() > 300 ? 2 : 3), b = dn::subdSurfaceMesh(*S.subd(id), before.faces.size() > 300 ? 2 : 3);
                    const double change = std::max(farthest(a, b), farthest(b, a));
                    const double size = dn::knifeNetSize(before);
                    std::printf("    %s: %zu picks, %zu new points, the smooth surface moves up to %.4f (%.2f%% of its size %.2f), preview off by %.2g\n",
                                shape.name, path.size(), cut[0].pts.size() - before.pts.size(), change, 100 * change / size, size, off);
                }
                CHECK(S.doc.undo() && S.net(id).pts.size() == before.pts.size());
            }
            const double d = largestDifference(cut[0], cut[1]);
            CHECK(d < 1e-6 * dn::knifeNetSize(before));
            if (d >= 1e-6 * dn::knifeNetSize(before)) std::printf("    %s: nets differ by %g\n", shape.name, d);
        }
    }
}

// Where a click lands on the smooth box: anywhere along a line, the middle only when near, a node, and nothing in the
// middle of a face unless Option is held (or InFace=Yes).
TEST(fixes_77p_where_a_click_lands)
{
    Session s;
    const auto box = boxShape();
    const dn::ObjectId id = s.doc.add(*box);
    s.doc.clearSelection();
    const dn::SubDNet net = s.net(id);
    const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
    CHECK(skin.smooth && skin.lines.size() == 12 && skin.levels >= 3);
    const dn::KnifeView view = dn::knifeView(s.view);
    auto aim = [&](const ON_3dPoint& p, const dn::KnifeAim& how) { return dn::knifeAim(net, skin, view, s.rayThrough(p), s.pixels(), how); };
    dn::KnifeAim free, magnet;
    free.midpoint = false;
    // Every visible place along the top's front edge (4-5) and the front's upright edge (1-5), at its own parameter: also
    // right beside the three-edged corner.
    for (const auto& [a, b] : {std::pair{4, 5}, std::pair{1, 5}})
        for (double t : {0.2, 0.31, 0.45, 0.5, 0.58, 0.77}) {
            const KnifeSpot want = onEdge(net, a, b, t);
            CHECK(sameSpot(aim(skin.seen(net, want), free), want, 1e-6));
        }
    const KnifeSpot near = aim(skin.seen(net, onEdge(net, 4, 5, 0.47)), magnet), far = aim(skin.seen(net, onEdge(net, 4, 5, 0.3)), magnet);
    CHECK(near.kind == KnifeSpot::Kind::Edge && near.t == 0.5);
    CHECK(sameSpot(far, onEdge(net, 4, 5, 0.3), 1e-6));
    CHECK(sameSpot(aim(skin.nodes[5], magnet), onNode(net, 5), 0));
    // The middle of the top face: nothing; a little way off a line: that line; Option: the face, at the matching place.
    const dn::FaceLimit top = dn::faceLimit(net, 1, 4);
    ON_3dPoint mid = ON_3dPoint::UnsetPoint, side = mid;
    for (size_t i = 0; i < top.flat.size(); ++i) {
        if (top.flat[i].DistanceTo(P(2, 2, 4)) < 1e-9) mid = top.smooth[i];
        if (top.flat[i].DistanceTo(P(1.5, 2, 4)) < 1e-9) side = top.smooth[i];
    }
    CHECK(mid.IsValid() && side.IsValid());
    CHECK(!aim(mid, magnet));
    dn::KnifeAim in = magnet;
    in.inFace = true;
    const KnifeSpot f = aim(side, in);
    CHECK(f.kind == KnifeSpot::Kind::Face && f.f == 1 && f.at.DistanceTo(P(1.5, 2, 4)) < 1e-3);
    CHECK(skin.seen(net, f).DistanceTo(side) < 1e-3);
    ON_3dPoint off = skin.seen(net, onEdge(net, 4, 5, 0.3)) + 0.2 * ON_3dVector::YAxis;  // some 15 pixels into the top
    const KnifeSpot pulled = aim(off, magnet);
    CHECK(pulled.kind == KnifeSpot::Kind::Edge && dn::SubDNet::key(pulled.a, pulled.b) == std::make_pair(4, 5));
    CHECK(aim(off, in).kind == KnifeSpot::Kind::Face);
    // In the command: the click in the middle of the face adds nothing and says how to; with Option held it is taken.
    s.run.typed("Knife");
    CHECK(s.run.prompt().text.find("Option") != std::string::npos);
    CHECK(s.previewAt(mid).readout == "0 points");
    s.click(mid);
    CHECK(s.heard("hold Option") && s.previewAt(mid).readout == "0 points");
    s.click(skin.seen(net, onEdge(net, 4, 7, 0.5)));
    s.held = dn::CommandContext::HeldOption;
    CHECK(s.previewAt(side).readout.find("(face)") != std::string::npos);
    s.click(side);
    s.held = 0;
    s.click(skin.seen(net, onEdge(net, 4, 5, 0.3)));
    s.enter();
    const dn::SubDNet after = s.net(id);
    CHECK(after.pts.size() == 11 && after.faces.size() == 7);
    if (after.pts.size() == 11)
        CHECK(std::any_of(after.pts.begin(), after.pts.end(), [](const ON_3dPoint& p) { return p.DistanceTo(P(1.5, 2, 4)) < 1e-3; }));
    // InFace=Yes does it without the key, and the next Knife starts without it again.
    s.run.start("Knife", "InFace=Yes");
    CHECK(s.previewAt(mid).readout.find("(face)") != std::string::npos);
    s.run.input(dn::Input::escape());
    s.run.typed("Knife");
    CHECK(s.previewAt(mid).readout.find("(face)") == std::string::npos);
    s.run.input(dn::Input::escape());
}

// Ctrl: the piece turns in steps and ends where that direction crosses a line.
TEST(fixes_77p_angle_lands_on_lines)
{
    for (const bool perspective : {false, true}) {
        Session s;
        const dn::ObjectId id = s.doc.add(*boxShape());
        s.doc.clearSelection();
        if (perspective) s.view = perspectiveView(P(5, -9, 20), P(2, 2, 2));  // from above: the top bulges, its far edge must show
        s.middle = P(2, 2, 2);
        const dn::SubDNet net = s.net(id);
        const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
        const dn::KnifeView view = dn::knifeView(s.view);
        s.run.start("Knife", "Midpoint=No");
        const ON_3dPoint a = skin.seen(net, onEdge(net, 4, 5, 0.6));
        s.click(a);
        s.held = dn::CommandContext::HeldControl;
        const ON_3dPoint b = skin.seen(net, onEdge(net, 6, 7, 0.45));
        const dn::Preview pv = s.previewAt(b);
        s.click(b);
        s.held = 0;
        CHECK(pv.readout.find("(edge)") != std::string::npos && pv.readout.find("°") != std::string::npos);
        ON_3dPoint landed = ON_3dPoint::UnsetPoint;
        for (const auto& m : pv.marks)
            if (m.color == ON_Color(31, 111, 235)) landed = m.dots.front();
        CHECK(landed.IsValid());
        const ON_2dPoint p = view.screen(a), q = view.screen(landed);
        const double deg = std::atan2(q.y - p.y, q.x - p.x) * 180 / ON_PI;
        CHECK(std::abs(deg / 15 - std::round(deg / 15)) < 1e-4);
        s.enter();
        CHECK(s.net(id).pts.size() == 10 && s.net(id).faces.size() == 7);
    }
}

// Nothing behind the surface is taken: every node and edge middle the surface hides gives something else (or nothing),
// and every one in sight is taken. The cup is open, so its inside shows through the mouth.
TEST(fixes_77p_hidden_parts_left_alone)
{
    for (Shape& shape : threeShapes()) {
        Session s;
        s.view = shape.view;
        const dn::ObjectId id = s.doc.add(*shape.subd);
        const dn::SubDNet net = s.net(id);
        s.middle = middleOf(net);
        s.pixel = 0.0012 * dn::knifeNetSize(net);
        const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
        const dn::KnifeView view = dn::knifeView(s.view);
        // Hidden worked out on its own: the display mesh's triangles between the eye and the point.
        auto inFront = [&](const ON_3dPoint& p) {
            const ON_3dVector look = view.lookAt(p);
            double gap = 1e300;
            for (const auto& T : skin.triangles) {
                const ON_3dPoint a = skin.pts[size_t(T[0])], b = skin.pts[size_t(T[1])], c = skin.pts[size_t(T[2])];
                ON_3dVector n = ON_CrossProduct(b - a, c - a);
                if (!n.Unitize() || std::abs(n * look) < 1e-9) continue;
                const double t = ((a - p) * n) / (look * n);  // the plane met at p + t look
                if (t >= -1e-9) continue;
                const ON_3dPoint q = p + t * look;
                if (ON_CrossProduct(b - a, q - a) * n >= 0 && ON_CrossProduct(c - b, q - b) * n >= 0 && ON_CrossProduct(a - c, q - c) * n >= 0)
                    gap = gap > 1e299 ? -t : std::max(gap, -t);
            }
            return gap > 1e299 ? 0.0 : gap;
        };
        const double size = dn::knifeNetSize(net);
        int hidden = 0, taken = 0, seen = 0, missed = 0;
        dn::KnifeAim how;
        how.midpoint = false;
        std::vector<KnifeSpot> spots;
        for (int v = 0; v < int(net.pts.size()); ++v) spots.push_back(onNode(net, v));
        for (const auto& l : skin.lines) spots.push_back(onEdge(net, l.a, l.b, 0.4));
        for (const KnifeSpot& spot : spots) {
            const ON_3dPoint p = skin.seen(net, spot);
            const double front = inFront(p);
            const KnifeSpot g = dn::knifeAim(net, skin, view, s.rayThrough(p), s.pixels(), how);
            // A line seen so far end on that the place is within the node's own reach gives the node.
            const bool atEnd = spot.kind == KnifeSpot::Kind::Edge && g.kind == KnifeSpot::Kind::Vertex && (g.v == spot.a || g.v == spot.b);
            const bool got = sameSpot(g, spot, 1e-5);
            if (front > 0.02 * size) ++hidden, taken += got;
            if (front < 1e-6 * size) ++seen, missed += !got && !atEnd;
        }
        std::printf("    %s: %d hidden, %d of them taken; %d in sight, %d missed\n", shape.name, hidden, taken, seen, missed);
        CHECK(hidden > 0 && taken == 0);
        CHECK(seen > 0 && missed == 0);
    }
}

// An open sheet with a crease: its rim and the crease are picked where they show, the crease goes on through the cut, and
// a cursor just off the sheet still takes the rim.
TEST(fixes_77p_crease_and_rim)
{
    dn::SubDNet n;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) n.pts.push_back(P(2 * i, 2 * j, i == 2 ? 1.5 : j * 0.3));
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) n.faces.push_back({4 * j + i, 4 * j + i + 1, 4 * j + i + 5, 4 * j + i + 4});
    n.creases = {{2, 6}, {6, 10}, {10, 14}};
    Session s;
    s.view = parallelView(ON_3dVector(0.05, 0.1, -1));
    const dn::ObjectId id = s.doc.add(*dn::subdOfNet(n));
    s.doc.clearSelection();
    const dn::SubDNet net = s.net(id);
    const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
    dn::KnifeAim how;
    how.midpoint = false;
    const dn::KnifeView view = dn::knifeView(s.view);
    const KnifeSpot rim = onEdge(net, 4, 8, 0.4), crease = onEdge(net, 6, 10, 0.4), rim2 = onEdge(net, 7, 11, 0.6);
    for (const KnifeSpot& w : {rim, crease, rim2}) {
        CHECK(sameSpot(dn::knifeAim(net, skin, view, s.rayThrough(skin.seen(net, w)), s.pixels(), how), w, 1e-6));
    }
    const ON_3dPoint outside = skin.seen(net, rim) - 0.05 * ON_3dVector::XAxis;  // 5 pixels off the sheet
    CHECK(sameSpot(dn::knifeAim(net, skin, view, s.rayThrough(outside), s.pixels(), how), rim, 0.01));
    s.run.start("Knife", "Midpoint=No");
    for (const KnifeSpot& w : {rim, crease, rim2}) s.click(skin.seen(net, w));
    s.enter();
    const dn::SubDNet after = s.net(id);
    CHECK(after.faces.size() == net.faces.size() + 3 && after.pts.size() == net.pts.size() + 4);
    CHECK(after.creases.size() == net.creases.size() + 1);
    CHECK(s.subd(id)->IsValid());
}

// Closing the loop, Undo (Backspace) and symmetry on the smooth surface; the preview shows the mirror side too.
TEST(fixes_77p_loop_undo_symmetry)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=4 YFaces=2 ZFaces=2 -4,0,0 4,4,0 4"));
    const dn::ObjectId id = s.doc.objects().back().id;
    s.doc.clearSelection();
    s.view = parallelView(ON_3dVector(0.2, 0.3, -1));
    const dn::SubDNet net = s.net(id);
    const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
    auto at = [&](const ON_3dPoint& p) {
        const KnifeSpot k = dn::knifeLocate(net, p, 1e-6);
        CHECK(k.kind != KnifeSpot::Kind::Face);
        return skin.seen(net, k);
    };
    dn::setMirrorEdit({dn::MirrorAxis::X, false});
    s.run.typed("Knife");
    s.click(at(P(2, 3, 4)));
    s.click(at(P(3, 2, 4)));
    s.click(at(P(4, 2, 4)));  // one too far
    s.run.typed("Undo");
    s.click(at(P(2, 1, 4)));
    s.click(at(P(1, 2, 4)));
    const dn::Preview pv = s.previewAt(at(P(2, 3, 4)));
    const dn::PreviewMarks* m = cutMarks(pv);
    CHECK(m && m->curves.size() == 8);  // the loop's four pieces and the mirror's
    s.click(at(P(2, 3, 4)));
    CHECK(s.run.prompt().text.find("closed") != std::string::npos);
    s.enter();
    dn::setMirrorEdit({});
    const dn::SubDNet after = s.net(id);
    CHECK(after.pts.size() == net.pts.size() + 8);
    for (double x : {1.0, 2.0, 3.0, -1.0, -2.0, -3.0}) {
        const double y = std::abs(x) == 2 ? 1 : 2;
        CHECK(std::any_of(after.pts.begin(), after.pts.end(), [&](const ON_3dPoint& p) { return p.DistanceTo(P(x, y, 4)) < 1e-9; }));
    }
    CHECK(s.subd(id)->IsSolid() && s.doc.undo() && s.net(id).pts.size() == net.pts.size());
}

// A typed point and a part name mean the control net as before, whatever is shown; a mesh takes clicks by the same rule.
TEST(fixes_77p_typed_and_mesh)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId id = s.doc.objects().back().id;
    s.doc.clearSelection();
    CHECK(s.line("Knife 0,2,4 1,1,4 2,0,4 Enter"));  // through a point inside the top
    const dn::SubDNet n = s.net(id);
    CHECK(n.pts.size() == 11 && n.faces.size() == 7);
    Session m;
    CHECK(m.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 4,4,0 4"));
    const dn::ObjectId mesh = m.doc.objects().back().id;
    m.doc.clearSelection();
    m.run.start("Knife", "Midpoint=No");
    m.click(P(2, 2, 4));  // the middle of the top: nothing there
    CHECK(m.heard("No edge or vertex near"));
    m.click(P(0.8, 0, 4));
    m.click(P(1.1, 4, 4));
    m.enter();
    const auto* cut = ON_Mesh::Cast(m.doc.find(mesh)->geometry.get());
    CHECK(cut && cut->IsClosed() && cut->Topology().TopVertexCount() == 10);
    bool a = false, b = false;
    for (int i = 0; cut && i < cut->m_V.Count(); ++i) {
        a = a || cut->Vertex(i).DistanceTo(P(0.8, 0, 4)) < 1e-4;
        b = b || cut->Vertex(i).DistanceTo(P(1.1, 4, 4)) < 1e-4;
    }
    CHECK(a && b);
}

// How long a mouse move takes: the pick and the preview after a few points, on 600 and on 5400 faces. Printed; the limit
// is wide (a loaded machine).
TEST(fixes_77p_time_of_a_move)
{
    for (const int side : {10, 30}) {
        Session s;
        s.view = perspectiveView(P(16, -24, 17), P(0, 0, 0));
        const auto form = organicShape(side);
        const dn::ObjectId id = s.doc.add(*form);
        s.doc.clearSelection();
        const dn::SubDNet net = s.net(id);
        s.pixel = 0.0006 * dn::knifeNetSize(net);
        const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
        const auto path = pathFor(s, net, skin, skin);
        CHECK(path.size() >= 3);
        if (path.size() < 3) continue;
        s.run.start("Knife", "Midpoint=No");
        for (size_t i = 0; i + 1 < path.size(); ++i) s.click(skin.seen(net, path[i]));
        KnifeSpot e = path.back();
        double total = 0, worst = 0;
        const int moves = 40;
        for (int k = 0; k < moves; ++k) {
            e.t = 0.2 + 0.6 * k / moves;
            const ON_3dPoint p = skin.seen(net, e);
            const auto t0 = std::chrono::steady_clock::now();
            const dn::Preview pv = s.previewAt(p);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            CHECK(cutMarks(pv) != nullptr);
            total += ms, worst = std::max(worst, ms);
        }
        std::printf("    %zu faces, %zu points: %.1f ms a move (worst %.1f)\n", net.faces.size(), path.size(), total / moves, worst);
        CHECK(total / moves < 400);
        s.run.input(dn::Input::escape());
    }
}

// ---------------------------------------------------------------- Inset with the mouse (docs/commands/inset.md, card 77P)

namespace {

void pickFaces(Session& s, dn::ObjectId id, const std::vector<int>& faces)
{
    s.doc.clearSelection();
    s.doc.setSubDParts(dn::partsFromNet(*s.subd(id), id, faces));
}
// A place on face f given on the net, where it shows.
ON_3dPoint shownOn(const dn::SubDNet& net, const dn::KnifeSkin& skin, int f, const ON_3dPoint& p)
{
    KnifeSpot s;
    s.kind = KnifeSpot::Kind::Face;
    s.f = f;
    s.at = p;
    return skin.seen(net, s);
}
double widthRead(const dn::Preview& pv) { return std::atof(pv.readout.c_str()); }
// How far the preview's lines lie from the lines the object now shows.
double offShown(const dn::Preview& pv, const dn::Document& doc, dn::ObjectId id, bool net)
{
    std::vector<std::vector<ON_3dPoint>> wire;
    if (net) {
        const dn::SubDNet n = dn::subdNet(*ON_SubD::Cast(doc.find(id)->geometry.get()));
        for (const auto& F : n.faces)
            for (size_t i = 0; i < F.size(); ++i) wire.push_back({n.pts[size_t(F[i])], n.pts[size_t(F[(i + 1) % F.size()])]});
    } else {
        wire = dn::cachedSubDShown(doc.find(id)->geometry)->wire;
    }
    double off = 0;
    for (const auto& l : pv.shapes) {
        double best = 1e300;
        for (const auto& w : wire) {
            double d = 0;
            for (const ON_3dPoint& p : l) {
                double one = 1e300;
                for (size_t k = 0; k + 1 < w.size(); ++k) one = std::min(one, pointToSegment(p, w[k], w[k + 1]));
                if ((d = std::max(d, one)) >= best) break;
            }
            best = std::min(best, d);
        }
        off = std::max(off, best);
    }
    return off;
}

}  // namespace

// The width under the cursor, the preview the click makes, the inner face left picked for E, one undo step; on the
// smooth surface and on the net.
TEST(fixes_77p_inset_follows_the_mouse)
{
    for (const bool flat : {false, true}) {
        Session s;
        s.view = perspectiveView(P(5, -9, 20), P(2, 2, 2));
        s.middle = P(2, 2, 2);
        const auto box = boxShape();
        const dn::ObjectId id = s.doc.add(flat ? *dn::subdWithAppearanceToggled(*box) : *box);
        const dn::SubDNet net = s.net(id);
        const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, !flat);
        pickFaces(s, id, {1});
        s.run.start("Inset");
        CHECK(s.run.active() && s.run.prompt().wantsRay);
        for (const double w : {0.25, 0.6, 1.0, 1.5}) {
            const dn::Preview pv = s.previewAt(shownOn(net, skin, 1, P(w, 2.1, 4)));
            CHECK(std::abs(widthRead(pv) - w) < 0.02 && pv.shapes.size() == (flat ? 8 : 12) && pv.highlight);
        }
        const ON_3dPoint at = shownOn(net, skin, 1, P(2.2, 3.2, 4));  // nearest the far side: 0.8
        const dn::Preview pv = s.previewAt(at);
        const size_t undo = s.doc.undoCount();
        s.click(at);
        CHECK(!s.run.active() && s.doc.undoCount() == undo + 1);
        const dn::SubDNet after = s.net(id);
        CHECK(after.faces.size() == 10 && after.pts.size() == 12 && s.subd(id)->IsSolid());
        for (size_t i = 0; i < 8; ++i) CHECK(after.pts[i].DistanceTo(net.pts[i]) == 0);
        double nearest = 1e300;
        for (size_t i = 8; i < 12; ++i) nearest = std::min(nearest, std::min({after.pts[i].x, after.pts[i].y, 4 - after.pts[i].x, 4 - after.pts[i].y}));
        CHECK(std::abs(nearest - 0.8) < 0.01);
        const double off = offShown(pv, s.doc, id, flat);
        CHECK(off < 1e-6);
        // The inner face is picked: E goes on with it.
        const auto parts = s.doc.subdParts();
        CHECK(parts.size() == 1 && parts[0].kind == dn::SubDPartFace);
        s.run.start("ExtrudeSubD");
        s.run.typed("1");
        CHECK(!s.run.active() && s.net(id).faces.size() == 14);
        CHECK(s.doc.undo() && s.doc.undo() && s.net(id).faces.size() == 6);
        // Esc: nothing changed.
        pickFaces(s, id, {1});
        s.run.start("Inset");
        s.previewAt(at);
        s.run.input(dn::Input::escape());
        CHECK(!s.run.active() && s.net(id).faces.size() == 6 && s.doc.undoCount() == undo);
    }
}

// The widest inset: the cursor is held to it and told so; a typed width above it is refused with the number, and a
// smaller one is made. Typed on the command's line too.
TEST(fixes_77p_inset_limit_and_typed)
{
    Session s;
    s.view = perspectiveView(P(5, -9, 20), P(2, 2, 2));
    s.middle = P(2, 2, 2);
    const dn::ObjectId id = s.doc.add(*boxShape());
    const dn::SubDNet net = s.net(id);
    CHECK(std::abs(dn::insetWidthLimit(net, {1}) - 2) < 1e-6);
    const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
    pickFaces(s, id, {1});
    s.run.start("Inset");
    const dn::Preview pv = s.previewAt(shownOn(net, skin, 1, P(2, 2, 4)));
    CHECK(std::abs(widthRead(pv) - 1.98) < 1e-6 && pv.readout.find("the most") != std::string::npos);
    CHECK(pv.labels.size() == 1 && pv.labels[0].second == pv.readout);  // beside the cursor
    s.run.typed("5");
    CHECK(s.run.active() && s.heard("less than 2") && s.net(id).faces.size() == 6);
    s.run.typed("1.5");
    CHECK(!s.run.active() && s.net(id).faces.size() == 10);
    const dn::SubDNet inset = s.net(id);
    CHECK(std::any_of(inset.pts.begin(), inset.pts.end(), [](const ON_3dPoint& p) { return p.DistanceTo(ON_3dPoint(1.5, 1.5, 4)) < 1e-9; }));
    CHECK(s.doc.undo());
    pickFaces(s, id, {1});
    s.run.start("Inset", "2.5");
    CHECK(s.run.active() && s.net(id).faces.size() == 6);
    s.run.input(dn::Input::escape());
    pickFaces(s, id, {1});
    CHECK(s.line("Inset 1") && s.net(id).faces.size() == 10);
    // A width under the limit folds nothing over, one above it does: on the organic form's regions of several faces.
    const dn::SubDNet form = dn::subdNet(*organicShape(10));
    for (const std::vector<int>& region : {std::vector<int>{0}, std::vector<int>{0, 1}, std::vector<int>{230, 231, 232}}) {
        const double most = dn::insetWidthLimit(form, region);
        CHECK(most > 0);
        dn::SubDNet a = form, b = form;
        std::string under, over;
        dn::insetRegion(a, region, 0.99 * most, &under);
        dn::insetRegion(b, region, 1.01 * most, &over);
        CHECK(under.empty() && !over.empty());
    }
}

// The cursor carried off the region, over its silhouette and to where the region is seen edge on: the width goes on
// without a jump.
TEST(fixes_77p_inset_steady)
{
    for (const int way : {0, 1, 2}) {
        Session s;
        // 0: from above, past the rim and off the box; 1: the region bends out of sight; 2: seen edge on.
        s.view = way == 0 ? perspectiveView(P(5, -9, 20), P(2, 2, 2)) : parallelView(way == 1 ? ON_3dVector(0.2, 1, -0.25) : ON_3dVector(0, 1, -0.02));
        s.middle = P(2, 2, 2);
        s.pixel = 0.01;
        const dn::ObjectId id = s.doc.add(way == 2 ? *dn::subdWithAppearanceToggled(*boxShape()) : *boxShape());
        pickFaces(s, id, way == 1 ? std::vector<int>{1, 2} : std::vector<int>{1});
        const dn::SubDInset in = dn::subdInsetOf(s.doc);
        CHECK(in.regionCount() == 1);
        const dn::KnifeView view = dn::knifeView(s.view);
        double last = -1, jump = 0, most = 0;
        for (int k = 0; k <= 4000; ++k) {
            const ON_3dPoint p = P(2, 2, 3) + (k / 4000.0 * 12 - 6) * view.up;
            const double w = dn::subdInsetWidthAt(in, view, s.rayThrough(p), s.pixels());
            if (last >= 0) jump = std::max(jump, std::abs(w - last));
            last = w, most = std::max(most, w);
        }
        std::printf("    way %d: up to %.2f, the largest step %.3f\n", way, most, jump);
        CHECK(most > 0.5 && most < 8 && jump < 0.2);  // 0.003 of cursor a step; it runs faster where the surface turns away
    }
}

// Two regions: the width from the one under the cursor, both inset by it; symmetric copies inset as well; creases inside
// a region go with its faces.
TEST(fixes_77p_inset_regions_symmetry_creases)
{
    Session s;
    s.view = perspectiveView(P(8, -13, 14), P(2, 2, 2));
    s.middle = P(2, 2, 2);
    const dn::ObjectId id = s.doc.add(*dn::subdWithAppearanceToggled(*boxShape()));
    // The top and the bottom do not touch; the bottom is out of sight.
    pickFaces(s, id, {0, 1});
    s.run.start("Inset");
    s.click(P(0.7, 2, 4));
    const dn::SubDNet n = s.net(id);
    CHECK(!s.run.active() && n.faces.size() == 14 && n.pts.size() == 16 && s.heard("2 regions") && s.doc.subdParts().size() == 2);
    int low = 0, high = 0;
    for (size_t i = 8; i < n.pts.size(); ++i) {
        const ON_3dPoint p = n.pts[i];
        CHECK(std::abs(std::min({p.x, p.y, 4 - p.x, 4 - p.y}) - 0.7) < 1e-9);
        (p.z < 2 ? low : high)++;
    }
    CHECK(low == 4 && high == 4);

    Session m;
    m.view = s.view;
    CHECK(m.line("SubDBox XFaces=4 YFaces=2 ZFaces=1 -4,0,0 4,4,0 4"));
    const dn::ObjectId wide = m.doc.objects().back().id;
    const dn::SubDNet w = m.net(wide);
    int pick = -1;
    for (size_t f = 0; f < w.faces.size(); ++f)
        if (w.normal(int(f)).z > 0.9 && w.center(int(f)).x > 2 && w.center(int(f)).y < 2) pick = int(f);
    CHECK(pick >= 0);
    dn::setMirrorEdit({dn::MirrorAxis::X, false});
    pickFaces(m, wide, {pick});
    m.run.start("Inset", "0.5");
    dn::setMirrorEdit({});
    const dn::SubDNet both = m.net(wide);
    CHECK(both.faces.size() == w.faces.size() + 8 && both.pts.size() == w.pts.size() + 8);
    for (size_t i = w.pts.size(); i < both.pts.size(); ++i)
        CHECK(std::any_of(both.pts.begin(), both.pts.end(), [&](const ON_3dPoint& p) { return p.DistanceTo(P(-both.pts[i].x, both.pts[i].y, both.pts[i].z)) < 1e-9; }));

    // A crease across two faces inset together.
    dn::SubDNet c;
    c.pts = {P(0, 0, 0), P(2, 0, 0), P(4, 0, 0), P(0, 2, 0), P(2, 2, 0), P(4, 2, 0)};
    c.faces = {{0, 1, 4, 3}, {1, 2, 5, 4}};
    c.creases = {dn::SubDNet::key(1, 4)};
    const auto ring = dn::insetRegion(c, {0, 1}, 0.5);
    CHECK(ring.size() == 6 && c.creases.size() == 3);
    for (const auto& [a, b] : c.creases) CHECK(!c.facesOf(a, b).empty());
}

// Started with no faces picked: clicked inside the command, a face again takes it out, Enter, then the mouse; one undo.
TEST(fixes_77p_inset_picks_inside)
{
    Session s;
    s.view = perspectiveView(P(5, -9, 20), P(2, 2, 2));
    s.middle = P(2, 2, 2);
    const dn::ObjectId id = s.doc.add(*boxShape());
    const dn::SubDNet net = s.net(id);
    const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
    const dn::SubDIndex ix = dn::subdIndex(*s.subd(id));
    s.doc.clearSelection();
    s.run.start("Inset");
    CHECK(s.run.prompt().pickFaces && s.run.prompt().subdParts == dn::SubDPickFaces);
    auto face = [&](int f) { s.run.input(dn::Input::pickedFace(id, int(ix.faceIds[size_t(f)]), net.center(f))); };
    face(1);
    CHECK(s.run.active() && !s.run.prompt().pickFaces && s.doc.subdParts().size() == 1);
    face(2);
    CHECK(s.doc.subdParts().size() == 2);
    face(2);
    CHECK(s.doc.subdParts().size() == 1);
    s.enter();
    CHECK(s.run.active() && s.run.prompt().wantsRay);
    const size_t undo = s.doc.undoCount();
    s.click(shownOn(net, skin, 1, P(1, 2, 4)));
    CHECK(!s.run.active() && s.net(id).faces.size() == 10 && s.doc.undoCount() == undo + 1);
    CHECK(s.doc.undo() && s.net(id).faces.size() == 6);
}

// How long a mouse move takes: two regions of nine faces on the organic form. Printed.
TEST(fixes_77p_inset_time_of_a_move)
{
    for (const int side : {10, 30}) {
        Session s;
        s.view = perspectiveView(P(16, -24, 17), P(0, 0, 0));
        const dn::ObjectId id = s.doc.add(*organicShape(side));
        const dn::SubDNet net = s.net(id);
        const dn::KnifeSkin skin = dn::knifeSkin(net, s.doc.find(id)->geometry, true);
        const dn::KnifeView view = dn::knifeView(s.view);
        // The face seen first, and one far from it, each with the faces round it.
        auto round = [&](int f) {
            std::set<int> out{f};
            for (size_t g = 0; g < net.faces.size(); ++g)
                for (int v : net.faces[g])
                    if (std::find(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end(), v) != net.faces[size_t(f)].end()) out.insert(int(g));
            return out;
        };
        int front = 0, back = 0;
        for (size_t f = 0; f < net.faces.size(); ++f) {
            auto z = [&](int g) { return (net.center(g) - view.eye) * view.forward; };
            if (z(int(f)) < z(front)) front = int(f);
            if (z(int(f)) > z(back)) back = int(f);
        }
        std::set<int> all = round(front);
        const std::set<int> far = round(back);
        all.insert(far.begin(), far.end());
        pickFaces(s, id, std::vector<int>(all.begin(), all.end()));
        s.run.start("Inset");
        double total = 0, worst = 0;
        const int moves = 40;
        for (int k = 0; k < moves; ++k) {
            const auto& F = net.faces[size_t(front)];
            const ON_3dPoint p = shownOn(net, skin, front, net.pts[size_t(F[0])] + (0.1 + 0.8 * k / moves) * (net.pts[size_t(F[2])] - net.pts[size_t(F[0])]));
            const auto t0 = std::chrono::steady_clock::now();
            const dn::Preview pv = s.previewAt(p);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            CHECK(!pv.shapes.empty());
            total += ms, worst = std::max(worst, ms);
        }
        std::printf("    %zu faces, %zu picked: %.1f ms a move (worst %.1f)\n", net.faces.size(), all.size(), total / moves, worst);
        CHECK(total / moves < 400);
        s.run.input(dn::Input::escape());
    }
}
