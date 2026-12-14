// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE5 (docs/commands/section_cage.md): line-drawn base-mesh images as references: each view takes its own
// image (front and rear both given), and the images give the reference's extent by the object on them, not the
// whole picture.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/ImageSilhouette.h"
#include "core/Likeness.h"
#include "core/MeshPrimitives.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

dn::ObjectId addBox(dn::Document& doc, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    const std::array<ON_3dPoint, 8> c{P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                                      P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return doc.add(*dn::meshBox(c, 4, 4, 4));
}

// A white picture w x h px with a dark rectangle [x0, x1) x [y0, y1), placed with its lower left at `origin` on the
// plane (xa, ya), `width` model units wide.
dn::LikenessImage picture(const std::string& view, int w, int h, int x0, int x1, int y0, int y1, const ON_3dPoint& origin, const ON_3dVector& xa,
                          const ON_3dVector& ya, double width, const std::string& path)
{
    dn::LikenessImage im;
    im.view = view;
    im.image.width = w, im.image.height = h;
    im.image.pixels.assign(size_t(w) * size_t(h), 0xffffff);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) im.image.pixels[size_t(y) * size_t(w) + size_t(x)] = 0x303030;
    im.plane = ON_Plane(origin, xa, ya);
    im.width = width, im.height = width * h / w;
    im.path = path;
    return im;
}

}  // namespace

TEST(cage5_likeness_front_and_rear_images)
{
    // A body 100 wide (x), 40 high, 300 long (y). The front picture shows it 100 wide; the rear one (given after it)
    // 160 wide. Each view takes its own: front matches, rear does not. Before, both views took the last image that
    // looked along y.
    dn::Document doc;
    const auto body = addBox(doc, P(-50, -150, 0), P(50, 150, 40));
    // 0.5 model units a pixel, 400 x 180 px pictures centred on x = 0, the bottom of the shape at z = 0 (a margin of
    // backdrop all round: the border is how the backdrop is told)
    const dn::LikenessImage front = picture("front", 400, 180, 100, 300, 80, 160, P(-100, 400, -10), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1), 200, "front.png");
    const dn::LikenessImage rear = picture("rear", 400, 180, 40, 360, 80, 160, P(-100, -400, -10), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1), 200, "rear.png");
    dn::LikenessRequest q;
    q.ours = {body}, q.images = {front, rear}, q.views = {"front", "rear"}, q.lengthAxis = 1, q.halfAxis = -1;
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.why.empty());
    CHECK(r.views.size() == 2);
    if (r.views.size() == 2) {
        CHECK(r.views[0].ok && r.views[1].ok);
        CHECK(r.views[0].refPath == "front.png");
        CHECK(r.views[1].refPath == "rear.png");
        CHECK(r.views[0].iou > 0.95);
        CHECK(r.views[1].iou < 0.7);
    }
    // the viewports' names: Front is the front with the length along y, Back the rear
    dn::LikenessImage f2 = front, b2 = rear;
    f2.view = "Front", b2.view = "Back";
    q.images = {f2, b2};
    const dn::LikenessResult r2 = dn::measureLikeness(doc, q);
    CHECK(r2.views.size() == 2);
    if (r2.views.size() == 2) {
        CHECK(r2.views[0].refPath == "front.png");
        CHECK(r2.views[1].refPath == "rear.png");
    }
    // only a rear picture: the front view still uses it (looking along the same axis)
    q.images = {rear};
    const dn::LikenessResult r3 = dn::measureLikeness(doc, q);
    CHECK(r3.views.size() == 2 && r3.views[0].ok && r3.views[0].refPath == "rear.png");
}

TEST(cage5_likeness_image_extent_is_the_object)
{
    // A side picture 600 px wide (300 units, a margin of backdrop all round) with the body only 200 px (100 units) long in it: the reference's
    // length is the body's, not the picture's.
    dn::Document doc;
    const auto body = addBox(doc, P(-10, 0, 0), P(10, 100, 30));
    const dn::LikenessImage side = picture("side", 600, 220, 200, 400, 140, 200, P(0, -100, -10), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), 300, "side.png");
    dn::LikenessRequest q;
    q.ours = {body}, q.images = {side}, q.views = {"side"}, q.lengthAxis = 1, q.halfAxis = -1;
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.why.empty());
    CHECK(std::abs(r.length - 100) < 2);
    CHECK(std::abs(r.height - 30) < 2);
    CHECK(r.views.size() == 1 && r.views[0].ok && r.views[0].iou > 0.95);
    // the length axis read from the object, not the picture: a picture far wider than the body across (x) still
    // gives y as the length
    dn::LikenessImage top = picture("top", 900, 340, 420, 480, 20, 320, P(-225, -10, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), 450, "top.png");
    // the top picture: 0.5 a px, the body 30 wide (x 420..480 px -> -15..15), 150 long (rows 20..320 -> y 150..0)
    q.images = {side, top}, q.views = {"side", "top"}, q.lengthAxis = -1;
    const dn::LikenessResult r2 = dn::measureLikeness(doc, q);
    CHECK(r2.lengthAxis == 1);
}

TEST(cage5_wireframe_render_mask)
{
    // A shaded wireframe on a light grey backdrop (210): the object 100..300 x 60..140 px, white (235) with dark grid
    // lines every 20 px, half its cells shaded down to the backdrop's grey exactly; a soft cast shadow (195) under it
    // and to the right. With shadows and wireCells the mask is the object alone, its grey cells in.
    dn::RgbImage img;
    img.width = 400, img.height = 220;
    img.pixels.assign(400 * 220, 0xd2d2d2);
    auto put = [&](int x, int y, std::uint32_t c) { img.pixels[size_t(y) * 400 + size_t(x)] = c; };
    for (int y = 130; y < 175; ++y)
        for (int x = 120; x < 340; ++x) put(x, y, 0xc3c3c3);  // the shadow
    for (int y = 60; y < 140; ++y)
        for (int x = 100; x < 300; ++x) {
            const bool line = (x - 100) % 20 == 0 || (y - 60) % 20 == 0 || x == 299 || y == 139;
            const bool grey = ((x - 100) / 20 + (y - 60) / 20) % 2 == 1;
            put(x, y, line ? 0x202020 : grey ? 0xd2d2d2 : 0xebebeb);
        }
    dn::ObjectMaskOptions mo;
    mo.shadows = true, mo.wireCells = true;
    const dn::ObjectMask m = dn::objectMask(img, std::nullopt, mo);
    CHECK(!m.empty());
    CHECK(std::abs(m.box.left - 100) <= 2 && std::abs(m.box.right - 300) <= 2);
    CHECK(std::abs(m.box.top - 60) <= 2 && std::abs(m.box.bottom - 140) <= 2);
    CHECK(m.at(130, 70));    // a grey cell (the backdrop's colour) inside the wireframe
    CHECK(m.at(110, 70));    // a white cell
    CHECK(!m.at(320, 160));  // the shadow
    CHECK(m.pixels > 0.95 * 200 * 80);
    // without the options the grey cells stay open (the backdrop showing through) or the shadow comes in
    const dn::ObjectMask plain = dn::objectMask(img);
    CHECK(!plain.at(130, 70) || plain.at(320, 160));
}

TEST(cage5_likeness_traced_target_lines)
{
    // A body 100 wide, 40 high, 300 long (y). Ours: a straight line along the length at z = 30, x = 50. The side
    // picture (0.5 units a pixel, lower left at y = -200, z = -10) has a target traced on it at z = 35: 5 off in the
    // side view. A second target given as 3D points: z = 30 but x = 40: 0 off in the side view, 10 off in the top.
    dn::Document doc;
    const auto body = addBox(doc, P(-50, -150, 0), P(50, 150, 40));
    const dn::LikenessImage side = picture("side", 800, 140, 100, 700, 40, 120, P(50, -200, -10), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), 400, "side.png");
    dn::LikenessRequest q;
    q.ours = {body}, q.images = {side}, q.views = {"side"}, q.lengthAxis = 1, q.halfAxis = -1;
    std::vector<ON_3dPoint> ours;
    for (int i = 0; i <= 20; ++i) ours.push_back(P(50, -100 + 10 * i, 30));
    dn::LikenessLineSpec a;
    a.name = "traced";
    a.oursPoints = ours;
    a.imageView = "side";
    // z = 35 is row 140 - (35 + 10) / 0.5 = 50; y -100..100 is x 200..600
    a.refPixels = {ON_2dPoint(200, 50), ON_2dPoint(400, 50), ON_2dPoint(600, 50)};
    dn::LikenessLineSpec b;
    b.name = "points";
    b.oursPoints = ours;
    for (int i = 0; i <= 4; ++i) b.refPoints.push_back(P(40, -100 + 50 * i, 30));
    b.inViews = {"side", "top"};
    q.lines = {a, b};
    const dn::LikenessResult r = dn::measureLikeness(doc, q);
    CHECK(r.lines.size() == 2);
    if (r.lines.size() == 2) {
        const auto& la = r.lines[0];
        CHECK(la.hasRef);
        CHECK(std::abs(la.meanOff - 5) < 0.6 && std::abs(la.maxOff - 5) < 0.6);
        CHECK(la.perView.size() == 1 && la.perView[0].view == "side" && la.perView[0].ok);
        const auto& lb = r.lines[1];
        CHECK(lb.perView.size() == 2);
        if (lb.perView.size() == 2) {
            CHECK(lb.perView[0].ok && lb.perView[0].maxOff < 0.5);
            CHECK(lb.perView[1].ok && std::abs(lb.perView[1].meanOff - 10) < 0.5);
        }
    }
    // a target over part of ours only (y 0..100): ours is cut to its span, still 5 off (not the far end's distance)
    dn::LikenessLineSpec h = a;
    h.refPixels = {ON_2dPoint(400, 50), ON_2dPoint(500, 50), ON_2dPoint(600, 50)};
    q.lines = {h};
    const dn::LikenessResult r3 = dn::measureLikeness(doc, q);
    CHECK(r3.lines.size() == 1 && r3.lines[0].hasRef && r3.lines[0].maxOff < 6);
    // no image for the view: said, not guessed
    dn::LikenessLineSpec c = a;
    c.imageView = "top";
    q.lines = {c};
    const dn::LikenessResult r2 = dn::measureLikeness(doc, q);
    CHECK(r2.lines.size() == 1 && !r2.lines[0].hasRef && !r2.lines[0].why.empty());
}
