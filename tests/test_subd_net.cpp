// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The SubD control net editing underneath docs/commands/subd_edit.md and the loops of docs/commands/subd_select.md.
#include <cmath>
#include <memory>

#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_SubD> box(int n = 1)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(4, 0, 0), P(4, 4, 0), P(0, 4, 0), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    return std::unique_ptr<ON_SubD>(ON_SubD::CreateSubDBox(c, ON_SubDEdgeTag::Smooth, unsigned(n), unsigned(n), unsigned(n), nullptr));
}

// The face whose centre is highest.
int topFace(const dn::SubDNet& net)
{
    int best = 0;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (net.center(int(f)).z > net.center(best).z) best = int(f);
    return best;
}

bool closedValid(const ON_SubD& s) { return s.IsValid() && s.IsSolid(); }

}  // namespace

TEST(subdnet_round_trip)
{
    auto b = box(2);
    const dn::SubDNet net = dn::subdNet(*b);
    CHECK(net.pts.size() == 26 && net.faces.size() == 24);
    std::string why;
    auto s = dn::subdOfNet(net, b.get(), &why);
    CHECK(s && closedValid(*s) && s->FaceCount() == 24 && s->VertexCount() == 26);
    if (!s) return;
    CHECK(dn::subdControlPoints(*s) == dn::subdControlPoints(*b));
    // The box's faces turn outwards: the top face's normal points up.
    CHECK(net.normal(topFace(net)).z > 0.99);
}

TEST(subdnet_insert_edge_ring)
{
    auto b = box(1);
    dn::SubDNet net = dn::subdNet(*b);
    // A vertical edge of the box: a ring round the four sides.
    int a = -1, c = -1;
    for (const auto& [k, n] : net.edges())
        if (std::abs(net.pts[size_t(k.first)].x - net.pts[size_t(k.second)].x) < 1e-9 &&
            std::abs(net.pts[size_t(k.first)].y - net.pts[size_t(k.second)].y) < 1e-9)
            a = k.first, c = k.second;
    CHECK(a >= 0);
    const int made = dn::insertEdgeRing(net, a, c, 0.5, true);
    CHECK(made >= 0 && net.faces.size() == 10 && net.pts.size() == 12);
    auto s = dn::subdOfNet(net, b.get());
    CHECK(s && closedValid(*s) && s->FaceCount() == 10);
    // Single: only the two faces on either side.
    dn::SubDNet one = dn::subdNet(*b);
    CHECK(dn::insertEdgeRing(one, a, c, 0.5, false) >= 0 && one.faces.size() == 8);
    auto s1 = dn::subdOfNet(one, b.get());
    CHECK(s1 && closedValid(*s1));
}

TEST(subdnet_extrude_face)
{
    auto b = box(1);
    dn::SubDNet net = dn::subdNet(*b);
    const int top = topFace(net);
    const auto sides = dn::extrudeFaces(net, {top}, 10, ON_3dVector::UnsetVector);
    CHECK(sides.size() == 4 && net.faces.size() == 10);
    CHECK(std::abs(net.center(top).z - 14) < 1e-9);
    auto s = dn::subdOfNet(net, b.get());
    CHECK(s && closedValid(*s) && s->FaceCount() == 10);
}

TEST(subdnet_bevel_edge)
{
    auto b = box(2);
    dn::SubDNet net = dn::subdNet(*b);
    // A middle edge on the top face, across it.
    int a = -1, c = -1;
    for (const auto& [k, n] : net.edges()) {
        const ON_3dPoint p = net.pts[size_t(k.first)], q = net.pts[size_t(k.second)];
        if (std::abs(p.z - 4) < 1e-9 && std::abs(q.z - 4) < 1e-9 && std::abs(p.x - 2) < 1e-9 && std::abs(q.x - 2) < 1e-9) a = k.first, c = k.second;
    }
    CHECK(a >= 0);
    const size_t before = net.faces.size();
    std::string why;
    const auto made = dn::bevelEdges(net, {{a, c}}, 0.3, 1, &why);
    CHECK(!made.empty());
    auto s = dn::subdOfNet(net, b.get(), &why);
    CHECK(s && closedValid(*s) && net.faces.size() > before);
    // A whole loop round the box: clean quads.
    dn::SubDNet loop = dn::subdNet(*b);
    auto ids = dn::subdIndex(*b);
    std::vector<std::pair<int, int>> ring;
    for (const auto& [k, n] : loop.edges()) {
        const ON_3dPoint p = loop.pts[size_t(k.first)], q = loop.pts[size_t(k.second)];
        if (std::abs(p.z - 2) < 1e-9 && std::abs(q.z - 2) < 1e-9) ring.push_back(k);
    }
    CHECK(ring.size() == 8);
    const auto strip = dn::bevelEdges(loop, ring, 0.3, 2, &why);
    CHECK(strip.size() == 8);
    auto s2 = dn::subdOfNet(loop, b.get(), &why);
    CHECK(s2 && closedValid(*s2) && s2->FaceCount() == 24 + 16);
}

TEST(subdnet_bridge_fill_stitch)
{
    // Two open tubes (boxes without top and bottom), one above the other: bridged into one tube, then its ends filled.
    auto tube = [](double z0) {
        dn::SubDNet n;
        for (int k = 0; k < 2; ++k)
            for (int i = 0; i < 4; ++i) {
                const double a = i * ON_PI / 2;
                n.pts.push_back(P(std::cos(a), std::sin(a), z0 + k));
            }
        for (int i = 0; i < 4; ++i) n.faces.push_back({i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i});
        return n;
    };
    dn::SubDNet net = tube(0);
    const int off = net.append(tube(3));
    std::vector<std::pair<int, int>> topA, botB;
    for (int i = 0; i < 4; ++i) topA.push_back({4 + i, 4 + (i + 1) % 4}), botB.push_back({off + i, off + (i + 1) % 4});
    auto ca = dn::openEdgeChains(net, topA), cb = dn::openEdgeChains(net, botB);
    CHECK(ca.size() == 1 && cb.size() == 1 && ca[0].closed && cb[0].closed);
    const auto made = dn::bridgeChains(net, ca[0], cb[0], 2);
    CHECK(made.size() == 8);
    auto s = dn::subdOfNet(net);
    CHECK(s && s->IsValid() && s->FaceCount() == 16);
    // Fill both ends: closed.
    std::vector<std::pair<int, int>> open;
    for (const auto& [k, n] : net.edges())
        if (n == 1) open.push_back(k);
    for (const auto& c : dn::openEdgeChains(net, open)) dn::fillChain(net, c);
    auto closed = dn::subdOfNet(net);
    CHECK(closed && closedValid(*closed));
    // Unequal: 4 edges to 6.
    dn::SubDNet u = tube(0);
    dn::SubDNet six;
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 6; ++i) six.pts.push_back(P(std::cos(i * ON_PI / 3), std::sin(i * ON_PI / 3), 3 + k));
    for (int i = 0; i < 6; ++i) six.faces.push_back({i, (i + 1) % 6, 6 + (i + 1) % 6, 6 + i});
    const int o6 = u.append(six);
    std::vector<std::pair<int, int>> e6;
    for (int i = 0; i < 6; ++i) e6.push_back({o6 + i, o6 + (i + 1) % 6});
    const auto m2 = dn::bridgeChains(u, dn::openEdgeChains(u, topA)[0], dn::openEdgeChains(u, e6)[0], 1);
    CHECK(m2.size() >= 6);
    auto su = dn::subdOfNet(u);
    CHECK(su && su->IsValid());
    // Stitch: two tubes touching end to end become one.
    dn::SubDNet st = tube(0);
    const int o2 = st.append(tube(1.0001));
    std::vector<std::pair<int, int>> b2;
    for (int i = 0; i < 4; ++i) b2.push_back({o2 + i, o2 + (i + 1) % 4});
    CHECK(dn::stitchChains(st, dn::openEdgeChains(st, topA)[0], dn::openEdgeChains(st, b2)[0]));
    CHECK(st.pts.size() == 12 && st.faces.size() == 8);
    auto ss = dn::subdOfNet(st);
    CHECK(ss && ss->IsValid());
}

TEST(subdnet_merge_offset_repair)
{
    auto b = box(2);
    dn::SubDNet net = dn::subdNet(*b);
    // The four faces of the top merged into one.
    std::vector<int> top;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (net.center(int(f)).z > 3.99) top.push_back(int(f));
    CHECK(top.size() == 4);
    CHECK(dn::mergeFaces(net, top));
    CHECK(net.faces.size() == 21 && net.pts.size() == 25);
    auto s = dn::subdOfNet(net, b.get());
    CHECK(s && closedValid(*s));
    // Offset as a solid shell: twice the faces, two closed pieces.
    dn::SubDNet o = dn::subdNet(*b);
    std::vector<ON_3dVector> normals;
    for (const auto& p : o.pts) {
        ON_3dVector d = p - P(2, 2, 2);
        d.Unitize();
        normals.push_back(d);
    }
    CHECK(dn::offsetNet(o, 0.5, normals, true));
    auto so = dn::subdOfNet(o);
    CHECK(so && so->IsValid() && so->FaceCount() == 48);
    // Repair: a doubled point and a repeated face.
    dn::SubDNet r = dn::subdNet(*b);
    r.pts.push_back(r.pts[0]);
    r.faces[0][0] == 0 ? r.faces[0][0] = int(r.pts.size()) - 1 : 0;
    r.faces.push_back(r.faces[1]);
    std::string report;
    CHECK(dn::repairNet(r, 1e-6, report) && !report.empty());
    auto sr = dn::subdOfNet(r);
    CHECK(sr && closedValid(*sr) && sr->FaceCount() == 24);
}

TEST(subdnet_loops)
{
    auto b = box(2);
    const dn::SubDIndex x = dn::subdIndex(*b);
    const dn::SubDNet net = dn::subdNet(*b);
    // An edge round the middle (z = 2): its loop is the 8 edges round the box.
    unsigned mid = 0;
    for (const auto& [id, ab] : x.edges)
        if (std::abs(net.pts[size_t(ab.first)].z - 2) < 1e-9 && std::abs(net.pts[size_t(ab.second)].z - 2) < 1e-9) mid = id;
    CHECK(mid != 0);
    CHECK(dn::subdEdgeLoop(*b, mid).size() == 8);
    CHECK(dn::subdEdgeRing(*b, mid).size() == 8);
    // Two side faces next to each other round the middle: a loop of 8 faces.
    std::vector<unsigned> low;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint c = net.center(int(f));
        if (std::abs(c.z - 1) < 1e-9 && std::abs(c.y) < 1e-9) low.push_back(x.faceIds[f]);
    }
    CHECK(low.size() == 2);
    if (low.size() == 2) CHECK(dn::subdFaceLoop(*b, low[0], low[1]).size() == 8);
    CHECK(dn::subdEdgesOfType(*b, 0).size() == 48 && dn::subdEdgesOfType(*b, 1).empty());
}

TEST(subdnet_symmetry_points)
{
    auto b = box(2);
    const ON_Symmetry sym = ON_Symmetry::CreateReflectSymmetry(ON_PlaneEquation(1, 0, 0, -2), ON_Symmetry::Coordinates::Object);
    CHECK(sym.IsSet());
    dn::setSubDSymmetry(*b, sym);
    CHECK(dn::subdSymmetry(*b).IsSet());
    auto pts = dn::subdControlPoints(*b);
    CHECK(dn::pointsSymmetric(pts, sym));
    // Move a point on the x = 0 side: its mirror at x = 4 follows; a point on the plane stays on it.
    size_t i0 = 0, onPlane = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (pts[i].x < 1e-9 && pts[i].y > 1 && pts[i].y < 3 && pts[i].z > 1 && pts[i].z < 3) i0 = i;
        if (std::abs(pts[i].x - 2) < 1e-9 && pts[i].z > 3.9 && std::abs(pts[i].y - 2) < 1e-9) onPlane = i;
    }
    auto moved = pts;
    moved[i0] += ON_3dVector(-1, 0, 0);
    moved[onPlane] += ON_3dVector(0.5, 0, 0.5);
    auto s = dn::subdWithControlPoints(*b, moved);
    CHECK(s);
    if (!s) return;
    const auto now = dn::subdControlPoints(*s);
    CHECK(dn::pointsSymmetric(now, sym));
    CHECK(std::abs(now[onPlane].x - 2) < 1e-9 && std::abs(now[onPlane].z - 4.5) < 1e-9);
    // Kept through a copy and a move.
    ON_SubD copy(*s);
    copy.Transform(ON_Xform::TranslationTransformation(10, 0, 0));
    const ON_Symmetry moved2 = dn::subdSymmetry(copy);
    CHECK(moved2.IsSet() && std::abs(moved2.ReflectionPlane().ValueAt(P(12, 0, 0))) < 1e-9);
}
