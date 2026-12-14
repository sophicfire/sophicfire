// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39F (docs/commands/batch39_plan.md): reading depth from one perspective image by fitting ellipses. Here the
// core's side with a pinhole camera of its own: an ellipse fitted to points and to a drawn disc's outline (all of it,
// or one side with the straight sides dropped), carried onto a known plane, onto a plane of known normal whose depth
// a rule fixes (its lowest point on the ground), and a true circle's two possible normals. The MCP side is tested live
// on DNURBS's own renders (tests/mcp/test_batch39f_live.py).
#include <cmath>
#include <vector>

#include "core/ImageMeasure.h"
#include "testing.h"

namespace {

bool near39f(double a, double b, double tol) { return std::fabs(a - b) <= tol; }
double rel39f(double got, double want) { return std::fabs(got - want) / std::fabs(want); }

// A pinhole camera: eye, looking at a target, focal length in pixels, an image of w x h.
struct Pinhole {
    ON_3dPoint eye;
    ON_3dVector fwd, right, up;
    double focal = 900, w = 1000, h = 800;
    Pinhole(const ON_3dPoint& e, const ON_3dPoint& target) : eye(e)
    {
        fwd = target - e;
        fwd.Unitize();
        right = ON_CrossProduct(fwd, ON_3dVector(0, 0, 1));
        right.Unitize();
        up = ON_CrossProduct(right, fwd);
    }
    ON_2dPoint project(const ON_3dPoint& p) const
    {
        const ON_3dVector v = p - eye;
        const double z = v * fwd;
        return ON_2dPoint(w / 2 + focal * (v * right) / z, h / 2 - focal * (v * up) / z);
    }
    ON_Line ray(const ON_2dPoint& q) const
    {
        return ON_Line(eye, eye + fwd + right * ((q.x - w / 2) / focal) + up * ((h / 2 - q.y) / focal));
    }
    dn::PixelRay pixelRay() const
    {
        return [this](const ON_2dPoint& q) { return ray(q); };
    }
};

// An ellipse in space: centre, its two half axes as vectors.
std::vector<ON_2dPoint> projected(const Pinhole& cam, const ON_3dPoint& c, const ON_3dVector& u, const ON_3dVector& v, int n = 360)
{
    std::vector<ON_2dPoint> pts;
    for (int i = 0; i < n; ++i) {
        const double t = 2 * M_PI * i / n;
        pts.push_back(cam.project(c + std::cos(t) * u + std::sin(t) * v));
    }
    return pts;
}

}  // namespace

// Points of an ellipse give it back; a disc's ellipse on the ground plane gives its radius and centre; a true circle's
// normal is one of the two found.
TEST(batch39f_fit_and_plane)
{
    // Plain fit: centre (300, 200), half axes 150 x 60, at 25 deg.
    dn::Ellipse2d e0;
    e0.cx = 300, e0.cy = 200, e0.a = 150, e0.b = 60, e0.angle = 25 * M_PI / 180;
    std::vector<ON_2dPoint> pts;
    for (int i = 0; i < 50; ++i) pts.push_back(e0.at(2 * M_PI * i / 50));
    double rms = 1;
    const auto e = dn::fitEllipse(pts, &rms);
    CHECK(e && near39f(e->cx, 300, 1e-6) && near39f(e->a, 150, 1e-6) && near39f(e->b, 60, 1e-6) && near39f(e->angle, e0.angle, 1e-8));
    CHECK(rms < 1e-6);
    // Half of it only (an arc), still found.
    std::vector<ON_2dPoint> arc(pts.begin(), pts.begin() + 26);
    const auto ea = dn::fitEllipse(arc);
    CHECK(ea && near39f(ea->a, 150, 1e-4) && near39f(ea->b, 60, 1e-4));
    // A line is no ellipse.
    CHECK(!dn::fitEllipse({ON_2dPoint(0, 0), ON_2dPoint(1, 1), ON_2dPoint(2, 2), ON_2dPoint(3, 3), ON_2dPoint(4, 4), ON_2dPoint(5, 5)}));

    // A circle of radius 1000 on the ground at (200, 100), seen from (3000, -6000, 4000).
    const Pinhole cam(ON_3dPoint(3000, -6000, 4000), ON_3dPoint(0, 0, 500));
    const auto img = dn::fitEllipse(projected(cam, ON_3dPoint(200, 100, 0), ON_3dVector(1000, 0, 0), ON_3dVector(0, 1000, 0)));
    CHECK(img.has_value());
    if (!img) return;
    const auto ground = dn::ellipseOnPlane(*img, cam.pixelRay(), ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1)));
    CHECK(ground && rel39f(ground->a, 1000) < 1e-4 && rel39f(ground->b, 1000) < 1e-4);
    CHECK(ground && ground->centre.DistanceTo(ON_3dPoint(200, 100, 0)) < 1);
    // As a true circle (plane unknown): one of the two normals is +z, its plane through the centre.
    const auto normals = dn::circleNormals(*img, cam.pixelRay(), ON_3dPoint(200, 100, 0));
    CHECK(!normals.empty() && normals.size() <= 2);
    double best = 180;
    for (const auto& n : normals) best = std::min(best, std::acos(std::min(1.0, std::fabs(n.normal.z))) * 180 / M_PI);
    CHECK(best < 0.5);
    for (const auto& n : normals) CHECK(n.roundness > 0.999);
}

// An ellipse 1200 x 700 standing in a plane of normal y (a wheel's rim, an elliptical section's face), its lowest point
// on the ground: the normal and that rule give its size; a drawn disc's outline gives its radius within 2%.
TEST(batch39f_normal_and_outline)
{
    const Pinhole cam(ON_3dPoint(-4000, -7000, 2500), ON_3dPoint(0, 0, 700));
    const ON_3dPoint c(300, 500, 700);
    const auto img = dn::fitEllipse(projected(cam, c, ON_3dVector(1200, 0, 0), ON_3dVector(0, 0, 700)));
    CHECK(img.has_value());
    if (!img) return;
    const ON_3dVector ny(0, 1, 0), z(0, 0, 1);
    const auto d = dn::solvePlaneOffset(*img, cam.pixelRay(), ny, 0, [&](const dn::SpaceEllipse& s) -> std::optional<double> { return s.lowest(z); });
    CHECK(d && near39f(*d, 500, 1));
    if (d) {
        const auto s = dn::ellipseOnPlane(*img, cam.pixelRay(), ON_Plane(ON_3dPoint(0, *d, 0), ny));
        CHECK(s && rel39f(s->a, 1200) < 1e-3 && rel39f(s->b, 700) < 1e-3 && s->centre.DistanceTo(c) < 2);
        CHECK(s && near39f(s->halfExtent(ON_3dVector(1, 0, 0)), 1200, 1) && near39f(s->halfExtent(z), 700, 1));
    }

    // A disc of radius 1000 on the ground drawn into an image (dark on light grey): its outline fitted.
    const Pinhole cam2(ON_3dPoint(2500, -5000, 3500), ON_3dPoint(0, 0, 0));
    dn::RgbImage pic;
    pic.width = 1000, pic.height = 800;
    pic.pixels.assign(size_t(pic.width) * size_t(pic.height), 0xd0d0d0);
    for (int y = 0; y < pic.height; ++y)
        for (int x = 0; x < pic.width; ++x) {
            const ON_Line r = cam2.ray(ON_2dPoint(x + 0.5, y + 0.5));
            double t = 0;
            ON_Intersect(r, ON_Plane(ON_3dPoint(0, 0, 0), z), &t);
            const ON_3dPoint p = r.PointAt(t);
            if (std::hypot(p.x, p.y) <= 1000) pic.pixels[size_t(y) * 1000 + size_t(x)] = 0x404858;
        }
    const dn::ImageBackground bg = dn::imageBackground(pic);
    const auto all = dn::pieceOutline(pic, bg, std::nullopt, dn::OutlineSide::All);
    int used = 0;
    const auto ed = dn::fitEllipseRobust(all, nullptr, &used);
    CHECK(ed.has_value() && used > 100);
    if (ed) {
        const auto s = dn::ellipseOnPlane(*ed, cam2.pixelRay(), ON_Plane(ON_3dPoint(0, 0, 0), z));
        CHECK(s && rel39f(s->a, 1000) < 0.02 && rel39f(s->b, 1000) < 0.02 && s->centre.DistanceTo(ON_3dPoint(0, 0, 0)) < 20);
    }
    // Only its bottom side (the front half), still the same circle.
    const auto bottom = dn::pieceOutline(pic, bg, std::nullopt, dn::OutlineSide::Bottom);
    const auto eb = dn::fitEllipseRobust(bottom);
    if (eb) {
        const auto s = dn::ellipseOnPlane(*eb, cam2.pixelRay(), ON_Plane(ON_3dPoint(0, 0, 0), z));
        CHECK(s && rel39f(s->a, 1000) < 0.03 && rel39f(s->b, 1000) < 0.03);
    } else {
        CHECK(false);
    }
}

// A flat ellipse (235 x 37 px) drawn as a ring: its outline still fits (the ends do not run away).
TEST(batch39f_flat_ring)
{
    dn::RgbImage pic;
    pic.width = 988, pic.height = 714;
    pic.pixels.assign(size_t(pic.width) * size_t(pic.height), 0xa0a3a8);
    for (int y = 0; y < pic.height; ++y)
        for (int x = 0; x < pic.width; ++x) {
            const double u = (x + 0.5 - 494) / 235, v = (y + 0.5 - 362) / 37;
            const double r = std::sqrt(u * u + v * v);
            if (r <= 1 && r >= 0.93) pic.pixels[size_t(y) * 988 + size_t(x)] = 0x101010;
        }
    const dn::ImageBackground bg = dn::imageBackground(pic);
    const auto pts = dn::pieceOutline(pic, bg, std::nullopt, dn::OutlineSide::All);
    int used = 0;
    double rms = 0;
    const auto e = dn::fitEllipseRobust(pts, &rms, &used);
    std::printf("  flat ring: %zu points, used %d, %.2f x %.2f at (%.1f, %.1f), rms %.2f\n", pts.size(), used, e ? e->a : 0, e ? e->b : 0, e ? e->cx : 0,
                e ? e->cy : 0, rms);
    CHECK(e && std::fabs(e->a - 235) < 1.5 && std::fabs(e->b - 37) < 1.5);
}
