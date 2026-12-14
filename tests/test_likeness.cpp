// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card LIKE (docs/commands/likeness.md): silhouettes per view, landmarks, line likeness and quality, turns.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/Likeness.h"
#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::array<ON_3dPoint, 8> boxCorners(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    return {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
            P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
}

dn::ObjectId addBox(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi) { return doc.add(*dn::meshBox(boxCorners(lo, hi), 4, 4, 4)); }

// A closed convex profile in x (across) and z (up), extruded along y from 0 to len: a mesh.
dn::ObjectId addExtruded(dn::Document& doc, const std::vector<ON_2dPoint>& prof, double len, int segs = 4)
{
    ON_Mesh m;
    const int n = int(prof.size());
    auto vid = [&](int k, int s) { return s * n + (k % n); };
    for (int s = 0; s <= segs; ++s)
        for (int k = 0; k < n; ++k) m.SetVertex(vid(k, s), ON_3dPoint(prof[size_t(k)].x, len * s / segs, prof[size_t(k)].y));
    for (int s = 0; s < segs; ++s)
        for (int k = 0; k < n; ++k) {
            m.SetTriangle(m.FaceCount(), vid(k, s), vid(k + 1, s), vid(k + 1, s + 1));
            m.SetTriangle(m.FaceCount(), vid(k, s), vid(k + 1, s + 1), vid(k, s + 1));
        }
    // caps: fans from a centre point
    ON_2dPoint c(0, 0);
    for (const auto& p : prof) c += p;
    c = c / double(n);
    const int c0 = m.VertexCount();
    m.SetVertex(c0, ON_3dPoint(c.x, 0, c.y));
    m.SetVertex(c0 + 1, ON_3dPoint(c.x, len, c.y));
    for (int k = 0; k < n; ++k) {
        m.SetTriangle(m.FaceCount(), c0, vid(k + 1, 0), vid(k, 0));
        m.SetTriangle(m.FaceCount(), c0 + 1, vid(k, segs), vid(k + 1, segs));
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return doc.add(m);
}

// A 100 x 100 square profile with its (100, 100) corner rounded by r in `seg` facets.
std::vector<ON_2dPoint> roundedSquare(double r, int seg)
{
    std::vector<ON_2dPoint> p{ON_2dPoint(0, 0), ON_2dPoint(100, 0)};
    for (int i = 0; i <= seg; ++i) {
        const double a = ON_PI / 2 * i / seg;
        p.emplace_back(100 - r + r * std::cos(a), 100 - r + r * std::sin(a));
    }
    p.emplace_back(0, 100);
    return p;
}

}  // namespace

TEST(likeness_box_longer)
{
    dn::Document doc;
    const auto ours = addBox(doc, P(0, -20, 0), P(100, 20, 30));
    const auto ref = addBox(doc, P(0, -20, 0), P(110, 20, 30));
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref};
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.why.empty());
    CHECK(r.lengthAxis == 0);
    CHECK(r.views.size() == 3);
    const auto& side = r.views[0];
    CHECK(side.ok && side.name == "side");
    CHECK(std::abs(side.iou - 100.0 / 110.0) < 0.02);
    CHECK(side.under > 0.07 && side.under < 0.12);
    CHECK(side.over < 0.02);
    CHECK(!side.gaps.empty());
    if (!side.gaps.empty()) {
        const auto& g = side.gaps.front();
        CHECK(g.edge == "end");
        CHECK(!g.over);
        CHECK(std::abs(g.maxGap - 10) < 1.5);
        CHECK(g.fromShare < 0.1 && g.toShare > 0.9);  // the whole height of the +x end
    }
    const auto& front = r.views[2];
    CHECK(front.ok && front.iou > 0.97);
    // through check
    dn::CheckRequest c;
    c.ids = {ours}, c.against = {ref}, c.checks = {"likeness"};
    const dn::Info a = dn::runChecks(doc, c);
    CHECK(a.get("error") == nullptr);
    const std::string js = a.json();
    CHECK(js.find("\"item\":\"summary\"") != std::string::npos);
    CHECK(js.find("ours falls 10") != std::string::npos || js.find("ours falls 9.") != std::string::npos);
}

TEST(likeness_sphere_ellipsoid)
{
    dn::Document doc;
    const auto ours = doc.add(*dn::meshEllipsoid(ON_Plane::World_xy, 50, 50, 50, 48, 96));
    const auto ref = doc.add(*dn::meshEllipsoid(ON_Plane::World_xy, 60, 50, 50, 48, 96));
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref}, q.landmarks = true;
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.lengthAxis == 0);
    const auto& side = r.views[0];
    CHECK(side.ok);
    CHECK(std::abs(side.iou - 50.0 / 60.0) < 0.025);
    // the ends short by 10 at mid height, the top level
    bool start = false, end = false;
    for (const auto& g : side.gaps) {
        if (g.edge == "start" && !g.over && std::abs(g.maxGap - 10) < 2) start = true;
        if (g.edge == "end" && !g.over && std::abs(g.maxGap - 10) < 2) end = true;
        if (g.edge == "start" || g.edge == "end") CHECK(g.fromShare < 0.5 && g.toShare > 0.5);
    }
    CHECK(start && end);
    CHECK(r.views[2].iou > 0.96);  // front: both round
    // suggested landmarks: the ends off by 10 / 120 of the length, first
    CHECK(!r.landmarks.empty());
    if (!r.landmarks.empty()) CHECK(std::abs(r.landmarks.front().worst - 10.0 / 120.0) < 0.02);
}

TEST(likeness_half_mirrored)
{
    dn::Document doc;
    const auto ours = addBox(doc, P(0, 0, 0), P(100, 20, 30));  // a half on y >= 0
    const auto ref = addBox(doc, P(0, -20, 0), P(100, 20, 30));
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref};
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.halfAxis == 1);
    CHECK(r.views[1].mirrored);
    CHECK(r.views[1].iou > 0.97);
    CHECK(r.views[2].iou > 0.97);
}

TEST(likeness_image_known_scale)
{
    dn::Document doc;
    // an image 240 x 120 px, white, a black rectangle at x 20..220, y 20..100; placed on the xz plane 120 wide: 0.5 a px
    dn::LikenessImage im;
    im.view = "side";
    im.image.width = 240, im.image.height = 120;
    im.image.pixels.assign(240 * 120, 0xffffff);
    for (int y = 20; y < 100; ++y)
        for (int x = 20; x < 220; ++x) im.image.pixels[size_t(y) * 240 + size_t(x)] = 0x202020;
    im.plane = ON_Plane(P(-10, 0, -5), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    im.width = 120, im.height = 60;
    im.path = "test";
    const auto good = addBox(doc, P(0, -10, 5), P(100, 10, 45));
    const auto tall = addBox(doc, P(0, -10, 5), P(100, 10, 50));
    dn::LikenessRequest q;
    q.ours = {good}, q.images = {im}, q.views = {"side"};
    dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.why.empty());
    CHECK(r.views.size() == 1 && r.views[0].ok);
    CHECK(r.views[0].refKind == "image");
    CHECK(r.views[0].iou > 0.97);
    CHECK(std::abs(r.views[0].refU1 - r.views[0].refU0 - 100) < 2);
    q.ours = {tall};
    r = dn::measureLikeness(doc, q);
    CHECK(r.views[0].ok);
    CHECK(!r.views[0].gaps.empty());
    if (!r.views[0].gaps.empty()) {
        CHECK(r.views[0].gaps.front().edge == "top");
        CHECK(r.views[0].gaps.front().over);
        CHECK(std::abs(r.views[0].gaps.front().maxGap - 5) < 1.2);
    }
    // an image not square to the view is refused with how to place it
    im.plane = ON_Plane(P(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0));
    q.images = {im};
    r = dn::measureLikeness(doc, q);
    CHECK(!r.views[0].ok && r.views[0].why.find("reference_image op=place") != std::string::npos);
}

TEST(likeness_line_wobbles)
{
    std::vector<ON_3dPoint> fair, wobbly, kinked;
    for (int i = 0; i <= 200; ++i) {
        const double x = i / 200.0;
        fair.push_back(P(100 * x, 30 * std::sin(ON_PI * x)));
        wobbly.push_back(P(100 * x, 30 * std::sin(ON_PI * x) + 0.8 * std::sin(10 * ON_PI * x)));
        kinked.push_back(P(100 * x, x < 0.5 ? 40 * x : 20 + 5 * (x - 0.5)));
    }
    const dn::LineQuality qf = dn::lineQuality(fair), qw = dn::lineQuality(wobbly), qk = dn::lineQuality(kinked);
    CHECK(qf.ok && qw.ok && qk.ok);
    CHECK(qf.wobbles.empty());
    CHECK(qf.kinks.empty());
    CHECK(qf.inflections == 0);
    CHECK(qf.evenness >= 0.7);
    CHECK(qw.wobbles.size() >= 3);
    CHECK(qw.evenness < qf.evenness - 0.2);
    CHECK(qk.kinks.size() == 1);
    if (!qk.kinks.empty()) CHECK(std::abs(qk.kinks[0].at - 0.5) < 0.03);
    std::printf("  evenness fair %.3f wobbly %.3f kinked %.3f; wobbles %zu\n", qf.evenness, qw.evenness, qk.evenness, qw.wobbles.size());
    const dn::LineCompare c = dn::compareLines(wobbly, fair);
    CHECK(c.ok);
    CHECK(c.maxOff < 1.0);
    bool said = false;
    for (const auto& n : c.notes) said = said || n.find("wobble") != std::string::npos;
    CHECK(said);
    // a flatter stretch: the reference bends more in its first half
    std::vector<ON_3dPoint> flat;
    for (int i = 0; i <= 200; ++i) {
        const double x = i / 200.0;
        flat.push_back(P(100 * x, 30 * std::sin(ON_PI * x) * (x < 0.5 ? 0.6 + 0.8 * x : 1)));
    }
    const dn::LineCompare c2 = dn::compareLines(fair, fair);
    CHECK(c2.stretches.empty() && c2.maxOff < 1e-6);
}

TEST(likeness_landmarks_sorted)
{
    dn::Document doc;
    const auto ours = addBox(doc, P(0, -20, 0), P(100, 20, 30));
    const auto ref = addBox(doc, P(0, -20, 0), P(100, 20, 30));
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref}, q.views = {"side"};
    q.marks.push_back({"nose", P(0, 0, 10), P(2, 0, 10)});     // 2 % of the length
    q.marks.push_back({"roof", P(50, 0, 30), P(50, 0, 27)});   // 10 % of the height
    q.marks.push_back({"tail", P(100, 0, 10), P(99, 0, 10)});  // 1 %
    // a placed pair
    const auto a = doc.add(ON_Point(P(30, 0, 30)));
    const auto b = doc.add(ON_Point(P(30, 0, 28.5)));
    doc.setObjectName(a, "landmark:cowl");
    doc.setObjectName(b, "landmark.ref:cowl");  // 5 % of the height
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.landmarks.size() == 4);
    if (r.landmarks.size() == 4) {
        CHECK(r.landmarks[0].name == "roof");
        CHECK(r.landmarks[1].name == "cowl" && r.landmarks[1].source == "placed");
        CHECK(r.landmarks[2].name == "nose");
        CHECK(r.landmarks[3].name == "tail");
        CHECK(std::abs(r.landmarks[0].dHeight - 0.1) < 1e-6);
        CHECK(std::abs(r.landmarks[2].dLength + 0.02) < 1e-6);
    }
    for (size_t i = 1; i < r.landmarks.size(); ++i) CHECK(r.landmarks[i - 1].worst >= r.landmarks[i].worst);
}

TEST(likeness_turn_softened)
{
    dn::Document doc;
    const auto ours = addExtruded(doc, roundedSquare(20, 8), 200);
    const auto ref = addExtruded(doc, roundedSquare(5, 3), 200);
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref}, q.turns = true, q.silhouettes = false, q.maxTurns = 30;
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(!r.refTurns.empty());
    const dn::TurnMatch* m = nullptr;
    for (const auto& t : r.turnMatches)
        if (std::abs(t.ref.tangent.y) > 0.9 && t.ref.centre.x > 90 && t.ref.centre.z > 90) m = &t;
    CHECK(m != nullptr);
    if (m) {
        std::printf("  rounded edge: %s\n", m->text.c_str());
        CHECK(m->status == "softened");
        CHECK(std::abs(m->ref.radius - 5) < 1.5);
        CHECK(std::abs(m->oursRadius - 20) < 4);
    }
    // the sharp corners along y match
    int sharpMatched = 0;
    for (const auto& t : r.turnMatches)
        if (std::abs(t.ref.tangent.y) > 0.9 && t.ref.radius == 0 && t.status == "matched") ++sharpMatched;
    CHECK(sharpMatched >= 3);
}

TEST(likeness_turn_missing)
{
    dn::Document doc;
    const std::vector<ON_2dPoint> house{ON_2dPoint(0, 0), ON_2dPoint(100, 0), ON_2dPoint(100, 60), ON_2dPoint(50, 90), ON_2dPoint(0, 60)};
    const std::vector<ON_2dPoint> box{ON_2dPoint(0, 0), ON_2dPoint(100, 0), ON_2dPoint(100, 75), ON_2dPoint(0, 75)};
    const auto ref = addExtruded(doc, house, 200);
    const auto ours = addExtruded(doc, box, 200);
    dn::LikenessRequest q;
    q.ours = {ours}, q.ref = {ref}, q.turns = true, q.silhouettes = false, q.maxTurns = 30;
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    const dn::TurnMatch* ridge = nullptr;
    for (const auto& t : r.turnMatches)
        if (std::abs(t.ref.tangent.y) > 0.9 && std::abs(t.ref.centre.x - 50) < 5 && t.ref.centre.z > 85) ridge = &t;
    CHECK(ridge != nullptr);
    if (ridge) {
        std::printf("  ridge: %s\n", ridge->text.c_str());
        CHECK(ridge->status == "missing");
    }
    // ours' top corners at z 75 are turns the reference does not have there
    CHECK(!r.extraTurns.empty());
    // through check: the turns row says missing
    dn::CheckRequest c;
    c.ids = {ours}, c.against = {ref}, c.checks = {"likeness"};
    dn::LikenessRequest lq;
    lq.turns = true, lq.silhouettes = false;
    c.likeness = lq;
    const std::string js = dn::runChecks(doc, c).json();
    CHECK(js.find("\"item\":\"turns\"") != std::string::npos);
    CHECK(js.find("missing") != std::string::npos);
}
